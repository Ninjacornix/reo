using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace Outbreak.Launcher;

// A text of a code overlay (BIN/N.DAT): a table entry (pointer), a text whose address is part of
// the code (text), a number that must match its label (word) or the place of a word drawn in a texture
// (sprite), these two with both values in hexadecimal.
public sealed class OverlayText {
    public uint Overlay { get; set; }
    public string Kind { get; set; } = "";
    public string Address { get; set; } = "";
    public string Target { get; set; } = "";
    public string OriginalHex { get; set; } = "";
    public string TextHex { get; set; } = "";
}

// Menu texts that the US games keep in their code overlays. The PAL editions have them in the
// executable (File #1), in their own menu overlay or in BIN/14.DAT (File #2), in tables with the
// same order, so runs of pointers are paired like in SpanishStrings.cs. Offsets refer to files with
// a known SHA-256 and to the unpacked US overlays, whose texts the game build verifies again.
internal static class OverlayStrings {
    internal const string Capability = "[OVERLAY-STRINGS-1]";
    internal const string PlanName = "overlay-strings.bin";
    internal const string PointerKind = "pointer", TextKind = "text", WordKind = "word",
                          SpriteKind = "sprite";
    // Copies repeats the same PAL run every Stride bytes of the US table.
    internal sealed record Run(int Us, int Pal, int Count, int File = 0, int Copies = 1,
                               int Stride = 0);
    // A text named by the code that the PAL edition has whole.
    internal sealed record Whole(int Us, int Pal);
    // A text with values or spacing of its own: only some words change.
    internal sealed record Words(int Us, bool Pointer, params(string Us, int Pal)[] Pairs);
    // Own wording where the PAL text does not fit what the US game draws or does. The menus draw
    // each title at a place chosen for the length of the US one, and color the answers by position.
    internal sealed record Label(string Text, bool Pointer, params int[] Us);
    internal sealed record Number(int Us, uint Value, uint Replacement);
    // Words of the tables that say where each sprite is in its texture and on the screen.
    internal sealed record Sprites(int Us, int Pal, int Count, int File = 0);
    // Two halfwords of those tables with a value of their own.
    internal sealed record Place(int Us, (int, int) Value, (int, int) Replacement);
    // Pointers below Texts lead to other tables.
    internal sealed record Overlay(string File, uint Id, uint Base, int Texts, Run[] Runs,
                                   Whole[] Whole, Words[] Words, Label[] Labels, Number[] Numbers,
                                   Sprites[] Sprites, Place[] Places);
    internal sealed record PalFile(string Name, string Sha256, uint Base);
    internal sealed record Edition(PalFile[] Files, Overlay[] Overlays);
    const int MaximumSize = 4 * 1024 * 1024;
    const uint Magic = 0x336F574D; // "MWo3"
    const uint MilesPerKilometer = 0x3F1EB852, One = 0x3F800000; // 0.62 and 1

    // A mark the US menus draw between a button and its text, and the PAL ones space differently.
    static readonly Regex Mark = new("\\A *(?:\u0081\u0046|:) ?");
    // ＜heading＞ and 【heading】 in the US text, <heading> and [heading] in the PAL one.
    static readonly Regex UsHeading = new("\\A<c[0-9]>\u0081([\u0083\u0079])"),
                          PalHeading = new(@"\A(<c[0-9]>)[<\[](.*)[>\]](<c0>)\z");

