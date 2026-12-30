using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;

public record BuildKitFile(string Path, string Sha256);
public record LocalBuildStep(string Name, string Tool, string[] Arguments);
public record LocalBuildKit(int Format, string RuntimeAbi, string Architecture, string ElfSha256,
                            BuildKitFile[] Files, LocalBuildStep[] Steps, string[] Outputs,
                            string? Toolchain = null);
public record LocalBuildReceipt(int Format, string KitSha256, string ElfSha256, string Architecture,
                                BuildKitFile[] Outputs);

// A kit contains independent tools/runtime inputs; the final game is built only in user storage.
public static partial class LocalGameBuild {
    public const string ManifestName = "build-kit.json";
    static readonly JsonSerializerOptions Json =
        new() { PropertyNameCaseInsensitive = true, WriteIndented = true };
    // Windows and Linux packages carry a build kit; macOS packages ship the native game.
    public static bool BuildsLocally(string root) => AppLayout.Packaged(root) &&
        (OperatingSystem.IsWindows() || OperatingSystem.IsLinux());
    internal static string KitArchitecture => OperatingSystem.IsLinux() ? "linux-x64" : "win-x64";
    // A Linux kit names each game's executable; Windows kits use one name for both.
    internal static string ExecutableName(string game = "file1") =>
        !OperatingSystem.IsLinux() ? "reo_recomp.exe" : game == "file2" ? "reo_recomp_file2" : "reo_recomp";
    // The Linux sysroot has headers whose names differ only in case.
    static StringComparer PathNames =>
        OperatingSystem.IsLinux() ? StringComparer.Ordinal : StringComparer.OrdinalIgnoreCase;
    static string KitFolder(string root, string game = "file1") => PayloadFolder(root, game);
    public static bool Available(string root, string game = "file1") => File.Exists(Path.Combine(KitFolder(root, game),
                                                                          ManifestName)) ||
                                                 HasPayload(root, game);

    // Windows will not start a program, or run one in a folder, whose path passes 259
    // characters, even though the build scripts reach deeper files through extended paths.
    // The build's working folder and its Python sit about 90-100 characters below the data
    // folder, so the data folder itself must stay within 150.
    public const int MaxDataFolderLength = 150;
    const int MaxProcessPath = 245;
    public static string? DataFolderProblem(string dataFolder) {
        if (!OperatingSystem.IsWindows())
            return null;
        int length = Path.TrimEndingDirectorySeparator(Path.GetFullPath(dataFolder)).Length;
        return length <= MaxDataFolderLength ? null : TooDeep(length);
    }
    static string TooDeep(int length) =>
        $"This folder is too deep for Windows to build the game (the data folder path is {length} characters; " +
        $"at most {MaxDataFolderLength}). Move the launcher folder somewhere shorter, such as D:\\Outbreak, " +
        "or choose a shorter storage folder in Game files.";

