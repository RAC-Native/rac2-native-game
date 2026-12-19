# Menu settings

**Options → Display → HD Menus** changes presentation immediately. This is independent of the window size,
3D render resolution and graphics preset. It defaults to on. The host writes `hd_menus=0` or `hd_menus=1`
in settings.ini. Existing input files keep their formats. See [Controls](controls.md) and [Graphics](graphics.md)
for the settings specific to Going Commando.

The HD page fills the window. It uses a 1280 × 720 design at 16:9, the same height at 4:3 and more horizontal
space on wider displays. **HUD** limits the width of the interactive area. The outer rails always reach the edges.
Classic mode keeps the game's panels and draws the same sections with its labels. The developer switch
`RAC2_PAUSE_SECTIONS=0` still selects the old four-row PC pages.

## Input regression checklist

Run with a disposable profile for the assignment and reset checks.

1. At the title, open Options. From a level, press Start, move down five rows to Options and open it. Check
   that Start appears only in pause. Check the end of each Options list, then wrap to the beginning.
2. Open Controls with Cross. Move through all five entries. Neither Left nor Right opens any of them.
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
8. Check Camera, Sound, Classic pad, Save, Load and quit confirmations. Cancel without writing or quitting.
   Return to pause and inspect the inventory, weapons and Quick Select. Press Start to resume play.

## Implementation and capture

The existing menu-frame hook receives four data addresses from the recompiler for each image. These locate the
loaded string table, label metrics, texture descriptors and texture bank. No new game function is intercepted.
The game thread publishes the selected page and labels. The host presents one complete picture.
The GS stage reads the scene the game uploads to block `0x1e80` before the dimming pass. The menu
uses this frozen scene at the edges and through the translucent list. It keeps the selected row opaque.
The font and controller symbols come from the loaded game. The line icons are drawn by the port.
For pages with game-owned previews the GS stage replays the content into a private surface using the engine's
software GS. The observer runs before the HUD aspect transform so grids and their pointer targets agree.
Blocking questions suspend their parent page. The HD renderer uses the game's glyph positions and pad
symbols for these questions, including Circle to create a save file and Cross to quit. This pass never
writes to the game's local memory.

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