    internal static Edition For(string game) => game switch {
        "file1" => new(
            [
                new("SLES_515.89",
                    "04351cac10215b199c94752b4b45a4207fe9b58cad55e8d38c5687515d5782d3", 0xFFE80),
                new("BIN/1.DAT",
                    "33be9b896ed8e1c830b51a5d36ad3fcc67daa2ff56e62c5d8e1b4125a6fabf07", 0x52C000),
                new("BIN/2.DAT",
                    "70bd77d5870dbdfdd8e06d1d8bd5f69bb80fee03890927525cf039b40979ec10", 0x52C000),
                new("BIN/4.DAT",
                    "d97693b153b8f1894539beeb1e3384cffa0659426009a8dac6f87877c3510b86", 0x710000)
            ],
            [
                new("BIN/1.DAT", 2, 0x570000, 0x20880,
                    [
                        new(0x193E0, 0x1065D0, 5), new(0x19430, 0x1065B0, 7),
                        new(0x1A1B0, 0x106270, 5), new(0x1A1C4, 0x106288, 1),
                        new(0x1A1CC, 0x10628C, 1), new(0x1A1D0, 0x106270, 5),
                        new(0x1A1E4, 0x106288, 2), new(0x1A1F0, 0x106290, 12),
                        new(0x1A224, 0x1062C4, 8), new(0x1A248, 0x1062E8, 19),
                        new(0x1A2C0, 0x106360, 7), new(0x1A2E0, 0x106380, 3),
                        new(0x1A2F0, 0x106390, 19), new(0x1A34C, 0x1063D8, 1),
                        new(0x1F488, 0x105AA8, 3), new(0x1F4A0, 0x105AC0, 44),
                        new(0x20740, 0x1063E0, 2), new(0x20754, 0x1063F4, 2),
                        new(0x20760, 0x106410, 2), new(0x207A0, 0x106400, 4, 0, 2, 0x10),
                        new(0x1D700, 0x20150, 0x421, 1),
                        new(0x1E810, 0x21260, 3, 1, 11, 0x10),
                        new(0x1EA80, 0x212F0, 114, 1), new(0x1EC4C, 0x214BC, 2, 1),
                        new(0x1EC5C, 0x214CC, 3, 1)
                    ],
                    [
                        new(0x20E80, 0x1064A0), new(0x20EA0, 0x1064A4), new(0x20EE0, 0x1064B0),
                        new(0x20F10, 0x1064B8), new(0x20FF0, 0x1064C0), new(0x21030, 0x1064C8),
                        new(0x21050, 0x1064CC), new(0x210C0, 0x1064E4), new(0x210F0, 0x1064F0),
                        new(0x21110, 0x1064F4), new(0x21150, 0x1064FC), new(0x21260, 0x106504),
                        new(0x212A0, 0x106510), new(0x212C0, 0x106514), new(0x212F0, 0x10651C),
                        new(0x213A0, 0x106530), new(0x213C0, 0x106538), new(0x213E0, 0x106540),
                        new(0x21440, 0x106550), new(0x21470, 0x106560), new(0x216A0, 0x1065A0),
                        new(0x21490, 0x106564), new(0x214C0, 0x106568),
                        new(0x214F0, 0x10656C), new(0x21550, 0x10657C), new(0x21580, 0x106580),
                        new(0x215B0, 0x106584), new(0x215E0, 0x106588), new(0x21620, 0x106590),
                        new(0x21650, 0x106594), new(0x21670, 0x106598), new(0x216C0, 0x1065A4),
                        new(0x216F0, 0x1065A8)
                    ],
                    [
                        new(0x1A360, true, ("EASY", 0x106400)),
                        new(0x1A368, true, ("HARD", 0x106408)),
                        new(0x1A36C, true, ("VERY HARD", 0x10640C)),
                        new(0x20EC0, false, ("hours", 0x1064A8), ("minutes", 0x1064AC)),
                        new(0x20EF8, false, ("points", 0x1064B4)),
                        new(0x20FB0, false, ("OTHERS", 0x1064BC)),
                        new(0x21018, false, ("miles", 0x1064C4)),
                        new(0x21070, false, ("FINE     ", 0x1064D0)),
                        new(0x21080, false, ("CAUTION  ", 0x1064D4)),
                        new(0x21090, false, ("DANGER   ", 0x1064D8)),
                        new(0x210A0, false, ("POISON   ", 0x1064DC)),
                        new(0x210B0, false, ("BLEED    ", 0x1064E0)),
                        new(0x21130, false, ("times", 0x1064F8)),
                        new(0x211A0, false, ("times", 0x1064F8)),
                        new(0x211E0, false, ("times", 0x1064F8)),
                        new(0x21220, false, ("times", 0x1064F8), ("OTHERS", 0x106500)),
                        new(0x212E0, false, ("times", 0x106518)),
                        new(0x21320, false, ("melee      ", 0x106520)),
                        new(0x21340, false, ("firearms   ", 0x106524)),
                        new(0x21360, false, ("no weapons ", 0x106528)),
                        new(0x21380, false, ("others     ", 0x10652C)),
                        new(0x21400, false, ("items given     ", 0x106548), ("times", 0x106544)),
                        new(0x21420, false, ("items received  ", 0x10654C), ("times", 0x106544)),
                        new(0x21600, false, ("points", 0x10658C))
                    ],
                    [
                        // The PAL edition leaves these lines out, but the US game does delete it.
                        new("Nota: al reiniciar se borrarán los datos", true, 0x20748),
                        new("temporales. (Aunque elijas NO, los datos", true, 0x2074C),
                        new("temporales también se borrarán).", true, 0x20750),
                        // The US menu draws the buttons in the gaps.
                        new("Pulsa   o    para parar la pista.", true, 0x1EC48),
                        new(" LUCHA", true, 0x193E4),
                        new("%s %s  %4d horas%2d min.%2d seg.", false, 0x21520),
                        new(" SÍ", false, 0x24008), new(" SÍ/", false, 0x24018),
                        new(" CONFIGURAR MANDO", true, 0x1A1B4, 0x1A1D4, 0x1A218),
                        new("CONFIG. SONIDO", true, 0x1A1B8, 0x1A1D8, 0x1A2F0),
                        new(" AJUSTAR BRILLO", true, 0x1A1BC, 0x1A1DC, 0x1A2C0),
                        new("AJUS. PANTALLA", true, 0x1A1C0, 0x1A1E0, 0x1A2E0),
                        new("GUARDADO", true, 0x1A1C4, 0x1A1E4, 0x1A320)
                    ],
                    [new(0x21B50, MilesPerKilometer, One)],
                    // Scenario, character and difficulty selection.
                    [new(0x1F61C, 0x21E6C, 1060, 1)],
                    [
                        TypeHelp(0x1FD44),
                        // Title screen: the words that MenuWords.cs puts in its texture.
                        ..Title(0x1F240, (256, 256, 128, 20, 0, 432), (286, 256, 68, 20, 0, 432)),
                        ..Title(0x1F254, (244, 280, 152, 20, 0, 452), (250, 280, 140, 20, 0, 452)),
                        ..Title(0x1F268, (252, 304, 136, 20, 256, 456), (261, 304, 118, 20, 256, 456)),
                        ..Title(0x1F27C, (236, 328, 168, 20, 256, 384), (226, 328, 188, 20, 256, 384)),
                        ..Title(0x1F290, (278, 352, 84, 20, 156, 452), (270, 352, 100, 20, 156, 452)),
                        ..Title(0x1F2B8, (270, 280, 108, 20, 256, 476), (263, 280, 114, 20, 256, 434)),
                        ..Title(0x1F2CC, (280, 304, 88, 20, 364, 476), (277, 304, 86, 20, 364, 476)),
                        ..Title(0x1F2F4, (212, 320, 220, 20, 0, 492), (201, 320, 238, 20, 0, 492), 19)
                    ]),
                new("BIN/2.DAT", 3, 0x570000, 0x198540,
                    [
                        new(0x19D4D8, 0x1061C4, 1), new(0x1C3AB0, 0x106450, 8),
                        new(0x1C3B10, 0x106438, 3), new(0x1C4490, 0x106420, 5),
                        new(0x1C44D0, 0x106490, 2)
                    ],
                    [
                        new(0x1D2BC8, 0x106498), new(0x1D2CD0, 0x10648C), new(0x1D2CE0, 0x106474),
                        new(0x1D2CE8, 0x106478), new(0x1D2CF0, 0x10647C), new(0x1D2CF8, 0x106480),
                        new(0x1D2D08, 0x106484), new(0x1D2D20, 0x106488)
                    ],
                    [
                        new(0x1D2CC8, false, ("TYPE", 0x106470)),
                        new(0x1CF600, false, ("RANK", 0x1061C0)),
                        new(0x1CF710, false, ("COMPLETION RATIO     ", 0x1061C8))
                    ],
                    [
                        new("Tienes \"<c2>%s<c7>\".", false, 0x1D2A30),
                        new(" SÍ", false, 0x1D2E10), new(" SÍ/", false, 0x1D2E20),
                        new(" SÍ/NO", true, 0x1C44A0)
                    ],
                    [],
                    [
                        new(0x1C2B40, 0x1C64E0, 284, 2), new(0x1C3074, 0x1C6A14, 6, 2),
                        new(0x1C344C, 0x1C6E2C, 12, 2), new(0x1C3524, 0x1C6F04, 31, 2),
                        // Results of the online mode, which the PAL edition does not have: the words
                        // of the other results, their titles and help, and the last texture.
                        new(0x19CBB0, 0x1A5C0, 219, 3), new(0x19CFB8, 0x1A9C8, 3, 3),
                        new(0x19D190, 0x1AB60, 15, 3), new(0x19D46C, 0x1B1A4, 5, 3),
                        new(0x19DC1C, 0x1AE8C, 5, 3), new(0x19DEE4, 0x1B1A4, 5, 3),
                        new(0x19DF84, 0x1B394, 1, 3)
                    ],
                    [
                        ..Tabs(0x1C30AC),
                        // PAUSE and OPTIONS as in File #2: the PAL File #1 draws part of the glow of
                        // one behind the other menus, and an empty place for the other one.
                        new(0x1C2F44, (0x3028, 0x1010), (0x3030, 0x1006)),
                        new(0x1C2FAC, (0xE080, 0x1038), (0xC070, 0x1048)),
                        // "COMPLETION RATIO", without the "%" that follows it in the PAL texture.
                        new(0x19CC00, (164, 24), (196, 24)),
                        ..ResultButtons(0x19CBB0), ..Exit(0x19D670, 400), ..Exit(0x19D690, 400)
                    ]),
                // The character selection of the online mode repeats rows of the other one.
                new("BIN/3.DAT", 4, 0x570000, 0, [], [], [], [], [],
                    [new(0xA3C3C, 0x2254C, 35, 1), new(0xA3E94, 0x227A4, 5, 1)],
                    [TypeHelp(0xA3C84)]),
                new("BIN/9.DAT", 9, 0x810000, 0x189C0, [new(0x1AAE0, 0x1061C4, 1)], [],
                    [
                        new(0x1B960, false, ("RANK", 0x1061C0)),
                        new(0x1B9E0, false, ("COMPLETION RATIO     ", 0x1061C8))
                    ],
                    [], [],
                    [
                        // Results. All but "SP ITEM", which the PAL edition leaves empty.
                        new(0x1A540, 0x1A5C0, 219, 3), new(0x1A8B8, 0x1A938, 96, 3),
                        new(0x1AAF0, 0x1AB60, 15, 3), new(0x1AE00, 0x1AE80, 8, 3),
                        new(0x1B124, 0x1B1A4, 5, 3), new(0x1B2B0, 0x1B330, 2, 3),
                        new(0x1B2D4, 0x1B394, 1, 3)
                    ],
                    [
                        ..ResultButtons(0x1A540), ..Exit(0x1AB40, 401),
                        // "YOU DIED" and "ATTENTION!", which the PAL edition does not center.
                        new(0x1A9F8, (144, 32), (148, 32)), new(0x1AE00, (212, 72), (209, 72)),
                        new(0x1AE04, (216, 48), (222, 48)), new(0x1AA1C, (176, 32), (128, 32)),
                        new(0x1B2A4, (232, 96), (256, 96)), new(0x1B2A8, (176, 32), (128, 32))
                    ])
            ]),
        "file2" => new(
            [
                new("BIN/14.DAT",
                    "623b46b0c89983003c1338b6be1f29260b7b1d2cd8dc9b3565146e5c3bf7e2bd", 0x875A00),
                new("BIN/2.DAT",
                    "14441b4259ba482d7362b3cf22cbdffaa93e374979c2ae2ac43616e0a0d2bbb6", 0x5AC300),
                new("BIN/1.DAT",
                    "07c150ec67d9b8ad45fc7bd285b8b85053bb5774915304aff3d2dac8362cd89c", 0x5AC300),
                new("BIN/8.DAT",
                    "cc261daa3a56258a7a8f050ad60e7e2aadcf572b425f95e9b756200eede33ffb", 0x7DBA00)
            ],
            [
                new("BIN/1.DAT", 2, 0x58D000, 0x29BC8,
                    [
                        new(0x260D0, 0x6EB0, 10), new(0x260FC, 0x6EDC, 8),
                        new(0x26120, 0x6F60, 5), new(0x26140, 0x6F80, 6), new(0x26160, 0x6FC0, 7)
                    ],
                    [], [], [
                        // Drawn on the same line as the next one.
                        new("Al reproducir,", true, 0x260F4),
                        new("usa   o    para parar.", true, 0x260F8),
                        new("   Al reproducir,", true, 0x26118),
                        new(": Ant./Siguiente", true, 0x26120, 0x26140),
                        new("Cambiar categ.", true, 0x2610C), new("Elegir", true, 0x26110),
                        new("Atrás", true, 0x26114)
                    ], [],
                    [
                        // All but the title of the event list, which the PAL edition leaves empty.
                        new(0x269C8, 0x267E8, 270, 2), new(0x26E14, 0x26C34, 475, 2),
                        new(0x27594, 0x273B4, 415, 2)
                    ], [
                        TypeHelp(0x27118),
                        // Title screen.
                        ..Title(0x26624, (244, 276, 152, 20, 0, 452), (247, 276, 146, 20, 0, 452)),
                        ..Title(0x26638, (252, 296, 136, 20, 256, 456), (259, 296, 122, 20, 256, 456)),
                        ..Title(0x2664C, (236, 316, 168, 20, 256, 384), (223, 316, 193, 20, 256, 384)),
                        ..Title(0x26660, (278, 336, 84, 20, 156, 452), (268, 336, 104, 20, 152, 452)),
                        ..Title(0x26688, (264, 256, 112, 20, 256, 476), (237, 256, 165, 20, 256, 476)),
                        ..Title(0x2669C, (260, 276, 108, 20, 368, 476), (260, 276, 119, 20, 256, 434)),
                        ..Title(0x266B0, (244, 316, 152, 20, 0, 472), (226, 317, 187, 17, 0, 384)),
                        ..Title(0x266C4, (212, 320, 220, 20, 0, 492), (250, 320, 140, 20, 0, 492), 19),
                        ..Title(0x266D8, (252, 276, 136, 20, 256, 456), (259, 276, 122, 20, 256, 456)),
                        ..Title(0x266EC, (244, 296, 152, 20, 0, 472), (226, 297, 187, 17, 0, 384))
                    ]),
                new("BIN/2.DAT", 3, 0x58D000, 0x1D67C0, [], [new(0x217778, 0xA60)], [], [], [],
                    [
                        // All but the cross and the circle, which trade their numbers in the PAL
                        // File #2 and are at the same place in both textures.
                        new(0x200EF0, 0x2059B0, 46, 1), new(0x200FB8, 0x205A78, 234, 1),
                        new(0x201424, 0x205F24, 6, 1),
                        new(0x2018D4, 0x206454, 31, 1),
                        // Results of the online mode.
                        new(0x1DC150, 0x1DF3D0, 303, 1), new(0x1DC624, 0x1DF8A4, 9, 1),
                        new(0x1DC730, 0x1DF9C0, 593, 1), new(0x1DD2C0, 0x1E0590, 6, 1)
                    ],
                    [
                        ..Tabs(0x20145C),
                        // The PAL table has one more sprite, the frame of the health and status. It
                        // takes the place of one that the PAL edition does not draw.
                        new(0x1DC4A8, (41, 80), (160, 0)), new(0x1DC4AC, (20, 16), (96, 48)),
                        new(0x1DCD14, (121, 0), (71, 0)),
                        // The PAL edition draws the frame of the special items in six pieces.
                        new(0x1DCE84, (176, 20), (216, 20)), new(0x1DCE90, (176, 19), (216, 19)),
                        new(0x1DCA90, (455, 400), (432, 400)), new(0x1DCA94, (112, 24), (160, 24)),
                        new(0x1DCAB0, (455, 400), (432, 400)), new(0x1DCAB4, (112, 24), (160, 24)),
                        // "BEST!" stays clear of the points.
                        new(0x1DC910, (520, 232), (520, 232)),
                        // "ATTENTION!" and its button, as in the other results.
                        new(0x1DD444, (232, 96), (160, 96)), new(0x1DD448, (176, 32), (320, 32)),
                        new(0x1DD450, (408, 320), (368, 320)), new(0x1DD454, (80, 16), (160, 16))
                    ]),
                new("BIN/8.DAT", 9, 0x810000, 0, [], [], [], [], [],
                    [new(0x1F8B0, 0x1F8E0, 846, 3)], [])
            ]),
        _ => throw new ArgumentException("Unknown game", nameof(game))
    };

