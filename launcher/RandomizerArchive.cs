using System.Buffers.Binary;
using System.IO;
using System.Text;

namespace Outbreak.Launcher;

internal static class RandomizerArchive {
    internal readonly record struct Member(string Name, long Offset, long Size);

    internal static Dictionary<string, Member> Directory(Stream archive, Member container,
        Func<string, bool> include, StringComparer comparer) {
        if (container.Offset < 0 || container.Size < 16 || container.Offset > archive.Length - container.Size)
            throw new IOException($"Invalid randomizer archive extent: {container.Name}.");
        Span<byte> header = stackalloc byte[8];
        Read(archive, container.Offset, header);
        uint count = BinaryPrimitives.ReadUInt32LittleEndian(header[4..]);
        long tableEnd = 16 + count * 8L;
        if (!header[..4].SequenceEqual("AFS\0"u8) || count is < 1 or > 65536 || tableEnd > container.Size)
            throw new IOException($"Invalid randomizer archive directory: {container.Name}.");
        var table = new byte[checked((int)(tableEnd - header.Length))];
        Read(archive, container.Offset + header.Length, table);
        var nameInfo = table.AsSpan(checked((int)count * 8));
        uint names = BinaryPrimitives.ReadUInt32LittleEndian(nameInfo);
        uint namesSize = BinaryPrimitives.ReadUInt32LittleEndian(nameInfo[4..]);
        if (names < tableEnd || namesSize < count * 48L || names > container.Size - namesSize)
            throw new IOException($"Invalid randomizer archive name table: {container.Name}.");

        var result = new Dictionary<string, Member>(comparer);
        Span<byte> rawName = stackalloc byte[32];
        for (int i = 0; i < count; ++i) {
            Read(archive, container.Offset + names + i * 48L, rawName);
            string name = Encoding.ASCII.GetString(rawName).TrimEnd('\0', ' ');
            if (!include(name)) continue;
            var entry = table.AsSpan(i * 8, 8);
            uint offset = BinaryPrimitives.ReadUInt32LittleEndian(entry);
            uint size = BinaryPrimitives.ReadUInt32LittleEndian(entry[4..]);
            if (offset < tableEnd || size == 0 || offset > container.Size - size)
                throw new IOException($"Randomizer member {name} lies outside {container.Name}. Verify or reimport the selected disc.");
            if (!result.TryAdd(name, new(name, container.Offset + offset, size)))
                throw new IOException($"Duplicate randomizer member {name} in {container.Name}.");
        }
        return result;
    }

    internal static Member Required(Dictionary<string, Member> directory, string archive, string member) =>
        directory.TryGetValue(member, out var entry) ? entry :
            throw new IOException($"Missing randomizer member {member} in {archive}. Verify or reimport the selected disc.");

    internal static byte[] Read(Stream archive, Member member, int maximum) {
        if (member.Size > maximum) throw new IOException($"Randomizer member {member.Name} is too large.");
        var data = new byte[checked((int)member.Size)];
        Read(archive, member.Offset, data);
        return data;
    }

    static void Read(Stream archive, long offset, Span<byte> destination) {
        archive.Position = offset;
        archive.ReadExactly(destination);
    }
}
