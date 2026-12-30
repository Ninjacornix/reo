namespace Outbreak.Launcher;

// The smallest header each system's admission check accepts; never executed.
internal static class NativeGameFixture {
    internal static byte[] Executable() {
        var file = new byte[128];
        if (OperatingSystem.IsLinux()) {
            new byte[] { 0x7f, (byte)'E', (byte)'L', (byte)'F', 2, 1, 1 }.CopyTo(file, 0);
            BitConverter.GetBytes((ushort)62).CopyTo(file, 18);
            return file;
        }
        BitConverter.GetBytes((ushort)0x5a4d).CopyTo(file, 0);
        BitConverter.GetBytes(64).CopyTo(file, 60);
        BitConverter.GetBytes(0x00004550).CopyTo(file, 64);
        BitConverter.GetBytes((ushort)0x8664).CopyTo(file, 68);
        return file;
    }
}
