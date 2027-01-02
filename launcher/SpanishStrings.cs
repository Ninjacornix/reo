using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace Outbreak.Launcher;

// Prompts and labels stored in the executable. Both editions reach them through pointer tables, so
// a run of US pointers is paired with the run of PAL pointers that holds the same texts. The runs
// are offsets into files with a known SHA-256 and contain no game text. Runs are replaced in place.
// Moved covers what cannot be: texts longer than their US slot, and lines shared by messages that
// translate them differently. Their pointers get new text, which newer builds keep in free memory.
// Messages are tables of pointers to line lists, moved as a whole because the number of lines
// differs. Wording the US game assembles in another way stays in English.
internal static class SpanishStrings {
    // Prefix is the part of the US text that the PAL table keeps elsewhere.
    internal sealed record Run(int Us, int Pal, int Count, string Prefix = "");
    // Shorter wording for a US pointer whose PAL text would overlap what the US menu draws next to
    // it. The button names are the ones of the File #1 PAL edition.
    internal sealed record Label(int Us, string Text);
    // Units the PAL text cannot provide as they are: "segundos" does not fit and "times" has no
    // single counterpart. The runtime shows kilometers when the distance label is "km".
    internal sealed record Unit(uint Address, string Text);
    internal const uint Distance = 0x258F18;
    internal const string KilometersCapability = "[DISTANCE-UNITS-1]";
    // Base is the guest address of the file's first byte.
    // Warning points to the lines that "%t" stands for in the File #1 PAL messages. The US game does
    // not know that code: its own messages end with the first two of those lines.
    internal sealed record Source(string File, string Sha256, uint Base, Run[] Runs, Unit[] Units,
                                  Run[] Moved, Run[] Messages, int Warning, Label[] Labels);
    const uint UsBase = 0xFFE00;
    const string WarningCode = "%t";
    const int WarningLines = 2;
    const int CommandWidth = 9; // File #1 US centers its item commands with leading spaces

