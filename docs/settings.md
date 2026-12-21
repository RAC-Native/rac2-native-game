# Menu settings

**Options → Display → HD Menus** changes presentation immediately. This is independent of the window size,
3D render resolution and graphics preset. It defaults to on. The host writes `hd_menus=0` or `hd_menus=1`
in settings.ini. Existing input files keep their formats. See [Controls](controls.md) and [Graphics](graphics.md)
for the settings specific to Going Commando.

The HD window sits over the paused scene. It uses a 1280 × 720 design at 16:9, the same height at 4:3 and more horizontal
space on wider displays. **HUD** limits the width of the interactive area.
Classic mode keeps the game's panels and draws the same sections with its labels. The developer switch
`RAC2_PAUSE_SECTIONS=0` still selects the old four-row PC pages.

## Where settings live

The title and pause share **Controls, Display, Graphics, Audio & Language, Gameplay** as sibling
categories, in that order. Pause starts with Save and Load and ends with Quit Game and Exit to Desktop.
The title has Exit to Desktop. HD shows the entire index. The classic list scrolls over the same entries.

| Section | Contents |
| --- | --- |
| Controls | Controller, Style, Camera, Buttons, Mouse, Feedback |
| Display | HD Menus, window, presentation, HUD, field of view, detail and device options |
| Graphics | Original or Enhanced, preset and ambient occlusion |
| Audio & Language | Music, effects, Mono/Stereo, text, voice, subtitles |
| Gameplay | Cutscenes, fades, Buy All Ammo, ring count, Pause on Focus Loss (off), Quick Select pause, help text, spoken help, speed |

Camera edits the two original inversion words and the three rotation speeds. Feedback presents one
strength control. A save with the motors disabled reads Off and the next increase starts at Low.
Merely visiting the page never writes a setting. The two language choices retain their existing timing.
Text applies on load. The audio levels and subtitle switch use the game's settings block.

Style tabs come from the supported styles in `src/host/controls_menu.cpp`. The current player implements
Third Person and Modern. Lock-On in Buttons sends both triggers. Lock-Strafe would require a movement and
camera implementation before enabling its style bit. The shared UI can already enumerate additional styles.

## Input regression checklist

Run with a disposable profile for the assignment and reset checks.

1. At the title, open Options. From a level, press Start, move down five rows to Options and open it. Check
   that Start appears only in pause. Check the end of each Options list, then wrap to the beginning.
2. Open Controls with Cross. Move through all six entries. Neither Left nor Right opens any of them.
   Cross opens each one. Triangle returns to that entry, and another Triangle returns to Controls in Options.
3. On Controller, choose a pad with Left and Right. Cross listens for the next pad. Test disconnect and reconnect.
4. On Style, use L1 and R1 in both directions. Check the Modern aim rows, both views, and both ends of a
   scrolling list. Switch to Third Person while on the last row. The selection must stay valid.
5. On Buttons, change device. Cross on a binding starts assignment. Check timeout and swapping. Wrap from
   Device to Reset. Press Cross once, then Triangle. Verify the bindings remain. Press Cross twice and verify
   only the selected device resets.
6. On Mouse and Feedback, adjust values with Left and Right. Cross on a value must leave it unchanged.
   Check Adaptive Triggers with a DualSense in Modern.
7. Switch HD Menus off and on without leaving Display. Return to the same entry after opening a page. In HD,
   change HUD width and resize through 4:3, 16:9, 21:9 and 32:9. Check pointer targets, wrap, long German help
   and the legends on links, settings, bindings and confirmations. Repeat the navigation in classic mode.
8. Open Camera from Controls, change one axis and return to Camera with Triangle. Under Audio & Language
   adjust both volumes, stereo and subtitles. Under Gameplay change Quick Select pause and both help switches.
   Check the same values on re-entry and on a save reload. Cancel Quit.
9. With a disposable card, save to an empty slot. Reopen it and cancel overwrite with Triangle. Open Load
   and check all four rows. Move between empty and occupied slots by pad and mouse, then load the test slot.
   At the title repeat Load and check New Game on an occupied slot. In HD, choose Yes and press Cross or Enter. Verify that No, Escape and right click leave the slot intact.
   Return to pause and inspect the inventory, weapons and Quick Select. Press Start to resume play.

## Implementation and capture

The existing menu-frame hook receives four data addresses from the recompiler for each image. These locate the
loaded string table, label metrics, texture descriptors and texture bank. No new game function is intercepted.
The game thread publishes the selected page and labels. The host presents one complete picture.
Once the first page is ready, the GS waits for the paused scene upload and the dimming strips that follow it.
The drawing thread reads the visible output at its rendered size once per opening.
The menu uses this frozen image at the edges and through the translucent list.
The selected row stays opaque. In classic mode the game draws its own menu and
the renderer preserves the full-resolution back buffer on a matching upload. See
[paused frames](../engine/docs/gs-paused-frames.md).
The font and controller symbols come from the loaded game. The line icons are drawn by the port.
The slot pages use four HD cards. The game supplies its summary records at `0x139410` and active slot
at `0x1a7c08`. The planet preview widget supplies a 256 × 128 indexed image as each planet is visited.
The UI caches that image in memory. An icon stands in while a preview is unavailable. The original slot
page and overwrite panel are never composited into the HD window. The card routines still perform all I/O.
The [HD page inventory](native-menus.md) describes the grid and wheel navigation, entry transitions,
map data and dynamic pages. Only isolated preview images and map geometry use a private image target.
Blocking questions suspend their parent page. The port lays out the message and presents Yes and No on binary questions.
No is the initial choice. Use the arrow keys or D-pad to select an answer, Enter or Cross to confirm,
Escape or Triangle to cancel, or click the answer. Single-action notices keep their original prompts.

For headless tests set `RAC2_GRAPHICS_PAGE=1`, `RAC2_HD_MENUS=1` or `0`, `RAC2_MRP_OUTPUT=1920x1080`,
and `RAC2_HUD=0` through `3`. Set `RAC2_DUMP_MENU` to an existing directory to save the HD pictures as PPM.
The cadence follows `RAC2_DUMP_FROM` and `RAC2_DUMP_EVERY`. `RAC2_DUMP_PICTURE` captures the underlying GS
output, including classic pages. Use `RAC2_POINTER_LOG=1` to trace selected rows and `RAC2_SIM_POINTER`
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

## Memory card regression

Use [pad_hd_slots.txt](../tools/test/pad_hd_slots.txt) for 7,200 frames with the same options and a **fresh,
disposable** `RAC2_SAVE_DIR`. This run creates a save. Run
`python3 tools/test/check_hd_menus.py LOG --slots --pictures DIRECTORY`. Check the creation prompt at 4300,
the empty cards at 4800 and the occupied first slot at 5300. Overwrite starts on No at 5500. Left selects
Yes at 5600. Right and Cross cancel and restore the selected card. Load must list the same data at 6700.
Check that moving to slot two and backing out returns to Load. Relaunch with that directory and open
Load from the title to check that the saved game starts. Try New Game on the occupied slot and cancel.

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
