using System.Buffers.Binary;
using System.IO;

namespace Outbreak.Launcher;

// The title screen texture (demo_com.tex). The PAL files cannot replace the US ones: File #1 leaves
// out pictures and the online entry, and File #2 has its words over a background that the US game
// draws. So the US file stays and only its words change, with the letters of the PAL one. Some of
// them take the place of Japanese words that the US games do not draw. OverlayStrings.cs has the
// matching places of the sprites.
internal static class MenuWords {
    // A TIM2 picture with 256 colors, in a member of the package or at an offset of the file.
    internal sealed record Picture(int Member, int At, int Width = 512, int Height = 512);
    internal sealed record Slice(Picture From, int X, int Y, int Width, int Height, int Down = 0);
    // The slices go side by side. Cleared also covers the rest of the US words, because the game
    // would blend their edge into the new one.
    internal sealed record Word(Picture To, int X, int Y, int Width, int Height, int Cleared,
                                params Slice[] Slices);
    internal sealed record Edition((Picture Us, Picture Pal)[] Whole, Word[] Words);
    const int File = -1, Pixels = 0x100, Colors = 256;

    internal static Edition For(string game) => game == "file1" ? File1() : File2();

    static Edition File1() {
        Picture menu = new(File, 0x121840), extras = new(File, 0x161D40),
                palMenu = new(File, 0xA0E40), palExtras = new(File, 0xE1340);
        Slice n = new(palExtras, 322, 472, 13, 20);
        return new(
            [(new(File, 0x1E2740, 256, 128), new(File, 0x121840, 256, 128))], // loading
            [
                new(menu, 0, 432, 68, 20, 128, new Slice(palMenu, 46, 432, 68, 20)), // JUGAR
                // JUGAR ONLINE, which the PAL edition does not have.
                new(menu, 0, 452, 140, 20, 156, new(palMenu, 46, 432, 68, 20),
                    new(palMenu, 0, 450, 17, 20), n, new(palExtras, 326, 433, 11, 20),
                    new(palExtras, 346, 472, 4, 20), n, new(palExtras, 430, 384, 14, 20)),
                // OPCIONES.
                new(menu, 156, 452, 100, 20, 100, new Slice(palMenu, 0, 452, 100, 18, 2)),
                // PULSA EL BOTÓN START.
                new(menu, 0, 492, 238, 19, 238, new Slice(palMenu, 0, 493, 238, 19)),
                // DATOS PERSONAJE.
                new(extras, 256, 384, 188, 20, 256, new Slice(palExtras, 258, 384, 188, 20)),
                // ESCENARIO.
                new(extras, 256, 434, 114, 20, 130, new Slice(palExtras, 297, 453, 114, 19, 1)),
                // COLECCIÓN.
                new(extras, 256, 456, 118, 20, 136, new Slice(palExtras, 293, 433, 118, 20)),
                // INFINITO.
                new(extras, 364, 476, 86, 20, 88, new Slice(palExtras, 313, 473, 86, 19, 1))
            ]);
    }

    static Edition File2() {
        Picture menu = new(2, 0), extras = new(3, 0), events = new(11, 0, 256, 512),
                loading = new(12, 0, 256, 128);
        return new(
            [(events, events), (loading, loading)],
            [
                new(menu, 0, 432, 128, 20, 128, new Slice(extras, 104, 0, 128, 20)), // UN JUGADOR
                new(menu, 0, 452, 146, 20, 152, new Slice(extras, 94, 40, 146, 20)), // JUGAR ONLINE
                new(menu, 152, 452, 104, 20, 104, new Slice(extras, 118, 60, 104, 20)), // OPCIONES
                new(menu, 0, 492, 140, 19, 220, new Slice(extras, 98, 100, 140, 19)), // PULSA START
                // CONVERTIR DATOS, over a copyright line that the game does not draw.
                new(menu, 0, 384, 187, 17, 200, new Slice(extras, 75, 81, 187, 17)),
                // DATOS PERSONAJE, like File #1: "ESTADÍSTICAS PERSONAJE" does not fit.
                new(extras, 256, 384, 193, 20, 256, new(extras, 190, 80, 72, 20),
                    new(extras, 181, 120, 121, 20)),
                // CONTINUAR.
                new(extras, 256, 434, 119, 20, 130, new Slice(extras, 108, 180, 119, 20)),
                // COLECCIÓN.
                new(extras, 256, 456, 122, 20, 136, new Slice(extras, 106, 140, 122, 20)),
                // NUEVA PARTIDA.
                new(extras, 256, 476, 165, 20, 220, new Slice(extras, 87, 160, 165, 20)),
                new(new(10, 0, 128, 128), 0, 56, 128, 24, 128,
                    new Slice(new(10, 0, 256, 256), 0, 56, 128, 24)) // DEMOSTRACIÓN
            ]);
    }

