# Menu settings

**Options → Display → HD Menus** changes presentation immediately. This is independent of the window size,
3D render resolution and graphics preset. It defaults to on. The host writes `hd_menus=0` or `hd_menus=1`
in settings.ini. Existing input files keep their formats. See [Controls](controls.md) and [Graphics](graphics.md)
for the settings specific to Going Commando.

**Options → Display → HD Fonts** switches live between Oozla and the original bitmap text. It
defaults to on (`hd_fonts=1` in settings.ini) and works independently of HD Menus. It applies to
both menu layouts, the HUD, help, gameplay hints and subtitles. The subtitle switch in Audio &
Language still controls visibility. See [Oozla](../fonts/README.md) for implementation and tests.

**Options → Display → HD Icons** switches the PlayStation button artwork
independently of both options above. The default is on (`hd_icons=1`).
The [SVG set](../icons/README.md) also supplies the directional hints in HD menus.
Configured inputs and controller detection are unchanged.

The extended lists use the game's blue frames, character metrics and pad glyphs. Short pages have room between
rows. Long lists show up to twelve entries. Position, scroll marks, help and button prompts are
outside the selection. The paused scene remains visible beyond the centred panel.
Classic mode keeps the game's panels and draws the same sections with its labels. The developer switch
`RAC2_PAUSE_SECTIONS=0` still selects the old four-row PC pages.

## Where settings live

The title and pause share **Controls, Display, Graphics, Audio and Language, Gameplay** as sibling
categories, in that order. Pause starts with Save and Load and ends with Quit Game and Exit to Desktop.
The title has Exit to Desktop, and Mods before it when there are [mods](mods.md). HD shows the entire index. The classic list scrolls over the same entries.

