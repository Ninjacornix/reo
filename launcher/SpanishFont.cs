using System.IO;

namespace Outbreak.Launcher;

// Draws the accented letters in the US 20x20 fonts (2 bits per pixel, high bits first) by adding
// marks to each font's own letters. The results replace katakana cells that US text never uses.
internal static class SpanishFont {
    const int Size = 20, RowBytes = Size / 4, GlyphBytes = RowBytes * Size;
    const int ExclamationCell = 752, FirstCell = 877, LastCell = 897;
    const string Levels = ".-+#";

    internal sealed record Style(int BodyTop, int CapitalSqueeze, int CapitalMarkTop,
                                 int InvertedDrop, int SuperscriptTop,
                                 Dictionary<char, string[]> Marks);

    // Marks are keyed by the accent they draw; º, ª and ° are whole glyphs.
    static readonly Dictionary<string, Style> Styles = new() {
        ["s20le04.bin"] =
            new(6, 1, 1, 2, 3,
                new() {
                    ['´'] = ["..+#-", ".-#+.", ".+#.."],
                    ['`'] = ["-#+..", ".+#-.", "..#+."],
                    ['¨'] = ["##..##", "++..++"],
                    ['~'] = ["-##-.#", "#-+##-"],
                    ['º'] = ["-###-", "#+.+#", "#-.-#", "#+.+#", "-###-", ".....", "#####"],
                    ['ª'] = ["-###-", "...+#", "-####", "#+.+#", "-##+#", ".....", "#####"],
                    ['°'] = ["-###-", "#+.+#", "#-.-#", "#+.+#", "-###-"],
                }),
        ["d20le04.bin"] =
            new(7, 1, 1, 2, 4,
                new() {
                    ['´'] = ["..+#", ".-#-", ".+-."],
                    ['`'] = ["#+..", "-#-.", ".-+."],
                    ['¨'] = ["#-.-#", "+...+"],
                    ['~'] = ["-#+.-+", "+-+#+-"],
                    ['º'] = [".+#+.", "+-.-+", "#...#", "+-.-+", ".+#+.", ".....", "+++++"],
                    ['ª'] = [".+#+.", "...-+", ".+###", "+-.-#", ".+#++", ".....", "+++++"],
                    ['°'] = [".+#+.", "+-.-+", "#...#", "+-.-+", ".+#+."],
                }),
        ["d20go04.bin"] =
            new(6, 2, 0, 1, 2,
                new() {
                    ['´'] = ["..-##", ".-##-", ".+#-."],
                    ['`'] = ["##-..", "-##-.", ".-#+."],
                    ['¨'] = ["##..##", "##..##"],
                    ['~'] = ["-##+.-#", "##+####", "#-.-+#-"],
                    ['º'] = ["-####-", "##--##", "#+..+#", "##--##", "-####-", "......", "######"],
                    ['ª'] = ["-####-", "...-##", "-#####", "##..##", "-###+#", "......", "######"],
                    ['°'] = ["-####-", "##--##", "#+..+#", "##--##", "-####-"],
                }),
    };

    static readonly(char Letter, char Base, char Mark)[] Accented = [
        ('á', 'a', '´'), ('é', 'e', '´'), ('í', 'i', '´'), ('ó', 'o', '´'), ('ú', 'u', '´'),
        ('ü', 'u', '¨'), ('ñ', 'n', '~'), ('à', 'a', '`'), ('Á', 'A', '´'), ('É', 'E', '´'),
        ('Í', 'I', '´'), ('Ó', 'O', '´'), ('Ú', 'U', '´'), ('Ü', 'U', '¨'), ('Ñ', 'N', '~')
    ];

    internal static byte[] Draw(string font, byte[] data) {
        var style = Styles[font];
        if (data.Length % GlyphBytes != 0 || data.Length < (LastCell + 1) * GlyphBytes)
            throw Unsupported();
        byte[] result = data.ToArray();
        void Put(char letter, byte[][] glyph) => Pack(glyph, result, LetterCell(letter));
        foreach (var (letter, source, mark) in Accented)
            Put(letter, Accent(Unpack(data, AsciiCell(source)), Art(style.Marks[mark]), style,
                               char.IsUpper(source)));
        Put('¿', Invert(Unpack(data, AsciiCell('?')), style.InvertedDrop));
        Put('¡', Invert(Unpack(data, AsciiCell('!')), style.InvertedDrop));
        foreach (char sign in "ºª°")
            Put(sign, Overlay(Blank(), Art(style.Marks[sign]), 2, style.SuperscriptTop));
        return result;
    }

