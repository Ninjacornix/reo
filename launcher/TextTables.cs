using System.Buffers.Binary;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;

// Each character of a line holds one byte of the game's text (Latin-1 view).
internal sealed record TextSlot(string[] Lines, byte[] Effects, int MissingLines = 0);
internal sealed record TextMerge(List<TextSlot> Slots, int Translated, int Untranslated);

// Room (rNNNu.bin), scene (dmNNN.bin) and callout (spmNNNNNN.bin) text: a u32 offset to the
// effects, a (line list, line count) pair per slot, the line pointers, the NUL-terminated texts and
// 16 effect bytes per slot.
internal static class TextTables {
    const int EffectSize = 16;
    const int MaximumSize = 0x10000; // the game's text buffer
    static readonly char[] Whitespace = [' ', '\t', '\n', '\r', '\v', '\f'];
    static readonly Regex Tag = new("<[a-z][A-Za-z0-9_]*>");
    static readonly Regex PositionTag = new(@"\A<p[0-9]+>");
    static readonly Regex LineEnding = new(@"[\r\n]*\z");
    static readonly UTF8Encoding StrictUtf8 = new(false, true);
    internal static readonly Dictionary<char, string> Glyphs = SpanishGlyphs();

    // The US fonts read bytes C0-DF as single half-width katakana cells, which US text never uses.
    // PlayStation buttons already have full-width Shift-JIS glyphs.
    static Dictionary<char, string> SpanishGlyphs() {
        var glyphs =
            "áéíóúüñÁÉÍÓÚÜÑ¿¡ºª".Select((letter, index) => (letter, index))
                .ToDictionary(item => item.letter, item => ((char)(0xC0 + item.index)).ToString());
        glyphs['°'] = "\u00D3";
        glyphs['à'] = "\u00D4";
        glyphs['×'] = "\u0081\u007E";
        glyphs['○'] = "\u0081\u009B";
        glyphs['□'] = "\u0081\u00A0";
        glyphs['△'] = "\u0081\u00A2";
        return glyphs;
    }

    static void Require(bool condition) {
        if (!condition)
            throw new InvalidDataException(
                "A game text table is damaged or has an unsupported layout.");
    }
    static uint U32(byte[] data, long at) {
        Require(at >= 0 && at <= data.Length - 4);
        return BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan((int)at));
    }

    internal static List<TextSlot> Read(byte[] data) {
        var slots = new List<TextSlot>();
        if (data.Length == 0)
            return slots;
        long effects = U32(data, 0), count = (data.Length - effects) / EffectSize;
        Require(count >= 0 && 4 + 8 * count <= effects &&
                effects + EffectSize * count == data.Length);
        var descriptors = new (long Reference, long Lines)[count];
        for (int i = 0; i < count; i++)
            descriptors[i] = (U32(data, 4 + 8 * i), U32(data, 8 + 8 * i));
        long texts = 4 + 8 * count;
        if (texts != effects && descriptors.Any(d => d.Lines != 0))
            texts = U32(data, descriptors.Where(d => d.Lines != 0).Min(d => d.Reference));
        Require(texts <= effects);
        for (int i = 0; i < count; i++) {
            var (reference, lines) = descriptors[i];
            byte[] own = data.AsSpan((int)effects + EffectSize * i, EffectSize).ToArray();
            // Some US slots declare lines whose list was never written.
            if (reference + 4 * lines > texts) {
                Require(lines <= int.MaxValue);
                slots.Add(new([], own, (int)lines));
                continue;
            }
            var text = new string[lines];
            for (int line = 0; line < lines; line++) {
                long start = U32(data, reference + 4 * line);
                Require(start < effects);
                int length = data.AsSpan((int)start, (int)(effects - start)).IndexOf((byte)0);
                Require(length >= 0);
                text[line] = Encoding.Latin1.GetString(data, (int)start, length);
            }
            slots.Add(new(text, own));
        }
        return slots;
    }

    // share writes repeated lines once, for tables that would not fit otherwise.
    internal static byte[] Write(List<TextSlot> slots, int maximum = MaximumSize,
                                 bool share = false) {
        int lists = 4 + 8 * slots.Count, texts = lists + 4 * slots.Sum(slot => slot.Lines.Length);
        var descriptors = new List<int>();
        var pointers = new List<int>();
        var body = new List<byte>();
        var written = new Dictionary<string, int>();
        foreach (var slot in slots) {
            descriptors.Add(lists + 4 * pointers.Count);
            descriptors.Add(slot.Lines.Length + slot.MissingLines);
            foreach (string line in slot.Lines) {
                if (share && written.TryGetValue(line, out int earlier)) {
                    pointers.Add(earlier);
                    continue;
                }
                written[line] = texts + body.Count;
                pointers.Add(texts + body.Count);
                body.AddRange(Encoding.Latin1.GetBytes(line));
                body.Add(0);
                if (body.Count % 2 != 0)
                    body.Add(0);
            }
        }
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream);
        writer.Write(texts + body.Count);
        foreach (int value in descriptors.Concat(pointers))
            writer.Write(value);
        writer.Write(body.ToArray());
        foreach (var slot in slots)
            writer.Write(slot.Effects);
        if (stream.Length > maximum)
            throw new InvalidDataException(
                $"A translated text table needs {stream.Length} bytes; the game reserves {maximum}.");
        return stream.ToArray();
    }

    // The game addresses text by slot number, so the US slots, their order and effects stay.
    internal static TextMerge Merge(List<TextSlot> us, List<TextSlot> pal) =>
        Merge(us, i => i < pal.Count ? pal[i] : null);
    internal static TextMerge Merge(List<TextSlot> us, Func<int, TextSlot?> pal) {
        var slots = new List<TextSlot>(us.Count);
        int translated = 0, untranslated = 0;
        for (int i = 0; i < us.Count; i++) {
            if (us[i].Lines.Length > 0 && pal(i) is {} spanish && Spanish(spanish)) {
                slots.Add(new(spanish.Lines.Select(line => LikeUs(line, us[i].Lines[0])).ToArray(),
                              us[i].Effects));
                translated++;
                continue;
            }
            slots.Add(us[i]);
            if (HasText(us[i]))
                untranslated++;
        }
        return new(slots, translated, untranslated);
    }

    internal static string WithoutTags(string line) => Tag.Replace(line, "");
    static bool HasText(TextSlot slot) =>
        slot.Lines.Any(line => WithoutTags(line).Trim(Whitespace).Length > 0);
    // The PAL discs leave some slots in Japanese.
    internal static bool Spanish(TextSlot slot) =>
        HasText(slot) && slot.Lines.All(line => Decode(line).All(c => c < '\u3000'));
    static string LikeUs(string line, string us) {
        string prefix = PositionTag.IsMatch(line) ? "" : PositionTag.Match(us).Value;
        return prefix + Encode(Decode(line).TrimEnd('\r', '\n')) + LineEnding.Match(us).Value;
    }
    internal static string Convert(string line) => Encode(Decode(line));
    static string Decode(string line) {
        try {
            return StrictUtf8.GetString(Encoding.Latin1.GetBytes(line));
        } catch (DecoderFallbackException) {
            throw new InvalidDataException("The PAL disc contains text that is not valid UTF-8.");
        }
    }
    static string Encode(string text) => string.Concat(text.Select(Glyph));
    static string Glyph(char c) {
        if (char.IsAscii(c))
            return c.ToString();
        if (Glyphs.TryGetValue(c, out string? glyph))
            return glyph;
        throw new InvalidDataException(
            $"The game font has no glyph for U+{(int)c:X4} in the PAL disc's text.");
    }
}
