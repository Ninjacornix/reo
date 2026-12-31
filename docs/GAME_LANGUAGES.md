# Game languages

The supported US game is always the one that runs. The launcher can read an official translation
from the player's own PAL disc and keep it in its storage folder. No game text is redistributed.

Spanish is the only language so far. The import covers room text (`rNNNu.bin`) and scene text
(`dmNNN.bin`). The game does not use the imported text yet, so the launcher window does not show
a language option.

```
Outbreak.Launcher --import-language file1 "<PAL File #1.iso>"
Outbreak.Launcher --import-language file2 "<PAL File #2.iso>"
```

The US game must be imported first. The launcher accepts File #1 `SLES-51589` and File #2
`SLES-53319`, checked by the SHA-256 of their executables. Later runs verify and reuse the stored
tables without reading the disc.

## Stored files

`game-languages/<game>/es/` holds the tables and `language.json`. For each table the receipt lists
the index path in the US archive (the same paths as [asset packs](ASSET_PAKS.md)), the SHA-256 of
the US table it replaces and its own SHA-256. "Remove game" deletes the folder.

## Conversion

- The game addresses text by slot number. Each table keeps the US slots, their order and their
  effects, and takes only the lines from the PAL disc. Slots without Spanish text stay in English.
- PAL text is UTF-8, while the US fonts are Shift-JIS. Accented letters and `¿ ¡ º ª °` become the
  single bytes `C0`-`D4`, which US text never uses, and buttons become their Shift-JIS pairs. The
  US fonts show katakana in those cells until replacement glyphs are served with the text.
