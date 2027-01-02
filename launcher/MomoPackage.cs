using System.Buffers.Binary;
using System.IO;

namespace Outbreak.Launcher;

// "MOMO", a count, an (offset, size) pair per member and the members, each aligned to 64 bytes.
internal static class MomoPackage {
    const int Table = 8, Alignment = 64;
    const byte Padding = 0xFF;

    internal static (int Start, int Size) Member(byte[] data, int index) {
        Require(data.Length >= Table && data.AsSpan(0, 4).SequenceEqual("MOMO"u8));
        int count = Count(data);
        Require(count >= 0 && index < count && Table + 8L * count <= data.Length);
        uint start = U32(data, Table + 8 * index), size = U32(data, Table + 4 + 8 * index);
        Require((long)start + size <= data.Length);
        return ((int)start, (int)size);
    }

    // The other members keep their bytes; the ones after this one move when its size changes.
    internal static byte[] Replace(byte[] data, int index, byte[] member) {
        var (start, size) = Member(data, index);
        int end = Math.Min(start + Align(size), data.Length), room = Align(member.Length),
            moved = room - (end - start);
        byte[] result = [..data.AsSpan(0, start), ..member,
                         ..Enumerable.Repeat(Padding, room - member.Length), ..data.AsSpan(end)];
        Write(result, Table + 4 + 8 * index, member.Length);
        for (int next = index + 1; next < Count(data); next++) {
            int at = Member(data, next).Start;
            Require(at >= end);
            Write(result, Table + 8 * next, at + moved);
        }
        return result;
    }

    internal static int Count(byte[] data) => (int)Math.Min(U32(data, 4), int.MaxValue);
    static int Align(int size) => (size + Alignment - 1) / Alignment * Alignment;
    static uint U32(byte[] data, int at) =>
        BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at));
    static void Write(byte[] data, int at, int value) =>
        BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(at), value);
    static void Require(bool condition) {
        if (!condition)
            throw new InvalidDataException(
                "A game item package is damaged or has an unsupported layout.");
    }
}
