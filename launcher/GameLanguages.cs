using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;

public sealed record ImportedLanguage(string Root, int Tables, int Translated, int Untranslated,
                                      bool Reused, IReadOnlyList<PreparedAsset> Files,
                                      IReadOnlyList<ExecutableStringReplacement> Strings,
                                      IReadOnlyList<ExecutableTextPointer> Pointers,
                                      IReadOnlyList<OverlayText> Overlays) {
    // Builds that cannot move texts only replace the ones that fit.
    internal ImportedLanguage WithoutPointers() => this with { Pointers = [] };
    // Builds that cannot change the overlays keep those menus in English.
    internal ImportedLanguage WithoutOverlays() => WithoutSprites() with { Overlays = [] };
    // The texture and the places of its words go together.
    internal ImportedLanguage WithoutSprites() => this with {
        Files = Files.Where(file => !MenuTextures.IsTexture(file.File)).ToList(),
        Overlays = Overlays.Where(text => text.Kind != OverlayStrings.SpriteKind).ToList()
    };
    // Builds without the kilometer conversion keep the US label, which matches their number.
    internal ImportedLanguage WithoutKilometers() => this with {
        Strings =
            Strings.Where(s => ExecutableStrings.Address(s.Address) != SpanishStrings.Distance)
                .ToList()
    };
    // Builds that cannot leave out the first line keep the US loading messages.
    internal ImportedLanguage WithoutLoadMessages() => this with {
        Files = Files.Where(file => !PlaceTexts.IsLoadMessage(file.File)).ToList()
    };
}

