using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace Outbreak.Launcher;

// Synthetic discs and text only: no commercial ISO is needed.
internal static class GameLanguageTests {
    static readonly byte[] PalElf = Encoding.ASCII.GetBytes("synthetic PAL executable");

    internal static void Run(Action<bool, string> check) {
        Tables(check);
        Merging(check);
        Fonts(check);
        Selection(check);
        string home =
            Path.Combine(Path.GetTempPath(), "reo-languages-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(home);
        try {
            Importing(check, home, "file1", "SLES_515.89", "SLUS_207.65", "s", "s20le04.bin");
            Importing(check, home, "file2", "SLES_533.19", "SLUS_209.84", "_spa", "d20le04.bin");
        } finally {
            Directory.Delete(home, true);
        }
    }

    static byte[] Effects(byte value) => Enumerable.Repeat(value, 16).ToArray();
    static TextSlot Slot(byte effects, params string[] lines) =>
        new(lines.Select(line => Encoding.Latin1.GetString(Encoding.UTF8.GetBytes(line))).ToArray(),
            Effects(effects));
    static bool Rejects(Action action, params string[] parts) {
        try {
            action();
            return false;
        } catch (Exception error) when (error is IOException or InvalidDataException) {
            return parts.All(error.Message.Contains);
        }
    }

    static void Tables(Action<bool, string> check) {
        // Two slots, "Hi" and an empty one, laid out by hand.
        byte[] table = [
            32,          0,  0,         0,         20, 0, 0, 0, 1, 0,  0,
            0,           24, 0,         0,         0,  0, 0, 0, 0, 24, 0,
            0,           0,  (byte)'H', (byte)'i', 0,  0, 0, 0, 0, 0,  ..Effects(7),
            ..Effects(9)
        ];
        // The writer packs texts tightly, so the four spare bytes above are not reproduced.
        byte[] packed = [28, ..table[1..28], ..Effects(7), ..Effects(9)];
        var slots = TextTables.Read(packed);
        check(slots.Count == 2 && slots[0].Lines.SequenceEqual(["Hi"]) &&
                  slots[1].Lines.Length == 0 && slots[0].Effects.SequenceEqual(Effects(7)) &&
                  slots[1].Effects.SequenceEqual(Effects(9)),
              "Text tables expose each slot's lines and effects");
        check(TextTables.Write(slots).SequenceEqual(packed),
              "An unchanged text table is written back byte for byte");
        check(TextTables.Read(table).Count == 2,
              "Padding between the texts and the effects is accepted");
        var missing = new List<TextSlot> { new(["A"], Effects(1)), new([], Effects(2), 3) };
        byte[] withMissing = TextTables.Write(missing);
        BinaryPrimitives.WriteUInt32LittleEndian(withMissing.AsSpan(12), 0xFFFFFF);
        check(TextTables.Read(withMissing)[1] is { MissingLines : 3, Lines.Length : 0 },
              "Slots whose line list is absent keep their declared line count");
        check(TextTables.Read([]).Count == 0, "An empty file is an empty table");
        check(Rejects(() => TextTables.Read(packed[..^ 1])) &&
                  Rejects(() => TextTables.Read([0xFF, 0xFF, 0xFF, 0xFF, 0, 0])),
              "Truncated and malformed text tables are rejected");
        byte[] badPointer = packed.ToArray();
        BinaryPrimitives.WriteUInt32LittleEndian(badPointer.AsSpan(20), 0x7FFFFFFF);
        check(Rejects(() => TextTables.Read(badPointer)),
              "Text pointers outside the table are rejected");
        check(Rejects(() => TextTables.Write([new([new string('x', 0x10000)], Effects(0))])),
              "Tables larger than the game's 64 KiB buffer are rejected");
    }

    static void Merging(Action<bool, string> check) {
        List<TextSlot> us = [
            Slot(1, "<p12>A door.\n", "Locked.\n"), Slot(2, "Untranslated"), Slot(3, ""), Slot(4),
            Slot(5, "Japanese"), Slot(6, "Past the end")
        ];
        List<TextSlot> pal = [
            Slot(8, "¿Una puerta?\r\n"), Slot(8, "<c1> "), Slot(8, "Sobra"), Slot(8, "Sobra"),
            Slot(8, "ドア")
        ];
        var merge = TextTables.Merge(us, pal);
        check(merge.Slots.Count == us.Count &&
                  merge.Slots.Zip(us).All(p => p.First.Effects.SequenceEqual(p.Second.Effects)),
              "Merging keeps the US slot count, order and effects");
        check(merge.Slots[0].Lines.SequenceEqual(["<p12>\u00CEUna puerta?\n"]),
              "Translated lines take the US position tag and line ending");
        check(merge.Slots[1] == us[1] && merge.Slots[3] == us[3] && merge.Slots[4] == us[4] &&
                  merge.Slots[5] == us[5],
              "Slots without Spanish text keep the US text");
        check(merge.Translated == 2 && merge.Untranslated == 3,
              "Merging counts translated and untranslated slots");
        var letters = TextTables.Merge([Slot(0, "x")], [Slot(0, "áéíóúüñÁÉÍÓÚÜÑ¿¡ºª°à×○□△")])
                          .Slots[0]
                          .Lines[0];
        check(
            letters ==
                "\u00C0\u00C1\u00C2\u00C3\u00C4\u00C5\u00C6\u00C7\u00C8\u00C9\u00CA\u00CB\u00CC\u00CD\u00CE\u00CF" +
                    "\u00D0\u00D1\u00D3\u00D4\u0081\u007E\u0081\u009B\u0081\u00A0\u0081\u00A2",
            "Accented letters use the font's free C0-D4 bytes and buttons their Shift-JIS pairs");
        check(Rejects(() => TextTables.Merge([Slot(0, "x")], [Slot(0, "œ")]), "U+0153"),
              "Characters without a glyph are reported");
        check(Rejects(() => TextTables.Merge([Slot(0, "x")], [new(["\u00C3"], Effects(0))])),
              "Invalid UTF-8 is rejected");
    }

    static byte[] SyntheticFont() {
        var font = new byte[900 * 100];
        for (int cell = 0; cell < 900; cell++)
            for (int y = 5; y <= 16; y++)
                for (int x = 3; x < 11; x++)
                    font[cell * 100 + y * 5 + x / 4] |=
                        (byte)((cell * 7 + x * 3 + y * 5 + x * y / 4) % 4 << (6 - x % 4 * 2));
        return font;
    }
    static string Sha(byte[] data) => Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();

    static void Fonts(Action<bool, string> check) {
        byte[] font = SyntheticFont(), original = font.ToArray();
        // Expected values come from a separate implementation of the same drawing.
        foreach (var (name, expected) in new[] {
                     ("s20le04.bin",
                      "5dd94c32af6aff30053b8d36d62a0c9134f55dd66b680fb82f96fcfcc72715bb"),
                     ("d20le04.bin",
                      "5827d60b93d59688cea72dd8c47cbd228d8cc09930d12c2f97e034487c93fc1c"),
                     ("d20go04.bin",
                      "f066426730a3718b352e96a44a137f9cb54fc8a78dec7a60b8fbd47e636d488f")
                 }) {
            byte[] drawn = SpanishFont.Draw(name, font);
            check(Sha(drawn) == expected, name + " gets the expected Spanish letters");
            check(
                drawn.Length == font.Length &&
                    drawn[..(877 * 100)].SequenceEqual(font[..(877 * 100)]) &&
                    drawn[(895 * 100)..(896 * 100)].SequenceEqual(font[(895 * 100)..(896 * 100)]) &&
                    drawn[(898 * 100)..].SequenceEqual(font[(898 * 100)..]),
                name + " keeps every other glyph");
        }
        check(font.SequenceEqual(original), "Drawing leaves the US font untouched");
        check(Rejects(() => SpanishFont.Draw("s20le04.bin", font[..(897 * 100)])) &&
                  Rejects(() => SpanishFont.Draw("s20le04.bin", font[..^ 1])) &&
                  Rejects(() => SpanishFont.Draw("s20le04.bin", new byte[font.Length])),
              "Short, truncated and blank fonts are rejected");
    }

    static void Selection(Action<bool, string> check) {
        var settings = new Settings { CoopMode = "offline" };
        check(settings.GameLanguage("file1") == "en" && settings.GameLanguage("file2") == "en",
              "Games play in English by default");
        settings.SetGameLanguage("es", "file2");
        check(settings.GameLanguage("file1") == "en" &&
                  settings.PlayedGameLanguage("file2") == "es",
              "Each game keeps its own language");
        foreach (string mode in new[] { "host", "join" }) {
            settings.CoopMode = mode;
            check(settings.PlayedGameLanguage("file2") == "en" &&
                      settings.GameLanguage("file2") == "es",
                  "Co-op (" + mode + ") plays in English and keeps the choice");
        }
        settings = System.Text.Json.JsonSerializer.Deserialize<Settings>(
            "{\"CoopMode\":\"offline\",\"GameLanguageFile1\":\"xx\"}")!;
        check(settings.PlayedGameLanguage("file1") == "en",
              "Unknown languages fall back to English");
    }

    // What a launch adds to the asset overlay plan.
    static void Launching(Action<bool, string> check, string game, string data,
                          ImportedLanguage language) {
        foreach (string name in new[] { "NETBIO01.DAT", "NETBIO02.DAT" })
            File.WriteAllBytes(Path.Combine(data, name), Afs(("other.bin", [1])));
        var index = AssetPaks.Index(data, game);
        var layer = AssetPaks.LanguageLayer(language, index, data, []);
        check(layer.Select(file => file.Path).Order().SequenceEqual([
            "NETBIO00.DAT/1/0", "NETBIO00.DAT/1/1", "NETBIO00.DAT/2/0", "NETBIO00.DAT/2/1"
        ]) && layer.All(file => Path.IsPathFullyQualified(file.File) &&
                                file.Size == new FileInfo(file.File).Length &&
                                file.Sha256 == Sha(File.ReadAllBytes(file.File))),
              game + " launches with the imported tables and fonts");
        check(AssetPaks.LanguageLayer(language, index, data, ["NETBIO00.DAT/1/0"])
                  .All(file => file.Path != "NETBIO00.DAT/1/0"),
              game + " lets an asset pack replace a language file");
        check(AssetPaks.LanguageLayer(null, index, data, []).Count == 0,
              game + " replaces nothing in English");
        var other =
            language with { Files = [language.Files[0] with { BaseSha256 = new('0', 64) }] };
        check(Rejects(() => AssetPaks.LanguageLayer(other, index, data, []), "does not match"),
              game + " refuses a language made for other game data");
    }

    static void Importing(Action<bool, string> check, string home, string game, string palName,
                          string usName, string suffix, string textFont) {
        byte[] usRoom = TextTables.Write([Slot(1, "A door.\n"), Slot(2, "Pending")]),
               usScene = TextTables.Write([Slot(3, "Hello")]);
        byte[] untouched = TextTables.Write([Slot(4, "No PAL table")]);
        byte[] palRoom = TextTables.Write([Slot(9, "Una puerta más.\n")]),
               palScene = TextTables.Write([Slot(9, "¡Hola!")]);
        string data = Path.Combine(home, game + "-data"),
               storage = Path.Combine(home, game + "-home");
        Directory.CreateDirectory(data);
        File.WriteAllBytes(Path.Combine(data, "NETBIO00.DAT"),
                           Afs(("other.bin", [1]),
                               ("r001.afs", Afs(("r001u.bin", usRoom), ("dm001.bin", usScene),
                                                ("dm002.bin", untouched), ("r001j.bin", [2]))),
                               ("romdata_usa.afs", Afs((textFont, SyntheticFont()),
                                                       ("d20go04.bin", SyntheticFont())))));
        byte[] palArchive = Afs(("r001.afs", Afs(($"r001{suffix}.bin", palRoom), ("r001e.bin", [3]),
                                                 ($"dm001{suffix}.bin", palScene))));
        string iso = Path.Combine(home, game + "-pal.iso"),
               hash = Convert.ToHexString(SHA256.HashData(PalElf)).ToLowerInvariant();
        File.WriteAllBytes(iso, Iso(palName, PalElf, palArchive));
        ImportedLanguage Ensure(string? source, string? expected = null, string? folder = null) =>
            GameLanguages.Ensure(data, game, source, folder ?? storage, expected ?? hash);

        var imported = Ensure(iso);
        check(!imported.Reused && imported is { Tables : 2, Translated : 2, Untranslated : 2 },
              game + " imports the tables the PAL disc translates");
        byte[] Cached(string name) =>
            File.ReadAllBytes(Path.Combine(imported.Root, "r001.afs", name));
        check(Cached("r001u.bin")
                      .SequenceEqual(TextTables.Write(
                          [new(["Una puerta m\u00C0s.\n"], Effects(1)), Slot(2, "Pending")])) &&
                  Cached("dm001.bin")
                      .SequenceEqual(TextTables.Write([new(["\u00CFHola!"], Effects(3))])),
              game + " caches tables with the US layout and Spanish text");
        check(!File.Exists(Path.Combine(imported.Root, "r001.afs", "dm002.bin")),
              game + " leaves untranslated tables to the US disc");
        check(new[] { textFont, "d20go04.bin" }.All(
                  name => File.ReadAllBytes(Path.Combine(imported.Root, "romdata_usa.afs", name))
                              .SequenceEqual(SpanishFont.Draw(name, SyntheticFont()))),
              game + " caches both text fonts with Spanish letters");
        string receipt = File.ReadAllText(Path.Combine(imported.Root, "language.json"));
        check(receipt.Contains("\"NETBIO00.DAT/1/0\"") &&
                  receipt.Contains(Convert.ToHexString(SHA256.HashData(usRoom)).ToLowerInvariant()),
              game + " records each table's archive index and the US table it replaces");

        File.Delete(iso);
        check(Ensure(iso).Reused && Ensure(null).Reused,
              game + " reuses the cache without the PAL disc");
        Launching(check, game, data, Ensure(null));
        File.WriteAllBytes(Path.Combine(imported.Root, "r001.afs", "r001u.bin"), usRoom);
        check(Rejects(() => Ensure(null), "PAL"),
              game + " asks for the PAL disc when the cache is damaged");
        File.WriteAllBytes(iso, Iso(palName, PalElf, palArchive));
        check(!Ensure(iso).Reused && Ensure(iso).Reused,
              game + " repairs a damaged cache from the disc");
        check(Directory.GetDirectories(Path.GetDirectoryName(imported.Root)!).Length == 1,
              game + " leaves no staging folder behind");

        string empty = Path.Combine(home, game + "-rejected"),
               serial = palName.Replace('_', '-').Replace(".", "");
        check(Rejects(() => Ensure(iso, new string('0', 64), empty), "SHA-256", "PAL", serial),
              game + " rejects a modified PAL executable");
        File.WriteAllBytes(iso, Iso(usName, PalElf, palArchive));
        check(Rejects(() => Ensure(iso, null, empty), "NTSC-U", "Required", serial),
              game + " rejects the US disc and names the PAL one");
        File.WriteAllBytes(
            iso, Iso(game == "file1" ? "SLES_533.19" : "SLES_515.89", PalElf, palArchive));
        check(Rejects(() => Ensure(iso, null, empty), "Wrong game", serial),
              game + " rejects the other game's PAL disc");
        File.WriteAllBytes(iso, new byte[4096]);
        check(Rejects(() => Ensure(iso, null, empty)),
              game + " rejects a file that is not a disc image");
        File.WriteAllBytes(iso, Iso(palName, PalElf, Afs(("r001.afs", Afs(("r001e.bin", [3]))))));
        check(Rejects(() => Ensure(iso, null, empty), "Spanish"),
              game + " rejects a disc without Spanish tables");
        check(!Directory.Exists(Path.Combine(empty, "game-languages", game, "es")),
              game + " keeps nothing from a rejected disc");
        var targets = GameRemoval.Targets(home, new Settings(), game, false, false, storage);
        check(targets.Any(target => imported.Root.StartsWith(
                              target.Path + Path.DirectorySeparatorChar, StringComparison.Ordinal)),
              game + " removal includes the imported language");
    }

    static byte[] Afs(params(string Name, byte[] Data)[] files) {
        static int Align(int value) => (value + 2047) / 2048 * 2048;
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream);
        writer.Write(0x00534641);
        writer.Write(files.Length);
        int at = 2048;
        foreach (var file in files) {
            writer.Write(at);
            writer.Write(file.Data.Length);
            at = Align(at + file.Data.Length);
        }
        writer.Write(at);
        writer.Write(files.Length * 48);
        int names = at;
        at = 2048;
        foreach (var file in files) {
            stream.Position = at;
            writer.Write(file.Data);
            at = Align(at + file.Data.Length);
        }
        for (int i = 0; i < files.Length; i++) {
            stream.Position = names + i * 48;
            writer.Write(Encoding.ASCII.GetBytes(files[i].Name));
        }
        stream.SetLength(Align(names + files.Length * 48));
        return stream.ToArray();
    }

