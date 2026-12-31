# Game languages

The supported US game is always the one that runs. The launcher can read an official translation
from the player's own PAL disc and keep it in its storage folder. No game text is redistributed.

Spanish is the only language so far. It covers room text (`rNNNu.bin`), scene text (`dmNNN.bin`)
and part of the prompts and menus stored in the executable. File #2 US does not load scene text, so
its subtitles do not appear. Everything else stays in English.

Choose it in **Game files > Game language**. The first time, the launcher asks for the PAL disc
image and reads it once; after that the image is not needed. Each game keeps its own language.
Co-op always runs in English, and the Play page says so when Spanish is selected.

The import is also available from the command line:

```
Outbreak.Launcher --import-language file1 "<PAL File #1.iso>"
Outbreak.Launcher --import-language file2 "<PAL File #2.iso>"
```

The US game must be imported first. The launcher accepts File #1 `SLES-51589` and File #2
`SLES-53319`, checked by the SHA-256 of their executables. Later runs verify and reuse the stored
files without reading the disc.

## Stored files

`game-languages/<game>/es/` holds the tables, the two text fonts and `language.json`. For each file
the receipt lists the index path in the US archive (the same paths as
[asset packs](ASSET_PAKS.md)), the SHA-256 of the US file it replaces and its own SHA-256. It also
holds the executable strings: address, size, SHA-256 of the US text and the Spanish bytes. "Remove
game" deletes the folder.

## Launch

The files join the asset overlay plan that asset packs use, so the game build is the same. If an
enabled asset pack replaces the same file, the pack wins. The executable strings join the string
plan of asset packs under the same rule. In English nothing is added to either plan.

## Conversion

- The game addresses text by slot number. Each table keeps the US slots, their order and their
  effects, and takes only the lines from the PAL disc. Slots without Spanish text stay in English.
- PAL text is UTF-8, while the US fonts are Shift-JIS. Accented letters and `¿ ¡ º ª °` become the
  single bytes `C0`-`D4`, which US text never uses, and buttons become their Shift-JIS pairs. The
  launcher draws those glyphs in the matching cells of the US fonts, from each font's own letters.
- File #2 units follow the PAL edition: `times` and `seconds` use short Spanish forms, and the
  distance in the character log is shown in kilometers. The US game multiplies it by 0.62 to get
  miles; `reo_distance_units.h` removes that step when the label is `km`. Older game builds keep the
  label in miles.
- Executable strings come from the PAL executable (File #1) or `BIN/14.DAT` (File #2). Both editions
  reach them through pointer tables, so `SpanishStrings.cs` pairs runs of US and PAL pointers. The
  replacement happens inside each US slot and its alignment padding: 88 strings in File #1 and 224
  in File #2. These stay in English:
  - texts longer than their slot, such as `RELOAD` and `CHECK` in File #2;
  - messages where some line does not fit or is shared with another message that needs a different
    translation, which covers most memory card messages;
  - statistics headings in File #2, whose `<...>` text counts as a formatting tag;
  - text the US game assembles in another way, such as the File #2 event log;
  - hard disk messages, which the PAL discs do not have.
