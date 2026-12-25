# RAC2 menu inventory

**Options → Display → HD Menus** selects the presentation. The switch is live. Both modes use the same saves, bindings, player settings, unlock conditions and game actions. See [settings](settings.md) for the controls and test profile.

## Rendering and input

The setting keeps the key `hd_menus`. With it enabled the menu dispatcher has three destinations.

1. `present_list` publishes the main menu, grouped settings and list indexes. The GS consumes only the plate, related pictograms and text. It writes the extended rows, title, counters, scroll marks, help and prompts into that same target. `ListLayout` also supplies pointer targets. Reference pages use the same path and keep the Help cursor at the entry that opened them.
2. Widgets with their own game layouts keep their packets and input. This includes the pause index, Gadgets and Items, illustrated Help pages, maps, missions, unlockable readers and movies. The original widgets position their own pictures and handle animation, selection and navigation. The pointer uses the same widget coordinates as Classic.
3. Save, Load, New Game and blocking questions use `CardScreen`. The card routines supply slots, summaries, thumbnails and I/O. Questions run their own loop without a parent update. The observer reads the prompt glyphs and identifies the affirmative button on binary questions. No is initially selected. `CardLayout` supplies the click targets and row geometry.

The GS drains queued packets before the consumer changes. An opening captures the rendered scene once, after its tiled upload and the game's own dimming strips. Cards and blocking questions use that picture directly. Both rendering paths use `MenuPainter` for the panel, labels and button strip. Both use label metrics from slot 2, including horizontal offsets for accent marks. [HD Fonts](../fonts/README.md) supplies the corresponding masks when enabled. See [paused frames](../engine/docs/gs-paused-frames.md). A new opening gets its own generation. Classic and `RAC2_PAUSE_SECTIONS=0` bypass the extended presentation. The weapon grids have their own per-image bindings.

## Weapon grids

For local development set `RAC_ENGINE_DIR` to the matching engine checkout with `rac/ui/sections.h`. Regenerate the translations after changing the bindings in `tools/recomp/fixes.py`. Builds with the older release pin keep the original grids. In HD Menus the two pages in `rc_weapon_menu.cpp` own the sections, navigation, cell geometry and mouse targets. They call the game's widgets for the art, text, animations, wheel and preview. Classic mode, `RAC2_PAUSE_SECTIONS=0` or an invalid source list leaves the original implementation in charge.

The level supplies both read-only lists. Standard cells can take focus even when unowned. The gap in the hand tools and unused extension cells take no focus. Each enabled extension supplies its own cells and a translated title. With LaserMines available the weapons shrink to 78% and Recovered appears underneath. Down from the last row enters it. Up returns to the previous column. In Quick Select choose a destination with L1/R1, the wheel buttons or scrolling, then use Cross or click the source.

The recovered item covers a slot in the HUD table. Each ring keeps its own choice. Moving or disabling the item reveals the underlying slot. With no explicit placement it uses the first empty slot. On a full ring the next/previous bindings can still reach it. The original question mark also stands in for the missing weapon preview. A successful card write stores the three choices beside `.rings` in `.recovered`. The format is `recovered-v1` and three numbers, zero for automatic placement or 1 through 8 for an explicit slot. The serializer restores the ordinary values for the held weapon, ammo and experience in the copy before the game's checksum. No ownership bit is granted.

## Native UI resolution

The MRP draws the title and paused screens into the same back buffer
that holds 3D in a level. The first dimming strip over a complete tiled
upload marks a UI pass. The GPU uses the display scale for both axes
until geometry returns to the buffer. This also covers the classic
layout. It leaves 3D resolution, HUD placement, font density and input
coordinates unchanged. See [the engine hook](../engine/docs/gs-paused-frames.md).

