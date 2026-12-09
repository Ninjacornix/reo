using System.Buffers.Binary;
using System.IO.Compression;

namespace Outbreak.Launcher;

internal static class DiagnosticCaptureTests {
    internal static void Run(Action<bool, string> check) {
        var trigger = new DiagnosticCapture.Trigger();
        check(!trigger.Pressed(false, 0x40) && trigger.Pressed(false, 0xC0) && !trigger.Pressed(false, 0xC0) &&
              !trigger.Pressed(false, 0) && trigger.Pressed(true, 0) && !trigger.Pressed(true, 0xC0),
              "Bug capture fires once per F12 press or L3+R3 chord, not on L3 alone or while held");

        byte[] bgra = { 1, 2, 3, 0, 10, 20, 30, 0, 40, 50, 60, 0, 70, 80, 90, 0, 100, 110, 120, 0, 130, 140, 150, 0 };
        byte[] png = DiagnosticCapture.Png(3, 2, bgra);
        bool signature = png.AsSpan(0, 8).SequenceEqual(new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A });
        int idat = png.AsSpan().IndexOf("IDAT"u8);
        int length = BinaryPrimitives.ReadInt32BigEndian(png.AsSpan(idat - 4));
        using var inflated = new MemoryStream();
        using (var zlib = new ZLibStream(new MemoryStream(png, idat + 4, length), CompressionMode.Decompress))
            zlib.CopyTo(inflated);
        byte[] rows = inflated.ToArray();
        check(signature && BinaryPrimitives.ReadInt32BigEndian(png.AsSpan(16)) == 3 &&
              BinaryPrimitives.ReadInt32BigEndian(png.AsSpan(20)) == 2 && rows.Length == 2 * (1 + 12) &&
              rows[0] == 0 && rows[1] == 3 && rows[2] == 2 && rows[3] == 1 && rows[4] == 255 &&
              rows[13] == 0 && rows[14] == 90 && rows[25] == 255 && png.AsSpan(png.Length - 8, 4).SequenceEqual("IEND"u8),
              "Bug capture PNG stores BGRA rows as opaque RGBA");

        string root = Path.Combine(Path.GetTempPath(), "reo-capture-test-" + Guid.NewGuid().ToString("N"));
        string session = Path.Combine(root, "session"), target = Path.Combine(root, "capture");
        Directory.CreateDirectory(session); Directory.CreateDirectory(target);
        try {
            using (var writer = new StreamWriter(new FileStream(Path.Combine(session, "stderr.log"), FileMode.Create,
                                                                FileAccess.Write, FileShare.Read)) { AutoFlush = true }) {
                writer.Write("still running");
                File.WriteAllText(Path.Combine(session, "stdout.log"), "out");
                int copied = DiagnosticCapture.CopyLogs(session, target);
                check(copied == 2 && File.ReadAllText(Path.Combine(target, "stderr.log")) == "still running",
                      "Bug capture copies session logs the game still has open");
            }
            check(DiagnosticCapture.CopyLogs(Path.Combine(root, "missing"), target) == 0 &&
                  DiagnosticCapture.CopyLogs(null, target) == 0,
                  "Bug capture without a session folder copies nothing");
        } finally { Directory.Delete(root, true); }
    }
}
