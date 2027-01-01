using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;

internal sealed record ItemMerge(byte[] Data, int Translated, int Untranslated);
// The PAL file with the same items, and which member of each file holds them.
internal sealed record ItemSource(string File, (int Us, int Pal)[] Blocks);

// Item names and descriptions. The text is stored inverted, in NUL-padded fields at the same place
// on both discs. File #1 US keeps each block in its own file; the others pack them in MOMO files.
internal static class ItemTexts {
    internal const int SpecialSize = 260 * SpecialRecord;
    const int SpecialRecord = 256, SpecialName = 4, SpecialDescription = 46;
    const int NameSize = 64, DescriptionSize = 96;
    // The widest US descriptions, which fill the boxes they are drawn in.
    const int SpecialLine = 37, InventoryLine = 34;
    const int Whole = -1;
    static readonly Regex Room =
        new(@"\Ar(?<room>[0-9]{3})\.afs/(?:(?<loose>itmsg)\k<room>e|pit_s\k<room>)\.dat\z");
    static readonly Regex Break = new(@"(?<before>[^\n]*) \n(?<after>[^\n]*)");

    internal static ItemSource? Source(string file) {
        if (Room.Match(file) is { Success : true } match) {
            string room = match.Groups["room"].Value;
            return match.Groups["loose"].Success
                       ? new($"r{room}.afs/p_s{room}_s.dat", [(Whole, 0)])
                       : new($"r{room}.afs/pit_s{room}_spa.dat", [(0, 0)]);
        }
        return file switch {
            "romdata_usa.afs/itmsge.dat" => new("romdata_eur.afs/p_comn_s.dat", [(Whole, 4)]),
            "romdata_usa.afs/spitem.dat" => new("romdata_eur.afs/spitem_s.dat", [(Whole, Whole)]),
            "romdata_usa.afs/pit_comn.dat" =>
                new("romdata_pal.afs/pit_comn_spa.dat", [(0, 0), (4, 4)]),
            "romdata_usa.afs/spitem2.dat" =>
                new("romdata_pal.afs/spitem2_spa.dat", [(Whole, Whole)]),
            _ => null
        };
    }

    static void Require(bool condition) {
        if (!condition)
            throw new InvalidDataException(
                "A game item file is damaged or has an unsupported layout.");
    }

    // counted holds the blocks already counted: File #2 stores the special items twice.
    internal static ItemMerge Merge(string file, byte[] us, byte[]? pal, HashSet<string> counted) {
        byte[] data = [..us];
        int translated = 0, untranslated = 0;
        foreach (var (usMember, palMember) in Source(file)!.Blocks) {
            var (start, size) = Member(us, usMember);
            if (size == 0)
                continue;
            byte[] original = us.AsSpan(start, size).ToArray(), source = original;
            if (pal != null) {
                var (palStart, palSize) = Member(pal, palMember);
                source = pal.AsSpan(palStart, palSize).ToArray();
            }
            var merge = Merge(original, source);
            merge.Data.CopyTo(data, start);
            if (!counted.Add(Convert.ToHexString(SHA256.HashData(original))))
                continue;
            translated += merge.Translated;
            untranslated += merge.Untranslated;
        }
        return new(data, translated, untranslated);
    }

    // "MOMO", a count and an (offset, size) pair per member.
    static (int Start, int Size) Member(byte[] data, int index) {
        if (index == Whole)
            return (0, data.Length);
        Require(data.Length >= 8 && data.AsSpan(0, 4).SequenceEqual("MOMO"u8));
        uint count = U32(data, 4);
        Require(index < count && 8 + 8L * count <= data.Length);
        uint start = U32(data, 8 + 8 * index), size = U32(data, 12 + 8 * index);
        Require((long)start + size <= data.Length);
        return ((int)start, (int)size);
    }
    static uint U32(byte[] data, int at) =>
        BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at));

    internal static ItemMerge Merge(byte[] us, byte[] pal) {
        Require(us.Length == pal.Length);
        byte[] data = [..us];
        int translated = 0, untranslated = 0,
            widest = us.Length == SpecialSize ? SpecialLine : InventoryLine;
        foreach (var (at, size) in Fields(us.Length)) {
            byte[] original = Text(us, at, size), source = Text(pal, at, size);
            if (original.Length == 0)
                continue;
            if (source.Length == 0 || source.SequenceEqual(original)) {
                untranslated++;
                continue;
            }
            byte[] spanish = Encoding.Latin1.GetBytes(
                Fit(TextTables.Convert(Encoding.Latin1.GetString(source)), widest));
            Require(spanish.Length < size);
            data.AsSpan(at, size).Clear();
            Invert(spanish).CopyTo(data, at);
            translated++;
        }
        return new(data, translated, untranslated);
    }

    static IEnumerable<(int At, int Size)> Fields(int length) {
        if (length == SpecialSize)
            return Enumerable.Range(0, length / SpecialRecord)
                .SelectMany(record => new[] {
                    (record * SpecialRecord + SpecialName, SpecialDescription - SpecialName),
                    (record * SpecialRecord + SpecialDescription,
                     SpecialRecord - SpecialDescription)
                });
        // A header with four bytes per item, the names and the descriptions.
        int items = (length - 4) / (4 + NameSize + DescriptionSize), names = 4 + 4 * items,
            descriptions = names + NameSize * items;
        Require(items > 0 && descriptions + DescriptionSize * items == length);
        return Enumerable.Range(0, items)
            .SelectMany(item => new[] { (names + NameSize * item, NameSize),
                                        (descriptions + DescriptionSize * item, DescriptionSize) });
    }
    static byte[] Text(byte[] data, int at, int size) =>
        Invert(data.AsSpan(at, size).ToArray().TakeWhile(value => value != 0).ToArray());
    static byte[] Invert(byte[] text) => text.Select(value => (byte)~value).ToArray();

    // The PAL text was wrapped for other boxes. Some lines were cut again, leaving a space at the
    // cut: those words go back to their line when it still fits. Text that is too wide is wrapped
    // again, unless it would need more lines.
    static string Fit(string text, int widest) {
        text = Break.Replace(text, match => {
            string before = match.Groups["before"].Value, after = match.Groups["after"].Value;
            bool fits = before.Length + 1 + after.Length <= widest;
            return before + (fits ? " " : "\n") + after;
        });
        string[] lines = text.Split('\n');
        if (lines.All(line => line.Length <= widest))
            return text;
        var wrapped = new List<string>();
        foreach (string word in text.Split(' ', '\n'))
            if (wrapped.Count > 0 && wrapped[^1].Length + 1 + word.Length <= widest)
                wrapped[^1] += " " + word;
            else
                wrapped.Add(word);
        return wrapped.Count <= lines.Length ? string.Join('\n', wrapped) : text;
    }
}