For a regression run use the [isolated profile](settings.md#repeatable-pad-run)
with `pad_hd_menus.txt`, `RAC2_MRP_OUTPUT=5120x1440`, `RAC2_ASPECT=3.55555556`
and `RAC2_HUD=3`. Run 955 frames and capture pictures 600 and 900.
Repeat with `RAC2_MRP_RENDER_SCALE` set to 50, 100 and 150. Save each run
in its own directory with `log` and `pics/`. Run
`python3 tools/test/check_native_ui.py HALF NORMAL HIGH` with these directories.
The test checks the UI target width and compares the two frames across
all three settings. For the old route use `RAC2_MRP_RT_SCALE=4`.

## Page census

Addresses below identify static page records in level 01 of SCUS-97268 v1.01. Other level images relocate these pages. They are debugging landmarks, not a dispatch table. The title image has its own main menu and option list. Some branches are conditional on progress or the location where the pause was opened.

| Route | Level 01 records in hexadecimal | Presentation and data |
| --- | --- | --- |
| Pause | 282f78 | Enabled categories from the pause object, including conditional entries |
| Weapons | 283990 | Section grid with current upgrade, ammunition and streamed preview |
| Gadgets | 283798 | Hand tools, backpacks and boots, with the missing hand cell excluded |
| Quick Select | 283ca8 | Weapons, hand tools and eight destinations. L1/R1 move between destinations. L2/R2 change rings when enabled |
| Items | 287dd8 | Headgear, armour, inventory and four counters with separate symbols |
| Help | 2844b8 | Game index with pictograms and per-entry descriptions |
| Monsterpedia and Ship help | 2846e0, 286f98 | Game text and preview widgets |
| Help Log and Controls | 2848d0, 287b78 | Extended reference lists using acquired messages and current bindings |
| Moves, weapon and gadget guides | 2853e0, 286ba8, 286da8 | Game previews and descriptions. HD shows an empty message until the first hand tool is acquired |
| Options and original children | 2856e0, 2852b0, 286a78, 287120, 2874b0, 287a48 | Grouped Display, Graphics, Controls, Audio and Language, Gameplay and exit actions. Port sections are created at runtime |
| Save, Load, overwrite | 287688, 2877b8, 2884c0 | Four blue rows, planet thumbnails and explicit confirmation and localized progress notices |
| Alternate entry, title and option branches | 2830a8, 2831d8, 283308, 283438, 287250, 287380, 28a750 | Extended lists on the title and both Options routes |
| Additional load, new-game and card prompts | 28aa08, 28ab38, 28ad58, 28ae88, 28b008 | Same slot and question adapters |
| Special | 2858c8 | Index gated by the game's unlock flags |
| Cheats and Skill Points | 285a50, 285b80 | Game lists with their own highlighted selection |
| Movies, galleries and nested extras | 285d70, 285f08, 2860a0, 286238, 2863d0, 2865c0, 2867b0, 286948 | Game galleries, unlock checks and movie playback |
| Map and Missions | 283de0, 2840e8 | Map tiles, markers, planet, local actions, mission description and preview |
| Ship and destination missions | 2880d8, 2882d0 | Destination list and mission adapter |
| Conditional pause branch | 288698, 288a10, 288f70, 2891b8, 2894c8, 289758, 289a38, 289dc8 | Extended list for supported index widgets, game layout otherwise |
| Other standalone list branch | 28a280, 28a4a0, 28a620, 28a880 | Extended list for supported index widgets, game layout otherwise |
| Blocking questions | Parent state | Two selectable answers for save creation, starting without a save and quit. Single-action notices retain their button |

The vendor strip uses a separate in-world purchase loop outside this dispatcher. Its pointer mapping and purchase behaviour are unchanged. The in-game weapon wheel is also separate from the pause menu's Quick Select editor.

## Verification

Build and run `rac2-menu-tests` for synthetic MRP packets, section navigation, ring edits and sidecar persistence without game assets. It checks consumption before focus, classic pass-through, rejection of unrelated preview pixels, prompt glyph extraction, and stale page rejection. Run `rac2-controls-tests` for the controller settings.

Run the scripts in [settings](settings.md) with a disposable profile. Use [pad_hd_inventory.txt](../tools/test/pad_hd_inventory.txt) for 10,100 frames, starting at an empty title profile. Set `RAC2_DUMP_FROM=3500`, `RAC2_DUMP_EVERY=100` and direct both picture dumps to the same fresh directory. Then run `python3 tools/test/check_hd_menus.py LOG --inventory --pictures DIRECTORY`.

| Frames | Inspect |
| --- | --- |
| 3700 through 4200 | Pause, first weapon, second weapon and empty cell |
| 4700 and 5000 | Hand tools and backpacks |
| 5400 and 5700 | Change wheel destination, then change source weapon |
| 6100 and 6300 | Platinum bolts and moonstones |
| 6700, 6900, 7600, 7800 | Help, Monsterpedia, Help Log and return to Help Log row |
| 8300, 8400, 9000 | Special index, Cheats and Skill Points |
| 9500, 9700, 9900 | Resume, local map and missions |

For continuous opening captures use [pad_hd_opening.txt](../tools/test/pad_hd_opening.txt) through frame 3770 at 640×480 with HUD 0 and a cadence of one starting at 3596. Use `--opening --pictures DIRECTORY` to check the transition to Weapons and back. The entire sequence belongs to the GS.

For a second opening use [pad_hd_reopen.txt](../tools/test/pad_hd_reopen.txt) through frame 4220 with `RAC2_GS_DEPTH=2` and 1280×720 output. Start at 3600 and capture every 40 frames. The Weapons views at 3680 and 4120 must differ because the right stick moves the camera between them.

For the card and answer backgrounds use `--background 4300 4800 5050 5500 6700` with the slot script and both dumps at the same widescreen size. The checker compares both margins against Options at frame 4000. For the gameplay lists, test the left and right margins directly in the GS pictures. Compare with Classic in the same scene, using the same display and HUD settings.

For mouse coverage of the inventory script set `RAC2_SIM_POINTER=3850:@1;3880:@0;5430:#4l` as one quoted value. The weapon selection must follow the first two targets and destination five must highlight on click.

A fresh save does not establish coverage of unlocked media, populated Monsterpedia entries, travel to additional planets, optional challenge pages, advanced weapon variants or purchases. Check those with a progressed save before treating the census as a complete playtest.
