# Game languages

The supported US game is always the one that runs. The launcher can read an official translation
from the player's own PAL disc and keep it in its storage folder. No game text is redistributed.

Spanish is the only language so far. It covers room text (`rNNNu.bin`), scene text (`dmNNN.bin`),
inventory and special items, the documents of the FILE screen, the names on the map, the messages
shown while a scene loads, the events of each scenario, the notices of unlocked extras, the File #2
collection, part of the lines that characters say during play, most of the prompts and menus
stored in the executable and in its code overlays, and the words drawn in the textures of the title
screen, the loading screen, the status screen, the map, the scenario, character and difficulty
selection, and the results. Everything else stays in English.

Choose it in **Game files > Game language**. The first time, the launcher asks for the PAL disc
image and reads it once; after that the image is not needed. Each game keeps its own language.
Co-op uses it too, and the players of a room can choose different languages. Each game shows its own
text: the network carries numbers for messages, items and character lines, never their text. Asset
packs stay offline. Game builds without `[GAME-LANGUAGE-1]` need an update before co-op in Spanish.

The import is also available from the command line:

```
Outbreak.Launcher --import-language file1 "<PAL File #1.iso>"
Outbreak.Launcher --import-language file2 "<PAL File #2.iso>"
```

The US game must be imported first. The launcher accepts File #1 `SLES-51589` and File #2
`SLES-53319`, checked by the SHA-256 of their executables. Later runs verify and reuse the stored
files without reading the disc.

## Stored files

`game-languages/<game>/es/` holds the tables, the item, document, map, loading message, event, notice, collection and character line files, the menu textures, the two text fonts and `language.json`. For each file
the receipt lists the index path in the US archive (the same paths as
[asset packs](ASSET_PAKS.md)), the SHA-256 of the US file it replaces and its own SHA-256. It also
holds the executable strings: address, size, SHA-256 of the US text and the Spanish bytes, and for
moved texts the pointer, its US value and the Spanish lines. The texts of the code overlays have their
overlay, address, US text and Spanish text, and the places of the sprites have both values. "Remove game" deletes the folder.

## Launch

The files join the asset overlay plan that asset packs use, so the game build is the same. If an
enabled asset pack replaces the same file, the pack wins. The executable strings join the string
plan of asset packs under the same rule: a pack that replaces a line of a message keeps the whole
message as the pack has it. The overlay texts have a plan of their own, `REO_OVERLAY_STRINGS`, which asset
packs cannot change. In English nothing is added to any plan.

## Conversion

- The game addresses text by slot number. Each table keeps the US slots, their order and their
  effects, and takes only the lines from the PAL disc. Slots without Spanish text stay in English.
- PAL text is UTF-8, while the US fonts are Shift-JIS. Accented letters and `¿ ¡ º ª °` become the
  single bytes `C0`-`D4`, which US text never uses, and buttons become their Shift-JIS pairs. The
  launcher draws those glyphs in the matching cells of the US fonts, from each font's own letters.
- Item names and descriptions are stored inverted (each byte XOR `FF`) in fixed fields, at the same
  places on both discs. Only those fields change, and a field that the PAL disc leaves empty keeps the
  US text:

  | Items | File #1 US | File #2 US |
  |---|---|---|
  | Common | `itmsge.dat` | `pit_comn.dat`, member 4 |
  | Of a scenario | `itmsgNNNe.dat` | `pit_sNNN.dat`, member 0 |
  | Special | `spitem.dat` | `spitem2.dat` and `pit_comn.dat`, member 0 |

  The PAL discs and File #2 US pack them in MOMO files, whose other members stay as they are.
  The Spanish edition of File #2 keeps the item names in English and translates the descriptions.
- Item descriptions stay within the widest US lines: 34 characters in the inventory and 37 for special
  items. The File #1 PAL disc leaves single words of some special items on a line of their own, and they
  rejoin the previous line. Two descriptions that are too wide for the US boxes are wrapped again.
