using System.Buffers.Binary;
using System.IO;

namespace Outbreak.Launcher;

// The events of each scenario, the notices of unlocked extras and the File #2 collection. The text
// is stored inverted, in NUL-padded fields at the same place on both discs.
internal static class RecordTexts {
    const int EventSize = 64, NoticeSize = 256;
    const string Events = "romdata_usa.afs/evelist.dat", Notices = "romdata_usa.afs/newfact.dat",
                 Collection = "rfff.afs/gallery.dat";
    // The record size and the text fields of each section of the collection: costumes, pictures,
    // movies, sounds and extras.
    static readonly (int Record, (int At, int Size)[] Fields)[] Sections = [
        (352, [(32, 64), (96, 256)]), (152, [(24, 64), (88, 64)]), (136, [(8, 64), (72, 64)]),
        (136, [(8, 128)]), (136, [(8, 128)])
    ];

    internal static bool IsRecord(string file) => file is Events or Notices or Collection;

    // Both games use the same US names, so the PAL file depends on the game.
    internal static string? Source(string game, string file) => (game, file) switch {
        ("file1", Events) => "romdata_eur.afs/evlist_s.dat",
        ("file1", Notices) => "romdata_eur.afs/nwfact_s.dat",
        ("file2", Events) => "romdata_pal.afs/evelist_spa.dat",
        ("file2", Notices) => "romdata_pal.afs/newfact_spa.dat",
        ("file2", Collection) => "rfff.afs/gallery_spa.dat",
        _ => null
    };

    internal static ItemMerge Merge(string file, byte[] us, byte[]? pal) {
        var fields = Fields(file, us);
        byte[] source = pal ?? us;
        Require(source.Length == us.Length && Fields(file, source).SequenceEqual(fields));
        return ItemTexts.Merge(us, source, fields, text => text);
    }

    static (int At, int Size)[] Fields(string file, byte[] data) => file switch {
        Events => Rows(data, EventSize),
        Notices => Rows(data, NoticeSize),
        _ => Sections.SelectMany((section, index) => Table(data, index, section.Record,
                                                           section.Fields)).ToArray()
    };
    static (int At, int Size)[] Rows(byte[] data, int size) {
        Require(data.Length % size == 0);
        return Enumerable.Range(0, data.Length / size).Select(row => (row * size, size)).ToArray();
    }
    // The file starts with the offset and the number of records of each section.
    static IEnumerable<(int At, int Size)> Table(byte[] data, int section, int record,
                                                 (int At, int Size)[] fields) {
        uint start = U32(data, 8 * section), count = U32(data, 8 * section + 4);
        Require(start + (long)count * record <= data.Length);
        return Enumerable.Range(0, (int)count)
            .SelectMany(i => fields.Select(field => ((int)start + i * record + field.At,
                                                     field.Size)));
    }
    static uint U32(byte[] data, int at) {
        Require(at <= data.Length - 4);
        return BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at));
    }
    static void Require(bool condition) {
        if (!condition)
            throw new InvalidDataException(
                "A game record or collection file is damaged or has an unsupported layout.");
    }
}