    static byte[] Iso(string elfName, byte[] elf, byte[] archive) {
        const int sector = 2048;
        byte[] config = Encoding.ASCII.GetBytes(
            $"BOOT2 = cdrom0:\\{elfName};1\r\nVER = 1.00\r\nVMODE = PAL\r\n");
        int sectors = 23 + (archive.Length + sector - 1) / sector;
        var image = new byte[sectors * sector];
        void Dual(int at, int value) {
            BinaryPrimitives.WriteInt32LittleEndian(image.AsSpan(at), value);
            BinaryPrimitives.WriteInt32BigEndian(image.AsSpan(at + 4), value);
        }
        int Record(int at, string name, int lba, int size, bool directory = false) {
            int length = (33 + name.Length + 1) & ~1;
            image[at] = (byte)length;
            Dual(at + 2, lba);
            Dual(at + 10, size);
            image[at + 25] = directory ? (byte)2 : (byte)0;
            image[at + 32] = (byte)name.Length;
            Encoding.ASCII.GetBytes(name).CopyTo(image, at + 33);
            return at + length;
        }
        int volume = 16 * sector;
        image[volume] = image[volume + 6] = 1;
        Encoding.ASCII.GetBytes("CD001").CopyTo(image, volume + 1);
        Dual(volume + 80, sectors);
        BinaryPrimitives.WriteUInt16LittleEndian(image.AsSpan(volume + 128), sector);
        BinaryPrimitives.WriteUInt16BigEndian(image.AsSpan(volume + 130), sector);
        Record(volume + 156, "\0", 20, sector, true);
        int row = Record(20 * sector, "\0", 20, sector, true);
        row = Record(row, "\u0001", 20, sector, true);
        row = Record(row, elfName + ";1", 21, elf.Length);
        row = Record(row, "SYSTEM.CNF;1", 22, config.Length);
        Record(row, "NETBIO00.DAT;1", 23, archive.Length);
        elf.CopyTo(image, 21 * sector);
        config.CopyTo(image, 22 * sector);
        archive.CopyTo(image, 23 * sector);
        return image;
    }
}
