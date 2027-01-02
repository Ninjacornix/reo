using System.Buffers.Binary;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;

// The title and the pages of a document. Each character holds one byte of its text (Latin-1 view).
internal sealed record GameDocument(ushort Kind, string[] Texts);

// The documents of the FILE screen: a count, then per document the offset of the next one, its page
// count, its kind, the offsets of the title and the pages, and their inverted text. Offsets delimit
// the texts, so they are written again when the text changes. File #1 US keeps the documents of a
// scenario in their own file; the others pack them with its items.
internal static class DocumentTexts {
    const int Header = 8, Alignment = 4, FileAlignment = 16, PackageMember = 1;
    const uint End = 0xFFFFFFFF;
    const int LongestText = 255; // the game copies each text to a 256-byte buffer
    static readonly Regex Room =
        new(@"\Ar(?<room>[0-9]{3})\.afs/(?:(?<loose>file)\k<room>e|pit_s\k<room>)\.dat\z");

    internal static (string File, bool Loose)? Source(string file) {
        if (Room.Match(file) is not { Success : true } match)
            return null;
        string room = match.Groups["room"].Value;
        return match.Groups["loose"].Success ? ($"r{room}.afs/p_s{room}_s.dat", true)
                                             : ($"r{room}.afs/pit_s{room}_spa.dat", false);
    }

    internal static ItemMerge Merge(string file, byte[] us, byte[]? pal) {
        byte[] original = Source(file)!.Value.Loose ? us : Member(us);
        if (original.Length == 0)
            return new(us, 0, 0);
        byte[] source = pal == null ? [] : Member(pal);
        var merge = Merge(original, source.Length == 0 ? original : source);
        return merge with { Data = Source(file)!.Value.Loose
                                       ? merge.Data
                                       : MomoPackage.Replace(us, PackageMember, merge.Data) };
    }
    static byte[] Member(byte[] package) {
        var (start, size) = MomoPackage.Member(package, PackageMember);
        return package.AsSpan(start, size).ToArray();
    }

    internal static ItemMerge Merge(byte[] us, byte[] pal) {
        var documents = Read(us);
        var source = Read(pal);
        int translated = 0, untranslated = 0;
        for (int i = 0; i < documents.Count; i++) {
            var original = documents[i];
            // Placeholders and manuals that the US disc left in Japanese.
            if (original.Texts[0].Any(c => c >= 0x80))
                continue;
            if (i >= source.Count || source[i].Texts.SequenceEqual(original.Texts)) {
                untranslated++;
                continue;
            }
            documents[i] = original with { Texts = source[i].Texts.Select(Spanish).ToArray() };
            translated++;
        }
        return new(translated == 0 ? us : Write(documents), translated, untranslated);
    }
    static string Spanish(string text) {
        string spanish = TextTables.Convert(text);
        if (spanish.Length > LongestText)
            throw new InvalidDataException(
                $"A translated document page needs {spanish.Length} bytes; " +
                $"the game reserves {LongestText}.");
        return spanish;
    }

    internal static List<GameDocument> Read(byte[] data) {
        var documents = new List<GameDocument>();
        long at = 4;
        for (uint left = U32(data, 0); left > 0; left--) {
            long next = U32(data, at), pages = U32(data, at + 4) & 0xFFFF;
            long[] offsets = [..Enumerable.Range(0, (int)pages + 1)
                                  .Select(text => (long)U32(data, at + Header + 4 * text)),
                              next];
            Require(offsets[0] == at + Header + 4 * (pages + 1) && next <= data.Length);
            var texts = new string[pages + 1];
            for (int i = 0; i < texts.Length; i++) {
                Require(offsets[i] <= offsets[i + 1]);
                texts[i] = Encoding.Latin1.GetString(
                    Invert(data.AsSpan((int)offsets[i], (int)(offsets[i + 1] - offsets[i]))
                               .TrimEnd((byte)0)));
            }
            documents.Add(new((ushort)(U32(data, at + 4) >> 16), texts));
            at = next;
        }
        return documents;
    }

    internal static byte[] Write(List<GameDocument> documents) {
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream);
        void Pad(int alignment) {
            while (stream.Length % alignment != 0)
                writer.Write((byte)0);
        }
        writer.Write(documents.Count);
        foreach (var (kind, texts) in documents) {
            int at = (int)stream.Length + Header + 4 * texts.Length,
                size = texts.Sum(text => text.Length);
            writer.Write(at + (size + Alignment - 1) / Alignment * Alignment);
            writer.Write((ushort)(texts.Length - 1));
            writer.Write(kind);
            foreach (string text in texts) {
                writer.Write(at);
                at += text.Length;
            }
            foreach (string text in texts)
                writer.Write(Invert(Encoding.Latin1.GetBytes(text)));
            Pad(Alignment);
        }
        writer.Write(End);
        Pad(FileAlignment);
        return stream.ToArray();
    }

    static byte[] Invert(ReadOnlySpan<byte> text) {
        byte[] inverted = text.ToArray();
        for (int i = 0; i < inverted.Length; i++)
            inverted[i] ^= 0xFF;
        return inverted;
    }
    static uint U32(byte[] data, long at) {
        Require(at >= 0 && at <= data.Length - 4);
        return BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan((int)at));
    }
    static void Require(bool condition) {
        if (!condition)
            throw new InvalidDataException(
                "A game document file is damaged or has an unsupported layout.");
    }
}