    // ITEM, SPECIAL and FILE in the status screen. The PAL games center each word in its 80-pixel tab
    // with the width it has in the language; these are the results for Spanish.
    static Place[] Tabs(int us) => [
        new(us + 4, (222, 28), (213, 28)), new(us + 8, (40, 16), (70, 16)),
        new(us + 28, (293, 28), (285, 28)), new(us + 32, (56, 16), (88, 16)),
        new(us + 52, (385, 28), (367, 28)), new(us + 56, (32, 16), (70, 16))
    ];

    // "Select A Type": the PAL table cuts the button out of the sprite.
    static Place TypeHelp(int us) => new(us, (0, 440), (8, 440));

    // A word of the title screen: its place, its size and the two corners of its rectangle in the
    // texture. All of them are centered.
    static IEnumerable<Place> Title(int us, (int X, int Y, int Width, int Height, int U, int V) from,
                                    (int X, int Y, int Width, int Height, int U, int V) to,
                                    int? lines = null) {
        yield return new(us, (from.X, from.Y), (to.X, to.Y));
        yield return new(us + 4, (from.Width, from.Height), (to.Width, to.Height));
        yield return new(us + 12, (from.U, from.V), (to.U, to.V));
        yield return new(us + 16, (from.U + from.Width, from.V + (lines ?? from.Height)),
                         (to.U + to.Width, to.V + (lines ?? to.Height)));
    }