    static Source For(string game) => game switch {
        "file1" => new("SLES_515.89",
                       "04351cac10215b199c94752b4b45a4207fe9b58cad55e8d38c5687515d5782d3", 0xFFE80,
                       [
                           new(0x1354F0, 0x105880, 12), new(0x135524, 0x1058B4, 2),
                           new(0x135540, 0x1058D0, 7),  new(0x135564, 0x1058F4, 24),
                           new(0x1355C8, 0x105958, 1),  new(0x1355D0, 0x105960, 1),
                           new(0x1355F0, 0x105980, 15), new(0x1356B0, 0x105A40, 3),
                           new(0x1356C0, 0x105A50, 3),  new(0x1356E0, 0x105A70, 3),
                           new(0x1356F0, 0x105A80, 3),  new(0x135818, 0x105C60, 2),
                           new(0x1358C8, 0x105D10, 1),  new(0x135938, 0x105D88, 1),
                           new(0x1359B8, 0x105E00, 1),  new(0x1359C0, 0x105E08, 1),
                           new(0x135A48, 0x105E80, 2),  new(0x135A58, 0x105E90, 2),
                           new(0x135B38, 0x105F50, 1),  new(0x136090, 0x1061A0, 5),
                           new(0x1360A8, 0x1061B8, 2)
                       ],
                       [],
                       [
                           new(0x1355C4, 0x105954, 1), new(0x1355D4, 0x105964, 1),
                           new(0x1356D0, 0x105A60, 3), new(0x135730, 0x105B90, 1),
                           new(0x1360A4, 0x1061B4, 1)
                       ],
                       [
                           new(0x135C1C, 0x10609C, 10), new(0x135C48, 0x1060C8, 3),
                           new(0x135C5C, 0x1060DC, 6), new(0x135C78, 0x1060F8, 32)
                       ],
                       0x106080, []),
        "file2" =>
            new("BIN/14.DAT", "623b46b0c89983003c1338b6be1f29260b7b1d2cd8dc9b3565146e5c3bf7e2bd",
                0x875A00,
                [
                    new(0x118B60, 0x580, 15), new(0x118BB0, 0x5D0, 7),  new(0x118BDC, 0x5FC, 9),
                    new(0x118C00, 0x660, 2),  new(0x118C10, 0x9F0, 9),  new(0x118C38, 0xA18, 6),
                    new(0x118C54, 0xA34, 5),  new(0x118C6C, 0xA4C, 5),  new(0x118C80, 0xAF0, 2),
                    new(0x118C94, 0xB04, 9),  new(0x118CB8, 0xB38, 4),  new(0x118D38, 0xCB8, 4),
                    new(0x118D50, 0xD70, 3),  new(0x118D70, 0xEC0, 3),  new(0x118D90, 0x1030, 3),
                    new(0x118DA0, 0x10E0, 3), new(0x118E44, 0x12F4, 5), new(0x118E64, 0x16D4, 4),
                    new(0x118E80, 0x16F0, 1), new(0x118E8C, 0x16FC, 1), new(0x118E94, 0x1704, 6),
                    new(0x118EB8, 0x1728, 2), new(0x118EC8, 0x1738, 1), new(0x118ED0, 0x1740, 2),
                    new(0x118EE0, 0x1750, 5), new(0x118EF8, 0x1768, 3), new(0x118F14, 0x1784, 9),
                    new(0x119020, 0x1DA8, 1), new(0x119098, 0x20D8, 1), new(0x119170, 0x24F0, 1),
                    new(0x1193E0, 0x3200, 7), new(0x119430, 0x3400, 1), new(0x119484, 0x3594, 3),
                    new(0x119B98, 0x42D8, 2), new(0x119BA4, 0x42E8, 2), new(0x119BC0, 0x43A0, 1),
                    new(0x119BC8, 0x43A8, 2), new(0x119BD4, 0x43B4, 5), new(0x119BEC, 0x43CC, 5),
                    new(0x119C04, 0x43E4, 1), new(0x119C0C, 0x441C, 2), new(0x119CC4, 0x45E4, 3),
                    new(0x119CD8, 0x45F8, 4), new(0x119CF4, 0x4644, 5), new(0x119D38, 0x4968, 7),
                    new(0x119DA0, 0x4A20, 4), new(0x119DB0, 0x4B60, 1), new(0x119DB8, 0x4B68, 3),
                    new(0x119DD8, 0x4B8C, 2), new(0x119E10, 0x4BF0, 1), new(0x119E50, 0x4D70, 1),
                    new(0x119E7C, 0x4E34, 2), new(0x119E90, 0x3FF0, 6), new(0x119EB0, 0x4010, 1),
                    new(0x119EC4, 0x4024, 1), new(0x119ED0, 0x41B0, 3), new(0x119EEC, 0x41CC, 9),
                    new(0x119F28, 0x4208, 2), new(0x119F50, 0x4FC0, 1), new(0x119F70, 0x4FE0, 3),
                    new(0x119F80, 0x4FF0, 6), new(0x119FA0, 0x5110, 1), new(0x11A000, 0x5300, 6),
                    new(0x11A018, 0x5338, 1), new(0x11A020, 0x5360, 1), new(0x11A034, 0x54B4, 5),
                    new(0x11A04C, 0x54CC, 4), new(0x11A064, 0x5524, 2)
                ],
                [new(Distance, "km"), new(0x259070, "veces"), new(0x259078, "seg.")],
                [
                    new(0x118BD4, 0x5F4, 2),        new(0x118C34, 0xA14, 1),
                    new(0x118C50, 0xA30, 1),        new(0x118C68, 0xA48, 1),
                    new(0x118C88, 0xAF8, 3),        new(0x118D60, 0xE20, 3),
                    new(0x118D80, 0xF70, 3),        new(0x118DB0, 0x10F0, 3),
                    new(0x118DC0, 0x1100, 3),       new(0x118DD0, 0x11A0, 3),
                    new(0x118DE0, 0x11B0, 3),       new(0x118DF0, 0x11C0, 3),
                    new(0x118E00, 0x1280, 3),       new(0x118E78, 0x16E8, 2),
                    new(0x118E84, 0x16F4, 1),       new(0x118E90, 0x1700, 1),
                    new(0x118EAC, 0x171C, 1),       new(0x118EB4, 0x1724, 1),
                    new(0x118EC0, 0x1730, 1),       new(0x118ECC, 0x173C, 1),
                    new(0x118EDC, 0x174C, 1),       new(0x118EF4, 0x1764, 1),
                    new(0x118F08, 0x1778, 2),       new(0x118F50, 0x1830, 1),
                    new(0x119B90, 0x42D0, 2),       new(0x119BA0, 0x42E0, 1),
                    new(0x119BB0, 0x42F0, 1),       new(0x119BC4, 0x43A4, 1),
                    new(0x119BD0, 0x43B0, 1),       new(0x119BE8, 0x43C8, 1),
                    new(0x119C00, 0x43E0, 1),       new(0x119C90, 0x4540, 7),
                    new(0x119CB0, 0x4560, 3),       new(0x119CC0, 0x45E0, 1),
                    new(0x119C08, 0x4418, 1), new(0x119C20, 0x4418, 1), new(0x119C28, 0x4418, 1), new(0x119C3C, 0x4418, 1), new(0x119C50, 0x4418, 1), new(0x119C5C, 0x4418, 1),        new(0x119CE8, 0x4608, 2),
                    new(0x119CF0, 0x4640, 1),       new(0x119D08, 0x4658, 1),
                    new(0x119D30, 0x4960, 1),       new(0x119D54, 0x4984, 1),
                    new(0x119D90, 0x49D0, 4),       new(0x119DCC, 0x4B7C, 3),
                    new(0x119E00, 0x4BE0, 4),       new(0x119DE8, 0x4418, 1, ": "),
                    new(0x119DEC, 0x4420, 1, ": "), new(0x119DF0, 0x441C, 1, ": "),
                    new(0x119E14, 0x4BF4, 8),       new(0x119E3C, 0x4C1C, 1),
                    new(0x119E40, 0x4D60, 1),       new(0x119E48, 0x4D68, 1),
                    new(0x119E54, 0x4D74, 3),       new(0x119E64, 0x4D84, 3),
                    new(0x119E78, 0x4E30, 1),       new(0x119EA8, 0x4008, 2),
                    new(0x119EB4, 0x4014, 4),       new(0x119EDC, 0x41BC, 4),
                    new(0x119F1C, 0x41FC, 1),       new(0x119F24, 0x4204, 1),
                    new(0x119FC0, 0x5130, 5),       new(0x11A030, 0x54B0, 1),
                    new(0x11A048, 0x54C8, 1),       new(0x11A0D0, 0x56A8, 2)
                ],
                [
                    new(0x11951C, 0x37BC, 14), new(0x11955C, 0x37FC, 6), new(0x119578, 0x3818, 19),
                    new(0x1195D4, 0x3874, 12), new(0x119608, 0x38A8, 2), new(0x119614, 0x38B4, 14)
                ],
                0, [new(0x119C0C, "OK/ATACAR"), new(0x119C10, "CORRER"), new(0x119C18, "CORRER"), new(0x119C1C, "OK/ATACAR"), new(0x119C2C, "CORRER"), new(0x119C30, "OK/ATACAR"), new(0x119C38, "CORRER"), new(0x119C40, "OK/ATACAR"), new(0x119C48, "OK/ATACAR"), new(0x119C4C, "CORRER"), new(0x119C58, "OK/ATACAR"), new(0x119C60, "CORRER"), new(0x119CD0, "MÚSICA Y EFECTOS"), new(0x119CD4, "COMENTARIOS"), new(0x119E34, "MÚSICA/EFECTOS"), new(0x119E38, "COMENTARIOS")]),
        _ => throw new ArgumentException("Unknown game", nameof(game))
    };