    internal static byte[] Draw(byte[] us, byte[] pal) {
        bool packed = us.AsSpan().StartsWith("MOMO"u8);
        var edition = packed ? File2() : File1();
        var source = new Dictionary<int, byte[]>();
        var target = new Dictionary<int, byte[]>();
        static byte[] Read(Dictionary<int, byte[]> files, byte[] file, Picture picture) {
            if (!files.TryGetValue(picture.Member, out byte[]? data)) {
                var (start, size) = picture.Member == File
                                        ? (0, file.Length)
                                        : MomoPackage.Member(file, picture.Member);
                files[picture.Member] = data = OverlayStrings.Expand(file[start..(start + size)]);
            }
            Check(data, picture);
            return data;
        }
        foreach (var (to, from) in edition.Whole)
            Read(source, pal, from)
                .AsSpan(from.At + Pixels, from.Width * from.Height + 4 * Colors)
                .CopyTo(Read(target, us, to).AsSpan(to.At + Pixels));
        foreach (var word in edition.Words) {
            byte[] to = Read(target, us, word.To);
            int clear = Enumerable.Range(0, Colors).FirstOrDefault(
                color => Color(to, word.To, color).A == 0, -1);
            if (clear < 0)
                throw Unsupported();
            for (int y = 0; y < word.Height; y++)
                Row(to, word.To, word.X, word.Y + y, word.Cleared).Fill((byte)clear);
            int x = word.X;
            foreach (var slice in word.Slices) {
                byte[] from = Read(source, pal, slice.From);
                byte[] colors = Nearest(from, slice.From, to, word.To);
                for (int y = 0; y < slice.Height; y++) {
                    var line = Row(from, slice.From, slice.X, slice.Y + y, slice.Width);
                    var output = Row(to, word.To, x, word.Y + slice.Down + y, slice.Width);
                    for (int i = 0; i < line.Length; i++)
                        output[i] = colors[line[i]];
                }
                x += slice.Width;
            }
        }
        if (!packed)
            return OverlayStrings.Pack(target[File]);
        foreach (var (member, data) in target)
            us = MomoPackage.Replace(us, member, OverlayStrings.Pack(data));
        return us;
    }

    static InvalidDataException Unsupported() =>
        new("A PAL menu texture has an unsupported layout.");
    // File header, picture header, pixels of one byte and colors of four.
    static void Check(byte[] data, Picture picture) {
        if (data.Length < picture.At + Pixels + picture.Width * picture.Height + 4 * Colors ||
            !data.AsSpan(picture.At, 4).SequenceEqual("TIM2"u8) || data[picture.At + 5] == 0 ||
            data[picture.At + 0x93] != 5 || U16(data, picture.At + 0x8C) != Pixels - 0x80 ||
            U16(data, picture.At + 0x8E) != Colors ||
            U16(data, picture.At + 0x94) != picture.Width ||
            U16(data, picture.At + 0x96) != picture.Height)
            throw Unsupported();
    }
    static int U16(byte[] data, int at) =>
        BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(at));
    static Span<byte> Row(byte[] data, Picture picture, int x, int y, int width) =>
        data.AsSpan(picture.At + Pixels + y * picture.Width + x, width);

    // The PS2 stores the second and third groups of eight colors of every 32 swapped.
    static (int R, int G, int B, int A) Color(byte[] data, Picture picture, int index) {
        int stored = index & ~0x18 | (index & 8) << 1 | (index & 0x10) >> 1,
            at = picture.At + Pixels + picture.Width * picture.Height + 4 * stored,
            a = data[at + 3];
        // What is seen of each color, so transparent ones are all alike.
        return (data[at] * a / 128, data[at + 1] * a / 128, data[at + 2] * a / 128, a);
    }
    static byte[] Nearest(byte[] from, Picture source, byte[] to, Picture target) {
        var available =
            Enumerable.Range(0, Colors).Select(index => Color(to, target, index)).ToArray();
        return Enumerable.Range(0, Colors)
            .Select(index => {
                var color = Color(from, source, index);
                return (byte)Enumerable.Range(0, Colors).MinBy(other => {
                    var (r, g, b, a) = available[other];
                    r -= color.R;
                    g -= color.G;
                    b -= color.B;
                    a -= color.A;
                    return r * r + g * g + b * b + 2 * a * a;
                });
            })
            .ToArray();
    }
}
