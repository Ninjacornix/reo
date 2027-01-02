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
        Items(check);
        ItemPackages(check);
        Documents(check);
        DocumentPackages(check);
        Places(check);
        PlacePackages(check);
        Records(check);
        Callouts(check);
        Fonts(check);
        Strings(check);
        Pointers(check);
        Overlays(check);
        Textures(check);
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

    // Item text is stored inverted, in fixed fields: names, then descriptions.
    static byte[] ItemFile(int size, params(int At, string Text)[] fields) {
        var data = Enumerable.Repeat((byte)0, size).ToArray();
        foreach (var (at, text) in fields)
            Inverted(Encoding.UTF8.GetBytes(text)).CopyTo(data, at);
        return data;
    }
    static byte[] Inverted(byte[] text) => text.Select(value => (byte)~value).ToArray();
    static string Field(byte[] data, int at) =>
        Encoding.Latin1.GetString(Inverted(data.Skip(at).TakeWhile(value => value != 0).ToArray()));

    static void Items(Action<bool, string> check) {
        // Two items: a 12-byte header, names at 12 and 76, descriptions at 140 and 236.
        byte[] us =
            ItemFile(332, (12, "GREEN HERB"), (76, "KNIFE"), (140, "Heals a bit."), (236, "Cuts.")),
               pal = ItemFile(332, (12, "HIERBA VERDE"), (76, "KNIFE"),
                              (140, "Te curar\u00E1\nun poco."), (236, "Corta."));
        us[0] = 0xFD;
        pal[0] = 0xFC;
        var merge = ItemTexts.Merge(us, pal);
        check(Field(merge.Data, 12) == "HIERBA VERDE" &&
                  Field(merge.Data, 140) == "Te curar\u00C0\nun poco." &&
                  Field(merge.Data, 236) == "Corta.",
              "item names and descriptions take the PAL text in the US font's letters");
        check(merge.Data.Length == us.Length && merge.Data[0] == 0xFD &&
                  merge.Data[140 + "Te curar\u00C0\nun poco.".Length] == 0,
              "item data outside the text stays as on the US disc");
        check(Field(merge.Data, 76) == "KNIFE" && merge is { Translated : 3, Untranslated : 1 },
              "items that the PAL disc keeps in English count as untranslated");
        merge = ItemTexts.Merge(us, ItemFile(332, (76, "CUCHILLO")));
        check(Field(merge.Data, 12) == "GREEN HERB" && Field(merge.Data, 76) == "CUCHILLO" &&
                  merge is { Translated : 1, Untranslated : 3 },
              "items missing from the PAL disc keep the US text");
        merge = ItemTexts.Merge(ItemFile(332, (12, "KEY")),
                                ItemFile(332, (12, "LLAVE"), (76, "SOBRA")));
        check(merge.Data[76] == 0 && merge is { Translated : 1, Untranslated : 0 },
              "empty US items stay empty");

        // Special items use 256-byte records: the name at 4 and the description at 46.
        merge = ItemTexts.Merge(
            ItemFile(ItemTexts.SpecialSize, (260, "Cap"), (302, "A cap.")),
            ItemFile(ItemTexts.SpecialSize, (260, "Gorra"),
                     (302, "Est\u00E1 en muy buen estado, \naunque\nno huele a rosas.")));
        check(Field(merge.Data, 260) == "Gorra" &&
                  Field(merge.Data, 302) ==
                      "Est\u00C0 en muy buen estado, aunque\nno huele a rosas.",
              "words that the PAL disc leaves on a line of their own rejoin the line before");
        merge = ItemTexts.Merge(
            ItemFile(ItemTexts.SpecialSize, (302, "Tea.")),
            ItemFile(ItemTexts.SpecialSize,
                     (302, "con el t\u00E9 para devolver la juventud \na la piel.")));
        check(Field(merge.Data, 302) == "con el t\u00C1 para devolver la juventud\na la piel.",
              "lines that would become too wide stay apart");
        merge =
            ItemTexts.Merge(us, ItemFile(332, (140, "Una compilaci\u00F3n de informes.\n" +
                                                        "Habla de esas malditas sanguijuelas.")));
        check(Field(merge.Data, 140) ==
                  "Una compilaci\u00C3n de informes. Habla\nde esas malditas sanguijuelas.",
              "descriptions wider than the inventory box are wrapped again");
        merge =
            ItemTexts.Merge(us, ItemFile(332, (140, "Dos l\u00EDneas que ya ocupan casi todo\n" +
                                                        "el cuadro del inventario, sin espacio.")));
        check(Field(merge.Data, 140) == "Dos l\u00C2neas que ya ocupan casi todo\n" +
                                            "el cuadro del inventario, sin espacio.",
              "descriptions that would need another line keep their own");

        check(Rejects(() => ItemTexts.Merge(us, us[..^ 1]), "item") &&
                  Rejects(() => ItemTexts.Merge(new byte[100], new byte[100]), "item"),
              "item files with another layout are rejected");
    }

    static byte[] Momo(params byte[][] members) {
        static int Align(int value) => (value + 63) / 64 * 64;
        int at = Align(8 + 8 * members.Length);
        var data = new byte[at + members.Sum(member => Align(member.Length))];
        data.AsSpan(at).Fill(0xFF);
        Encoding.ASCII.GetBytes("MOMO").CopyTo(data, 0);
        BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(4), members.Length);
        for (int i = 0; i < members.Length; i++) {
            BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(8 + 8 * i), at);
            BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(12 + 8 * i), members[i].Length);
            members[i].CopyTo(data, at);
            at += Align(members[i].Length);
        }
        return data;
    }

    static void ItemPackages(Action<bool, string> check) {
        byte[] us = ItemFile(168, (8, "KEY"), (72, "A key.")),
               pal = ItemFile(168, (8, "LLAVE"), (72, "Una llave.")), other = [1, 2, 3];
        check(ItemTexts.Source("r001.afs/itmsg001e.dat") is { File : "r001.afs/p_s001_s.dat" } &&
                  ItemTexts.Source("r006.afs/pit_s006.dat")
                  is { File : "r006.afs/pit_s006_spa.dat" } &&
                  ItemTexts.Source("r001.afs/r001u.bin") == null &&
                  ItemTexts.Source("r001.afs/itmsg002e.dat") == null,
              "item files are paired with their PAL package");
        var loose = ItemTexts.Merge("r001.afs/itmsg001e.dat", us, Momo(pal, other), []);
        check(Field(loose.Data, 8) == "LLAVE" && loose is { Translated : 2, Untranslated : 0 },
              "loose US item files take their text from a PAL package");
        byte[] package = Momo(us, other, other, other, us);
        var packed = ItemTexts.Merge("romdata_usa.afs/pit_comn.dat", package,
                                     Momo(pal, [9, 9, 9], other, other, pal), []);
        check(packed.Data.SequenceEqual(Momo(loose.Data, other, other, other, loose.Data)),
              "packaged item text changes in place and the other members stay");
        check(packed is { Translated : 2, Untranslated : 0 },
              "copies of the same item text are counted once");
        check(ItemTexts.Merge("r021.afs/pit_s021.dat", Momo([], other), Momo([], other), [])
              is { Translated : 0, Untranslated : 0 },
              "packages without items are left alone");
        check(ItemTexts.Merge("r006.afs/pit_s006.dat", Momo(us), null, [])
              is { Translated : 0, Untranslated : 2 },
              "items stay in English when the PAL package is missing");
        check(Rejects(() => ItemTexts.Merge("r006.afs/pit_s006.dat", other, Momo(pal), []), "item"),
              "damaged item packages are rejected");
    }

    // The first text of a document is its title and the others are its pages.
    static byte[] DocumentFile(params(ushort Kind, string[] Texts)[] documents) {
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream);
        writer.Write(documents.Length);
        foreach (var (kind, texts) in documents) {
            byte[][] raw = texts.Select(text => Inverted(Encoding.UTF8.GetBytes(text))).ToArray();
            int at = (int)stream.Length + 8 + 4 * raw.Length, size = raw.Sum(text => text.Length);
            writer.Write(at + (size + 3) / 4 * 4);
            writer.Write((ushort)(raw.Length - 1));
            writer.Write(kind);
            foreach (byte[] text in raw) {
                writer.Write(at);
                at += text.Length;
            }
            foreach (byte[] text in raw)
                writer.Write(text);
            writer.Write(new byte[(4 - size % 4) % 4]);
        }
        writer.Write(0xFFFFFFFF);
        writer.Write(new byte[(16 - stream.Length % 16) % 16]);
        return stream.ToArray();
    }
    static string[] Texts(byte[] data,
                          int document) => DocumentTexts.Read(data)[document].Texts.ToArray();

    static void Documents(Action<bool, string> check) {
        // One document of kind 3, "Hi" with the page "Go\n", laid out by hand.
        byte[] single = [
            1,  0, 0, 0, 28,   0,    0,    0,    1,    0, 3, 0, 20,   0,    0,    0,
            22, 0, 0, 0, 0xB7, 0x96, 0xB8, 0x90, 0xF5, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF
        ];
        check(DocumentTexts.Read(single).Single() is { Kind : 3, Texts : ["Hi", "Go\n"] } &&
                  DocumentTexts.Write(DocumentTexts.Read(single)).SequenceEqual(single),
              "documents expose their title and pages and are written back byte for byte");

        byte[] us = DocumentFile((4, ["NEWS", "One.\n", "Two.\n"]), (0, ["Memo", "Page.\n"]),
                                 (1, ["CODES", "123\n"])),
               pal = DocumentFile(
                   (4, ["PERI\u00D3DICO", "Uno, m\u00E1s largo.\n", "Dos.\n", "Tres.\n"]),
                   (0, ["Memo", "P\u00E1gina.\n"]), (1, ["CODES", "123\n"]));
        var merge = DocumentTexts.Merge(us, pal);
        check(Texts(merge.Data, 0).SequenceEqual([
            "PERI\u00CADICO", "Uno, m\u00C0s largo.\n", "Dos.\n", "Tres.\n"
        ]) && Texts(merge.Data, 1).SequenceEqual(["Memo", "P\u00C0gina.\n"]),
              "documents take the PAL title and pages, even when there are more pages");
        check(DocumentTexts.Read(merge.Data).Select(document => (int)document.Kind).SequenceEqual([
            4, 0, 1
        ]) && merge is { Translated : 2, Untranslated : 1 },
              "documents that are the same on both discs count as untranslated");

        byte[] japanese = DocumentFile((0, ["\u30C0\u30DF\u30FC", "\u30C0\u30DF\u30FC"]),
                                       (0, ["Memo", "Page.\n"]), (2, ["Extra", "More.\n"]),
                                       (2, ["\u30DE\u30CB\u30E5", "A"]));
        merge = DocumentTexts.Merge(
            japanese, DocumentFile((0, ["damey", "damey"]), (0, ["Nota", "P\u00E1gina.\n"])));
        check(DocumentTexts.Read(merge.Data).Count == 4 &&
                  Texts(merge.Data, 0).SequenceEqual(Texts(japanese, 0)) &&
                  Texts(merge.Data, 1)[0] == "Nota" &&
                  Texts(merge.Data, 2).SequenceEqual(["Extra", "More.\n"]) &&
                  Texts(merge.Data, 3).SequenceEqual(Texts(japanese, 3)),
              "documents that only the US disc has stay, and so do its Japanese leftovers");
        check(merge is { Translated : 1, Untranslated : 1 },
              "leftover Japanese documents are not counted");

        string longest = new('x', 255);
        check(Texts(DocumentTexts.Merge(us, DocumentFile((4, ["A", longest]))).Data, 0)[1] ==
                      longest &&
                  Rejects(() => DocumentTexts.Merge(us, DocumentFile((4, ["A", longest + "x"]))),
                          "256"),
              "pages that do not fit in the game's buffer are rejected");
        byte[] damaged = single.ToArray();
        damaged[12] = 24;
        check(Rejects(() => DocumentTexts.Read(damaged), "document") &&
                  Rejects(() => DocumentTexts.Read(single[..20]), "document") &&
                  Rejects(() => DocumentTexts.Read([1]), "document"),
              "damaged documents are rejected");
    }

    static void DocumentPackages(Action<bool, string> check) {
        byte[] us = DocumentFile((0, ["Memo", "Page.\n"])),
               pal = DocumentFile((0, ["Nota", new string('a', 120) + "\n"])), other = [1, 2, 3];
        check(DocumentTexts.Source("r001.afs/file001e.dat") is { File : "r001.afs/p_s001_s.dat" } &&
                  DocumentTexts.Source("r006.afs/pit_s006.dat")
                  is { File : "r006.afs/pit_s006_spa.dat" } &&
                  DocumentTexts.Source("r001.afs/file002e.dat") == null &&
                  DocumentTexts.Source("r001.afs/itmsg001e.dat") == null,
              "document files are paired with their PAL package");
        byte[] spanish = DocumentTexts.Merge(us, pal).Data;
        var loose = DocumentTexts.Merge("r001.afs/file001e.dat", us, Momo(other, pal));
        check(loose.Data.SequenceEqual(spanish) && loose is { Translated : 1, Untranslated : 0 },
              "loose US document files take their text from a PAL package");
        var packed = DocumentTexts.Merge("r006.afs/pit_s006.dat", Momo(other, us, other, [], other),
                                         Momo([9], pal, [9], [], [9]));
        check(spanish.Length > 64 + us.Length &&
                  packed.Data.SequenceEqual(Momo(other, spanish, other, [], other)),
              "packages grow with their documents and the other members move unchanged");
        byte[] empty = Momo(other, [], other);
        check(DocumentTexts.Merge("r021.afs/pit_s021.dat", empty, empty).Data.SequenceEqual(empty),
              "packages without documents are left alone");
        check(DocumentTexts.Merge("r001.afs/file001e.dat", us, null)
              is { Translated : 0, Untranslated : 1 },
              "documents stay in English when the PAL package is missing");
        check(Rejects(() => DocumentTexts.Merge("r006.afs/pit_s006.dat", other, Momo(other, pal)),
                      "package"),
              "damaged document packages are rejected");
    }

    // One map with its room names and its views, each with a title and a subtitle.
    static byte[] MapFile(string[] rooms, params string[] views) {
        const int room = 0x58, view = 0x5C, header = 32;
        int viewTable = header + room * rooms.Length;
        var data = Enumerable.Repeat((byte)0x5A, viewTable + view * (views.Length / 2) + 40)
                       .ToArray();
        int[] fields = [data.Length, rooms.Length, header, views.Length / 2, viewTable];
        for (int i = 0; i < fields.Length; i++)
            BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(4 * i), fields[i]);
        void Put(int at, int size, string text) {
            data.AsSpan(at, size).Clear();
            Inverted(Encoding.UTF8.GetBytes(text)).CopyTo(data, at);
        }
        for (int i = 0; i < rooms.Length; i++)
            Put(header + room * i + 40, 48, rooms[i]);
        for (int i = 0; i < views.Length; i++)
            Put(viewTable + view * (i / 2) + 32 * (i % 2), 32, views[i]);
        return data;
    }
    // Two bytes of keys per message, the messages and a table that stays as it is.
    static byte[] LoadFile(params string[] messages) {
        int texts = 8 + 2 * messages.Length;
        var data = Enumerable.Repeat((byte)0x5A, texts + (64 + 128) * messages.Length).ToArray();
        BinaryPrimitives.WriteInt32LittleEndian(data, data.Length);
        BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(4), messages.Length);
        for (int i = 0; i < messages.Length; i++) {
            data.AsSpan(texts + 64 * i, 64).Clear();
            Inverted(Encoding.UTF8.GetBytes(messages[i])).CopyTo(data, texts + 64 * i);
        }
        return data;
    }

    static void Places(Action<bool, string> check) {
        byte[] us = MapFile(["Tunnel", "", "J's BAR"], "Town", "Map", "", "1F"),
               pal = MapFile(["T\u00FAnel", "", "J's BAR"], "Ciudad", "Mapa", "", "1\u00BA");
        var merge = PlaceTexts.Merge("r001.afs/map001e.dat", us, Momo([], [], [], pal));
        check(Field(merge.Data, 32 + 40) == "T\u00C4nel" &&
                  Field(merge.Data, 32 + 3 * 0x58) == "Ciudad" &&
                  Field(merge.Data, 32 + 3 * 0x58 + 0x5C + 32) == "1\u00D0",
              "maps show their rooms and views in Spanish");
        check(merge is { Translated : 4, Untranslated : 1 },
              "map names that are the same on both discs count as untranslated");
        check(merge.Data.Where((value, at) => us[at] == 0x5A).All(value => value == 0x5A) &&
                  merge.Data.AsSpan(0, 32).SequenceEqual(us.AsSpan(0, 32)),
              "the rest of a map keeps the US bytes");

        us = LoadFile("Meanwhile...\nRooftop", "5 minutes later...\nHall", "Canal");
        pal = LoadFile("@Mientras tanto...\nAzotea", "5 minutos despu\u00E9s...\nSal\u00F3n",
                       "\nCanal sur");
        merge = PlaceTexts.Merge("r001.afs/dlmsg001.dat", us, Momo([], [], [], [], pal));
        check(Field(merge.Data, 14) == "@Mientras tanto...\nAzotea" &&
                  Field(merge.Data, 14 + 64) == "5 minutos despu\u00C1s...\nSal\u00C3n",
              "loading messages keep the mark of the line that the game can leave out");
        check(Field(merge.Data, 14 + 128) == "Canal sur",
              "loading messages with one line start where the US ones do");
        check(merge is { Translated : 3, Untranslated : 0 } &&
                  merge.Data.Where((value, at) => us[at] == 0x5A).All(value => value == 0x5A),
              "the rest of a loading message file keeps the US bytes");

        check(Rejects(() => PlaceTexts.Merge("r001.afs/dlmsg001.dat", us,
                                             Momo([], [], [], [], LoadFile("Uno"))),
                      "map"),
              "place files with another layout are rejected");
        foreach (string file in new[] { "r001.afs/map001e.dat", "r001.afs/dlmsg001.dat" }) {
            byte[] damaged = file.Contains("map") ? MapFile(["A"], "B", "C") : LoadFile("A");
            damaged[5] = 0x7F;
            check(Rejects(() => PlaceTexts.Merge(file, damaged, null), "map") &&
                      Rejects(() => PlaceTexts.Merge(file, [1], null), "map"),
                  "damaged place files are rejected");
        }
    }

    static void PlacePackages(Action<bool, string> check) {
        check(PlaceTexts.Source("r001.afs/map001e.dat") == "r001.afs/p_s001_s.dat" &&
                  PlaceTexts.Source("r001.afs/dlmsg001.dat") == "r001.afs/p_s001_s.dat" &&
                  PlaceTexts.Source("r006.afs/pit_s006.dat") == "r006.afs/pit_s006_spa.dat" &&
                  PlaceTexts.Source("r001.afs/map002e.dat") == null &&
                  PlaceTexts.Source("r001.afs/dlmsg002.dat") == null &&
                  PlaceTexts.Source("r001.afs/map001.dat") == null,
              "place files are paired with their PAL package");
        byte[] other = [1, 2, 3], map = MapFile(["Hall"], "A", "B"), load = LoadFile("Later\nHall"),
               palMap = MapFile(["Sal\u00F3n"], "A", "B"), palLoad = LoadFile("Luego\nSal\u00F3n");
        byte[] us = Momo(other, other, other, map, load);
        var merge = PlaceTexts.Merge("r006.afs/pit_s006.dat", us,
                                     Momo([9], [9], [9], palMap, palLoad));
        check(merge.Data.SequenceEqual(
                  Momo(other, other, other,
                       PlaceTexts.Merge("r006.afs/map006e.dat", map, Momo([], [], [], palMap)).Data,
                       PlaceTexts.Merge("r006.afs/dlmsg006.dat", load,
                                        Momo([], [], [], [], palLoad)).Data)) &&
                  merge is { Translated : 2, Untranslated : 2 },
              "packages take their map and loading messages and keep the other members");
        byte[] empty = Momo(other, other, other, map, []);
        check(PlaceTexts.Merge("r010.afs/pit_s010.dat", empty, empty).Data.SequenceEqual(empty),
              "packages without loading messages are accepted");
        check(PlaceTexts.Merge("r006.afs/pit_s006.dat", us, null)
                      is { Translated : 0, Untranslated : 4 } untouched &&
                  untouched.Data.SequenceEqual(us),
              "places stay in English when the PAL package is missing");

        PreparedAsset Asset(string file) => new("", file, 0, "", "", "language-es");
        var language = new ImportedLanguage("", 0, 0, 0, false,
                                            [Asset("/es/r001.afs/map001e.dat"),
                                             Asset("/es/r001.afs/dlmsg001.dat"),
                                             Asset("/es/r006.afs/pit_s006.dat")],
                                            [], [], []);
        check(language.WithoutLoadMessages().Files.SequenceEqual(
                  [language.Files[0], language.Files[2]]),
              "builds that cannot leave out a line keep the US loading messages");
    }

    static byte[] RowFile(int size, params string[] texts) =>
        ItemFile(size * texts.Length, [..texts.Select((text, i) => (i * size, text))]);
    // One record per section. The bytes outside the text fields are 5A.
    static byte[] CollectionFile(string costume, string details, string picture, string subject,
                                 string movie, string scene, string sound, string extra) {
        (int Size, (int At, int Size, string Text)[] Fields)[] records = [
            (352, [(32, 64, costume), (96, 256, details)]),
            (152, [(24, 64, picture), (88, 64, subject)]), (136, [(8, 64, movie), (72, 64, scene)]),
            (136, [(8, 128, sound)]), (136, [(8, 128, extra)])
        ];
        var data = Enumerable.Repeat((byte)0x5A, 40 + records.Sum(record => record.Size)).ToArray();
        int start = 40;
        for (int i = 0; i < records.Length; i++) {
            BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(8 * i), start);
            BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(8 * i + 4), 1);
            foreach (var (at, size, text) in records[i].Fields) {
                data.AsSpan(start + at, size).Clear();
                Inverted(Encoding.UTF8.GetBytes(text)).CopyTo(data, start + at);
            }
            start += records[i].Size;
        }
        return data;
    }
    static readonly byte[] UsCollection =
                               CollectionFile("New costume", "Kevin:B\nSIX SHOOTER", "Picture",
                                              "Hunter", "wild things", "Gate", "Theme", "HARD"),
                           PalCollection = CollectionFile(
                               "Nuevo uniforme", "Kevin: B\nPISTOLERO", "Imagen", "Cazador",
                               "wild things", "Verja", "M\u00FAsica", "DIF\u00CDCIL");

    static void Records(Action<bool, string> check) {
        const string events = "romdata_usa.afs/evelist.dat", notices = "romdata_usa.afs/newfact.dat",
                     collection = "rfff.afs/gallery.dat";
        check(RecordTexts.Source("file1", events) == "romdata_eur.afs/evlist_s.dat" &&
                  RecordTexts.Source("file2", events) == "romdata_pal.afs/evelist_spa.dat" &&
                  RecordTexts.Source("file1", notices) == "romdata_eur.afs/nwfact_s.dat" &&
                  RecordTexts.Source("file2", notices) == "romdata_pal.afs/newfact_spa.dat" &&
                  RecordTexts.Source("file2", collection) == "rfff.afs/gallery_spa.dat" &&
                  RecordTexts.Source("file1", collection) == null &&
                  RecordTexts.Source("file1", "romdata_usa.afs/spitem.dat") == null,
              "record files are paired with the PAL file of their game");

        byte[] us = RowFile(64, "Used key.", "", "Bob"),
               pal = RowFile(64, "Us\u00F3 llave.", "", "Bob");
        var merge = RecordTexts.Merge(events, us, pal);
        check(merge is { Translated : 1, Untranslated : 1 } && merge.Data.Length == us.Length &&
                  Field(merge.Data, 0) == "Us\u00C3 llave." && Field(merge.Data, 128) == "Bob",
              "events are shown in Spanish and keep their rows");
        merge = RecordTexts.Merge(notices, RowFile(256, "New!\n\nAdded.\n"),
                                  RowFile(256, "\u00A1Nuevo!\n\nA\u00F1adido.\n"));
        check(merge.Translated == 1 && Field(merge.Data, 0) == "\u00CFNuevo!\n\nA\u00C6adido.\n",
              "notices keep their line breaks");

        merge = RecordTexts.Merge(collection, UsCollection, PalCollection);
        check(merge is { Translated : 7, Untranslated : 1 } &&
                  Field(merge.Data, 40 + 96) == "Kevin: B\nPISTOLERO" &&
                  Field(merge.Data, 40 + 352 + 88) == "Cazador" &&
                  Field(merge.Data, 40 + 352 + 152 + 72) == "Verja" &&
                  Field(merge.Data, 40 + 352 + 152 + 136 + 8) == "M\u00C4sica",
              "every section of the collection is shown in Spanish");
        check(merge.Data.AsSpan(0, 40).SequenceEqual(UsCollection.AsSpan(0, 40)) &&
                  merge.Data.Where((value, at) => UsCollection[at] == 0x5A)
                      .All(value => value == 0x5A),
              "the rest of the collection keeps the US bytes");

        check(RecordTexts.Merge(collection, UsCollection, null)
                      is { Translated : 0, Untranslated : 8 } untouched &&
                  untouched.Data.SequenceEqual(UsCollection),
              "records stay in English when the PAL file is missing");
        byte[] damaged = UsCollection.ToArray(), moved = PalCollection.ToArray();
        damaged[7] = 0x7F;
        moved[0]++;
        check(Rejects(() => RecordTexts.Merge(events, us, pal[..64]), "record") &&
                  Rejects(() => RecordTexts.Merge(events, us[..^ 1], null), "record") &&
                  Rejects(() => RecordTexts.Merge(collection, damaged, null), "record") &&
                  Rejects(() => RecordTexts.Merge(collection, UsCollection, moved), "record") &&
                  Rejects(() => RecordTexts.Merge(collection, [1], null), "record"),
              "record files that are damaged or have another layout are rejected");
    }

    // "HTGN", an offset to the table of 6000 selections, and a 20-byte record per used selection.
    static byte[] CueFile(params(int Selection, int Text)[] cues) {
        const int table = 24, selections = 6000, record = 20;
        var data = new byte[table + selections * 4 + cues.Length * record];
        "HTGN"u8.CopyTo(data);
        BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(16), table);
        for (int i = 0; i < cues.Length; i++) {
            int at = table + selections * 4 + i * record;
            BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(table + cues[i].Selection * 4), at);
            BinaryPrimitives.WriteUInt16LittleEndian(data.AsSpan(at + 2), (ushort)cues[i].Text);
        }
        return data;
    }

    static void Callouts(Action<bool, string> check) {
        byte[] cues = CueFile((3, 7), (5999, 2));
        BinaryPrimitives.WriteUInt32LittleEndian(cues.AsSpan(24 + 4 * 9), 0xFFFFFFFF);
        check(CalloutTexts.Cues(cues).SequenceEqual([(3, 7), (5999, 2)]) &&
                  CalloutTexts.Cues([]).Count == 0,
              "Cues map each used selection to its text and skip sentinels");
        check(Rejects(() => CalloutTexts.Cues("HTGN\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"u8.ToArray())),
              "Truncated cue files are rejected");

        List<TextSlot> repeated = [Slot(1, "Go!"), Slot(2, "Stop"), Slot(3, "Go!", "Stop")];
        byte[] shared = TextTables.Write(repeated, 0x5C00, true);
        check(shared.Length == TextTables.Write(repeated).Length - 10 &&
                  TextTables.Read(shared).Zip(repeated).All(
                      p => p.First.Lines.SequenceEqual(p.Second.Lines) &&
                           p.First.Effects.SequenceEqual(p.Second.Effects)),
              "Callout tables write each repeated line once");
        check(TextTables.Write(repeated, shared.Length, true).Length == shared.Length &&
                  Rejects(() => TextTables.Write(repeated, shared.Length - 1, true)),
              "Callout tables that would overwrite the next character are rejected");

        // The PAL disc has fewer callouts, in another order.
        const string first = "r001.afs/spm010000.bin", second = "r001.afs/spm010100.bin",
                     other = "r001.afs/spm010001.bin";
        byte[] Table(params string[] lines) =>
            TextTables.Write(lines.Select((line, i) => Slot((byte)i, line)).ToList());
        var us = new Dictionary<string, byte[]> {
            [first] = Table("<p1>Go!\n", "<p1>Stop!\n", "<p1>Thank you.\n"),
            ["r001.afs/sp010000.bin"] = CueFile((5, 0), (6, 1)),
            [second] = Table("<p1>GO\n", "<p1>Thank you.\n", "<p1>...\n"),
            [other] = Table("<p1>Go!\n")
        };
        var pal = new Dictionary<string, byte[]> {
            ["r001.afs/spm010000_e.bin"] = Table("Thank you.", "Go!", "Wait!", "Go!", "Go!"),
            ["r001.afs/sp010000_e.bin"] = CueFile((1, 0), (5, 1), (6, 2), (7, 3), (8, 4), (9, 90)),
            ["r001.afs/spm010000_s.bin"] =
                Table("Gracias.", "¡Vamos!", "¡Espera!", "Venga", "Venga"),
            ["r001.afs/sp010000_s.bin"] = CueFile((1, 0), (5, 1), (6, 2), (7, 3), (8, 4), (9, 0))
        };
        var callouts =
            new CalloutTexts(new("_e", "_s", 0x5C00), us.Keys, us.GetValueOrDefault,
                             pal.GetValueOrDefault);
        string[] Lines(string name) => TextTables.Read(callouts.Merge(name, us[name]).Data)
                                           .Select(slot => slot.Lines.Single())
                                           .ToArray();
        var merge = callouts.Merge(first, us[first]);
        check(Lines(first).SequenceEqual(
                  ["<p1>\u00CFVamos!\n", "<p1>Stop!\n", "<p1>Gracias.\n"]) &&
                  merge is { Translated: 2, Untranslated: 1 } &&
                  TextTables.Read(merge.Data).Select(slot => slot.Effects[0]).SequenceEqual(
                      new byte[] { 0, 1, 2 }),
              "Callouts pair by cue and English text, then by phrase, and keep the US slots");
        check(Lines(second).SequenceEqual(["<p1>Venga\n", "<p1>Gracias.\n", "<p1>...\n"]),
              "A phrase takes the character's most frequent translation in any section");
        check(callouts.Merge(other, us[other]).Data == us[other],
              "Phrases of another character are not used and the US table stays");
        check(CalloutTexts.IsCallout(first) && !CalloutTexts.IsCallout("r001.afs/sp010000.bin") &&
                  CalloutTexts.IsCue("r001.afs/sp010000.bin") && !CalloutTexts.IsCue(first) &&
                  CalloutTexts.Sources(new("_e", "_s", 0), first)
                      .Order()
                      .SequenceEqual(pal.Keys.Order()) &&
                  CalloutTexts.CueFile(first) == "r001.afs/sp010000.bin",
              "Callouts come from the English and Spanish files of the same bank");
    }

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

    static void Strings(Action<bool, string> check) {
        const uint usBase = 0x250000, palBase = 0x800000;
        byte[] us = new byte[0x100], pal = new byte[0x100];
        var slots = new List<ElfStringReferences.Entry>();
        // Four pointers at the start of each file, then the texts they reach.
        void Us(int index, int at, string text, int room) {
            BinaryPrimitives.WriteUInt32LittleEndian(us.AsSpan(4 * index), usBase + (uint)at);
            byte[] raw = Encoding.ASCII.GetBytes(text);
            if (slots.All(slot => slot.FileOffset != at))
                slots.Add(new("test", at, $"0x{usBase + at:X8}", "ui-region-candidate", text, null,
                              "cp932", raw.Length, 1, Convert.ToHexString(raw).ToLowerInvariant(),
                              Sha(raw), 0, true, [], [], true, []) { PaddingMaxBytes = room });
        }
        void Pal(int index, int at, string text) {
            BinaryPrimitives.WriteUInt32LittleEndian(pal.AsSpan(4 * index), palBase + (uint)at);
            pal.AsSpan(at).Clear();
            Encoding.UTF8.GetBytes(text).CopyTo(pal, at);
        }
        List<ExecutableStringReplacement> Match(int count) =>
            SpanishStrings.Match(us, pal, palBase, [new(0, 0, count)], slots);
        string Spanish(ExecutableStringReplacement value) =>
            Encoding.Latin1.GetString(Convert.FromHexString(value.BytesHex!));

        Us(0, 0x40, "Take it?", 15);
        Us(1, 0x50, "  LOOK", 7);
        Us(2, 0x60, "NO", 7);
        Us(3, 0x40, "Take it?", 15);
        Pal(0, 0x40, "\u00BFCogerlo?");
        Pal(1, 0x60, "VER\u00AE");
        Pal(2, 0x70, "NO");
        Pal(3, 0x80, "\u00BFCogerlo?");
        var strings = Match(4);
        check(strings.Count == 2,
              "Repeated and identical executable strings are listed once or not at all");
        check(Spanish(strings[0]) == "\u00CECogerlo?" && strings[0].UsePadding &&
                  strings[0].MaxBytes == 15 && strings[0].BaseSha256 == slots[0].OriginalSha256,
              "Longer Spanish strings use the verified padding of their US slot");
        check(Spanish(strings[1]) == " VER(R)",
              "Centered commands are centered again within their slot");
        ExecutableStrings.ValidateManifest(strings);
        var built = ExecutableStrings.Build(ExecutableStrings.WithLanguage([], Language(strings)),
                                            new(new(), slots, slots.Count));
        check(built.Count == 2, "Spanish executable strings pass the asset pack checks");

        var units = SpanishStrings.Match(us, pal, palBase, [], slots,
                                         [new(usBase + 0x60, "km"), new(usBase + 0x90, "x")]);
        check(units.Count == 1 && Spanish(units[0]) == "km",
              "Units without a PAL text are added to known strings only");
        var distance = Language(
            [strings[0], new() { Address = $"0x{SpanishStrings.Distance:X8}", BytesHex = "6b6d" }]);
        check(distance.WithoutKilometers().Strings.SequenceEqual([strings[0]]),
              "Builds without the conversion keep the US distance label");

        Pal(3, 0x80, "\u00BFLo coges?");
        check(Rejects(() => Match(4), "share"), "One US string cannot get two Spanish texts");
        Pal(0, 0x40, "\u00BFQuieres cogerlo?");
        check(Rejects(() => Match(1), "fit"),
              "Spanish strings longer than their slot are rejected");
        BinaryPrimitives.WriteUInt32LittleEndian(pal, 0);
        check(Rejects(() => Match(1), "damaged"),
              "Spanish string pointers must stay in their file");

        var pack = new AssetPakManifest {
            Id = "test.pack", Name = "Pack",
            Strings = [new() { Address = strings[0].Address.ToLowerInvariant(),
                               MaxBytes = slots[0].MaxBytes, BaseSha256 = slots[0].OriginalSha256,
                               Text = "Pack" }]
        };
        built = ExecutableStrings.Build(ExecutableStrings.WithLanguage([pack], Language(strings)),
                                        new(new(), slots, slots.Count));
        check(built.Count == 2 && built.Single(patch => patch.Pack == "test.pack")
                                      .Replacement.SequenceEqual(Encoding.ASCII.GetBytes("Pack")),
              "An asset pack string wins over the game language");
        check(ExecutableStrings.WithLanguage([], null).Count == 0,
              "English adds no executable strings");
    }
    // Texts that do not fit in their US slot, and messages with another number of lines.
    static void Pointers(Action<bool, string> check) {
        const uint usBase = 0xFFE00, palBase = 0x800000;
        byte[] us = new byte[0x400], pal = new byte[0x200];
        void Word(byte[] data, int at, uint value) =>
            BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(at), value);
        void Text(byte[] data, int at, string text) {
            data.AsSpan(at, 32).Clear();
            Encoding.UTF8.GetBytes(text).CopyTo(data, at);
        }
        // US: pointers at 0x200, a message list at 0x220, texts from 0x300.
        Word(us, 0x200, usBase + 0x300);
        Word(us, 0x204, usBase + 0x320);
        Word(us, 0x208, usBase + 0x220);
        Word(us, 0x220, usBase + 0x340);
        Word(us, 0x224, usBase + 0x360);
        Text(us, 0x300, "RELOAD");
        Text(us, 0x320, "USE");
        Text(us, 0x340, "Loading slot %s.");
        Text(us, 0x360, "Do not remove it.");
        // PAL: the same pointers at 0, the list at 0x20, the shared warning at 0x40.
        Word(pal, 0, palBase + 0x80);
        Word(pal, 4, palBase + 0xA0);
        Word(pal, 8, palBase + 0x20);
        Word(pal, 0x20, palBase + 0xC0);
        Word(pal, 0x24, palBase + 0xE0);
        Word(pal, 0x40, palBase + 0x100);
        Word(pal, 0x44, palBase + 0x120);
        Text(pal, 0x80, "RECARGAR");
        Text(pal, 0xA0, "USAR");
        Text(pal, 0xC0, "Carga autom\u00E1tica");
        Text(pal, 0xE0, "de la ranura %s.%t");
        Text(pal, 0x100, "No la extraigas");
        Text(pal, 0x120, "ni el mando.");
        List<ExecutableTextPointer> Move(int warning,
                                         params ExecutableStringReplacement[] strings) =>
            SpanishStrings.Move(us, usBase, pal, palBase, [new(0x200, 0, 2)], [new(0x208, 8, 1)],
                                warning, strings);
        string Lines(ExecutableTextPointer value) => string.Join(
            "|",
            value.LinesHex.Select(hex => Encoding.Latin1.GetString(Convert.FromHexString(hex))));

        var pointers = Move(0x40);
        check(pointers.Count == 3 && Lines(pointers[0]) == "RECARGAR" && !pointers[0].Message &&
                  pointers[0].Address == "0x00100000" && pointers[0].Target == "0x00100100",
              "Texts longer than their US slot move to a new address");
        check(pointers[2].Message &&
                  Lines(pointers[2]) ==
                      "Carga autom\u00C0tica|de la ranura %s.|" + "No la extraigas|ni el mando.",
              "Messages take every Spanish line and the warning their code stands for");
        check(Move(0x40, new ExecutableStringReplacement { Address = "0x00100120",
                                                           BytesHex = "55534152" })
                      .Count == 2,
              "Texts already replaced in place do not move");
        var worded = SpanishStrings.Move(us, usBase, pal, palBase, [new(0x200, 0, 1, ": ")], [], 0,
                                         [], [new(0x204, "M\u00DASICA")]);
        check(Lines(worded[0]) == ": RECARGAR" && Lines(worded[1]) == "M\u00CBSICA",
              "Labels that the PAL edition words differently keep their place in the US menu");
        check(Rejects(() => Move(0), "codes"), "Messages must keep the codes the US game knows");
        ExecutableStrings.ValidatePointers(pointers);
        check(Rejects(() => ExecutableStrings.ValidatePointers([pointers[0], pointers[0]]),
                      "Duplicate"),
              "A text pointer is listed once");
        check(Language([]) with { Pointers = pointers } is var language &&
                  language.WithoutPointers().Pointers.Count == 0,
              "Builds that cannot move texts get none");

        string elf = Path.GetTempFileName();
        try {
            File.WriteAllBytes(elf, us);
            int Kept(string address) =>
                ExecutableStrings
                    .Unowned(pointers,
                             [new() { Id = "test.pack", Strings = [new() { Address = address }] }],
                             elf)
                    .Count;
            check(Kept("0x00100100") == 2 && Kept("0x00100160") == 2 && Kept("0x001001F0") == 3,
                  "An asset pack keeps its text, alone or as a line of a message");
        } finally {
            File.Delete(elf);
        }
    }
    // Menus of the code overlays: tables, texts named by the code and a unit.
    static void Overlays(Action<bool, string> check) {
        const uint usBase = 0x570000, palBase = 0x52C000;
        byte[] us = new byte[0x400], pal = new byte[0x300];
        void Word(byte[] data, int at, uint value) =>
            BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(at), value);
        void Text(byte[] data, int at, byte[] text) => text.CopyTo(data, at);
        byte[] Us(string text) => Encoding.Latin1.GetBytes(text);
        Word(us, 0, 0x336F574D);
        Word(us, 4, 2);
        Word(us, 8, usBase);
        // US: two options, a gap, a pointer to another table and a label with a button mark.
        uint[] table = [usBase + 0x200, usBase + 0x210, 0, usBase + 0x100, usBase + 0x220];
        // Two sprites (page, place in the atlas) and the place where the menu draws one of them.
        uint[] usSprites = [0, 0x1028C070, 3, 0x10380000, 0x001C00DE],
               palSprites = [0, 0x104080C0, 3, 0x10380000];
        for (int i = 0; i < usSprites.Length; i++)
            Word(us, 0x1C0 + 4 * i, usSprites[i]);
        for (int i = 0; i < palSprites.Length; i++)
            Word(pal, 0x40 + 4 * i, palSprites[i]);
        for (int i = 0; i < table.Length; i++)
            Word(us, 0x100 + 4 * i, table[i]);
        Word(us, 0x180, 0x3F1EB852);
        Text(us, 0x200, Us("EXIT"));
        Text(us, 0x210, Us("KEVIN"));
        Text(us, 0x220, Us("\u0081\u0046Back"));
        Text(us, 0x240, Us("<c2>\u0081\u0083total score\u0081\u0084<c0>"));
        Text(us, 0x280, Us("%4dhours%2dminutes"));
        Text(us, 0x2A0, Us("YES"));
        for (int i = 0; i < 5; i++)
            Word(pal, 4 * i, i is 2 or 3 ? 0 : palBase + 0x100 + 0x20 * (uint)i);
        string[] texts = ["SALIR", "KEVIN", "", "", " : Atr\u00E1s", "<c2><puntuaci\u00F3n><c0>",
                          " hora(s)", " minuto(s)"];
        for (int i = 0; i < texts.Length; i++)
            Text(pal, 0x100 + 0x20 * i, Encoding.UTF8.GetBytes(texts[i]));
        for (int i = 0; i < 3; i++)
            Word(pal, 0x20 + 4 * i, palBase + 0x1A0 + 0x20 * (uint)i);
        OverlayStrings.Label[] labels = [];
        OverlayStrings.Edition Edition(params(string, int)[] words) =>
            new([new("PAL.DAT", "", palBase)],
                [new("US.DAT", 2, usBase, 0x200, [new(0x100, 0, 5)], [new(0x240, 0x20)],
                     [new(0x280, false, words)], [new(" S\u00CD", false, 0x2A0), ..labels],
                     [new(0x180, 0x3F1EB852, 0x3F800000)], [new(0x1C0, 0x40, 4)],
                     [new(0x1D0, (222, 28), (213, 28))])]);
        var edition = Edition(("hours", 0x24), ("minutes", 0x28));
        List<OverlayText> Match(OverlayStrings.Edition source, byte[] image) =>
            OverlayStrings.Match(source, _ => image, _ => pal);
        string Shown(OverlayText value) =>
            Encoding.Latin1.GetString(Convert.FromHexString(value.TextHex));
        var menu = Match(edition, us);
        check(menu.Count == 8 && menu[0].Address == "0x00570100" &&
                  menu[0].Target == "0x00570200" && Shown(menu[0]) == "SALIR" &&
                  menu[0].Kind == OverlayStrings.PointerKind,
              "Overlay tables take the Spanish texts and skip names, gaps and other tables");
        check(Shown(menu[1]) == "\u0081\u0046Atr\u00C0s" &&
                  Shown(menu[2]) == "<c2>\u0081\u0083puntuaci\u00C3n\u0081\u0084<c0>",
              "Button marks and heading signs stay as in the US menu");
        check(Shown(menu[3]) == "%4d hora(s)%2d minuto(s)" && Shown(menu[4]) == " S\u00C9" &&
                  menu[3].Kind == OverlayStrings.TextKind && menu[3].Address == menu[3].Target,
              "Texts with values change only their words");
        check(menu[5] is { Kind : OverlayStrings.WordKind, Target : "0x3F1EB852",
                             TextHex : "0x3F800000" },
              "The distance factor changes with its label");
        check(menu[6] is { Kind : OverlayStrings.SpriteKind, Address : "0x005701C4",
                             Target : "0x1028C070", TextHex : "0x104080C0" },
              "Sprites take the place their word has in the PAL texture");
        check(menu[7] is { Kind : OverlayStrings.SpriteKind, Address : "0x005701D0",
                             Target : "0x001C00DE", TextHex : "0x001C00D5" },
              "Words that the PAL game centers get the Spanish position");
        var overlay = edition.Overlays[0];
        var placed = edition with {
            Overlays = [overlay with { Places = [new(0x1C4, (0xC070, 0x1028), (0xC078, 0x1028))] }]
        };
        check(Match(placed, us).Single(text => text.Address == "0x005701C4").TextHex == "0x1028C078",
              "A place of its own replaces the one of the PAL table");
        var emptied = edition with {
            Overlays = [overlay with { Places = [new(0x1C4, (0xC070, 0x1028), (0, 0))] }]
        };
        check(Match(emptied, us).Single(text => text.Address == "0x005701C4").TextHex == "0x00000000",
              "A sprite can be emptied");
        check(Rejects(() => OverlayStrings.Validate(
                          [new() { Kind = OverlayStrings.SpriteKind, Address = "0x005701C4",
                                   Target = "0x00000000" }])),
              "A sprite needs its new value");
        labels = [new("FIN", true, 0x100)];
        check(Match(Edition(("hours", 0x24), ("minutes", 0x28)), us) is var worded &&
                  worded.Count == 8 &&
                  Shown(worded.Single(text => text.Address == "0x00570100")) == "FIN",
              "A label replaces the PAL text of its table entry");
        // Table entry and the characters that fit before the next text or the border of the box.
        var collection = OverlayStrings.For("file2").Overlays[0].Labels;
        check(((int Entry, int Room)[])[(0x260F4, 14), (0x26118, 17), (0x26120, 18),
                                        (0x26140, 18)] is var places &&
                  places.All(place => collection.Any(label => label.Us.Contains(place.Entry) &&
                                                              label.Text.Length <= place.Room)),
              "The help of the File #2 collection fits the US boxes");
        bool Keeps(string file, int start, int end) =>
            OverlayStrings.For("file2").Overlays.Single(overlay => overlay.File == file)
                .Sprites.All(table => table.Us + 4 * table.Count <= start || table.Us >= end);
        check(Keeps("BIN/2.DAT", 0x200FA8, 0x200FB8), "File #2 keeps the US cross and circle");
        check(Keeps("BIN/1.DAT", 0x26E00, 0x26E14) && Keeps("BIN/1.DAT", 0x27580, 0x27594),
              "File #2 keeps the title of the event list, which its PAL edition leaves empty");
        check(OverlayStrings.For("file1").Overlays.Single(overlay => overlay.Id == 4)
                      is { File : "BIN/3.DAT", Sprites.Length : > 0 },
              "The online character selection of File #1 moves its sprites too");
        check(((uint Id, int Offset)[])[(3, 0x19DF84), (9, 0x1B2D4)] is var results &&
                  results.All(result => OverlayStrings.For("file1")
                                            .Overlays.Single(overlay => overlay.Id == result.Id)
                                            .Sprites.Any(table => table.Us == result.Offset)),
              "Both results of File #1 find the last texture of the PAL file");
        check(Rejects(() => Match(Edition(("seconds", 0x24)), us), "different"),
              "A US text without the expected words is refused");
        check(Rejects(() => Match(Edition(("%4d", 0x24)), us), "codes"),
              "Translations keep the codes of the original");
        check(Rejects(() => Match(edition, [..us[..4], 3, ..us[5..]]), "different"),
              "Another overlay is refused");
        check(Rejects(() => OverlayStrings.Validate([menu[0], menu[0]])),
              "An overlay text is listed once");

        // Fourteen halfwords, a copy of the last two and another halfword, as the game packs them.
        byte[] packed = [2, 0, ..Us("aaaaaaaaaaaaaaaaaaaaaaaaaaaa"), 2, 0x10, (byte)'b', (byte)'b',
                         0, 0x80, 0, 8];
        check(OverlayStrings.Unpack(packed).SequenceEqual(Us(new string('a', 32) + "bb")),
              "Packed overlays are unpacked");
        check(Rejects(() => OverlayStrings.Unpack(packed[..^ 4]), "damaged") &&
                  OverlayStrings.Unpack(us) == us,
              "Damaged overlays are refused and plain ones are read as they are");

        PreparedAsset Asset(string name) => new("NETBIO00.DAT/0/1", name, 1, "", "", "language-es");
        var language = Language([]) with {
            Overlays = menu, Files = [Asset("romdata_usa.afs/cockpit.tex"), Asset("r001.afs/r001u.bin")]
        };
        check(language.WithoutOverlays() is { Overlays.Count : 0 } older &&
                  older.Files.Single().File == "r001.afs/r001u.bin",
              "Builds that cannot move the sprites keep the US textures");
        check(language.WithoutSprites() is { Overlays.Count : 6, Files.Count : 1 } packed0 &&
                  packed0.Overlays.All(text => text.Kind != OverlayStrings.SpriteKind),
              "An asset pack with its own texture keeps the US sprites");
        string folder =
            Path.Combine(Path.GetTempPath(), "reo-overlays-" + Guid.NewGuid().ToString("N"));
        try {
            check(OverlayStrings.Prepare(null, "file1", folder) == "" &&
                      OverlayStrings.Prepare(language.WithoutOverlays(), "file1", folder) == "" &&
                      !Directory.Exists(folder),
                  "English and older game builds get no overlay plan");
            byte[] plan = File.ReadAllBytes(OverlayStrings.Prepare(language, "file1", folder));
            byte[] first = [0, 0, 0, 0, 0, 1, 0x57, 0, 0, 2, 0x57, 0, 4, 0, 0, 0, ..Us("EXIT"),
                            5, 0, 0, 0, ..Us("SALIR")];
            byte[] last = [2, 0, 0, 0, 0x80, 1, 0x57, 0, 0x52, 0xB8, 0x1E, 0x3F, 0, 0, 0x80, 0x3F,
                           2, 0, 0, 0, 0xC4, 1, 0x57, 0, 0x70, 0xC0, 0x28, 0x10, 0xC0, 0x80, 0x40, 0x10,
                           2, 0, 0, 0, 0xD0, 1, 0x57, 0, 0xDE, 0, 0x1C, 0, 0xD5, 0, 0x1C, 0];
            check(plan.AsSpan(0, 28).SequenceEqual(
                      (byte[])[..Us("REOOVL1\0"), 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0x57, 0, 2, 0, 0,
                               0, 0, 0, 0x40, 0]) &&
                      plan[28] == 8 && plan.AsSpan(32, first.Length).SequenceEqual(first) &&
                      plan.AsSpan(plan.Length - last.Length).SequenceEqual(last),
                  "The overlay plan has the layout the game build reads");
        } finally {
            if (Directory.Exists(folder))
                Directory.Delete(folder, true);
        }
    }
    // Two small TIM2 textures, packed with literals only.
    static byte[] Atlas(byte color, int second = 0x100) {
        var data = new byte[(second + 0x11F) / 32 * 32];
        foreach (int at in (int[])[0, second]) {
            "TIM2"u8.CopyTo(data.AsSpan(at));
            data[at + 0x90] = color;
        }
        return [..data.Chunk(32).SelectMany(items => (byte[])[0, 0, ..items]), 0, 0x80, 0, 8];
    }
    static void Textures(Action<bool, string> check) {
        check(MenuTextures.IsTexture("romdata_usa.afs/cockpit.tex") &&
                  MenuTextures.IsTexture("romdata_usa.afs/select.tex") &&
                  MenuTextures.IsTexture("romdata_usa.afs/result.tex") &&
                  MenuTextures.IsTexture("romdata_usa.afs/demo_com.tex") &&
                  !MenuTextures.IsTexture("romdata_usa.afs/esrb.tm2"),
              "Only the textures with Spanish sprites are replaced");
        static byte[] Take(byte[] us, byte[]? pal) =>
            MenuTextures.Take("romdata_usa.afs/select.tex", us, pal);
        byte[] us = Atlas(1), pal = Atlas(2);
        check(Take(us, pal) == pal, "The PAL texture is used as it is");
        check(Rejects(() => Take(us, Atlas(2, 0x110)), "layout") &&
                  Rejects(() => Take(us, pal[..^ 4]), "damaged") &&
                  Rejects(() => Take(us, null), "missing"),
              "A PAL texture with another layout is refused");
        byte[] results = Atlas(1, 0x45840), moved = Atlas(2, 0x45900);
        check(Take(results, moved) == moved &&
                  Rejects(() => Take(results, results), "layout"),
              "The last texture of the File #1 results is where the PAL game has it");
        byte[] usPack = Momo(us, us), palPack = Momo(us, pal);
        check(Take(usPack, palPack) == palPack, "Packed textures are used as they are");
        check(Rejects(() => Take(usPack, Momo(pal)), "layout") &&
                  Rejects(() => Take(usPack, Momo(us, Atlas(2, 0x110))), "layout"),
              "A PAL package with other textures is refused");
        foreach (string game in (string[])["file1", "file2"])
            TitleScreen(check, game);
        byte[] mixed = [..Enumerable.Range(0, 9000).SelectMany(
                            i => (byte[])[(byte)(i * i / 7), (byte)(i % 90)]),
                        ..new byte[150000]];
        check(new[] { [], [7, 1], mixed }.All(
                  data => OverlayStrings.Expand(OverlayStrings.Pack(data)).SequenceEqual(data)) &&
                  OverlayStrings.Pack(mixed) is var small && small.Length < mixed.Length / 8 &&
                  small[^ 4..].All(value => value == 0),
              "A changed file is packed again, with the end that the games expect");
    }
    // The pictures of the title screen. Every picture has one color per index, and the PAL ones have
    // the colors in the opposite order.
    static byte[] TitleFile(string game, bool pal) {
        static byte[] Picture(int width, int height, bool pal) {
            var data = new byte[0x100 + width * height + 1024];
            "TIM2"u8.CopyTo(data);
            data[5] = 1;
            data[0x8C] = 0x80;
            data[0x8F] = 1;
            data[0x93] = 5;
            BinaryPrimitives.WriteUInt16LittleEndian(data.AsSpan(0x94), (ushort)width);
            BinaryPrimitives.WriteUInt16LittleEndian(data.AsSpan(0x96), (ushort)height);
            for (int i = 0; i < width * height; i++)
                data[0x100 + i] = (byte)(pal ? 1 + (i % width + i / width) % 200 : 255);
            for (int i = 0; i < 256; i++) {
                int color = pal ? 255 - i : i,
                    stored = i & ~0x18 | (i & 8) << 1 | (i & 0x10) >> 1,
                    at = 0x100 + width * height + 4 * stored;
                data[at] = (byte)color;
                data[at + 3] = (byte)(color == 0 ? 0 : 128);
            }
            return data;
        }
        var edition = MenuWords.For(game);
        var pictures = edition.Whole.Select(whole => pal ? whole.Pal : whole.Us)
                           .Concat(pal ? edition.Words.SelectMany(word => word.Slices)
                                             .Select(slice => slice.From)
                                       : edition.Words.Select(word => word.To))
                           .Distinct()
                           .ToList();
        if (game == "file2")
            return Momo([..Enumerable.Range(0, 13).Select(
                member => pictures.Find(picture => picture.Member == member) is {} found
                              ? OverlayStrings.Pack(Picture(found.Width, found.Height, pal))
                              : Atlas(1))]);
        var file = new byte[pictures.Max(picture =>
                                picture.At + 0x100 + picture.Width * picture.Height + 1024)];
        foreach (var picture in pictures)
            Picture(picture.Width, picture.Height, pal).CopyTo(file, picture.At);
        return OverlayStrings.Pack(file);
    }
    static void TitleScreen(Action<bool, string> check, string game) {
        byte[] us = TitleFile(game, false), pal = TitleFile(game, true),
               drawn = MenuTextures.Take("romdata_usa.afs/demo_com.tex", us, pal);
        var edition = MenuWords.For(game);
        static byte[] Data(byte[] file, MenuWords.Picture picture) {
            var (start, size) =
                picture.Member < 0 ? (0, file.Length) : MomoPackage.Member(file, picture.Member);
            return OverlayStrings.Expand(file[start..(start + size)])
                .AsSpan(picture.At, 0x100 + picture.Width * picture.Height + 1024)
                .ToArray();
        }
        var (to, from) = edition.Whole[0];
        check(Data(drawn, to).SequenceEqual(Data(pal, from)),
              game + " shows the PAL loading picture or event list");
        bool right = true;
        foreach (var picture in edition.Words.GroupBy(word => word.To)) {
            var expected = Data(us, picture.Key);
            foreach (var word in picture) {
                for (int y = 0; y < word.Height; y++)
                    expected.AsSpan(0x100 + (word.Y + y) * picture.Key.Width + word.X, word.Cleared)
                        .Clear();
                int x = word.X;
                foreach (var slice in word.Slices) {
                    for (int y = 0; y < slice.Height; y++)
                        for (int i = 0; i < slice.Width; i++)
                            // The same color has the opposite index.
                            expected[0x100 + (word.Y + slice.Down + y) * picture.Key.Width + x + i] =
                                (byte)(255 - (1 + (slice.X + i + slice.Y + y) % 200));
                    x += slice.Width;
                }
                right &= x == word.X + word.Width;
            }
            right &= Data(drawn, picture.Key).SequenceEqual(expected);
        }
        check(right, game + " draws the Spanish words in the US title screen and nothing else");
        // Every rectangle of a sprite is one of those words.
        var places = OverlayStrings.For(game).Overlays[0].Places;
        int first = game == "file1" ? 0x1F240 : 0x26610, last = game == "file1" ? 0x1F308 : 0x26700;
        var rows = places.Where(place => place.Us >= first && place.Us < last)
                       .GroupBy(place => (place.Us - first) / 20)
                       .Select(row => row.ToArray())
                       .ToList();
        check(rows.Count == (game == "file1" ? 8 : 10) &&
                  rows.All(row => edition.Words.Any(
                               word => (word.X, word.Y) == row[2].Replacement &&
                                       (word.X + word.Width, word.Y + word.Height) ==
                                           row[3].Replacement &&
                                       word.Width == row[1].Replacement.Item1 &&
                                       Math.Abs(2 * row[0].Replacement.Item1 + word.Width - 640) <= 3)),
              game + " finds each word of the title screen, centered");
        check(Rejects(() => MenuTextures.Take("romdata_usa.afs/demo_com.tex", us,
                                              game == "file1" ? Atlas(1) : Momo(us)), "") &&
                  Rejects(() => MenuTextures.Take("romdata_usa.afs/demo_com.tex", us, null),
                          "missing"),
              game + " refuses a PAL title screen with another layout");
    }
    static ImportedLanguage
    Language(List<ExecutableStringReplacement> strings) => new("", 0, 0, 0, true, [], strings, [], []);

    static void Selection(Action<bool, string> check) {
        var settings = new Settings { CoopMode = "offline" };
        check(settings.GameLanguage("file1") == "en" && settings.GameLanguage("file2") == "en",
              "Games play in English by default");
        settings.SetGameLanguage("es", "file2");
        check(settings.GameLanguage("file1") == "en" &&
                  settings.GameLanguage("file2") == "es",
              "Each game keeps its own language");
        foreach (string mode in new[] { "host", "join" }) {
            settings.CoopMode = mode;
            check(settings.GameLanguage("file2") == "es",
                  "Co-op (" + mode + ") plays in the chosen language");
        }
        settings = System.Text.Json.JsonSerializer.Deserialize<Settings>(
            "{\"CoopMode\":\"offline\",\"GameLanguageFile1\":\"xx\"}")!;
        check(settings.GameLanguage("file1") == "en",
              "Unknown languages fall back to English");
    }

    // What a launch adds to the asset overlay plan.
    static void Launching(Action<bool, string> check, string game, string data,
                          ImportedLanguage language) {
        foreach (string name in new[] { "NETBIO01.DAT", "NETBIO02.DAT" })
            File.WriteAllBytes(Path.Combine(data, name), Afs(("other.bin", [1])));
        var index = AssetPaks.Index(data, game);
        var layer = AssetPaks.LanguageLayer(language, index, data, []);
        string[] loose =
            game == "file1" ? ["NETBIO00.DAT/1/7", "NETBIO00.DAT/1/8", "NETBIO00.DAT/1/9"] : [],
                 collection = game == "file2" ? ["NETBIO00.DAT/3/0"] : [];
        check(layer.Select(file => file.Path).Order().SequenceEqual([
            "NETBIO00.DAT/1/0", "NETBIO00.DAT/1/1", "NETBIO00.DAT/1/4", "NETBIO00.DAT/1/5", ..loose,
            "NETBIO00.DAT/2/0", "NETBIO00.DAT/2/1", "NETBIO00.DAT/2/2", "NETBIO00.DAT/2/3",
            "NETBIO00.DAT/2/4", "NETBIO00.DAT/2/5", "NETBIO00.DAT/2/6",
            "NETBIO00.DAT/2/7",
            ..collection
        ]) && layer.All(file => Path.IsPathFullyQualified(file.File) &&
                                file.Size == new FileInfo(file.File).Length &&
                                file.Sha256 == Sha(File.ReadAllBytes(file.File))),
              game + " launches with the imported files and fonts");
        check(AssetPaks.LanguageLayer(language, index, data, ["NETBIO00.DAT/1/0"])
                  .All(file => file.Path != "NETBIO00.DAT/1/0"),
              game + " lets an asset pack replace a language file");
        var pack = new InstalledAssetPak(
            "", new() { Replace = { new() { Path = "NETBIO00.DAT/romdata_usa.afs/cockpit.tex" } } }, "");
        check(MenuTextures.Replaced(language, [pack], index) &&
                  !MenuTextures.Replaced(language, [], index),
              game + " notices an asset pack that replaces a translated texture");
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
        byte[] usItems = ItemFile(168, (8, "KEY"), (72, "A key.")),
               palItems = ItemFile(168, (8, "LLAVE"), (72, "Una llave."));
        byte[] usFiles = DocumentFile((0, ["Memo", "A page.\n"])),
               palFiles = DocumentFile((0, ["Nota", "Una p\u00E1gina.\n"])),
               usMap = MapFile(["Hall"], "1F", ""), palMap = MapFile(["Sal\u00F3n"], "1\u00BA", ""),
               usLoad = LoadFile("Meanwhile...\nHall"),
               palLoad = LoadFile("@Mientras tanto...\nSal\u00F3n"),
               palPackage = Momo(palItems, palFiles, [], palMap, palLoad);
        string itemFile = game == "file1" ? "itmsg001e.dat" : "pit_s001.dat",
               palItemFile = game == "file1" ? "p_s001_s.dat" : "pit_s001_spa.dat";
        if (game == "file2")
            usItems = Momo(usItems, usFiles, [], usMap, usLoad);
        string data = Path.Combine(home, game + "-data"),
               storage = Path.Combine(home, game + "-home");
        Directory.CreateDirectory(data);
        (string, byte[])[] room = [("r001u.bin", usRoom), ("dm001.bin", usScene),
                                   ("dm002.bin", untouched), ("r001j.bin", [2]),
                                   (itemFile, usItems),
                                   ("spm010000.bin",
                                    TextTables.Write([Slot(5, "Go!\n"), Slot(6, "Wait")])),
                                   ("sp010000.bin", CueFile((5, 0)))];
        if (game == "file1")
            room = [..room, ("file001e.dat", usFiles), ("map001e.dat", usMap),
                    ("dlmsg001.dat", usLoad)];
        byte[] usAtlas = Atlas(1), palAtlas = Atlas(2),
               usSelect = game == "file1" ? usAtlas : Momo(usAtlas, usAtlas),
               palSelect = game == "file1" ? palAtlas : Momo(usAtlas, palAtlas),
               usResult = game == "file1" ? Atlas(1, 0x45840) : usSelect,
               palResult = game == "file1" ? Atlas(2, 0x45900) : palSelect;
        byte[] usEvents = RowFile(64, "Used key."), palEvents = RowFile(64, "Us\u00F3 llave."),
               usNotices = RowFile(256, "New!\n"), palNotices = RowFile(256, "\u00A1Nuevo!\n");
        File.WriteAllBytes(
            Path.Combine(data, "NETBIO00.DAT"),
            Afs(("other.bin", [1]), ("r001.afs", Afs(room)),
                ("romdata_usa.afs",
                 Afs((textFont, SyntheticFont()), ("d20go04.bin", SyntheticFont()),
                     ("evelist.dat", usEvents), ("newfact.dat", usNotices),
                     ("cockpit.tex", usAtlas), ("select.tex", usSelect),
                     ("result.tex", usResult), ("demo_com.tex", TitleFile(game, false)))),
                ("rfff.afs",
                 Afs((game == "file2" ? "gallery.dat" : "other.dat", UsCollection)))));
        (string, byte[])[] palRecords =
            game == "file1" ? [("evlist_s.dat", palEvents), ("nwfact_s.dat", palNotices),
                               ("cockpit_s.tex", palAtlas), ("select_s.tex", palSelect),
                               ("result_s.tex", palResult), ("demo_com_s.tex", TitleFile(game, true))]
                            : [("evelist_spa.dat", palEvents), ("newfact_spa.dat", palNotices),
                               ("cockpit_spa.tex", palAtlas), ("select_spa.tex", palSelect),
                               ("result_spa.tex", palResult),
                               ("demo_com_spa.tex", TitleFile(game, true))];
        string english = game == "file1" ? "_e" : "_en", spanish = game == "file1" ? "_s" : "_sp";
        byte[] palArchive =
            Afs(("r001.afs", Afs(($"spm010000{english}.bin", TextTables.Write([Slot(0, "Go!")])),
                                 ($"sp010000{english}.bin", CueFile((5, 0))),
                                 ($"spm010000{spanish}.bin",
                                  TextTables.Write([Slot(0, "¡Vamos!")])),
                                 ($"sp010000{spanish}.bin", CueFile((5, 0))),
                                 ($"r001{suffix}.bin", palRoom), ("r001e.bin", [3]),
                                 ($"dm001{suffix}.bin", palScene), (palItemFile, palPackage))),
                (game == "file1" ? "romdata_eur.afs" : "romdata_pal.afs", Afs(palRecords)),
                ("rfff.afs", Afs(("gallery_spa.dat", PalCollection))));
        string iso = Path.Combine(home, game + "-pal.iso"),
               hash = Convert.ToHexString(SHA256.HashData(PalElf)).ToLowerInvariant();
        File.WriteAllBytes(iso, Iso(palName, PalElf, palArchive));
        ImportedLanguage Ensure(string? source, string? expected = null, string? folder = null) =>
            GameLanguages.Ensure(data, game, source, folder ?? storage, expected ?? hash,
                                 _ => new([new() { Address = "0x00250F30", MaxBytes = 8,
                                                   BaseSha256 = hash, BytesHex = "ce4c6f3f" }],
                                          [new() { Address = "0x002354F0", Target = "0x002506A0",
                                                   LinesHex = ["ce5665723f"] }],
                                          [new() { Overlay = 2, Kind = OverlayStrings.PointerKind,
                                                   Address = "0x005909C0", Target = "0x005909D0",
                                                   OriginalHex = "4f4e", TextHex = "53cb" }]));

        var imported = Ensure(iso);
        check(!imported.Reused && imported.Translated == (game == "file1" ? 11 : 18) &&
                  imported.Untranslated == (game == "file1" ? 3 : 4) &&
                  imported.Tables == (game == "file1" ? 13 : 11),
              game + " imports the tables the PAL disc translates");
        byte[] Cached(string name) =>
            File.ReadAllBytes(Path.Combine(imported.Root, "r001.afs", name));
        check(Cached("r001u.bin")
                      .SequenceEqual(TextTables.Write(
                          [new(["Una puerta m\u00C0s.\n"], Effects(1)), Slot(2, "Pending")])) &&
                  Cached("dm001.bin")
                      .SequenceEqual(TextTables.Write([new(["\u00CFHola!"], Effects(3))])),
              game + " caches tables with the US layout and Spanish text");
        byte[] items =
            ItemTexts
                .Merge(game == "file1" ? usItems : ItemFile(168, (8, "KEY"), (72, "A key.")),
                       palItems)
                .Data,
               files = DocumentTexts.Merge(usFiles, palFiles).Data,
               map = PlaceTexts.Merge("r001.afs/map001e.dat", usMap, palPackage).Data,
               load = PlaceTexts.Merge("r001.afs/dlmsg001.dat", usLoad, palPackage).Data;
        check(game == "file1"
                  ? Cached(itemFile).SequenceEqual(items) &&
                        Cached("file001e.dat").SequenceEqual(files) &&
                        Cached("map001e.dat").SequenceEqual(map) &&
                        Cached("dlmsg001.dat").SequenceEqual(load)
                  : Cached(itemFile).SequenceEqual(Momo(items, files, [], map, load)),
              game + " caches the scenario's items, documents and places in Spanish");
        bool Record(string folder, string name, byte[] us, byte[] pal) =>
            File.ReadAllBytes(Path.Combine(imported.Root, folder, name))
                .SequenceEqual(RecordTexts.Merge(folder + "/" + name, us, pal).Data);
        check(Record("romdata_usa.afs", "evelist.dat", usEvents, palEvents) &&
                  Record("romdata_usa.afs", "newfact.dat", usNotices, palNotices) &&
                  (game == "file1" ? !Directory.Exists(Path.Combine(imported.Root, "rfff.afs"))
                                   : Record("rfff.afs", "gallery.dat", UsCollection,
                                            PalCollection)),
              game + " caches the events, notices and collection in Spanish");
        bool Textured(string name, byte[] expected) =>
            File.ReadAllBytes(Path.Combine(imported.Root, "romdata_usa.afs", name))
                .SequenceEqual(expected);
        check(Textured("cockpit.tex", palAtlas) && Textured("select.tex", palSelect) &&
                  Textured("result.tex", palResult),
              game + " caches the textures of the status, selection and result screens in Spanish");
        check(Cached("spm010000.bin")
                  .SequenceEqual(TextTables.Write(
                      [new(["\u00CFVamos!\n"], Effects(5)), Slot(6, "Wait")])),
              game + " caches the callouts of the characters in Spanish");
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

        check(imported.Strings.Single().BytesHex == "ce4c6f3f" &&
                  Ensure(null).Strings.Single().BytesHex == "ce4c6f3f",
              game + " keeps the executable strings with the cache");
        check(Ensure(null).Pointers.Single() is { Message : false, LinesHex : ["ce5665723f"] },
              game + " keeps the texts that do not fit with the cache");
        check(Ensure(null).Overlays.Single() is { Overlay : 2, TextHex : "53cb" },
              game + " keeps the overlay texts with the cache");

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