| Section | Contents |
| --- | --- |
| Controls | Controller, Style, Camera, Buttons, Mouse, Feedback |
| Display | HD Menus, HD Fonts, HD Icons, window, presentation, HUD, field of view, detail and device options |
| Graphics | Original or Enhanced, preset, ambient occlusion, dynamic shadows and sun rays (both off) |
| Audio and Language | Music, effects, Mono/Stereo, audio mix, speakers, text, voice, [corrected texts](languages.md#corrected-texts) (off; with the European disc), subtitles |
| Gameplay | Cutscenes, intro movies, fades, Buy All Ammo, ring count, Tap Triangle, Fireboots, LaserMines, Pause on Focus Loss (off), the [bug fixes](bug-fixes.md) (off), Quick Select pause, help text, spoken help, speed |

Camera edits the two original inversion words and the three rotation speeds. Feedback presents one
strength control. A save with the motors disabled reads Off and the next increase starts at Low.
Merely visiting the page never writes a setting. The two language choices retain their existing timing.
Text applies on load, and a new install starts it in the system's language ([Languages](languages.md)).
The audio levels and subtitle switch use the game's settings block.

Style tabs come from `src/host/controls_menu.cpp`. The current order is Modern, Third Person and
Lock-Strafe. From the default Third Person use L1 for Modern or R1 for Lock-Strafe. Lock-On in Buttons
uses both triggers and is available with Third Person.

## Settings kept with each save

As in rac1-native, a playthrough's settings go with its save: the control style (its aim view, distance, side, height and speeds),
Skip Cutscenes, Fades, Buy All Ammo and Quick Select Rings. They are in `BASCUS-97268RATCHET-save<N>.pc` beside the `memcard`
folder, one for each save (the form: rac-engine `docs/kept-settings.md`). The save itself is the game's own and holds nothing of
ours, so an older build and an emulator load it as before.

- Loading a save puts its settings in force. A save without the file, and a new game, take the general ones.
- Back at the title (Quit Game), the general ones are in force again, and the quick select rings of the save loaded are let go.
- What you change becomes the general setting too, and goes with the next save written. `settings.ini` and
  `control_styles.txt` hold the general settings: loading a save never changes them.
- Everything else is the computer's and not kept: picture, window, sound, languages, buttons, mouse sensitivity, vibration, adaptive
  triggers.
- To bring a save to another computer with its settings, copy both files.

The code: `src/host/kept_settings.h` (which settings, and their ids), `runtime/recomp/rc_mc.cpp` (the card's reports), and
`rac2-kept-settings-tests`, which needs no disc.

## Input regression checklist

Run with a disposable profile for the assignment and reset checks.

1. At the title, open Options. From a level, press Start, move down five rows to Options and open it. Check
   that Start appears only in pause. Check the end of each Options list, then wrap to the beginning.
2. Open Controls with Cross. Move through all six entries. Neither Left nor Right opens any of them.
   Cross opens each one. Triangle returns to that entry, and another Triangle returns to Controls in Options.
3. On Controller, choose a pad with Left and Right. Cross listens for the next pad. Test disconnect and reconnect.
4. On Style, use L1 and R1 in both directions. Check the Modern aim rows, both views, and both ends of a
   scrolling list. Visit Lock-Strafe and both neighbouring tabs. Switch to Third Person while on the last row. The selection must stay valid.
5. On Buttons, change device. Cross on a binding starts assignment. Check timeout and swapping. Wrap from
   Device to Reset. Press Cross once, then Triangle. Verify the bindings remain. Press Cross twice and verify
   only the selected device resets.
6. On Mouse and Feedback, adjust values with Left and Right. Cross on a value must leave it unchanged.
   Check Adaptive Triggers with a DualSense in Modern.
7. Switch HD Menus off and on without leaving Display. Return to the same entry after opening a page. In HD,
   change HUD width and resize through 4:3, 16:9, 21:9 and 32:9. Check pointer targets, wrap, long German help
   and the legends on links, settings, bindings and confirmations. Repeat the navigation in classic mode.
8. Open Camera from Controls, change one axis and return to Camera with Triangle. Under Audio and Language
   adjust both volumes, stereo and subtitles. Under Gameplay change Quick Select pause and both help switches.
   Check the same values on re-entry and on a save reload. Cancel Quit.
9. With a disposable card, save to an empty slot. Reopen it and cancel overwrite with Triangle. Open Load
   and check all four rows. Move between empty and occupied slots by pad and mouse, then load the test slot.
   At the title repeat Load and check New Game on an occupied slot. In HD, choose Yes and press Cross or Enter. Verify that No, Escape and right click leave the slot intact.
   Return to pause and inspect the inventory, weapons and Quick Select. Press Start to resume play.

## Implementation and capture

The existing menu-frame hook receives four data addresses from the recompiler for each image. These locate the
loaded string table, label metrics, texture descriptors and texture bank. No new game function is intercepted.
The game thread publishes an immutable list to the GS. The list replaces the plate and label packets
in the game render target. The original widgets draw the pause index, equipment, maps, missions and
other specialised pages. See the [page inventory](native-menus.md) for the routes and ownership.

Cards and blocking questions use a separate picture. The GS keeps the background dimming strips and
reads the resulting scene once at its rendered size. The four summaries come from `0x139410` and
the active slot from `0x1a7c08`. Planet thumbnails come from the preview widget at runtime. The game
keeps ownership of card I/O. While the flag at page offset `0x138` is set, the localized label at
`0x13c` replaces the slot actions. The overwrite question uses phase 3 at `0xe4` for the same purpose. See [paused frames](../engine/docs/gs-paused-frames.md).
Blocking questions suspend their parent page. The port lays out the message and presents Yes and No on binary questions.
No is the initial choice. Use the arrow keys or D-pad to select an answer, Enter or Cross to confirm,
Escape or Triangle to cancel, or click the answer. Single-action notices keep their original prompts.

For headless tests set `RAC2_GRAPHICS_PAGE=1`, `RAC2_HD_MENUS=1` or `0`, `RAC2_MRP_OUTPUT=1920x1080`, `RAC2_ASPECT=1.777778`,
and `RAC2_HUD=0` through `4` (0 4:3, 1 16:9, 2 21:9, 3 Fit Screen, 4 32:9: the numbers of `hud=` in settings.ini). Set `RAC2_DUMP_MENU` to an existing directory for card and blocking question images.
The cadence follows `RAC2_DUMP_FROM` and `RAC2_DUMP_EVERY`. `RAC2_DUMP_PICTURE` captures GS output, including the extended lists and classic pages. Set both variables to the same directory for the tests. Use `RAC2_POINTER_LOG=1` to trace selected rows and `RAC2_SIM_POINTER`
for mouse tests. The default keyboard and pad bindings are checked in `rac2-controls-tests`.

## Repeatable pad run

Use an empty save directory and a fresh settings profile. The script confirms a **keyboard and mouse reset**.
Set `RAC2_CONTROLS_FILE` to a disposable file and isolate the XDG data and config directories before running it.

Use the contents of [pad_hd_menus.txt](../tools/test/pad_hd_menus.txt) as `RAC2_PAD_SCRIPT` for 8,650 frames
of `rac2-boot`. Enable `RAC2_VCLOCK=1`, `RAC2_GPU_GS=1`, `RAC2_RENDERER=mrp`, `RAC2_WARP=1`,
`RAC2_GRAPHICS_PAGE=1`, `RAC2_HD_MENUS=1` and `RAC2_POINTER_LOG=1`. Set `RAC2_DUMP_FROM=600` and
`RAC2_DUMP_EVERY=100` for a new, empty capture directory. Save standard error and standard output together.
Run `python3 tools/test/check_hd_menus.py LOG --pictures DIRECTORY` to check the selections across both menus,
switch styles in both directions, check the two reset paths and verify the return from classic mode.

| Frames | Expected result |
| --- | --- |
| 900, 1100, 1200, 1400, 1700, 1900 | Title Options, Controls, Third Person, Modern, Buttons, Display |
| 4900, 5100, 5400 | Pause, Options, Controls |
| 5600, 5700, 5800 | Modern, Third Person, Modern with changed aim distance |
| 6100, 6200, 6400 | Buttons, keyboard binding, Reset awaiting confirmation |
| 6500, 6600, 6700 | Cancel, arm again, confirm |
| 6900, 7300, 7800 | Mouse, Feedback, Display |
| 8200, 8400, 8600 | Classic, HD at the same row, resumed game |

Repeat the same setup with the following short tours. Each one needs its own empty profile and save directory.

| Pad script | Frames | What to check |
| --- | --- | --- |
| [Title](../tools/test/pad_hd_front.txt) | 3,200 | Controller, Camera, Graphics, Audio and Language, Gameplay and Exit. Return to the title on Options |
| [Assignments](../tools/test/pad_hd_device.txt) | 2,350 | Select a binding, listen for a button, cancel and return |
| [Pause settings](../tools/test/pad_hd_tour.txt) | 8,160 | Visit all three styles, Camera, Graphics, Audio and Language and Gameplay. Cancel Quit and Exit |
| [Help](../tools/test/pad_hd_help.txt) | 6,300 | Open Controls, Moves, Weapons and Gadgets. Each returns to the same entry in Help |
| [Inventory](../tools/test/pad_hd_inventory.txt) | 10,100 | Follow the [page inventory](native-menus.md) including the map and mission screen |

For the Help tour, run a devtools build with `RAC2_DEVTOOLS_SCRIPT=3400:unlock` and check
`python3 tools/test/check_hd_menus.py LOG --guides --pictures DIRECTORY`. The selection and preview should
change on all three illustrated pages. On a separate fresh run without the unlock, check that Gadgets
shows the empty message. Try `RAC2_SIM_POINTER='4701:@3l;5201:@0l'` to select a move and a weapon.

## Memory card regression

Use [pad_hd_slots.txt](../tools/test/pad_hd_slots.txt) for 7,200 frames with the same options and a **fresh,
disposable** `RAC2_SAVE_DIR`. Set `RAC2_DUMP_FROM=3900` and `RAC2_DUMP_EVERY=50`. This run creates a save. Run
`python3 tools/test/check_hd_menus.py LOG --slots --pictures DIRECTORY`. Check the creation prompt at 4300,
the empty cards at 4800, the saving notice at 5050 and the occupied first slot at 5300. Overwrite starts on No at 5500. Left selects
Yes at 5600. Right and Cross cancel and restore the selected card. Load must list the same data at 6700.
Check that moving to slot two and backing out returns to Load. Relaunch with a copy of that save directory and
[pad_hd_load.txt](../tools/test/pad_hd_load.txt) for 5,700 frames. Use a fresh capture directory with
`RAC2_DUMP_FROM=800` and `RAC2_DUMP_EVERY=100`. Run `python3 tools/test/check_hd_menus.py LOG --load --pictures DIRECTORY`
to check the loading notice and the return to level 01. Verify Load from the title, a change of slot,
New Game on an occupied slot, cancellation of the overwrite and a return to the saved level through Load.

## Original controls and Lock-On

Use [pad_hd_lock_on.txt](../tools/test/pad_hd_lock_on.txt) for 2,750 frames with a fresh Third Person profile and
the same input logging. Run `python3 tools/test/check_hd_menus.py LOG --lock-on`. The item just before Reset
should change from Lock-On to Previous Weapon after switching to Modern. The controls tests also check the
shortcut on the keyboard and mouse and the mapping of both physical triggers with Trigger Fire on and off.
In a progressed save, compare a weapon with the Lock-On Mod from Slim Cognito with one without the mod.
Switch back to Third Person and check that the original binding still works.

### Exit from the HD main menu

The last row of the main menu opens **Exit to Desktop**. The first press
selects **No**. Choose **Yes** with Left or Right and press Cross again to
close. Triangle cancels. The same confirmation is available in Options.
Quit Game in pause still returns to the title.

For a headless check use the HD menu test setup with
`tools/test/pad_hd_exit.txt` and 1100 frames. The first confirmation is
cancelled. The second closes the process after the press at vsync 1050.
Run `python3 tools/test/check_hd_menus.py LOG --desktop` on its pointer trace.
