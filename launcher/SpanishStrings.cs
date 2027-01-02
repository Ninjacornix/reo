using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace Outbreak.Launcher;

// Prompts and labels stored in the executable. Both editions reach them through pointer tables, so
// a run of US pointers is paired with the run of PAL pointers that holds the same texts. The runs
// are offsets into files with a known SHA-256 and contain no game text. They leave out what cannot
// be replaced in place: texts longer than their US slot, lines shared by messages that translate
// them differently, messages that would end up half translated, and wording the US game assembles in
// another way. Those stay in English.
internal static class SpanishStrings {
    internal sealed record Run(int Us, int Pal, int Count);
    // Units the PAL text cannot provide as they are: "segundos" does not fit and "times" has no
    // single counterpart. The runtime shows kilometers when the distance label is "km".
    internal sealed record Unit(uint Address, string Text);
    internal const uint Distance = 0x258F18;
    internal const string KilometersCapability = "[DISTANCE-UNITS-1]";
    // Base is the guest address of the file's first byte.
    internal sealed record Source(string File, string Sha256, uint Base, Run[] Runs, Unit[] Units);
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
                       []),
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
                [new(Distance, "km"), new(0x259070, "veces"), new(0x259078, "seg.")]),
        _ => throw new ArgumentException("Unknown game", nameof(game))
    };

    internal static List<ExecutableStringReplacement> Read(string data, string game, DiscImage disc,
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
        return Match(File.ReadAllBytes(elf), pal.ToArray(), source.Base, source.Runs,
                     ElfStringReferences.ReadReplaceable(elf, game, cancel).Entries, source.Units);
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
            string hex = Convert.ToHexString(bytes).ToLowerInvariant();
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
                Add(U32(us, run.Us + 4 * i),
                    TextTables.Convert(Text(pal, U32(pal, run.Pal + 4 * i) - palBase)
                                           .Replace("\u00C2\u00AE", "(R)")));
        foreach (var unit in units ?? [])
            Add(unit.Address, unit.Text);
        return result.OrderBy(item => item.Key).Select(item => item.Value).ToList();
    }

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
