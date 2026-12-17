using System.Buffers.Binary;
using System.Diagnostics;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;

namespace Outbreak.Launcher;

// Player-requested bug captures (issue #128): one key press or pad chord writes
// a screenshot of the game window and a copy of the running session's logs to
// <storage>/captures/<timestamp>/, so a bug seen while moving can be reported.
// Read-only: the game process is not touched beyond reading its window pixels.
public static class DiagnosticCapture {
    public const int HotkeyKey = 0x7B; // F12
    public const ushort ChordButtons = 0x40 | 0x80; // L3 + R3 (Z + X on the default keyboard layout)
    public static string Folder => Path.Combine(Settings.Home, "captures");

    // Edge detection shared by the key and the chord; holding does not repeat.
    public sealed class Trigger {
        bool held;
        public bool Pressed(bool keyDown, ushort buttons) {
            bool down = keyDown || (buttons & ChordButtons) == ChordButtons;
            bool fire = down && !held;
            held = down;
            return fire;
        }
    }

    public sealed record Result(string Folder, bool Screenshot, int Logs, string? Problem);

    public static string NewFolder(DateTime now) {
        string name = now.ToString("yyyyMMdd-HHmmss-fff");
        string path = Path.Combine(Folder, name);
        for (int i = 2; Directory.Exists(path); ++i) path = Path.Combine(Folder, name + "-" + i);
        Directory.CreateDirectory(path);
        return path;
    }

    // Copies every file of the session folder (stderr.log, stdout.log, traces);
    // the game keeps writing them, so open with shared read/write access.
    public static int CopyLogs(string? sessionLogs, string target) {
        if (sessionLogs == null || !Directory.Exists(sessionLogs)) return 0;
        int copied = 0;
        foreach (string file in Directory.EnumerateFiles(sessionLogs)) {
            try {
                using var source = new FileStream(file, FileMode.Open, FileAccess.Read,
                                                  FileShare.ReadWrite | FileShare.Delete);
                if (source.Length > 256L * 1024 * 1024) continue; // keep captures small
                using var output = File.Create(Path.Combine(target, Path.GetFileName(file)));
                source.CopyTo(output);
                ++copied;
            } catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
        }
        return copied;
    }

    public static Result Capture(Process? game, string? sessionLogs, string summary) {
        string folder = NewFolder(DateTime.Now);
        string? problem = null;
        bool shot = false;
        try {
            if (game is { HasExited: false } && OperatingSystem.IsWindows() &&
                CaptureWindow(game) is { } image) {
                File.WriteAllBytes(Path.Combine(folder, "screenshot.png"),
                                   Png(image.Width, image.Height, image.Bgra));
                shot = true;
            } else
                problem = "The game window could not be captured.";
        } catch (Exception error) when (error is IOException or UnauthorizedAccessException or
                                                 InvalidOperationException or ExternalException) {
            problem = "Screenshot failed: " + error.Message;
        }
        int logs = CopyLogs(sessionLogs, folder);
        File.WriteAllText(Path.Combine(folder, "capture.txt"),
                          summary + Environment.NewLine + "Captured: " + DateTime.Now.ToString("O") +
                          Environment.NewLine + "Session logs: " + (sessionLogs ?? "none") +
                          (problem == null ? "" : Environment.NewLine + problem) + Environment.NewLine,
                          new UTF8Encoding(false));
        return new(folder, shot, logs, problem);
    }