- Documents are stored inverted too, in `fileNNNe.dat` (File #1 US) and in member 1 of `pit_sNNN.dat`
  (File #2 US) and of the PAL packages. Offsets delimit the title and the pages, so they are written again
  for the Spanish text, and the members that follow in a package move with them. A document takes the title
  and all the pages of the PAL disc, which can be more than on the US disc. Placeholders and two manuals of
  File #2 that the US disc left in Japanese stay as they are. The game copies each page to a 256-byte
  buffer, so a longer one stops the import; the longest Spanish page has 227 bytes. The Spanish edition of
  File #2 keeps the document titles in English, except in the training.
- Map names and loading messages are inverted text in fixed fields too, at the same places on both discs.
  File #1 US keeps them in `mapNNNe.dat` and `dlmsgNNN.dat`; File #2 US, in members 3 and 4 of
  `pit_sNNN.dat`. Only the text changes: the map pictures stay the US ones. Only the scenario `r006` of
  File #2 has loading messages.
- When the local player is the one who triggered the scene, File #1 leaves out the line "Meanwhile..." of a loading
  message. The US executable compares it with the English text, and the PAL one looks for an `@` before
  the line. `reo_load_messages.h` follows the PAL rule for texts with that mark. Game builds without
  `[LOAD-MESSAGES-1]` keep the US loading messages.
- The events of each scenario, the notices of unlocked extras and the File #2 collection are inverted text
  in fixed fields as well, at the same places on both discs. Only the text changes:

  | Text | US file | PAL File #1 | PAL File #2 | Shown in |
  |---|---|---|---|---|
  | Events | `evelist.dat` | `evlist_s.dat` | `evelist_spa.dat` | Results, character log and, in File #1, the scenario information |
  | Notices | `newfact.dat` | `nwfact_s.dat` | `newfact_spa.dat` | After the results |
  | Collection | `gallery.dat` | none | `gallery_spa.dat` | The Collection menu |

  The PAL edition of File #2 keeps the scenario names, the movie titles and the names of the creatures in
  English. The File #1 notices use the Spanish scenario names, while the menus show the US ones.
- The lines that characters say during play are in `spmSSVVCC.bin` (scenario, section, character), and the
  cues of `spSSVVCC.bin` choose one by its slot. The PAL discs have fewer lines, in another order, so
  `CalloutTexts.cs` keeps the US slots and cues and looks for the Spanish text of each slot: first the
  same cue, when its English text is the same on both discs, and then the same English phrase said by the
  same character in any section. The rest stays in English, so both languages appear together: 25,472 of
  81,118 lines are in Spanish in File #1 and 44,550 of 182,810 in File #2, counting the repeated ones.
- The US games reserve 23,552 bytes (File #1) and 32,768 (File #2) for the lines of each character. File #1
  does not check the size, and seven US files are already longer, so the next character overwrites their
  end. The translated files write repeated lines once, which makes all of them fit; a longer one stops the
  import.
- File #2 units follow the PAL edition: `times` and `seconds` use short Spanish forms, and the
  distance in the character log is shown in kilometers. The US game multiplies it by 0.62 to get
  miles; `reo_distance_units.h` removes that step when the label is `km`. Older game builds keep the
  label in miles.
- The US scene texts are blank, and the File #2 US executable does not even load them: the two routines
  that show them in the PAL one are empty. The scene files still hold the events, with the same slots and
  times, so `reo_scene_subtitles_file2.h` fills those routines. It takes the texts from the overlay plan
  and draws them with the game's message queue, at the PAL heights for one to four lines. The launcher's
  Subtitles switch hides them. This works for asset packs that replace `dmNNN.bin` too; without a
  replacement nothing is drawn.
- The opening movie of a scenario starts counting subtitle frames before the movie is ready. The times on
  the disc expect the voices about 40 frames into that count, but here the movie is ready in about 8, so
  `reo_opening_clock.h` adds the difference to the frame that the subtitles use. Other scenes wait for
  their movie and need no correction.
- Executable strings come from the PAL executable (File #1) or `BIN/14.DAT` (File #2). Both editions
  reach them through pointer tables, so `SpanishStrings.cs` pairs runs of US and PAL pointers. Texts
  that fit in their US slot and its alignment padding are replaced there: 88 strings in File #1 and
  224 in File #2.
- The other texts are moved. The pointer in the US table gets a new text, so the same US string can
  have a different translation in each message: 6 pointers in File #1 and 108 in File #2. Memory card
  messages are moved as whole line lists, because the Spanish ones can have more lines: 51 in
  File #1 and 67 in File #2. Game builds without `[EXECUTABLE-STRINGS-3]` only get the texts that fit.
- The US menus of File #2 leave less room than the PAL ones, so the volume labels and the button names
  of the controller screen use shorter wording.
- The pause, options, character selection, character log, results and Collection menus of File #1, the
  Collection menu of File #2 and the label of an empty item slot are in the code overlays (`BIN/N.DAT`).
  The PAL text comes from the executable and the menu overlay (File #1) or from `BIN/14.DAT` (File #2), and
  `OverlayStrings.cs` pairs the tables of both editions: 901 texts in File #1 and 28 in File #2, counting
  the repeated ones.
- The game loads an overlay again every time it needs it, so `reo_overlay_strings.h` changes its table
  entries after each load. Some texts have their address in the code instead of a table; the three
  functions that receive them (copy, format and print) get the translation. All the texts are in the
  same free memory as the moved ones above. The build compares the loaded overlay with the US texts first, and
  leaves it in English if something differs. Game builds without `[OVERLAY-STRINGS-1]` keep these menus
  in English.
- The US menus draw each title at a fixed place and color the answers by position, so a few labels use
  shorter or padded wording. The character log of File #1 shows kilometers like the PAL edition: the US
  factor of 0.62 is a number in the overlay and changes with its label.
- The words of the status screen, the map and the pause title are sprites of `cockpit.tex`: the tabs,
  the conditions, the legend of the map and its help. `MenuTextures.cs` takes the PAL texture as it is, and
  checks that its images are at the offsets that the US executable uses. The PAL artists moved the
  words, so `OverlayStrings.cs` also brings the table that says where each sprite is in the texture, and
  the places of those that are drawn somewhere else: 58 words in File #1 and 41 in File #2. The plan of
  the overlay texts carries them, so no game build changes, and builds without `[OVERLAY-STRINGS-1]`
  keep the US textures. An asset pack that replaces one of these files keeps the US places too, and all
  of them stay in English.
- The selection of scenario, character, partners and difficulty works the same way with `select.tex`, which
  also has the scenario pictures. In File #2 that file is a package, and each member has to match the US one.
  The plan moves 100 values in File #1 and 71 in File #2, and 17 more in the overlay of the online mode of
  File #1, which has a copy of the character selection. Online rooms use the single-player selection
  (`reo_online_character_select.cpp`), which keeps an image of its overlay: the plan is applied before that
  image is taken.
- File #2 keeps the US place of "THE EVENT CHECKLIST", because its PAL edition leaves it empty. "Select A Type"
  shows its button like the US games; the PAL table cuts it out. File #2 scenario names are in English on the
  PAL disc too.
- The results use `result.tex`, and two overlays draw them: one after a solo game and the other after an online
  one. The PAL File #1 has only the first, so its online results take the same words with places of their own.
  Its `result.tex` has the last texture 192 bytes later, and the plan moves the offset that the game uses.
- The File #1 results keep the US "EXIT(SAVE)" button, and "YOU DIED" and "ATTENTION!" are centered, which the
  PAL edition does not do. In the online results of File #2, one sprite that the PAL edition never draws holds
  the frame of the health and status label, because the US table has no free row.
- The title screen uses `demo_com.tex`, and its PAL files cannot take the place of the US ones. File #1
  leaves out some pictures and the online entry, and File #2 has its words over a
  background that the US game draws. `MenuWords.cs` keeps the US file and changes only the words: it copies
  them from the PAL texture, with the closest colors of the US palette, and packs the file again. Some take
  the place of Japanese words and a copyright line that the US games do not draw. The loading picture and
  the File #2 event list are the PAL ones, whole.
- "JUGAR ONLINE" in File #1 is put together from letters of the other words, with the wording of File #2,
  because the PAL File #1 has no online mode. File #2 says "DATOS PERSONAJE" like File #1:
  "ESTADÍSTICAS PERSONAJE" is wider than the free part of the texture. The sprites are centered like the US ones.
- The cross and circle sprites have their numbers traded in the PAL File #2, so that game keeps the US
  ones; otherwise every menu would show the wrong button.
- The PAL games center the three tabs of the status screen with code of their own. Their results for
  Spanish are written as fixed places. The legend of the map shows the PAL icons instead of the initials
  of the English words, and "MUNICIÒN" has the wrong accent on the PAL discs.
- The PAL edition does not warn that temporary data is deleted even when the player answers no. The
  US game does delete it, so that warning is translated here.
- These texts stay in English:
  - names, scenario titles and everything else that the PAL edition also keeps in English;
  - hard disk messages and online menus and records, which the PAL discs do not have;
  - words drawn in other textures, like the File #1 violence notice, which the PAL disc has without its
    text, and the tabs of the collection;
  - "HDD INSTALL" in the title screen, which needs the hard disk of the console;
  - "Demonstration" in File #1, which is part of its videos;
  - in the File #1 results, "SP ITEM", "DEAD", "PLAY DATA" and the headings of the online pages, which are in
    English in the PAL texture too;
  - in File #1, "No key goals have been completed.", "Select LOAD GAME to continue game next time." and where
    some purchased characters are available, which the PAL edition does not have;
  - floor numbers, which match the signs and maps drawn in the US textures;
  - statistics headings in File #2, whose `<...>` text counts as a formatting tag;
  - text the US game assembles in another way: the File #2 event log, the help of the File #2 network
    settings and the item requests of other characters in File #1;
  - two File #2 messages whose PAL version uses other codes: saving the network file and "There is no
    scenario save data present".
