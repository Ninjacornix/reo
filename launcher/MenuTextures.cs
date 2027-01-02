using System.IO;

namespace Outbreak.Launcher;

// Textures with words drawn in them. The PAL file replaces the US one as it is, and the sprite tables
// of the code overlays say where each word is (OverlayStrings.cs), so both always go together.
internal static class MenuTextures {
    const string Cockpit = "cockpit.tex";

    internal static bool IsTexture(string path) => Path.GetFileName(path) == Cockpit;

    internal static string? Source(string game, string file) => (game, Path.GetFileName(file)) switch {
        ("file1", Cockpit) => "romdata_eur.afs/cockpit_s.tex",
        ("file2", Cockpit) => "romdata_pal.afs/cockpit_spa.tex",
        _ => null
    };

    // The game finds each texture of the file at an offset stored in the executable.
    internal static byte[] Take(byte[] us, byte[]? pal) {
        if (pal == null)
            throw new InvalidDataException("The PAL disc is missing a Spanish menu texture.");
        if (!Layout(us).SequenceEqual(Layout(pal)))
            throw new InvalidDataException("A PAL menu texture has an unsupported layout.");
        return pal;
    }
    static List<int> Layout(byte[] file) {
        // Packed like the overlays.
        byte[] data = OverlayStrings.Expand(file);
        var layout = new List<int> { data.Length };
        for (int at = 0; at <= data.Length - 4; at += 0x10)
            if (data.AsSpan(at, 4).SequenceEqual("TIM2"u8))
                layout.Add(at);
        return layout;
    }

    internal static bool Replaced(ImportedLanguage language, List<InstalledAssetPak> packs,
                                  AssetIndex index) {
        var textures = language.Files.Where(file => IsTexture(file.File))
                           .Select(file => file.Path)
                           .ToHashSet();
        return packs.SelectMany(pack => pack.Manifest!.Replace)
            .Any(asset => textures.Contains(AssetPaks.Resolve(index, asset.Path).Path));
    }
}
