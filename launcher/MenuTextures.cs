using System.IO;

namespace Outbreak.Launcher;

// Textures with words drawn in them. The PAL file replaces the US one as it is, and the sprite tables
// of the code overlays say where each word is (OverlayStrings.cs), so both always go together. The
// title screen is the exception: MenuWords.cs changes only the words of the US file.
internal static class MenuTextures {
    const string Cockpit = "cockpit.tex", Select = "select.tex", Result = "result.tex",
                 Title = "demo_com.tex";
    // The PAL File #1 has the last texture of its results 192 bytes later, and OverlayStrings.cs
    // changes the offset that the game uses.
    const int UsLastResult = 0x45840, PalLastResult = 0x45900;

    internal static bool IsTexture(string path) => Path.GetFileName(path)
                                                        is Cockpit or Select or Result or Title;

    internal static string? Source(string game, string file) => (game, Path.GetFileName(file)) switch {
        ("file1", Cockpit) => "romdata_eur.afs/cockpit_s.tex",
        ("file1", Select) => "romdata_eur.afs/select_s.tex",
        ("file1", Result) => "romdata_eur.afs/result_s.tex",
        ("file1", Title) => "romdata_eur.afs/demo_com_s.tex",
        ("file2", Cockpit) => "romdata_pal.afs/cockpit_spa.tex",
        ("file2", Select) => "romdata_pal.afs/select_spa.tex",
        ("file2", Result) => "romdata_pal.afs/result_spa.tex",
        ("file2", Title) => "romdata_pal.afs/demo_com_spa.tex",
        _ => null
    };

    // The game finds each texture of the file at an offset stored in the executable or in a code
    // overlay, or in its own member of the package.
    internal static byte[] Take(string path, byte[] us, byte[]? pal) {
        if (pal == null)
            throw new InvalidDataException("The PAL disc is missing a Spanish menu texture.");
        if (Path.GetFileName(path) == Title)
            return MenuWords.Draw(us, pal);
        if (!Layout(us)
                 .Select(at => at == UsLastResult ? PalLastResult : at)
                 .SequenceEqual(Layout(pal)))
            throw new InvalidDataException("A PAL menu texture has an unsupported layout.");
        return pal;
    }
    static List<int> Layout(byte[] file) {
        if (file.AsSpan().StartsWith("MOMO"u8))
            return Enumerable.Range(0, MomoPackage.Count(file))
                .Select(index => MomoPackage.Member(file, index))
                .SelectMany(member => Layout(file[member.Start..(member.Start + member.Size)]))
                .ToList();
        // Packed like the overlays.
        byte[] data = OverlayStrings.Expand(file);
        var layout = new List<int>();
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