    static InvalidDataException
    Unsupported() => new("The game font is damaged or has an unsupported layout.");
    static int AsciiCell(char letter) => ExclamationCell + letter - '!';
    static int LetterCell(char letter) => FirstCell + TextTables.Glyphs[letter][0] - 0xC0;
    static byte[][] Blank() => Enumerable.Range(0, Size)
                                   .Select(
                                       _ => new byte[Size])
                                   .ToArray();
    static byte[][] Art(string[] rows) =>
        rows.Select(row => row.Select(level => (byte)Levels.IndexOf(level)).ToArray()).ToArray();

    static byte[][] Unpack(byte[] data, int cell) {
        var glyph = Blank();
        for (int y = 0; y < Size; y++)
            for (int x = 0; x < Size; x++)
                glyph[y][x] =
                    (byte)(data[cell * GlyphBytes + y * RowBytes + x / 4] >> (6 - x % 4 * 2) & 3);
        return glyph;
    }
    static void Pack(byte[][] glyph, byte[] data, int cell) {
        Array.Clear(data, cell * GlyphBytes, GlyphBytes);
        for (int y = 0; y < Size; y++)
            for (int x = 0; x < Size; x++)
                data[cell * GlyphBytes + y * RowBytes + x / 4] |=
                    (byte)(glyph[y][x] << (6 - x % 4 * 2));
    }

    static byte[][] Accent(byte[][] letter, byte[][] mark, Style style, bool capital) {
        var (left, right) = Columns(letter);
        int start = Math.Max(0, (left + right + 2 - mark[0].Length) / 2);
        if (capital)
            return Overlay(Squeeze(letter, style.CapitalSqueeze), mark, start,
                           style.CapitalMarkTop);
        // The mark takes the place of the dot of the i.
        for (int y = 0; y < style.BodyTop; y++)
            letter[y] = new byte[Size];
        return Overlay(letter, mark, start, style.BodyTop - 1 - mark.Length);
    }
    static byte[][] Overlay(byte[][] glyph, byte[][] mark, int left, int top) {
        if (left < 0 || top < 0 || left + mark[0].Length > Size || top + mark.Length > Size)
            throw Unsupported();
        for (int y = 0; y < mark.Length; y++)
            for (int x = 0; x < mark[y].Length; x++)
                glyph[top + y][left + x] = Math.Max(glyph[top + y][left + x], mark[y][x]);
        return glyph;
    }
    // Makes room above a capital by dropping the rows that differ least from the next one.
    static byte[][] Squeeze(byte[][] glyph, int count) {
        var rows = glyph.ToList();
        for (; count > 0; count--) {
            var (top, bottom) = Rows(rows);
            if (bottom - top < 2)
                throw Unsupported();
            int dropped =
                Enumerable.Range(top + 1, bottom - top - 1)
                    .Where(y => rows[y].Any(level => level != 0))
                    .MinBy(y => (rows[y].Zip(rows[y + 1], (a, b) => Math.Abs(a - b)).Sum(),
                                 Math.Abs(2 * y - top - bottom)));
            rows.RemoveAt(dropped);
            rows.Insert(0, new byte[Size]);
        }
        return rows.ToArray();
    }
    static byte[][] Invert(byte[][] glyph, int drop) {
        var (left, right) = Columns(glyph);
        var (top, bottom) = Rows(glyph);
        var turned = glyph[top..(bottom + 1)]
                         .Reverse()
                         .Select(row => row[left..(right + 1)].Reverse().ToArray())
                         .ToArray();
        return Overlay(Blank(), turned, left, top + drop);
    }

    static (int First, int Last)
        Rows(IReadOnlyList<byte[]> glyph) => Ends(y => glyph[y].Any(level => level != 0));
    static (int First, int Last)
        Columns(byte[][] glyph) => Ends(x => glyph.Any(row => row[x] != 0));
    static (int First, int Last) Ends(Func<int, bool> inked) {
        var found = Enumerable.Range(0, Size).Where(inked).ToList();
        return found.Count > 0 ? (found[0], found[^1]) : throw Unsupported();
    }
}