    internal static ExecutableTexts Read(string data, string game, DiscImage disc,
                                         CancellationToken cancel) {
        var source = For(game);
        var entry = disc.Entries.SingleOrDefault(e => !e.Directory && e.Name == source.File) ??
                    throw new InvalidDataException("The PAL disc is incomplete: " + source.File +
                                                   " is missing.");
        using var pal = new MemoryStream();
        disc.Copy(entry, pal, cancel);
        if (Convert.ToHexString(SHA256.HashData(pal.ToArray())).ToLowerInvariant() != source.Sha256)
            throw new InvalidDataException("The PAL disc has a different " + source.File + ".");
        string elf = Path.Combine(data, GameDefinition.Find(game).ElfName);
        byte[] us = File.ReadAllBytes(elf), spanish = pal.ToArray();
        var strings =
            Match(us, spanish, source.Base, source.Runs,
                  ElfStringReferences.ReadReplaceable(elf, game, cancel).Entries, source.Units);
        return new(strings, Move(us, UsBase, spanish, source.Base, source.Moved, source.Messages,
                                 source.Warning, strings, source.Labels),
                   OverlayStrings.Read(data, game, disc, cancel));
    }

    internal static List<ExecutableStringReplacement>
    Match(byte[] us, byte[] pal, uint palBase, IEnumerable<Run> runs,
          IEnumerable<ElfStringReferences.Entry> catalogue, IEnumerable<Unit>? units = null) {
        var slots = catalogue.ToDictionary(slot => ExecutableStrings.Address(slot.Address));
        var result = new Dictionary<uint, ExecutableStringReplacement>();
        void Add(uint address, string spanish) {
            if (!slots.TryGetValue(address, out var slot))
                return;
            byte[] bytes = Encoding.Latin1.GetBytes(Centered(spanish, slot));
            string hex = Hex(Encoding.Latin1.GetString(bytes));
            if (hex == slot.OriginalBytesHex)
                return;
            if (bytes.Length > slot.PaddingMaxBytes)
                throw new InvalidDataException("A Spanish text does not fit at " + slot.Address +
                                               ".");
            bool padding = bytes.Length > slot.MaxBytes;
            var value = new ExecutableStringReplacement {
                Address = slot.Address, BaseSha256 = slot.OriginalSha256, UsePadding = padding,
                MaxBytes = padding ? slot.PaddingMaxBytes : slot.MaxBytes, BytesHex = hex
            };
            if (!result.TryAdd(address, value) && result[address].BytesHex != hex)
                throw new InvalidDataException("Two Spanish texts share " + slot.Address + ".");
        }
        foreach (var run in runs)
            for (int i = 0; i < run.Count; i++)
                Add(U32(us, run.Us + 4 * i), Spanish(pal, palBase, run.Pal + 4 * i));
        foreach (var unit in units ?? [])
            Add(unit.Address, unit.Text);
        return result.OrderBy(item => item.Key).Select(item => item.Value).ToList();
    }

