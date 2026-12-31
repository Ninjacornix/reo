using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;

public sealed record ImportedLanguage(string Root, int Tables, int Translated, int Untranslated,
                                      bool Reused);

// Official translations for the US games, read once from the player's own PAL disc and kept in the
// launcher's storage. The US game stays the one that runs.
public static class GameLanguages {
    const string Language = "es", Archive = "NETBIO00.DAT", ReceiptName = "language.json";
    const int ReceiptFormat = 1; // raise it when the same disc must be extracted again
    sealed record Edition(GameDefinition Disc, string ElfSha256, string Required,
                          string TableSuffix);
    sealed record Table(string Path, string File, string BaseSha256, string Sha256);
    sealed record Receipt(int Format, string Language, string Game, string ElfSha256,
                          string DiscElfSha256, int Translated, int Untranslated,
                          List<Table> Tables);
    sealed record SourceTable(string Path, byte[] Data);
    static readonly JsonSerializerOptions Json =
        new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };
    static readonly Regex UsTable =
        new(@"\A(?<room>r[0-9]{3}\.afs/)(?:(?<stem>r[0-9]{3})u|(?<stem>dm[0-9]{3}))\.bin\z");

    static Edition PalEdition(string game) => game switch {
        "file1" => new(new("file1", "Outbreak: File #1", "SLES_515.89", "", ""),
                       "04351cac10215b199c94752b4b45a4207fe9b58cad55e8d38c5687515d5782d3",
                       "Required: Outbreak File #1, PAL (SLES-51589).", "s"),
        "file2" => new(new("file2", "Outbreak: File #2", "SLES_533.19", "", ""),
                       "282f774bd0d89790ddfa81d0c6948594ada56bfabe10d4baa4f30a25da33f9f1",
                       "Required: Outbreak File #2, PAL (SLES-53319).", "_spa"),
        _ => throw new ArgumentException("Unknown game", nameof(game))
    };
    public static string GameFolder(string game, string? home = null) =>
        Path.Combine(home ?? Settings.Home, "game-languages", GameDefinition.Find(game).Id);
    static string Hash(byte[] data) =>
        Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();

    // data is the imported US disc. The PAL ISO is only needed while there is no valid cache.
    // expectedDiscElf lets tests use synthetic discs.
    public static ImportedLanguage Ensure(string data, string game, string? iso,
                                          string? home = null, string? expectedDiscElf = null,
                                          CancellationToken cancel = default) {
        var edition = PalEdition(game);
        if (expectedDiscElf != null)
            edition = edition with { ElfSha256 = expectedDiscElf };
        string parent = GameFolder(game, home), target = Path.Combine(parent, Language);
        Directory.CreateDirectory(parent);
        using var lease = new FileStream(Path.Combine(parent, "import.lock"), FileMode.OpenOrCreate,
                                         FileAccess.ReadWrite, FileShare.None);
        if (Reuse(target, game, edition) is {} reused)
            return reused;
        if (string.IsNullOrEmpty(iso) || !File.Exists(iso))
            throw new IOException("Choose your PAL disc image to import its Spanish text. " +
                                  edition.Required);
        string staging = Path.Combine(parent, "." + Language + "-" + Guid.NewGuid().ToString("N"));
        try {
            var receipt = Extract(data, game, iso, edition, staging, cancel);
            if (Directory.Exists(target))
                Directory.Delete(target, true);
            Directory.Move(staging, target);
            return new(target, receipt.Tables.Count, receipt.Translated, receipt.Untranslated,
                       false);
        } finally {
            if (Directory.Exists(staging))
                Directory.Delete(staging, true);
        }
    }

    static ImportedLanguage? Reuse(string root, string game, Edition edition) {
        try {
            var receipt = JsonSerializer.Deserialize<Receipt>(
                File.ReadAllText(Path.Combine(root, ReceiptName)), Json);
            if (receipt is
                not { Format : ReceiptFormat, Language : Language, Tables.Count : > 0 } ||
                receipt.Game != game || receipt.ElfSha256 != DiscImport.ExpectedElf(game) ||
                receipt.DiscElfSha256 != edition.ElfSha256 ||
                !receipt.Tables.All(table => UsTable.IsMatch(table.File) &&
                                             Hash(File.ReadAllBytes(
                                                 Path.Combine(root, table.File))) == table.Sha256))
                return null;
            return new(root, receipt.Tables.Count, receipt.Translated, receipt.Untranslated, true);
        } catch (Exception error) when (error is IOException or UnauthorizedAccessException or
                                            JsonException or ArgumentNullException) {
            return null;
        }
    }

    static Receipt Extract(string data, string game, string iso, Edition edition, string staging,
                           CancellationToken cancel) {
        using var disc = new DiscImage(iso);
        DiscValidation.Check(disc, edition.Disc, edition.ElfSha256, cancel, edition.Required);
        var entry = disc.Entries.SingleOrDefault(e => !e.Directory && e.Name == Archive) ??
                    throw new InvalidDataException("The PAL disc is incomplete: " + Archive +
                                                   " is missing. " + edition.Required);
        Dictionary<string, SourceTable> us, pal;
        using (var stream = File.OpenRead(Path.Combine(data, Archive)))
            us = Read(stream, 0, stream.Length, UsTable.IsMatch, cancel);
        var palNames = us.Keys.ToDictionary(name => name, name => {
            var match = UsTable.Match(name);
            return match.Groups["room"].Value + match.Groups["stem"].Value + edition.TableSuffix +
                   ".bin";
        });
        var wanted = palNames.Values.ToHashSet();
        using (var stream = File.OpenRead(iso))
            pal = Read(stream, entry.Offset, entry.Length, wanted.Contains, cancel);
        var tables = new List<Table>();
        int translated = 0, untranslated = 0;
        foreach (var (name, original) in us) {
            cancel.ThrowIfCancellationRequested();
            byte[] spanish = pal.TryGetValue(palNames[name], out var source) ? source.Data : [];
            var merge = TextTables.Merge(TextTables.Read(original.Data), TextTables.Read(spanish));
            untranslated += merge.Untranslated;
            if (merge.Translated == 0)
                continue;
            byte[] merged = TextTables.Write(merge.Slots);
            string output = Path.Combine(staging, name);
            Directory.CreateDirectory(Path.GetDirectoryName(output)!);
            File.WriteAllBytes(output, merged);
            tables.Add(new(original.Path, name, Hash(original.Data), Hash(merged)));
            translated += merge.Translated;
        }
        if (tables.Count == 0)
            throw new InvalidDataException("The PAL disc has no Spanish text for this game. " +
                                           edition.Required);
        var receipt = new Receipt(ReceiptFormat, Language, game, DiscImport.ExpectedElf(game),
                                  edition.ElfSha256, translated, untranslated, tables);
        File.WriteAllText(Path.Combine(staging, ReceiptName),
                          JsonSerializer.Serialize(receipt, Json));
        return receipt;
    }

    // Keyed by "room archive/file name"; Path is the index path that asset replacements use.
    static Dictionary<string, SourceTable> Read(Stream stream, long offset, long length,
                                                Func<string, bool> wanted,
                                                CancellationToken cancel) {
        var entries = new List<AssetIndexEntry>();
        AssetPaks.IndexArchive(stream, offset, length, Archive, entries, cancel);
        var folders = entries.Where(e => e.IsArchive).ToDictionary(e => e.Path, e => e.Name);
        var tables = new Dictionary<string, SourceTable>();
        foreach (var entry in entries.Where(e => !e.IsArchive)) {
            if (!folders.TryGetValue(entry.Path[..entry.Path.LastIndexOf('/')], out string? folder) ||
                !wanted(folder + "/" + entry.Name))
                continue;
            var data = new byte[entry.Size];
            stream.Position = entry.Offset;
            stream.ReadExactly(data);
            tables.Add(folder + "/" + entry.Name, new(entry.Path, data));
        }
        return tables;
    }
}