// Official translations for the US games, read once from the player's own PAL disc and kept in the
// launcher's storage. The US game stays the one that runs.
public static class GameLanguages {
    // Game builds with this marker accept a language in co-op. Older ones stop at launch.
    internal const string CoopCapability = "[GAME-LANGUAGE-1]";
    const string Language = "es", Archive = "NETBIO00.DAT", FontFolder = "romdata_usa.afs/",
                 ReceiptName = "language.json";
    const int ReceiptFormat = 14; // raise it when the same disc must be extracted again
    sealed record Edition(GameDefinition Disc, string ElfSha256, string Required,
                          string TableSuffix, string[] Fonts, CalloutTexts.Edition Callouts);
    sealed record Replacement(string Path, string File, string BaseSha256, string Sha256);
    sealed record Receipt(int Format, string Language, string Game, string ElfSha256,
                          string DiscElfSha256, int Translated, int Untranslated,
                          List<Replacement> Tables, List<Replacement> Fonts,
                          List<ExecutableStringReplacement> Strings,
                          List<ExecutableTextPointer> Pointers, List<OverlayText> Overlays);
    sealed record SourceFile(string Path, byte[] Data);
    static readonly JsonSerializerOptions Json =
        new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };
    static readonly Regex UsTable =
        new(@"\A(?<room>r[0-9]{3}\.afs/)(?:(?<stem>r[0-9]{3})u|(?<stem>dm[0-9]{3}))\.bin\z");

    static Edition PalEdition(string game) => game switch {
        "file1" => new(new("file1", "Outbreak: File #1", "SLES_515.89", "", ""),
                       "04351cac10215b199c94752b4b45a4207fe9b58cad55e8d38c5687515d5782d3",
                       "Required: Outbreak File #1, PAL (SLES-51589).", "s",
                       ["s20le04.bin", "d20go04.bin"], new("_e", "_s", 0x5C00)),
        "file2" => new(new("file2", "Outbreak: File #2", "SLES_533.19", "", ""),
                       "282f774bd0d89790ddfa81d0c6948594ada56bfabe10d4baa4f30a25da33f9f1",
                       "Required: Outbreak File #2, PAL (SLES-53319).", "_spa",
                       ["d20le04.bin", "d20go04.bin"], new("_en", "_sp", 0x8000)),
        _ => throw new ArgumentException("Unknown game", nameof(game))
    };
    public static string GameFolder(string game, string? home = null) =>
        Path.Combine(home ?? Settings.Home, "game-languages", GameDefinition.Find(game).Id);
    static string
        Hash(byte[] data) => Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();

    // The language already imported for a game, or null when it is missing or damaged.
    public static ImportedLanguage? Find(string game, string? home = null) =>
        Reuse(Path.Combine(GameFolder(game, home), Language), game, PalEdition(game));

    // data is the imported US disc. The PAL ISO is only needed while there is no valid cache.
    // expectedDiscElf and readStrings let tests use synthetic discs.
    public static ImportedLanguage Ensure(string data, string game, string? iso,
                                          string? home = null, string? expectedDiscElf = null,
                                          Func<DiscImage, ExecutableTexts>? readStrings = null,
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
            var receipt = Extract(
                data, game, iso, edition, staging,
                readStrings ?? (disc => SpanishStrings.Read(data, game, disc, cancel)), cancel);
            if (Directory.Exists(target))
                Directory.Delete(target, true);
            Directory.Move(staging, target);
            return Imported(target, receipt, false);
        } finally {
            if (Directory.Exists(staging))
                Directory.Delete(staging, true);
        }
    }

    static bool IsText(string file) => UsTable.IsMatch(file) || ItemTexts.Source(file) != null ||
                                       DocumentTexts.Source(file) != null ||
                                       PlaceTexts.Source(file) != null ||
                                       RecordTexts.IsRecord(file) ||
                                       MenuTextures.IsTexture(file) ||
                                       CalloutTexts.IsCallout(file);

    static ImportedLanguage Imported(string root, Receipt receipt, bool reused) =>
        new(root, receipt.Tables.Count, receipt.Translated, receipt.Untranslated, reused,
            receipt.Tables.Concat(receipt.Fonts)
                .Select(file => {
                    string path = Path.GetFullPath(Path.Combine(root, file.File));
                    return new PreparedAsset(file.Path, path, new FileInfo(path).Length,
                                             file.BaseSha256, file.Sha256,
                                             "language-" + receipt.Language);
                })
                .ToList(),
            receipt.Strings, receipt.Pointers, receipt.Overlays);

    static ImportedLanguage? Reuse(string root, string game, Edition edition) {
        try {
            var receipt = JsonSerializer.Deserialize<Receipt>(
                File.ReadAllText(Path.Combine(root, ReceiptName)), Json);
            if (receipt is
                not { Format : ReceiptFormat, Language : Language, Tables.Count : > 0,
                      Fonts : not null, Strings.Count : > 0 } ||
                receipt.Game != game || receipt.ElfSha256 != DiscImport.ExpectedElf(game) ||
                receipt.DiscElfSha256 != edition.ElfSha256 ||
                !receipt.Tables.All(table => IsText(table.File)) ||
                !receipt.Fonts.Select(font => font.File)
                     .Order()
                     .SequenceEqual(edition.Fonts.Select(font => FontFolder + font).Order()) ||
                !receipt.Tables.Concat(receipt.Fonts)
                     .All(file => Hash(File.ReadAllBytes(Path.Combine(root, file.File))) ==
                                  file.Sha256))
                return null;
            ExecutableStrings.ValidateManifest(receipt.Strings);
            ExecutableStrings.ValidatePointers(receipt.Pointers);
            OverlayStrings.Validate(receipt.Overlays);
            return Imported(root, receipt, true);
        } catch (Exception error) when (error is IOException or UnauthorizedAccessException or
                                            JsonException or ArgumentNullException) {
            return null;
        }
    }

    static Receipt Extract(string data, string game, string iso, Edition edition, string staging,
                           Func<DiscImage, ExecutableTexts> readStrings, CancellationToken cancel) {
        using var disc = new DiscImage(iso);
        DiscValidation.Check(disc, edition.Disc, edition.ElfSha256, cancel, edition.Required);
        var entry = disc.Entries.SingleOrDefault(e => !e.Directory && e.Name == Archive) ??
                    throw new InvalidDataException("The PAL disc is incomplete: " + Archive +
                                                   " is missing. " + edition.Required);
        Dictionary<string, SourceFile> source, us, pal, fonts;
        using (var stream = File.OpenRead(Path.Combine(data, Archive))) source =
            Read(stream, 0, stream.Length,
                 name => IsText(name) || CalloutTexts.IsCue(name) ||
                         edition.Fonts.Any(font => name == FontFolder + font),
                 cancel);
        fonts = source.Where(file => edition.Fonts.Any(font => file.Key == FontFolder + font))
                    .ToDictionary();
        us = source.Where(file => IsText(file.Key)).ToDictionary();
        if (fonts.Count != edition.Fonts.Length)
            throw new InvalidDataException("The imported US game is missing its text fonts.");
        var others = us.Keys.Where(name => !CalloutTexts.IsCallout(name));
        var palNames = others.ToDictionary(name => name, name => {
            if ((ItemTexts.Source(name)?.File ?? DocumentTexts.Source(name)?.File ??
                 PlaceTexts.Source(name) ?? RecordTexts.Source(game, name) ??
                 MenuTextures.Source(game, name)) is {} package)
                return package;
            var match = UsTable.Match(name);
            return match.Groups["room"].Value + match.Groups["stem"].Value + edition.TableSuffix +
                   ".bin";
        });
        var wanted =
            palNames.Values
                .Concat(us.Keys.Where(CalloutTexts.IsCallout)
                            .SelectMany(name => CalloutTexts.Sources(edition.Callouts, name)))
                .ToHashSet();
        using (var stream = File.OpenRead(iso)) pal =
            Read(stream, entry.Offset, entry.Length, wanted.Contains, cancel);
        Replacement Store(string name, SourceFile original, byte[] data) {
            string output = Path.Combine(staging, name);
            Directory.CreateDirectory(Path.GetDirectoryName(output)!);
            File.WriteAllBytes(output, data);
            return new(original.Path, name, Hash(original.Data), Hash(data));
        }
        var callouts = new CalloutTexts(edition.Callouts, us.Keys,
                                        name => source.GetValueOrDefault(name)?.Data,
                                        name => pal.GetValueOrDefault(name)?.Data);
        var tables = new List<Replacement>();
        var counted = new HashSet<string>();
        int translated = 0, untranslated = 0;
        foreach (var (name, original) in us) {
            cancel.ThrowIfCancellationRequested();
            var (spanish, added, missing) =
                CalloutTexts.IsCallout(name)
                    ? callouts.Merge(name, original.Data)
                    : Translate(name, original.Data, pal.GetValueOrDefault(palNames[name])?.Data,
                                counted);
            translated += added;
            untranslated += missing;
            if (!spanish.AsSpan().SequenceEqual(original.Data))
                tables.Add(Store(name, original, spanish));
        }
        if (tables.Count == 0)
            throw new InvalidDataException("The PAL disc has no Spanish text for this game. " +
                                           edition.Required);
        var texts = readStrings(disc);
        var receipt = new Receipt(
            ReceiptFormat, Language, game, DiscImport.ExpectedElf(game), edition.ElfSha256,
            translated, untranslated, tables,
            fonts
                .Select(font =>
                            Store(font.Key, font.Value,
                                  SpanishFont.Draw(font.Key[FontFolder.Length..], font.Value.Data)))
                .ToList(),
            texts.Strings, texts.Pointers, texts.Overlays);
        File.WriteAllText(Path.Combine(staging, ReceiptName),
                          JsonSerializer.Serialize(receipt, Json));
        return receipt;
    }

    // The US file with the PAL disc's text, unchanged when it has none.
    static ItemMerge Translate(string name, byte[] us, byte[]? pal, HashSet<string> counted) {
        if (UsTable.IsMatch(name)) {
            var merge = TextTables.Merge(TextTables.Read(us), TextTables.Read(pal ?? []));
            return new(merge.Translated == 0 ? us : TextTables.Write(merge.Slots), merge.Translated,
                       merge.Untranslated);
        }
        if (MenuTextures.IsTexture(name))
            return new(MenuTextures.Take(name, us, pal), 0, 0);
        var file = new ItemMerge(us, 0, 0);
        void Add(ItemMerge part) => file =
            new(part.Data, file.Translated + part.Translated, file.Untranslated + part.Untranslated);
        if (ItemTexts.Source(name) != null)
            Add(ItemTexts.Merge(name, file.Data, pal, counted));
        if (DocumentTexts.Source(name) != null)
            Add(DocumentTexts.Merge(name, file.Data, pal));
        if (PlaceTexts.Source(name) != null)
            Add(PlaceTexts.Merge(name, file.Data, pal));
        if (RecordTexts.IsRecord(name))
            Add(RecordTexts.Merge(name, file.Data, pal));
        return file;
    }

    // Keyed by "room archive/file name"; Path is the index path that asset replacements use.
    static Dictionary<string, SourceFile> Read(Stream stream, long offset, long length,
                                               Func<string, bool> wanted,
                                               CancellationToken cancel) {
        var entries = new List<AssetIndexEntry>();
        AssetPaks.IndexArchive(stream, offset, length, Archive, entries, cancel);
        var folders = entries.Where(e => e.IsArchive).ToDictionary(e => e.Path, e => e.Name);
        var files = new Dictionary<string, SourceFile>();
        foreach (var entry in entries.Where(e => !e.IsArchive)) {
            if (!folders.TryGetValue(entry.Path[..entry.Path.LastIndexOf('/')], out string? folder) ||
                !wanted(folder + "/" + entry.Name))
                continue;
            var data = new byte[entry.Size];
            stream.Position = entry.Offset;
            stream.ReadExactly(data);
            files.Add(folder + "/" + entry.Name, new(entry.Path, data));
        }
        return files;
    }
}

public sealed partial class Settings {
    public string GameLanguageFile1 { get; set; } = "en";
    public string GameLanguageFile2 { get; set; } = "en";
    // Solo and co-op. Each player in a room can use a different one.
    public string GameLanguage(string? game = null) => ((game ?? Game.Id) == "file2"
                                                            ? GameLanguageFile2
                                                            : GameLanguageFile1) == "es"
                                                           ? "es"
                                                           : "en";
    public void SetGameLanguage(string language, string? game = null) {
        if ((game ?? Game.Id) == "file2")
            GameLanguageFile2 = language;
        else
            GameLanguageFile1 = language;
    }
}