    // Pointers to change: whatever the strings replaced in place do not already show in Spanish.
    internal static List<ExecutableTextPointer>
    Move(byte[] us, uint usBase, byte[] pal, uint palBase, IEnumerable<Run> moved,
         IEnumerable<Run> messages, int warning, IEnumerable<ExecutableStringReplacement> strings,
         IEnumerable<Label>? labels = null) {
        var inPlace = strings.ToDictionary(item => ExecutableStrings.Address(item.Address),
                                           item => item.BytesHex);
        var result = new List<ExecutableTextPointer>();
        void Add(int at, uint target, bool message, List<string> original, List<string> lines) {
            if (original.SequenceEqual(lines))
                return;
            string[] hex = lines.Select(Hex).ToArray();
            if (!message && inPlace.GetValueOrDefault(target) == hex[0])
                return;
            string address = $"0x{usBase + (uint)at:X8}";
            if (!ExecutableStrings.SameCodes(original, lines, message))
                throw new InvalidDataException("A Spanish text has other codes at " + address +
                                               ".");
            result.Add(new() { Address = address, Target = $"0x{target:X8}", Message = message,
                               LinesHex = [..hex] });
        }
        foreach (var run in moved)
            for (int i = 0; i < run.Count; i++) {
                uint target = U32(us, run.Us + 4 * i);
                Add(run.Us + 4 * i, target, false, [Text(us, target - usBase)],
                    [run.Prefix + Spanish(pal, palBase, run.Pal + 4 * i)]);
            }
        foreach (var label in labels ?? []) {
            uint target = U32(us, label.Us);
            Add(label.Us, target, false, [Text(us, target - usBase)], [
                TextTables.Convert(Encoding.Latin1.GetString(Encoding.UTF8.GetBytes(label.Text)))
            ]);
        }
        foreach (var run in messages)
            for (int i = 0; i < run.Count; i++) {
                uint target = U32(us, run.Us + 4 * i);
                var lines = Lines(pal, (int)(U32(pal, run.Pal + 4 * i) - palBase))
                                .Select(at => Spanish(pal, palBase, at))
                                .ToList();
                if (warning != 0 && lines.Count > 0 && lines[^1].EndsWith(WarningCode)) {
                    lines[^1] = lines[^1][..^ WarningCode.Length];
                    lines.AddRange(Enumerable.Range(0, WarningLines)
                                       .Select(n => Spanish(pal, palBase, warning + 4 * n)));
                }
                Add(run.Us + 4 * i, target, true,
                    Lines(us, (int)(target - usBase))
                        .Select(at => Text(us, U32(us, at) - usBase))
                        .ToList(),
                    lines);
            }
        return result;
    }

    // Offsets of the pointers in a zero-terminated line list.
    static IEnumerable<int> Lines(byte[] data, int at) {
        for (; U32(data, at) != 0; at += 4)
            yield return at;
    }
    static string Spanish(byte[] pal, uint palBase, int pointer) =>
        TextTables.Convert(Text(pal, U32(pal, pointer) - palBase).Replace("\u00C2\u00AE", "(R)"));
    static string
    Hex(string text) => Convert.ToHexString(Encoding.Latin1.GetBytes(text)).ToLowerInvariant();
    static string Centered(string text, ElfStringReferences.Entry slot) {
        if (!slot.OriginalText.StartsWith(' ') || text.StartsWith(' '))
            return text;
        int spaces =
            Math.Min((CommandWidth - text.Length + 1) / 2, slot.PaddingMaxBytes - text.Length);
        return new string(' ', Math.Max(0, spaces)) + text;
    }
    static uint U32(byte[] data, int at) {
        if (at < 0 || at > data.Length - 4)
            throw new InvalidDataException("An executable text table is damaged.");
        return BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at));
    }
    static string Text(byte[] data, uint at) {
        int length = at < data.Length ? data.AsSpan((int)at).IndexOf((byte)0) : -1;
        if (length < 0)
            throw new InvalidDataException("An executable text table is damaged.");
        return Encoding.Latin1.GetString(data, (int)at, length);
    }
}
