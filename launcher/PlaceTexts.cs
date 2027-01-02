using System.Buffers.Binary;
using System.IO;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;

// The names on the map and the messages shown while a scene loads. The text is stored inverted, in
// NUL-padded fields at the same place on both discs. File #1 US keeps each of them in its own file;
// the others pack them with the scenario's items.
internal static class PlaceTexts {
    // In File #1 builds that know the mark of a line they can leave out.
    internal const string LoadMessageCapability = "[LOAD-MESSAGES-1]";
    const int MapMember = 3, LoadMember = 4;
    const int RoomSize = 0x58, RoomName = 0x28, RoomNameSize = 0x30;
    const int ViewSize = 0x5C, ViewTextSize = 0x20;
    const int LoadHeader = 8, LoadKeys = 2, LoadTextSize = 64;
    static readonly Regex Room = new(
        @"\Ar(?<room>[0-9]{3})\.afs/(?:(?<map>map)\k<room>e|(?<load>dlmsg)\k<room>|pit_s\k<room>)\.dat\z");

    internal static string? Source(string file) {
        if (Room.Match(file) is not { Success : true } match)
            return null;
        string room = match.Groups["room"].Value;
        return Members(match).Length == 1 ? $"r{room}.afs/p_s{room}_s.dat"
                                          : $"r{room}.afs/pit_s{room}_spa.dat";
    }
    internal static bool IsLoadMessage(string path) => Path.GetFileName(path).StartsWith("dlmsg");

    static int[] Members(Match match) => match.Groups["map"].Success    ? [MapMember]
                                         : match.Groups["load"].Success ? [LoadMember]
                                                                        : [MapMember, LoadMember];

    internal static ItemMerge Merge(string file, byte[] us, byte[]? pal) {
        int[] members = Members(Room.Match(file));
        byte[] data = [..us];
        int translated = 0, untranslated = 0;
        foreach (int member in members) {
            var (start, size) =
                members.Length == 1 ? (0, us.Length) : MomoPackage.Member(us, member);
            if (size == 0)
                continue;
            byte[] original = us.AsSpan(start, size).ToArray(), source = original;
            if (pal != null) {
                var (palStart, palSize) = MomoPackage.Member(pal, member);
                source = pal.AsSpan(palStart, palSize).ToArray();
            }
            var fields = Fields(original, member);
            Require(source.Length == size && Fields(source, member).SequenceEqual(fields));
            // A message without its first line starts where the US one does.
            var merge = ItemTexts.Merge(original, source, fields, text => text.TrimStart('\n'));
            merge.Data.CopyTo(data, start);
            translated += merge.Translated;
            untranslated += merge.Untranslated;
        }
        return new(data, translated, untranslated);
    }

    static (int At, int Size)[] Fields(byte[] data, int member) {
        if (member == LoadMember) {
            // Two keys per message and the messages. The Japanese ones that follow are not used.
            int messages = Count(data, 4, LoadKeys + LoadTextSize),
                texts = LoadHeader + LoadKeys * messages;
            return Table(data, texts, messages, LoadTextSize, (0, LoadTextSize));
        }
        return [..Table(data, Count(data, 8, 1), Count(data, 4, RoomSize), RoomSize,
                        (RoomName, RoomNameSize)),
                ..Table(data, Count(data, 16, 1), Count(data, 12, ViewSize), ViewSize,
                        (0, ViewTextSize), (ViewTextSize, ViewTextSize))];
    }
    static (int At, int Size)[] Table(byte[] data, int start, int count, int record,
                                      params(int At, int Size)[] fields) {
        Require(start + (long)count * record <= data.Length);
        return Enumerable.Range(0, count)
            .SelectMany(i => fields.Select(field => (start + i * record + field.At, field.Size)))
            .ToArray();
    }
    // A number of records, or of bytes, that the file has room for.
    static int Count(byte[] data, int at, int record) {
        Require(at <= data.Length - 4);
        uint count = BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at));
        Require(count <= data.Length / record);
        return (int)count;
    }
    static void Require(bool condition) {
        if (!condition)
            throw new InvalidDataException(
                "A game map or loading message file is damaged or has an unsupported layout.");
    }
}
