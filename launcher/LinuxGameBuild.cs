using System.Diagnostics;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;

// Linux source checkouts compile the native game from the player's ISO with
// tools/linux/build.py (Windows packages use LocalGameBuild and a sealed build kit instead).
// The script writes build-linux/native-build.json, which PlatformPaths.NativeRecord reads.
public static partial class LinuxGameBuild {
    public static string Script(string root) => Path.Combine(root, "tools", "linux", "build.py");
    public static string LogPath(string root) => Path.Combine(root, "build-linux", "launcher-build.log");

    // Only File #1 has a Linux build script so far.
    public static bool Available(string root, string game) =>
        OperatingSystem.IsLinux() && game == "file1" && File.Exists(Script(root));

    [GeneratedRegex(@"^\[(\d+)/(\d+)\]\s+(.*)$")]
    private static partial Regex NinjaStep();

    // A script line as launcher progress: ninja "[n/m] ..." steps carry a count, "+ command" lines a stage.
    public static ImportProgress? Progress(string line) {
        var step = NinjaStep().Match(line);
        if (step.Success && long.TryParse(step.Groups[1].Value, out long done) &&
            long.TryParse(step.Groups[2].Value, out long total))
            return new(done, total, step.Groups[3].Value, "Compiling the game");
        if (!line.StartsWith("+ ")) return null;
        string stage = line.Contains("generate_catalogues") ? "Reading the game program"
            : line.Contains("vu_whole_aot") ? "Rebuilding vector programs"
            : line.Contains("parallel_gs_check") ? "Checking the graphics renderer"
            : line.Contains("cmake -S") ? "Configuring the build"
            : line.Contains("git ") ? "Preparing build dependencies"
            : "Building the game";
        string command = line[2..];
        return new(0, 0, command.Length > 160 ? command[..160] : command, stage);
    }

    public static async Task<string> Build(string root, string iso, IProgress<ImportProgress>? progress = null,
                                           CancellationToken cancel = default) {
        if (!Available(root, "file1")) throw new IOException("This checkout has no Linux build script.");
        string python = new[] { "/usr/bin/python3", "/usr/local/bin/python3" }.FirstOrDefault(File.Exists) ?? "python3";
        var start = new ProcessStartInfo(python) {
            UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = root,
            RedirectStandardOutput = true, RedirectStandardError = true };
        foreach (string arg in new[] { "-u", Script(root), "--iso", iso }) start.ArgumentList.Add(arg);
        Directory.CreateDirectory(Path.GetDirectoryName(LogPath(root))!);
        progress?.Report(new(0, 0, "Starting the Linux build", "Preparing game"));
        using var log = new StreamWriter(LogPath(root), false) { AutoFlush = true };
        var recent = new Queue<string>();
        var gate = new object();
        void Line(string? text) {
            if (text == null) return;
            lock (gate) {
                log.WriteLine(text);
                recent.Enqueue(text);
                while (recent.Count > 40) recent.Dequeue();
            }
            if (Progress(text) is { } update) progress?.Report(update);
        }
        using var process = Process.Start(start) ?? throw new IOException("Could not start python3 for the Linux build.");
        process.OutputDataReceived += (_, e) => Line(e.Data);
        process.ErrorDataReceived += (_, e) => Line(e.Data);
        process.BeginOutputReadLine();
        process.BeginErrorReadLine();
        try { await process.WaitForExitAsync(cancel); }
        catch (OperationCanceledException) {
            try { process.Kill(true); } catch (InvalidOperationException) { }
            throw;
        }
        process.WaitForExit();
        if (process.ExitCode != 0) {
            string reason;
            lock (gate) reason = recent.LastOrDefault(l => l.Contains("error:", StringComparison.OrdinalIgnoreCase) ||
                                                           l.Contains("Missing developer tools") || l.StartsWith("RuntimeError"))
                                 ?? recent.LastOrDefault(l => l.Trim().Length > 0) ?? "unknown error";
            throw new IOException($"Linux build failed: {reason.Trim()} (log: {LogPath(root)})");
        }
        var record = PlatformPaths.NativeRecord(root) ?? throw new IOException("The Linux build finished without native-build.json.");
        string exe = record.GetValueOrDefault("executable") ?? "";
        if (!File.Exists(exe)) throw new IOException("The Linux build finished without a game executable.");
        return exe;
    }
}