    public static string TargetPath(string root, string game = "file1", string? home = null) {
        string manifest = Path.Combine(KitFolder(root, game), ManifestName);
        string kitHash =
            PayloadIdentity(root, game) ?? (File.Exists(manifest) ? Sha(manifest) : "missing-build-kit");
        string identity = Convert
                              .ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(
                                  kitHash + "\n" + DiscImport.ExpectedElf(game) + "\n" + KitArchitecture)))
                              .ToLowerInvariant();
        return Path.Combine(home ?? Path.Combine(Settings.Home, "local-games"), game, identity,
                            "ready", ExecutableName(game));
    }

    static string Sha(string file) {
        using var input = File.OpenRead(file);
        if (input.Length >= 1024 * 1024) {
            using var buffered = new BufferedStream(input, 1024 * 1024);
            return Convert.ToHexString(SHA256.HashData(buffered)).ToLowerInvariant();
        }
        return Convert.ToHexString(SHA256.HashData(input)).ToLowerInvariant();
    }

    public static string Inside(string root, string relative) {
        if (string.IsNullOrWhiteSpace(relative) || Path.IsPathRooted(relative) ||
            relative.Contains(':') || relative.Split('/', '\\').Any(p => p is "" or "." or ".."))
            throw new IOException("The build kit contains an invalid relative path.");
        string parent = Path.TrimEndingDirectorySeparator(Path.GetFullPath(root));
        string result = Path.GetFullPath(Path.Combine(parent, relative));
        if (!result.StartsWith(parent + Path.DirectorySeparatorChar,
                               StringComparison.OrdinalIgnoreCase))
            throw new IOException("The build kit path escapes its installation.");
        for (var path = new FileInfo(result) as FileSystemInfo; path != null;
             path = path is FileInfo f ? f.Directory : ((DirectoryInfo)path).Parent) {
            if (path.Exists && BuildPathLinks.Redirects(path.FullName, path.Attributes))
                throw new IOException("Build-kit paths must not traverse symbolic links or junctions: " +
                                      path.FullName + ". Choose a storage folder without linked files or folders in Game files.");
            if (path.FullName.Equals(parent, StringComparison.OrdinalIgnoreCase))
                break;
        }
        return result;
    }

    static LocalBuildKit ReadKit(string folder, string expectedElf, CancellationToken cancel,
                                 string game = "file1") {
        var kit = JsonSerializer.Deserialize<LocalBuildKit>(
                      File.ReadAllText(Path.Combine(folder, ManifestName)), Json) ??
                  throw new IOException("The local build kit is invalid.");
        if (kit.Format != 1 || kit.Architecture != KitArchitecture ||
            !RuntimeInformation.ProcessArchitecture.Equals(Architecture.X64) ||
            string.IsNullOrWhiteSpace(kit.RuntimeAbi) || kit.ElfSha256 != expectedElf ||
            kit.Files is not { Length : > 0 } || kit.Steps is not { Length : > 0 } ||
            kit.Outputs is not { Length : > 0 } ||
            !kit.Outputs.Contains(ExecutableName(game), PathNames))
            throw new IOException("The local build kit is incompatible with this launcher.");
        var unique = new HashSet<string>(PathNames);
        foreach (var file in kit.Files) {
            cancel.ThrowIfCancellationRequested();
            _ = Inside(folder, file.Path);
            if (!unique.Add(file.Path) || file.Sha256?.Length != 64 ||
                !file.Sha256.All(Uri.IsHexDigit))
                throw new IOException("The build kit has invalid or duplicate file records.");
        }
        foreach (var step in kit.Steps)
            if (string.IsNullOrWhiteSpace(step.Name) || step.Arguments == null ||
                !unique.Contains(step.Tool))
                throw new IOException("A build step names an unverified tool.");
        foreach (string output in kit.Outputs)
            _ = Inside(folder, output);
        return kit;
    }

    static bool Ready(string folder, string kitHash, LocalBuildKit kit) {
        try {
            var receipt = JsonSerializer.Deserialize<LocalBuildReceipt>(
                File.ReadAllText(Path.Combine(folder, "local-build.json")), Json);
            if (receipt is not { Format : 1 } || receipt.KitSha256 != kitHash ||
                receipt.ElfSha256 != kit.ElfSha256 || receipt.Architecture != kit.Architecture ||
                receipt.Outputs == null || receipt.Outputs.Length != kit.Outputs.Length)
                return false;
            var names = new HashSet<string>(PathNames);
            foreach (var file in receipt.Outputs) {
                if (!names.Add(file.Path) ||
                    !kit.Outputs.Contains(file.Path, PathNames))
                    return false;
                if (Sha(Inside(folder, file.Path)) != file.Sha256)
                    return false;
            }
            return true;
        } catch (Exception error) when (error is IOException or UnauthorizedAccessException or
                                            JsonException or ArgumentException) {
            return false;
        }
    }

    public static Task<string> Ensure(string root, ImportedDisc disc,
                                      IProgress<ImportProgress>? progress = null,
                                      CancellationToken cancel = default, string? home = null,
                                      Func<ProcessStartInfo, CancellationToken, Task<int>>? runner =
                                          null, string game = "file1") => Task.Run(async () => {
        ExpandPayload(root, progress, cancel, game);
        return await EnsureVerified(root, disc, DiscImport.ExpectedElf(game), progress, cancel, home,
                                    runner, game)
            .ConfigureAwait(false);
    }, cancel);

    internal static async Task<string>
    EnsureVerified(string root, ImportedDisc disc, string expectedElf,
                   IProgress<ImportProgress>? progress = null, CancellationToken cancel = default,
                   string? home = null,
                   Func<ProcessStartInfo, CancellationToken, Task<int>>? runner = null,
                   string game = "file1") {
        string kitFolder = KitFolder(root, game);
        if (!Available(root, game))
            throw new IOException(
                "This installation has no local build kit. The precompiled " +
                "game download was withdrawn; a compatible build kit is required.");
        progress?.Report(new(0, 0, "Checking local build files", "Preparing game"));
        var kit = ReadKit(kitFolder, expectedElf, cancel, game);
        string hash = Sha(Path.Combine(kitFolder, ManifestName));
        if (Sha(disc.Elf) != kit.ElfSha256)
            throw new IOException("The imported ELF does not match this build kit.");
        string executable = TargetPath(root, game, home: home);
        string ready = Path.GetDirectoryName(executable)!;
        string cache = Path.GetDirectoryName(ready)!;
        // Fail before a long setup rather than when a build step cannot start.
        string deepest = new[] { Path.Combine(cache, "work") }
                             .Concat(kit.Steps.Select(step => Inside(kitFolder, step.Tool)))
                             .MaxBy(path => path.Length)!;
        if (OperatingSystem.IsWindows() && deepest.Length > MaxProcessPath)
            throw new IOException(TooDeep(Path.GetFullPath(Settings.Home).Length));
        Directory.CreateDirectory(cache);
        using var lease = new FileStream(Path.Combine(cache, "build.lock"), FileMode.OpenOrCreate,
                                         FileAccess.ReadWrite, FileShare.None);
        if (Ready(ready, hash, kit)) {
            RemoveIntermediates(cache);
            return executable;
        }
        string? requestedCompilerHash = null, selectedCompiler = null;
        if (File.Exists(Path.Combine(kitFolder, "compile-plan.json"))) {
            using var plan =
                JsonDocument.Parse(File.ReadAllText(Path.Combine(kitFolder, "compile-plan.json")));
            if (plan.RootElement.TryGetProperty("externalToolchain", out var external) &&
                external.GetBoolean()) {
                requestedCompilerHash =
                    plan.RootElement.GetProperty("externalCompilerSha256").GetString();
            }
        }
        // Never compile from a modified input or reuse a partly verified tool installation.
        int verified = 0;
        foreach (var file in kit.Files) {
            cancel.ThrowIfCancellationRequested();
            if (Sha(Inside(kitFolder, file.Path)) != file.Sha256)
                throw new IOException("Build-kit file verification failed: " + file.Path);
            if (++verified % 100 == 0 || verified == kit.Files.Length)
                progress?.Report(
                    new(verified, kit.Files.Length, "Checking build files", "First-run setup"));
        }
        if (hash != Sha(Path.Combine(kitFolder, ManifestName)))
            throw new IOException("The build kit changed during validation.");
        if (requestedCompilerHash != null) {
            if (kit.Toolchain != "llvm-mingw")
                throw new IOException("Incompatible compiler configuration in the build kit.");
            selectedCompiler =
                await PortableCompilerSetup.Ensure(requestedCompilerHash, progress, cancel)
                    .ConfigureAwait(false);
        }
        if (kit.Toolchain == "msvc") {
            progress?.Report(
                new(0, kit.Steps.Length, "Checking compiler tools", "First-run setup"));
            await CompilerSetup.Ensure(cancel).ConfigureAwait(false);
        } else if (kit.Toolchain != null &&
                   kit.Toolchain != (OperatingSystem.IsLinux() ? "portable-clang" : "llvm-mingw"))
            throw new IOException("The build kit requests an unsupported compiler toolchain.");
        string work = Path.Combine(cache, "work");
        string output = Path.Combine(work, "output");
        AdoptPreviousObjects(cache, work);
        Directory.CreateDirectory(work);
        Directory.CreateDirectory(output);
        int jobs = BuildResources.WorkerCount();
        var values = new Dictionary<string, string> { ["{kit}"] = kitFolder,
                                                      ["{work}"] = work,
                                                      ["{output}"] = output,
                                                      ["{elf}"] = disc.Elf,
                                                      ["{disc}"] = Path.Combine(disc.Root, "data"),
                                                      ["{jobs}"] = jobs.ToString() };
        string Expand(string arg) {
            foreach (var pair in values)
                arg = arg.Replace(pair.Key, pair.Value, StringComparison.Ordinal);
            if (arg.Contains('{') || arg.Contains('}'))
                throw new IOException("A build step contains an unknown substitution.");
            return arg;
        }
        for (int i = 0; i < kit.Steps.Length; ++i) {
            cancel.ThrowIfCancellationRequested();
            var step = kit.Steps[i];
            progress?.Report(new(i, kit.Steps.Length, step.Name, "Building native code"));
            var start = new ProcessStartInfo(Inside(kitFolder, step.Tool)) {
                WorkingDirectory = work, UseShellExecute = false, CreateNoWindow = true,
                RedirectStandardOutput = true, RedirectStandardError = true,
                StandardOutputEncoding = System.Text.Encoding.UTF8,
                StandardErrorEncoding = System.Text.Encoding.UTF8
            };
            Storage.ProcessEnvironment(start, home);
            // Python writes piped output in the ANSI code page by default; a path outside it
            // (Cyrillic, for example) would fail while reporting the real build error.
            start.Environment["PYTHONUTF8"] = "1";
            start.Environment["PYTHONIOENCODING"] = "utf-8";
            foreach (string arg in step.Arguments)
                start.ArgumentList.Add(Expand(arg));
            string? externalCompiler =
                selectedCompiler ?? Environment.GetEnvironmentVariable("REO_LLVM_MINGW") ??
                Environment.GetEnvironmentVariable("REO_LLVM_MINGW",
                                                   EnvironmentVariableTarget.User);
            if (!string.IsNullOrWhiteSpace(externalCompiler))
                start.Environment["REO_LLVM_MINGW"] = externalCompiler;
            int code =
                runner != null
                    ? await runner(start, cancel).ConfigureAwait(false)
                    : await Run(start, Path.Combine(cache, $"step-{i:D3}.log"), cancel, line => {
                          var count = Regex.Match(line, @"^Compiled (\d+)/(\d+)");
                          if (count.Success)
                              progress?.Report(new(long.Parse(count.Groups[1].Value),
                                                   long.Parse(count.Groups[2].Value),
                                                   $"Building your game - up to {jobs} parallel workers",
                                                   "Compiling native code"));
                          else if (line.StartsWith("Generating ", StringComparison.Ordinal))
                              progress?.Report(
                                  new(0, 0, "Reading game instructions", "Generating native code"));
                          else if (line.StartsWith("Precompiling ", StringComparison.Ordinal))
                              progress?.Report(
                                  new(0, 0, "Preparing shared headers for faster compilation",
                                      "Preparing compilation"));
                          else if (line.StartsWith("Linking ", StringComparison.Ordinal))
                              progress?.Report(new(0, 0, "Finishing your game build", "Linking"));
                      }).ConfigureAwait(false);
            if (code != 0) {
                string stepLog = Path.Combine(cache, $"step-{i:D3}.log");
                string? text = null;
                try { text = File.ReadAllText(stepLog); } catch (IOException) { } catch (UnauthorizedAccessException) { }
                throw new IOException(BuildFailure.Message(step.Name, code, cache, text));
            }
        }
        cancel.ThrowIfCancellationRequested();
        // Output is admitted only after all stages succeed and its files are verified.
        var outputs =
            kit.Outputs.Select(name => new BuildKitFile(name, Sha(Inside(output, name)))).ToArray();
        string built = Inside(output, ExecutableName(game));
        if (new FileInfo(built).Length < 64 || !IsNativeExecutable(built))
            throw new IOException("The local build did not produce a native executable for this system.");
        if (hash != Sha(Path.Combine(kitFolder, ManifestName)))
            throw new IOException("The build kit changed during compilation.");
        string staging = Path.Combine(cache, "ready-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(staging);
        foreach (var file in outputs) {
            string target = Inside(staging, file.Path);
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(Inside(output, file.Path), target);
            if (Sha(target) != file.Sha256)
                throw new IOException("A local build output changed during publication.");
        }
        File.WriteAllText(
            Path.Combine(staging, "local-build.json"),
            JsonSerializer.Serialize(
                new LocalBuildReceipt(1, hash, kit.ElfSha256, kit.Architecture, outputs), Json));
        cancel.ThrowIfCancellationRequested();
        if (Directory.Exists(ready))
            Directory.Move(ready, ready + ".previous-" + Guid.NewGuid().ToString("N"));
        Directory.Move(staging, ready);
        RemoveIntermediates(cache);
        progress?.Report(new(kit.Steps.Length, kit.Steps.Length, "Ready", "Building native code"));
        return executable;
    }

    // A new kit gets the objects compiled for the previous one: the worker's content-keyed
    // receipts decide which units are reused, so only changed units compile again.
    internal static void AdoptPreviousObjects(string cache, string work) {
        string objects = Path.Combine(work, "objects");
        if (Directory.Exists(objects))
            return;
        string? previous =
            Directory.EnumerateDirectories(Path.GetDirectoryName(cache)!)
                .Where(d => !Path.GetFullPath(d).Equals(Path.GetFullPath(cache),
                                                        StringComparison.OrdinalIgnoreCase) &&
                            Directory.Exists(Path.Combine(d, "work", "objects")))
                .OrderByDescending(d => Directory.GetLastWriteTimeUtc(Path.Combine(d, "work", "objects")))
                .FirstOrDefault();
        if (previous == null)
            return;
        try {
            using var lease = new FileStream(Path.Combine(previous, "build.lock"), FileMode.OpenOrCreate,
                                             FileAccess.ReadWrite, FileShare.None);
            Directory.CreateDirectory(work);
            Directory.Move(Path.Combine(previous, "work", "objects"), objects);
        } catch (Exception error) when (error is IOException or UnauthorizedAccessException) {
            // Another build owns it, or it cannot be moved: compile everything instead.
        }
    }

    // A finished build keeps only its object cache (for fast rebuilds after an update). Generated
    // sources, precompiled headers, the duplicate output copy, replaced builds and other kits'
    // workspaces are removed. Other kits' finished builds stay for older installations.
    internal static long RemoveIntermediates(string cache) {
        long freed = 0;
        void Remove(string path) {
            if (!Directory.Exists(path) ||
                (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                return;
            try {
                long size = new DirectoryInfo(path).EnumerateFiles("*", SearchOption.AllDirectories)
                                .Sum(f => f.Length);
                Directory.Delete(path, true);
                freed += size;
            } catch (Exception error) when (error is IOException or UnauthorizedAccessException) {
            }
        }
        string work = Path.Combine(cache, "work");
        foreach (string name in new[] { "output", "project", "precompiled-headers" })
            Remove(Path.Combine(work, name));
        foreach (string pattern in new[] { "ready.previous-*", "ready-*", "existing-*" })
            foreach (string stale in Directory.EnumerateDirectories(cache, pattern))
                Remove(stale);
        foreach (string other in Directory.EnumerateDirectories(Path.GetDirectoryName(cache)!))
            if (!Path.GetFullPath(other).Equals(Path.GetFullPath(cache), StringComparison.OrdinalIgnoreCase)) {
                try {
                    using var lease = new FileStream(Path.Combine(other, "build.lock"), FileMode.OpenOrCreate,
                                                     FileAccess.ReadWrite, FileShare.None);
                    Remove(Path.Combine(other, "work"));
                } catch (Exception error) when (error is IOException or UnauthorizedAccessException) {
                }
            }
        return freed;
    }

    static bool IsNativeExecutable(string file) => OperatingSystem.IsLinux() ? IsElf(file) : IsPe(file);

    // 64-bit little-endian ELF for x86-64, as compile_linux.py checks.
    static bool IsElf(string file) {
        using var input = File.OpenRead(file);
        var header = new byte[20];
        return input.ReadAtLeast(header, header.Length, throwOnEndOfStream: false) == header.Length &&
               header.AsSpan(0, 7).SequenceEqual(new byte[] { 0x7f, (byte)'E', (byte)'L', (byte)'F', 2, 1, 1 }) &&
               header[18] == 62 && header[19] == 0;
    }

    static bool IsPe(string file) {
        using var input = File.OpenRead(file);
        using var reader = new BinaryReader(input);
        if (reader.ReadUInt16() != 0x5a4d)
            return false;
        input.Position = 60;
        uint offset = reader.ReadUInt32();
        if (offset > input.Length - 6)
            return false;
        input.Position = offset;
        return reader.ReadUInt32() == 0x00004550 && reader.ReadUInt16() == 0x8664;
    }

    static async Task<int> Run(ProcessStartInfo start, string log, CancellationToken cancel,
                               Action<string>? report = null) {
        using var process =
            Process.Start(start) ?? throw new IOException("Cannot start build tool.");
        using var writer = new StreamWriter(log, append: false);
        using var gate = new SemaphoreSlim(1);
        async Task Drain(StreamReader reader) {
            while (await reader.ReadLineAsync().ConfigureAwait(false) is {} line) {
                await gate.WaitAsync().ConfigureAwait(false);
                try {
                    await writer.WriteLineAsync(line).ConfigureAwait(false);
                } finally {
                    gate.Release();
                }
                report?.Invoke(line);
            }
        }
        Task stdout = Drain(process.StandardOutput), stderr = Drain(process.StandardError);
        try {
            await process.WaitForExitAsync(cancel).ConfigureAwait(false);
        } catch (OperationCanceledException) {
            if (!process.HasExited)
                process.Kill(entireProcessTree: true);
            await process.WaitForExitAsync().ConfigureAwait(false);
            await Task.WhenAll(stdout, stderr).ConfigureAwait(false);
            throw;
        }
        await Task.WhenAll(stdout, stderr).ConfigureAwait(false);
        return process.ExitCode;
    }
}