    // "OK" and "EXIT(SAVE)" in the File #1 results. The PAL table cuts the edge of the first one, and
    // the US button is narrower than the PAL one, so only the word is taken from the texture.
    static Place[] ResultButtons(int atlas) => [
        new(atlas + 8 * 12 + 8, (36, 16), (65, 16)), new(atlas + 16 * 12 + 8, (120, 24), (152, 24))
    ];
    static Place[] Exit(int us, int top) => [
        new(us, (455, top), (441, top)), new(us + 4, (112, 24), (142, 24))
    ];

    internal static List<OverlayText> Read(string data, string game, DiscImage disc,
                                           CancellationToken cancel) {
        var edition = For(game);
        return Match(edition, file => File.ReadAllBytes(Path.Combine(data, file)), file => {
            var entry = disc.Entries.SingleOrDefault(e => !e.Directory && e.Name == file.Name) ??
                        throw new InvalidDataException("The PAL disc is incomplete: " + file.Name +
                                                       " is missing.");
            using var output = new MemoryStream();
            disc.Copy(entry, output, cancel);
            byte[] bytes = output.ToArray();
            if (Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant() != file.Sha256)
                throw new InvalidDataException("The PAL disc has a different " + file.Name + ".");
            return bytes;
        });
    }

    internal static List<OverlayText> Match(Edition edition, Func<string, byte[]> readUs,
                                            Func<PalFile, byte[]> readPal) {
        var pal = edition.Files.Select(file => (Data: Unpack(readPal(file)), file.Base)).ToArray();
        // "®" has two bytes in UTF-8 and none in the US fonts.
        string Spanish(int at, int file = 0) => TextTables.Convert(
            Text(pal[file].Data, U32(pal[file].Data, at) - pal[file].Base)
                .Replace("\u00C2\u00AE", "(R)"));
        var result = new List<OverlayText>();
        foreach (var overlay in edition.Overlays) {
            byte[] us = Unpack(readUs(overlay.File));
            if (U32(us, 0) != Magic || U32(us, 4) != overlay.Id || U32(us, 8) != overlay.Base)
                throw new InvalidDataException("The imported US game has a different " +
                                               overlay.File + ".");
            void Add(int at, bool pointer, Func<string, string> translate) {
                uint target = pointer ? U32(us, at) - overlay.Base : (uint)at;
                // Zero words and pointers to other tables separate the texts.
                if (pointer && (target < overlay.Texts || target >= us.Length))
                    return;
                string original = Text(us, target), text = translate(original);
                if (text == original)
                    return;
                if (!Codes(original).SequenceEqual(Codes(text)))
                    throw new InvalidDataException(
                        $"A Spanish text has other codes at 0x{overlay.Base + (uint)at:X8}.");
                result.Add(new() { Overlay = overlay.Id, Kind = pointer ? PointerKind : TextKind,
                                   Address = Hex(overlay.Base + (uint)at),
                                   Target = Hex(overlay.Base + target),
                                   OriginalHex = Bytes(original), TextHex = Bytes(text) });
            }
            foreach (var run in overlay.Runs)
                for (int copy = 0; copy < run.Copies; copy++)
                    for (int i = 0; i < run.Count; i++) {
                        int source = run.Pal + 4 * i;
                        Add(run.Us + copy * run.Stride + 4 * i, true,
                            original => Like(original, Spanish(source, run.File)));
                    }
            foreach (var whole in overlay.Whole)
                Add(whole.Us, false, original => Like(original, Spanish(whole.Pal)));
            foreach (var words in overlay.Words)
                Add(words.Us, words.Pointer, original => {
                    foreach (var (word, source) in words.Pairs) {
                        if (!original.Contains(word))
                            throw new InvalidDataException("The imported US game has a different " +
                                                           overlay.File + ".");
                        original = original.Replace(word, Spanish(source));
                    }
                    return original;
                });
            foreach (var label in overlay.Labels)
                foreach (int at in label.Us) {
                    string address = Hex(overlay.Base + (uint)at);
                    result.RemoveAll(text => text.Overlay == overlay.Id && text.Address == address);
                    Add(at, label.Pointer,
                        _ => TextTables.Convert(
                            Encoding.Latin1.GetString(Encoding.UTF8.GetBytes(label.Text))));
                }
            void Change(string kind, int at, uint value, uint replacement) {
                if (U32(us, at) != value)
                    throw new InvalidDataException("The imported US game has a different " +
                                                   overlay.File + ".");
                if (value != replacement)
                    result.Add(new() { Overlay = overlay.Id, Kind = kind,
                                       Address = Hex(overlay.Base + (uint)at), Target = Hex(value),
                                       TextHex = Hex(replacement) });
            }
            foreach (var number in overlay.Numbers)
                Change(WordKind, number.Us, number.Value, number.Replacement);
            foreach (var table in overlay.Sprites)
                for (int at = 0; at < 4 * table.Count; at += 4)
                    Change(SpriteKind, table.Us + at, U32(us, table.Us + at),
                           U32(pal[table.File].Data, table.Pal + at));
            foreach (var place in overlay.Places) {
                string address = Hex(overlay.Base + (uint)place.Us);
                result.RemoveAll(text => text.Overlay == overlay.Id && text.Address == address);
                Change(SpriteKind, place.Us, Halves(place.Value), Halves(place.Replacement));
            }
        }
        Validate(result);
        return result;
    }

