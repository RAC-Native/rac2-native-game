# Options > Language

[Our Options pages](controls.md#the-options-pages) are in the language loaded with the level (or the title). Their words are UTF-8 in the
source; `rc_menu.cpp`'s `glyphs` makes an accented letter the font's one byte.

The pause menu's Options list has a Language page after Graphics: **Text** and **Voice**, as rac1-native's Language page
(its docs/settings.md "Language" and "Voice"). The code is `runtime/kernel/languages.{h,cpp}`; the rows are
`src/host/graphics_menu.cpp`'s (`kLanguage`).

| Row | Values | When |
|---|---|---|
| Text | English, French, German, Spanish, Italian | from the next load (a level's texts are chosen as it loads): the row reads "Text (next load)" until then, and a note under the rows says so |
| Voice | Same as Text (the default), English, French, German, Spanish, Italian, Japanese | at once; a level's scenes from its next load |

Voice offers only the languages it has a disc for: English always, French .. Italian with the European disc, Japanese
with the Japanese one (the setup's `--data-disc`, below). "Same as Text" with no disc for the text's language speaks English.

**The first start of a new install** takes Text from the system's language when it is one of the five, else English (as rac1-native
and rac3-native; `Settings::first_start`, `platform::system_language`: `LC_ALL`, `LC_MESSAGES` or `LANG` on Linux and macOS, the user's
locale on Windows), and writes settings.ini at once. Voice stays "Same as Text". A new install has neither settings.ini nor
controls.txt, so a player from before who never changed an option keeps English. A test's run (`--frames`, `rac2-boot`) never takes it.
Checked by `rac2-settings-tests` (Linux).

Kept in settings.ini as `text_language=en|fr|de|es|it` and `voice_language=same|en|fr|de|es|it|ja`. For one run (also
`rac2-boot`): `RAC2_TEXT_LANGUAGE` and `RAC2_VOICE_LANGUAGE`, the same names; they win over the page.

With English text and "Same as Text" the game is the original: nothing is written or rewritten.

## What the game has

The game has one language, a byte of the core: **0x1a7bb4** (0 US English, 1 UK English, 2 French, 3 German, 4 Spanish,
5 Italian). The North American code reads it as the European does; the disc decides what there is to read.

- **The texts**: every level's text block holds eight tables (US English, UK English, French, German, Spanish, Italian,
  Japanese, Korean: an offset each, the first 0x20) and the North American disc fills the five European ones. The front
  end's loader takes the byte's (front 0x26f180 / 0x26f330: the table at 0x1b1840, its count at 0x254ea4), each level's
  the same in its own code. So the page writes the byte when a load starts: each of the game's reads of the table of
  contents (RC2.HDR, sector 1001: the boot's, and each level's header sectors; `languages_load_starts`), English too: a
  save carries the byte, and one made in Italian, loaded with English text and no European disc, would have the scenes
  ask for their empty Italian places.
- **The voices**: the North American disc has the English only. The European disc (SCES-51607) has the five, the Japanese
  (SCPS-15056) the Japanese in the English places. With the byte at 5 and the North American data alone, Aranos's first
  scene stops at its first line (its Italian place empty).

## Corrected texts

**Corrected Texts: Off / On** (off by default; shown only with the European disc, SCES-51607, as a data disc). The American disc's
European texts have mistakes that the European disc corrects; with the row on those texts are the European disc's, in the language
the texts are in. They are read from the player's own disc when they are first needed. The repository holds the numbers of the texts,
never a text. `corrected_texts=0|1` in settings.ini, `RAC2_CORRECTED_TEXTS=0|1` for one run. rac1-native has the same row.

What is taken (`runtime/kernel/corrected_texts.cpp` `kTaken`), only plain corrections:

- French, German, Spanish and Italian: planets named wrong in coordinates, numbers that are not the English text's, the last game's
  villain named in place of this one's, a weapon's old name, a sentence missing, ordinals with a sign the font does not have.
- Italian: texts in Spanish, placeholders, texts cut short or about something else, buttons in words, agreement.
- Spanish: thirty texts in a row each in another's place, texts in Italian, cut texts, misspellings.
- German: cut texts, buttons in words. French and English: a few single texts.
- French: six memory card messages ask for 350 KB where the game needs 475: the American text with its number corrected.

Not taken: the many shorter wordings and moved line breaks, the game's European title and its memory card messages, what the
European version calls the console's parts, and the mistakes the European disc brings itself (a robot's description that is
another's, two gadget names swapped, a French text in German). The Japanese disc has no European texts.

How: the game asks its text lookup for a text by its number, where the port has its call for the Options pages' texts already
(`rc_menu.cpp` `menu_text`); a corrected text is answered from a block of the EE's memory that nothing uses (0xf4000 .. 0x100000).
The hints in play (the box that is also spoken) read the table themselves, once to measure the box and once to draw it: a call after
each of the two reads (`tools/recomp/fixes.py` `_corrected_texts`, `rc_menu.cpp` `text_read`), so the game's code is generated
again. With the row off nothing is read or written. The European disc numbers part of its
texts again: `kShifts` is the table between the two. A change shows as the game next asks for a text.

The texts are in every level (`LEVELn.WAD`'s gameplay data, its offsets 0x10 .. 0x2c) and all of them in the front end's
(`G/MISC.WAD`, its fifth part from +8, WAD LZ; the texts' offset at +0x48 of it): eight tables, `{count, size}` and 16 bytes a text
`{string's offset in the table, id, -1, 0}`. Only the front end's are read here. The American levels do not all have the same text
for one number (1, 2, 11 and 12 differ from the others), so a correction is by the number, whatever the level's text is.

`rac2-corrected-texts-tests` checks this without game data; `rac2-corrected-texts-check <American disc> <European disc>` says what
is taken from the real discs, by number, with no text in what it prints.

## Where the voices are read

All in the table of contents, RC2.HDR (sector 1001, 0x63b7c bytes; kept in the EE at 0x14b540): the global WADs' headers
one after the other (`{size, sector, ...}`: MPEG, MISC, HUD, BONUS, AUDIO at +0x2620, SPACE at +0x3e20, SCENE, GADGET,
ARMOR), then from +0x4ff8 the levels' table (0x18 bytes each), whose header sectors are inside RC2.HDR too.

| Header | The voices |
|---|---|
| a level's SCENE WAD (0x137c bytes) | 15 records of 83 words from word 2: a scene's voice for the language L at its word 2 L (sectors from the WAD's start; one VAG, the scene's whole line), its data from word 12 (the same in every language) |
| SPACE.WAD (0xba8) | the ship's flights: 8 records the same, from word 22 (its words 686 .. are the landing's sounds: the same on every disc) |
| AUDIO.WAD (0x1800) | the dialogue in play (Clank, the vendors, the radio): five blocks of 256 lines from word 256, the block `lang < 2 ? 0 : lang - 1` |
| AUDIO.WAD's first table (words 2 .. 255) | the sounds 1000 .. (the vendors' lines): a line in five languages, five sectors in a row, read at `id - 1000 + (lang ? lang - 1 : 0)` |
| a level's AUDIOn.WAD (0x1018, read into RC2.HDR's +0x52f8 as the level loads) | `{sector, bytes}` from word 2: the sounds 2000 .. (the announcers', Maktar's arena, the tractor beams'...) the same, five in a row at `id - 2000 + (lang ? lang - 1 : 0)`; 3000 .. one each |
| MPEG.WAD (0x328) | the movies: `{sector, bytes, subtitles' sector, bytes}` from word 4; the game asks the PSS's sound track by the byte (the European PSS carry 0, 2, 3, 4, 5) |

The other headers (MISC, HUD, BONUS, SCENE, GADGET, ARMOR) are the same on the North American and European discs.

## How

- **The data discs** are read as sectors past the game's disc: the European from **0x200000**, the Japanese from
  **0x400000** (`kPalBase`, `kJaBase`; the game's disc is under 4 GB). The disc's readers (rc_iop's cdvd and fileio,
  the kernel's `disc_read`: the sound streams, the movies) read those from the data disc's image.
- **The voice's places**: as RC2.HDR's sectors are read, every language's place in the SCENE, SPACE and AUDIO headers
  is written with the voice language's: the data disc's sector, as a sector from the game disc's WAD (32-bit, it wraps
  as the game adds it). A line the voice language lacks keeps the English; a line the game's disc lacks is not added.
  So the text's language and the voice's are apart: whatever language the game asks, it gets the voice's.
- **The sound tables** (AUDIO.WAD's first, the levels' AUDIOn.WAD): the North American disc has the five languages
  of most lines already, but not every disc's tables are alike (its level 11's lines are English alone, a line and an
  empty place: a place further is the next line; the Japanese disc's level 3 lacks a line). A line is known by its
  VAG's name ("l2_winner_e", "L2_winner_J", cut at 16 characters; the language's letter and the case aside, one letter
  of difference allowed: "v_embarassed" / "v_embarrassed_f"): five in a row with one name are a line in five languages
  (a music's two channels have one name too, but the same bytes). The game disc's lines are matched in order with the
  data disc's, and each takes the voice language's place of its match (the Japanese disc's first). The game reads every
  line's first place: `fixes.py` `_voice_place` makes the sound player's two loads of the byte (its 1000 .. and 2000 ..
  cases, one player in every image) `move v0,zero`; with English text that is what it read.
- **A change in play**: the copies already in the EE (RC2.HDR's AUDIO and SPACE, the level's SCENE and sound headers) are found by
  their first words and written again at the game's next pad poll (`languages_frame`).
- **The movies**: the pictures are the game's disc's; the sound is the data disc's movie of the same cut (at its place
  or one off: the North American disc has one more, its 43rd, 108 s, not on the others), when its sound is as long
  within a second (the Japanese lines are up to 0.5 s longer or shorter), its track the voice's (`movie_hw_open`'s
  `sound_lba`). Otherwise the movie's own sound.
- Not taken: the Japanese disc's levels' sound banks (AUDIOn.WAD, about 0.3 MB larger: Ratchet's efforts, as on
  rac1-native's Japanese disc).

## Checking it

`RAC2_DISC_LOG=1` says each read's first sector and count (`[disc] <lba> <sectors>`; a stream's sector-by-sector
reads once per run of sectors). The scripted run (`tools/test/pad_scripted_run.txt`) with `RAC2_TEXT_LANGUAGE=it`: Aranos's
first scene plays its line from sector 0x3022ee (the European disc's Italian VAG) and goes on; without the European
disc, from 0x13c880 (the English). `RAC2_VOICE_LANGUAGE=ja`: from 0x52fde0 ("speech0_j"). `RAC2_MOVIES=1` with
`RAC2_VOICE_LANGUAGE=it`: `[lang] movie 33: the it voices' movie 33 (23.40 s against 23.40 s)`. A change in play:
`RAC2_VOICE_CHANGE=<vsync>:<code>` (rac2-boot, testing) changes the voice there as the page would; with `RAC2_WARP=1` and
`2100:it` Oozla's first dialogue line (AUDIO.WAD) plays from 0x2fa1cd, the European disc's Italian. The page:
`RAC2_GRAPHICS_PAGE=1`, `RAC2_WARP=1`, Start at 3,600, five downs and cross (Options), nine downs and cross (Language).
The tours with neither variable are the golden traces.