    // 8-bit RGBA PNG from top-down BGRA pixels (alpha forced opaque).
    public static byte[] Png(int width, int height, ReadOnlySpan<byte> bgra) {
        if (width <= 0 || height <= 0 || bgra.Length < (long)width * height * 4)
            throw new ArgumentException("Pixel buffer does not match the image size.");
        var raw = new byte[(width * 4 + 1) * height];
        for (int y = 0, o = 0; y < height; ++y) {
            raw[o++] = 0; // filter: none
            var row = bgra.Slice(y * width * 4, width * 4);
            for (int x = 0; x < width * 4; x += 4) {
                raw[o++] = row[x + 2]; raw[o++] = row[x + 1]; raw[o++] = row[x]; raw[o++] = 255;
            }
        }
        using var png = new MemoryStream();
        png.Write(new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A });
        var header = new byte[13];
        BinaryPrimitives.WriteInt32BigEndian(header, width);
        BinaryPrimitives.WriteInt32BigEndian(header.AsSpan(4), height);
        header[8] = 8; header[9] = 6; // 8-bit RGBA
        Chunk(png, "IHDR", header);
        using (var compressed = new MemoryStream()) {
            using (var zlib = new ZLibStream(compressed, CompressionLevel.Fastest, true)) zlib.Write(raw);
            Chunk(png, "IDAT", compressed.ToArray());
        }
        Chunk(png, "IEND", Array.Empty<byte>());
        return png.ToArray();
    }

    static void Chunk(Stream png, string type, byte[] data) {
        var length = new byte[4];
        BinaryPrimitives.WriteInt32BigEndian(length, data.Length);
        png.Write(length);
        byte[] name = Encoding.ASCII.GetBytes(type);
        png.Write(name); png.Write(data);
        uint crc = Crc(Crc(0xFFFFFFFFu, name), data) ^ 0xFFFFFFFFu;
        var tail = new byte[4];
        BinaryPrimitives.WriteUInt32BigEndian(tail, crc);
        png.Write(tail);
    }

    static uint Crc(uint crc, byte[] data) {
        foreach (byte value in data) {
            crc ^= value;
            for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320u : 0);
        }
        return crc;
    }

    // The game presents through a DXGI/Vulkan flip swapchain that PrintWindow
    // cannot read; copy what the compositor shows for the client area instead.
    sealed record Image(int Width, int Height, byte[] Bgra);
    static Image? CaptureWindow(Process game) {
        game.Refresh();
        nint window = game.MainWindowHandle;
        if (window == 0 || IsIconic(window) || !GetClientRect(window, out var client)) return null;
        int width = client.Right - client.Left, height = client.Bottom - client.Top;
        if (width <= 0 || height <= 0 || width > 16384 || height > 16384) return null;
        var origin = new Point();
        if (!ClientToScreen(window, ref origin)) return null;
        nint screen = GetDC(0);
        if (screen == 0) return null;
        nint memory = 0, bitmap = 0, previous = 0;
        try {
            memory = CreateCompatibleDC(screen);
            bitmap = CreateCompatibleBitmap(screen, width, height);
            if (memory == 0 || bitmap == 0) return null;
            previous = SelectObject(memory, bitmap);
            if (!BitBlt(memory, 0, 0, width, height, screen, origin.X, origin.Y, 0x00CC0020 | 0x40000000))
                return null;
            SelectObject(memory, previous); previous = 0;
            var info = new BitmapInfoHeader {
                Size = Marshal.SizeOf<BitmapInfoHeader>(), Width = width, Height = -height, Planes = 1,
                BitCount = 32 };
            var pixels = new byte[width * height * 4];
            if (GetDIBits(memory, bitmap, 0, (uint)height, pixels, ref info, 0) != height) return null;
            return new(width, height, pixels);
        } finally {
            if (previous != 0) SelectObject(memory, previous);
            if (bitmap != 0) DeleteObject(bitmap);
            if (memory != 0) DeleteDC(memory);
            ReleaseDC(0, screen);
        }
    }

    [StructLayout(LayoutKind.Sequential)] struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] struct Point { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)]
    struct BitmapInfoHeader {
        public int Size, Width, Height; public short Planes, BitCount;
        public int Compression, SizeImage, XPelsPerMeter, YPelsPerMeter, ClrUsed, ClrImportant;
    }
    [DllImport("user32")] static extern bool IsIconic(nint window);
    [DllImport("user32")] static extern bool GetClientRect(nint window, out Rect rect);
    [DllImport("user32")] static extern bool ClientToScreen(nint window, ref Point point);
    [DllImport("user32")] static extern nint GetDC(nint window);
    [DllImport("user32")] static extern int ReleaseDC(nint window, nint dc);
    [DllImport("gdi32")] static extern nint CreateCompatibleDC(nint dc);
    [DllImport("gdi32")] static extern nint CreateCompatibleBitmap(nint dc, int width, int height);
    [DllImport("gdi32")] static extern nint SelectObject(nint dc, nint value);
    [DllImport("gdi32")] static extern bool BitBlt(nint target, int x, int y, int width, int height,
                                                   nint source, int sourceX, int sourceY, uint operation);
    [DllImport("gdi32")] static extern int GetDIBits(nint dc, nint bitmap, uint start, uint lines,
                                                     byte[] bits, ref BitmapInfoHeader info, uint usage);
    [DllImport("gdi32")] static extern bool DeleteObject(nint value);
    [DllImport("gdi32")] static extern bool DeleteDC(nint dc);
}