    // The PAL text with the mark and the heading signs of the US one.
    static string Like(string us, string spanish) {
        spanish = Mark.Replace(spanish, "");
        if (UsHeading.Match(us) is { Success : true } heading &&
            PalHeading.Match(spanish) is { Success : true } text) {
            char open = heading.Groups[1].Value[0];
            spanish = $"{text.Groups[1]}\u0081{open}{text.Groups[2]}\u0081{(char)(open + 1)}" +
                      text.Groups[3];
        }
        return Mark.Match(us).Value + spanish;
    }

    // Some overlays are packed: after every 16-bit control word come 16 items, a literal halfword
    // or a copy of earlier ones (tools/overlay_extract.py describes the format).
    internal static byte[] Unpack(byte[] data) =>
        data.Length < 2 || data[0] != 2 || data[1] != 0 ? data : Expand(data);
    internal static byte[] Expand(byte[] data) {
        var output = new List<byte>(data.Length * 2);
        int at = 0;
        ushort Next() {
            if (at > data.Length - 2)
                throw new InvalidDataException("A game overlay is damaged.");
            at += 2;
            return BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(at - 2));
        }
        while (true) {
            int control = Next();
            for (int bit = 15; bit >= 0; bit--) {
                int token = Next();
                if ((control >> bit & 1) == 0) {
                    output.Add((byte)token);
                    output.Add((byte)(token >> 8));
                    continue;
                }
                int distance = (token & 0x7FF) * 2, count = (token >> 11) * 2;
                if (count == 0)
                    count = Next() * 2;
                if (distance == 0)
                    return output.ToArray();
                if (distance > output.Count || output.Count + count > MaximumSize)
                    throw new InvalidDataException("A game overlay is damaged.");
                for (int i = 0; i < count; i++)
                    output.Add(output[^ distance]);
            }
        }
    }

    // The same format, for files that change. The length is always even.
    internal static byte[] Pack(byte[] data) {
        const int Window = 0x7FF, Longest = 0x7FFF, Tries = 64;
        int size = data.Length / 2;
        int Item(int at) => BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(2 * at));
        var output = new List<byte>(data.Length / 2);
        void Write(int value) {
            output.Add((byte)value);
            output.Add((byte)(value >> 8));
        }
        int control = 0, bit = 0;
        void Start(bool copy) {
            if (bit == 0) {
                control = output.Count;
                Write(0);
                bit = 16;
            }
            bit--;
            if (copy)
                output[control + bit / 8] |= (byte)(1 << bit % 8);
        }
        // Earlier places with the same two items, the latest one first.
        var latest = new Dictionary<int, int>();
        var previous = new int[size];
        int Pair(int at) => Item(at) | Item(at + 1) << 16;
        for (int at = 0; at < size;) {
            int count = 1, distance = 0;
            if (at + 1 < size) {
                int earlier = latest.GetValueOrDefault(Pair(at), -1);
                for (int i = 0; i < Tries && earlier >= 0 && at - earlier <= Window; i++) {
                    int length = 2;
                    while (length < Longest && at + length < size &&
                           Item(earlier + length) == Item(at + length))
                        length++;
                    if (length > count)
                        (count, distance) = (length, at - earlier);
                    earlier = previous[earlier];
                }
            }
            Start(distance > 0);
            if (distance == 0)
                Write(Item(at));
            else if (count < 32)
                Write(count << 11 | distance);
            else {
                Write(distance);
                Write(count);
            }
            for (int end = at + count; at < end; at++) {
                if (at + 1 >= size)
                    continue;
                previous[at] = latest.GetValueOrDefault(Pair(at), -1);
                latest[Pair(at)] = at;
            }
        }
        // The games stop at a copy of no items.
        Start(true);
        Write(0);
        Write(0);
        return output.ToArray();
    }

    internal static void Validate(IReadOnlyList<OverlayText> texts) {
        static bool IsHex(string? value, int maximum) =>
            value != null && value.Length <= maximum * 2 && value.Length % 2 == 0 &&
            value.All(char.IsAsciiHexDigit);
        // Zero is a value too: the PAL tables empty some sprites.
        static bool IsNumber(string? value) =>
            value is ['0', 'x', ..] && value.Length == 10 && value[2..].All(char.IsAsciiHexDigit);
        var seen = new HashSet<(uint, uint)>();
        foreach (var text in texts ?? throw new IOException("Overlay texts are missing."))
            if (text is not { Kind : PointerKind or TextKind or WordKind or SpriteKind } ||
                !seen.Add((text.Overlay, ExecutableStrings.Address(text.Address))) ||
                (text.Kind is WordKind or SpriteKind
                     ? !IsNumber(text.Target) || !IsNumber(text.TextHex)
                     : ExecutableStrings.Address(text.Target) == 0 ||
                           !IsHex(text.OriginalHex, 1024) || !IsHex(text.TextHex, 1024)))
                throw new IOException("Invalid overlay text.");
    }

    // The plan for the game build, or an empty path when there is nothing to translate.
    internal static string Prepare(ImportedLanguage? language, string game, string session) {
        var texts = language?.Overlays ?? [];
        if (texts.Count == 0)
            return "";
        Validate(texts);
        var overlays = For(game).Overlays.ToDictionary(overlay => overlay.Id);
        string path = Path.Combine(session, PlanName);
        Directory.CreateDirectory(session);
        using var output = new BinaryWriter(File.Create(path));
        void Write(string hex) {
            byte[] bytes = Convert.FromHexString(hex);
            output.Write(bytes.Length);
            output.Write(bytes);
        }
        output.Write(Encoding.ASCII.GetBytes("REOOVL1\0"));
        output.Write(game == "file1" ? 1 : 2);
        var groups = texts.GroupBy(text => text.Overlay).ToList();
        output.Write(groups.Count);
        foreach (var group in groups) {
            if (!overlays.TryGetValue(group.Key, out var overlay))
                throw new IOException("Invalid overlay text.");
            output.Write(overlay.Base);
            output.Write(overlay.Id);
            output.Write(MaximumSize);
            output.Write(group.Count());
            foreach (var text in group) {
                bool word = text.Kind is WordKind or SpriteKind;
                output.Write(word ? 2 : text.Kind == TextKind ? 1 : 0);
                output.Write(ExecutableStrings.Address(text.Address));
                output.Write(ExecutableStrings.Address(text.Target));
                if (word) {
                    output.Write(ExecutableStrings.Address(text.TextHex));
                    continue;
                }
                Write(text.OriginalHex);
                Write(text.TextHex);
            }
        }
        return path;
    }

    // "<< EMPTY >>" is plain text.
    static IEnumerable<string> Codes(string text) =>
        Regex.Matches(text, "<[a-z][0-9]+>")
            .Concat(Regex.Matches(text, "%[-+ #0]*[0-9]*(?:\\.[0-9]+)?[a-zA-Z%]"))
            .Select(match => match.Value);
    static uint Halves((int Low, int High) value) => (uint)(value.High << 16 | value.Low);
    static string Hex(uint value) => $"0x{value:X8}";
    static string Bytes(string text) =>
        Convert.ToHexString(Encoding.Latin1.GetBytes(text)).ToLowerInvariant();
    static uint U32(byte[] data, int at) {
        if (at < 0 || at > data.Length - 4)
            throw new InvalidDataException("A game overlay is damaged.");
        return BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at));
    }
    static string Text(byte[] data, uint at) {
        int length = at < data.Length ? data.AsSpan((int)at).IndexOf((byte)0) : -1;
        if (length < 0)
            throw new InvalidDataException("A game overlay is damaged.");
        return Encoding.Latin1.GetString(data, (int)at, length);
    }
}
