using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace Outbreak.Launcher;
public record ImportProgress(long Completed, long Total, string File, string Stage = "Importing") {
    public double Percent => Total == 0 ? 0 : Completed * 100.0 / Total;
}
public record ImportedDisc(string Root, string Elf, int Files, long Bytes, bool Reused) {
    public string Verification { get; init; } = "";
}
public record ImportedFile(string Name, long Length, string Sha256);
public record ImportManifest(int Version, string Game, string Source, long SourceLength,
                             long SourceWriteTicks, string ElfSha256, ImportedFile[] Files);
public static class DiscImport {
    public const string FirstElfSha256 =
        "06bd5fd7243144cd30cdd0c0023763a369738cb91b177b35e85f6a4782b4ca46";
    public const string SecondElfSha256 =
        "5c0411a26247ef9974cd94b844ac5aecbcbf4705db543f51814aeed89da0fd8d";
    public static string ExpectedElf(string game) => game switch {
        "file1" => FirstElfSha256,
        "file2" => SecondElfSha256,
        _ => throw new ArgumentException("Unknown game", nameof(game))
    };
    static readonly Dictionary<string, ImportManifest> manifests =
        new(StringComparer.OrdinalIgnoreCase);
    public static string ExpectedElf(Settings settings, string root) => ExpectedElf(settings.Game.Id);
    internal static ImportManifest? Manifest(string folder) {
        lock (manifests) {
            if (manifests.TryGetValue(folder, out var manifest))
                return manifest;
            try {
                string json = File.ReadAllText(Path.Combine(folder, "import.json"));
                using var document = JsonDocument.Parse(json);
                manifest = SharedReceipt(document.RootElement, folder) ??
                           JsonSerializer.Deserialize<ImportManifest>(json);
            } catch (Exception error)
                when (error is IOException or JsonException or UnauthorizedAccessException or
                          InvalidOperationException or KeyNotFoundException or FormatException) {
                return null;
            }
            if (manifest != null)
                manifests[folder] = manifest;
            return manifest;
        }
    }
    // tools/local_build/import_iso.py (development builds and the portable launchers) writes its
    // own receipt. It names no game and records no file lengths: the game follows from the
    // executable it lists, and its hash is checked like any other import's.
    static ImportManifest? SharedReceipt(JsonElement root, string folder) {
        if (!root.TryGetProperty("format", out var format) ||
            format.ValueKind != JsonValueKind.Number || format.GetInt32() != 1 ||
            !root.TryGetProperty("identity", out var identity))
            return null;
        string data = Path.Combine(folder, "data");
        var files = root.GetProperty("files")
                        .EnumerateArray()
                        .Select(entry => {
                            string name = entry.GetProperty("path").GetString()!;
                            var file = new FileInfo(Path.Combine(data, name));
                            return new ImportedFile(
                                name, SafeRelative(name) && file.Exists ? file.Length : -1,
                                entry.GetProperty("sha256").GetString()!);
                        })
                        .ToArray();
        var game = new[] { GameDefinition.First, GameDefinition.Second }.FirstOrDefault(
            definition => files.Any(file => file.Name == definition.ElfName));
        if (game == null)
            return null;
        return new(1, game.Id, identity.GetProperty("source").GetString()!,
                   identity.GetProperty("bytes").GetInt64(),
                   DateTime.UnixEpoch.Ticks + identity.GetProperty("mtimeNs").GetInt64() / 100,
                   root.GetProperty("elfSha256").GetString()!, files);
    }
    static bool Matches(ImportManifest? m, string source, FileInfo file, GameDefinition game,
                        string? expected = null) =>
        m is { Version : 1 } && m.Game == game.Id
        && string.Equals(m.Source, source, StringComparison.OrdinalIgnoreCase) &&
        m.SourceLength == file.Length && m.SourceWriteTicks == file.LastWriteTimeUtc.Ticks &&
        (expected == null || m.ElfSha256 == expected);
    public static bool Ready(Settings settings, string? gameId = null) {
        if (settings.UsesGamePak(gameId)) return GamePaks.Ready(settings, gameId);
        try {
            var game = GameDefinition.Find(gameId ?? settings.Game.Id);
            string folder = settings.ImportFolder(game.Id);
            if (folder.Length == 0 || !File.Exists(settings.GetIso(game.Id)))
                return false;
            var source = new FileInfo(settings.GetIso(game.Id));
            return Matches(Manifest(folder), source.FullName, source, game,
                           ExpectedElf(game.Id)) &&
                   File.Exists(Path.Combine(folder, "data", game.ElfName));
        } catch (Exception error)
            when (error is IOException or UnauthorizedAccessException or ArgumentException) {
            return false;
        }
    }
    static bool Complete(string folder, ImportManifest m, GameDefinition game) {
        string data = Path.Combine(folder, "data");
        foreach (var item in m.Files) {
            if (!SafeRelative(item.Name))
                return false;
            var file = new FileInfo(Path.Combine(data, item.Name));
            if (!file.Exists || file.Length != item.Length)
                return false;
        }
        using var elf = File.OpenRead(Path.Combine(data, game.ElfName));
        return Convert.ToHexString(SHA256.HashData(elf))
            .Equals(m.ElfSha256, StringComparison.OrdinalIgnoreCase);
    }
    static bool SafeRelative(string name) =>
        !Path.IsPathRooted(name) && name.Length != 0 &&
        !name.Split(new[] { '/', '\\' })
             .Any(p => p is "" or "." or ".." || p.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0);
    public static Task<ImportedDisc> Ensure(string iso, GameDefinition game, string expectedElf,
                                            IProgress<ImportProgress>? progress = null,
                                            CancellationToken cancel = default, string? home = null,
                                            string? existingImport = null) =>
        Task.Run(() => Extract(iso, game, expectedElf, progress, cancel, home, existingImport),
                 cancel);
    static ImportedDisc Extract(string iso, GameDefinition game, string expectedElf,
                                IProgress<ImportProgress>? progress, CancellationToken cancel,
                                string? home, string? existingImport) {
        iso = Path.GetFullPath(iso);
        var source = new FileInfo(iso);
        progress?.Report(
            new(0, 0, "Checking game, region and executable revision", "Checking ISO"));
        using var image = new DiscImage(iso);
        var verified = DiscValidation.Check(image, game, expectedElf, cancel);
        string elfHash = verified.Sha256;
        progress?.Report(new(1, 1, verified.Description, "Checking ISO"));
        // The selected import may live outside this storage, as a development build's does.
        if (!string.IsNullOrEmpty(existingImport) && Manifest(existingImport) is {} selected &&
            Matches(selected, iso, source, game, expectedElf) &&
            Complete(existingImport, selected, game))
            return new(existingImport, Path.Combine(existingImport, "data", game.ElfName),
                       selected.Files.Length, selected.Files.Sum(f => f.Length),
                       true) { Verification = verified.Description };
        string parent = Path.Combine(home ?? Path.Combine(Settings.Home, "imports"), game.Id);
        Directory.CreateDirectory(parent);
        using var lease = new FileStream(Path.Combine(parent, "import.lock"), FileMode.OpenOrCreate,
                                         FileAccess.ReadWrite, FileShare.None);
        string identity = Convert
                              .ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(
                                  iso + "\n" + source.Length + "\n" +
                                  source.LastWriteTimeUtc.Ticks + "\n" + expectedElf)))
                              .ToLowerInvariant();
        string target = Path.Combine(parent, identity);
        var old = Manifest(target);
        if (!Matches(old, iso, source, game, expectedElf)) {
            // A portable installation may have moved together with its ISO. Its
            // rebased manifest is still valid even though the path-based directory
            // identity predates the move; reuse it instead of extracting again.
            foreach (string candidate in Directory.EnumerateDirectories(parent)) {
                if ((File.GetAttributes(candidate) & FileAttributes.ReparsePoint) != 0) continue;
                var relocated = Manifest(candidate);
                if (Matches(relocated, iso, source, game, expectedElf) && Complete(candidate, relocated!, game))
                    return new(candidate, Path.Combine(candidate, "data", game.ElfName), relocated!.Files.Length,
                               relocated.Files.Sum(f => f.Length), true) { Verification = verified.Description };
            }
        }
        if (Matches(old, iso, source, game, expectedElf) && Complete(target, old!, game))
            return new(target, Path.Combine(target, "data", game.ElfName), old!.Files.Length,
                       old.Files.Sum(f => f.Length), true) { Verification = verified.Description };
        long total = image.Entries.Where(e => !e.Directory).Sum(e => e.Length);
        string temp = Path.Combine(parent, identity + ".import-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(temp);
        try {
            var drive = new DriveInfo(Path.GetPathRoot(temp)!);
            if (drive.AvailableFreeSpace < total + 64 * 1024 * 1024)
                throw new IOException("Not enough disk space to import this disc.");
            string data = Path.Combine(temp, "data");
            Directory.CreateDirectory(data);
            var files = new List<ImportedFile>();
            long copied = 0;
            var reportClock = Stopwatch.StartNew();
            progress?.Report(new(0, total, "Reading disc"));
            foreach (var entry in image.Entries) {
                cancel.ThrowIfCancellationRequested();
                string output = Path.Combine(data, entry.Name);
                if (entry.Directory) {
                    Directory.CreateDirectory(output);
                    continue;
                }
                Directory.CreateDirectory(Path.GetDirectoryName(output)!);
                using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
                using (var stream = new FileStream(output, FileMode.CreateNew, FileAccess.Write,
                                                   FileShare.None, 1024 * 1024)) {
                    image.Copy(entry, stream, cancel, n => {
                        copied += n;
                        if (reportClock.ElapsedMilliseconds >= 100) {
                            progress?.Report(new(copied, total, entry.Name));
                            reportClock.Restart();
                        }
                    }, hash);
                    stream.Flush();
                }
                files.Add(new(entry.Name, entry.Length,
                              Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant()));
            }
            cancel.ThrowIfCancellationRequested();
            var record =
                new ImportManifest(1, game.Id, iso, source.Length, source.LastWriteTimeUtc.Ticks,
                                   elfHash, files.ToArray());
            File.WriteAllText(Path.Combine(temp, "import.json"),
                              JsonSerializer.Serialize(
                                  record, new JsonSerializerOptions { WriteIndented = true }));
            if (Directory.Exists(target))
                Directory.Move(target, target + ".previous-" + Guid.NewGuid().ToString("N"));
            Directory.Move(temp, target);
            lock (manifests) manifests[target] = record;
            progress?.Report(new(total, total, "Imported"));
            return new(target, Path.Combine(target, "data", game.ElfName), files.Count, total,
                       false) { Verification = verified.Description };
        } finally {
            // Only the newly created, private staging directory is removed.
            if (Directory.Exists(temp) &&
                Path.GetDirectoryName(Path.GetFullPath(temp)) == Path.GetFullPath(parent))
                Directory.Delete(temp, true);
        }
    }
}
