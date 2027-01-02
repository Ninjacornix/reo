using System.Buffers.Binary;
using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;
public sealed class ExecutableStringReplacement {
    public string Address { get; set; } = "";
    public int MaxBytes { get; set; }
    public bool UsePadding { get; set; }
    public string BaseSha256 { get; set; } = "";
    public string? Text { get; set; }
    public string? BytesHex { get; set; }
}
// A word in the executable's text tables that gets new text, or a new list of message lines.
public sealed class ExecutableTextPointer {
    public string Address { get; set; } = "";
    public string Target { get; set; } = ""; // what it points to in the original executable
    public bool Message { get; set; }
    public List<string> LinesHex { get; set; } = new();
}
public sealed record ExecutableTexts(List<ExecutableStringReplacement> Strings, List<ExecutableTextPointer> Pointers, List<OverlayText> Overlays);
internal static class ExecutableStrings {
    internal const string Capability = "[EXECUTABLE-STRINGS-1]";
    internal const string PaddingCapability = "[EXECUTABLE-STRINGS-2]";
    internal const string PointerCapability = "[EXECUTABLE-STRINGS-3]";
    const string LanguageLayer = "language";
    internal const string PlanName = "executable-strings.bin";
    internal sealed record Patch(uint Address, byte[] Original, byte[] Replacement, string Pack, int Capacity);
    internal static string RequiredCapability(string plan) {
        using var input = File.OpenRead(plan); Span<byte> magic = stackalloc byte[8];
        input.ReadExactly(magic); return magic.SequenceEqual("REOSTR3\0"u8) ? PointerCapability :
            magic.SequenceEqual("REOSTR2\0"u8) ? PaddingCapability : Capability;
    }
    static void Require(bool value, string message) { if (!value) throw new IOException(message); }
    internal static uint Address(string value) {
        Require(value != null && Regex.IsMatch(value, @"\A(?:0x)?[0-9a-fA-F]{1,8}\z"), "Invalid executable string address.");
        return uint.Parse(value!.StartsWith("0x") ? value[2..] : value, NumberStyles.HexNumber, CultureInfo.InvariantCulture);
    }
    internal static void ValidateManifest(List<ExecutableStringReplacement> strings) {
        Require(strings != null && strings.Count <= 4096, "Too many executable string replacements.");
        var seen = new HashSet<uint>();
        foreach (var value in strings!) {
            Require(value != null, "Null executable string replacement.");
            Require(seen.Add(Address(value!.Address)), "Duplicate executable string address.");
            Require(value.MaxBytes is > 0 and <= 65535 && value.BaseSha256 != null && Regex.IsMatch(value.BaseSha256, @"\A[0-9a-fA-F]{64}\z"), "Invalid original string identity or byte budget.");
            Require((value.Text == null) != (value.BytesHex == null), "A string replacement needs either text or bytesHex.");
            Require(value.Text == null || (value.Text.Length <= 65535 && !value.Text.Contains('\0')), "Invalid executable string text.");
            Require(value.BytesHex == null || Regex.IsMatch(value.BytesHex, @"\A(?:[0-9a-fA-F]{2})*\z") && value.BytesHex.Length <= value.MaxBytes * 2,
                "Invalid encoded string bytes.");
        }
    }
    internal static void ValidatePointers(List<ExecutableTextPointer> pointers) {
        Require(pointers != null && pointers.Count <= 4096, "Too many executable text pointers.");
        var seen = new HashSet<uint>();
        foreach (var value in pointers!) {
            Require(value is { LinesHex.Count: > 0 and <= 16 } && (value.Message || value.LinesHex.Count == 1), "Invalid executable text lines.");
            Require(Address(value!.Target) != 0 && seen.Add(Address(value.Address)), "Duplicate executable text pointer.");
            Require(value.LinesHex.All(line => line != null && Regex.IsMatch(line, @"\A(?:[0-9a-fA-F]{2}){0,1024}\z")), "Invalid encoded text bytes.");
        }
    }
    // Messages use their own one-letter codes (%s, %r, %t), which a translation may move to another line.
    internal static bool SameCodes(IEnumerable<string> original, IEnumerable<string> translated, bool message) {
        string format = message ? "%[A-Za-z]" : @"%(?:\d+\$)?[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|ll|[hlLjzt])?[diuoxXfFeEgGaAcspn%]";
        string before = string.Join('\n', original), after = string.Join('\n', translated);
        return new[] { @"<[^>\r\n]+>", format }.All(pattern => Tokens(before, pattern).SequenceEqual(Tokens(after, pattern)));
    }
    // A pack that replaces any of the original lines wins over the language's text for that pointer.
    internal static List<ExecutableTextPointer> Unowned(IReadOnlyList<ExecutableTextPointer> pointers, List<AssetPakManifest> packs, string elf) {
        var owned = packs.Where(p => p.Id != LanguageLayer).SelectMany(p => p.Strings).Select(s => Address(s.Address)).ToHashSet();
        if (owned.Count == 0 || pointers.Count == 0) return [.. pointers];
        byte[] image = File.ReadAllBytes(elf);
        uint Word(uint address) => BinaryPrimitives.ReadUInt32LittleEndian(image.AsSpan((int)(address - 0x100000 + 0x200), 4));
        IEnumerable<uint> Originals(ExecutableTextPointer value) {
            uint target = Address(value.Target);
            if (!value.Message) { yield return target; yield break; }
            for (; Word(target) is not 0 and var line; target += 4) yield return line;
        }
        return pointers.Where(value => !Originals(value).Any(owned.Contains)).ToList();
    }
    static string[] Tokens(string value, string pattern) => Regex.Matches(value, pattern).Select(m => m.Value).ToArray();
    internal static List<Patch> Build(IEnumerable<AssetPakManifest> packs, ElfStringReferences.Reference reference, CancellationToken cancel = default) {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        var encoding = Encoding.GetEncoding(932, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback);
        var entries = reference.Entries.ToDictionary(e => Address(e.Address)); var owners = new Dictionary<uint, string>();
        var result = new List<Patch>(); long total = 0;
        foreach (var pack in packs) {
            ValidateManifest(pack.Strings);
            foreach (var value in pack.Strings) {
                cancel.ThrowIfCancellationRequested(); uint address = Address(value.Address);
                Require(entries.TryGetValue(address, out var original), "String target is outside the verified executable catalogue: " + value.Address);
                Require((value.UsePadding ? value.MaxBytes >= original!.MaxBytes && value.MaxBytes <= original.PaddingMaxBytes
                                          : original!.MaxBytes == value.MaxBytes) && original.OriginalSha256.Equals(value.BaseSha256, StringComparison.OrdinalIgnoreCase),
                        "Original executable string identity or verified padding budget differs: " + value.Address);
                Require(!owners.TryGetValue(address, out var owner), $"Pack {pack.Name} conflicts with {owner} at string {value.Address}."); owners.Add(address, pack.Name);
                byte[] bytes;
                try { bytes = value.Text != null ? encoding.GetBytes(value.Text) : Convert.FromHexString(value.BytesHex!); }
                catch (EncoderFallbackException e) { throw new IOException("Translation cannot be encoded as CP932; use verified font byte mappings via bytesHex.", e); }
                Require(bytes.Length <= value.MaxBytes && !bytes.Contains((byte)0), "Translation exceeds its original encoded byte budget or contains NUL: " + value.Address);
                string decoded;
                try { decoded = encoding.GetString(bytes); } catch (DecoderFallbackException e) { throw new IOException("Invalid CP932 translation byte sequence.", e); }
                Require(original.ControlTokens.SequenceEqual(Tokens(decoded, @"<[^>\r\n]+>")) && original.FormatTokens.SequenceEqual(Tokens(decoded,
                    @"%(?:\d+\$)?[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|ll|[hlLjzt])?[diuoxXfFeEgGaAcspn%]")), "Translation must preserve formatting tags and printf arguments: " + value.Address);
                var raw = Convert.FromHexString(original.OriginalBytesHex);
                if (raw.AsSpan().SequenceEqual(bytes)) continue;
                total += value.MaxBytes + bytes.Length; Require(total <= 1024 * 1024 && result.Count < 4096, "Executable string plan exceeds limits.");
                result.Add(new(address, raw, bytes, pack.Id, value.MaxBytes));
            }
        }
        return result;
    }
    // The game language is the base layer: an enabled pack that replaces the same string wins.
    internal static List<AssetPakManifest> WithLanguage(List<AssetPakManifest> packs, ImportedLanguage? language) {
        var owned = packs.SelectMany(p => p.Strings).Select(s => Address(s.Address)).ToHashSet();
        var layer = (language?.Strings ?? []).Where(s => !owned.Contains(Address(s.Address))).ToList();
        return layer.Count == 0 ? packs : [.. packs, new() { Id = LanguageLayer, Name = "Game language", Strings = layer }];
    }
    internal static void Prepare(List<AssetPakManifest> packs, string elf, string game, string session, CancellationToken cancel,
                                 IReadOnlyList<ExecutableTextPointer>? texts = null) {
        var pointers = Unowned(texts ?? [], packs, elf);
        if (!packs.Any(p => p.Strings.Count > 0) && pointers.Count == 0) return;
        var patches = Build(packs, ElfStringReferences.ReadReplaceable(elf, game, cancel), cancel);
        if (patches.Count == 0 && pointers.Count == 0) return;
        Directory.CreateDirectory(session);
        bool padded = pointers.Count > 0 || patches.Any(p => p.Capacity > p.Original.Length);
        using (var output = new BinaryWriter(File.Create(Path.Combine(session, PlanName)))) {
            output.Write(Encoding.ASCII.GetBytes(pointers.Count > 0 ? "REOSTR3\0" : padded ? "REOSTR2\0" : "REOSTR1\0")); output.Write(game == "file1" ? 1u : 2u);
            output.Write(Convert.FromHexString(DiscImport.ExpectedElf(game))); output.Write((uint)patches.Count);
            foreach (var patch in patches.OrderBy(p => p.Address)) {
                output.Write(patch.Address); output.Write((uint)patch.Original.Length);
                if (padded) output.Write((uint)patch.Capacity);
                output.Write((uint)patch.Replacement.Length);
                output.Write(patch.Original); output.Write((byte)0); output.Write(patch.Replacement);
            }
            if (pointers.Count > 0) output.Write((uint)pointers.Count);
            foreach (var pointer in pointers) {
                output.Write(Address(pointer.Address)); output.Write(Address(pointer.Target));
                output.Write(pointer.Message ? (uint)pointer.LinesHex.Count : 0u);
                foreach (byte[] line in pointer.LinesHex.Select(Convert.FromHexString)) { output.Write((uint)line.Length); output.Write(line); }
            }
        }
        File.WriteAllText(Path.Combine(session, "executable-strings.json"), JsonSerializer.Serialize(new { format = 1, game,
            replace = patches.Select(p => new { address = $"0x{p.Address:X8}", originalBytes = p.Original.Length, maxBytes = p.Capacity,
                usePadding = p.Capacity > p.Original.Length, bytesHex = Convert.ToHexString(p.Replacement).ToLowerInvariant(), pack = p.Pack }), pointers },
            new JsonSerializerOptions { WriteIndented = true }));
    }
}
