# RAC2 HD menu inventory

**Options → Display → HD Menus** selects the presentation. The switch is live. Both modes use the same saves, bindings, player settings, unlock conditions and game actions. See [settings](settings.md) for the controls and test profile.

## Rendering and input

The existing per-image menu frame hook claims presentation during entry, before a widget has focus. It keeps the last page during a page transition. In HD the RAC2 GS replica and the MRP 2D reader consume packets for the menu targets before the aspect transform and renderer. The game thread calls `gpu_drain()` once on entry and once on exit. This lets the GS finish parsing the previous packets before the menu filter changes state. Otherwise the filter can discard part of the terrain from a queued gameplay frame. Classic mode passes the packets through.

A transition can upload a background while the display still shows the gameplay HUD. The menu arms capture only when it publishes the first populated page. The GS waits for a full tiled upload of the back buffer at block `0x1e80` followed by the dimming strips. It consumes the strips and requests the rendered image for that frame. The request travels in the draw queue with that frame. A stale response from a previous opening is discarded. The host submits one picture.

The pause menu's first page is the game's own, and Options, Controls, Style and Buttons in the pause menu are drawn in the game's blue panels (`rc_menu_list`). On those pages the packets reach the GS: `list_packet` keeps the plate's triangles, lengthens the panel and writes the rows with the game's font. `menu_native` and `menu_begin` pass from one kind of page to the other. The full picture stays up while the last consumed frames leave the queue, a list stays until the picture after it is ready, and one capture of the frozen scene serves the whole pause. A question asked from a list takes the full picture.

On the other pages the port owns the screen, rows, grids, wheel, descriptions and pointer coordinates. The logical height is 540 points, or 720 design pixels. The width follows the window. HUD limits the interactive span to 4:3, 16:9, 21:9 or the full window. The same layout computes draw rectangles and pointer targets. The selected cell is a zone, row and column. The port sends that selection back to the game so equipping, committing a ring and updating a preview use gameplay state.

The game still runs its menu dispatcher. Some widgets prepare translated text and preview textures in their draw routines. The port uses their text runs or isolated image data. It never samples a picture of the complete menu. The HD settings page skips the Camera widget draw. The reference pages keep the Help index on the originating row, handle their own scrolling and consume Back locally. There is no new recompiler hook. The [engine capture and restore paths](../engine/docs/gs-paused-frames.md) preserve the resolution of the scene.

## Page census

Addresses below identify static page records in level 01 of SCUS-97268 v1.01. Other level images relocate these pages. They are debugging landmarks, not a dispatch table. The title image has its own main menu and option list. Some branches are conditional on progress or the location where the pause was opened.

| Route | Level 01 records in hexadecimal | Presentation and data |
| --- | --- | --- |
| Pause | 282f78 | Enabled categories from the pause object, including conditional entries |
| Weapons | 283990 | 24 slots, current upgrade, ammunition and streamed preview |
| Gadgets | 283798 | Hand tools, backpacks and boots, with the missing hand cell excluded |
| Quick Select | 283ca8 | Weapons, hand tools and eight destinations. L1/R1 move between destinations. L2/R2 change rings when enabled |
| Items | 287dd8 | Headgear, armour, inventory and four counters with separate symbols |
| Help | 2844b8 | Index with per-entry descriptions |
| Monsterpedia and Ship help | 2846e0, 286f98 | Dynamic reader for text and preview data |
| Help Log, Controls, Moves, weapon and gadget guides | 2848d0, 287b78, 2853e0, 286ba8, 286da8 | Port reference pages using acquired messages, current bindings, move labels and item records |
| Options and original children | 2856e0, 2852b0, 286a78, 287120, 2874b0, 287a48 | Grouped Display, Graphics, Controls, Audio & Language, Gameplay and exit actions. Port sections are created at runtime |
| Save, Load, overwrite | 287688, 2877b8, 2884c0 | Four cards, planet thumbnails and explicit confirmation |
| Alternate entry, title and option branches | 2830a8, 2831d8, 283308, 283438, 287250, 287380, 28a750 | Menu list and settings adapters |
| Additional load, new-game and card prompts | 28aa08, 28ab38, 28ad58, 28ae88, 28b008 | Same slot and question adapters |
| Special | 2858c8 | Index gated by the game's unlock flags |
| Cheats and Skill Points | 285a50, 285b80 | Dynamic rows with the game's highlighted selection |
| Movies, galleries and nested extras | 285d70, 285f08, 2860a0, 286238, 2863d0, 2865c0, 2867b0, 286948 | Dynamic reader. Actual movie playback remains with the movie player |
| Map and Missions | 283de0, 2840e8 | Map tiles, markers, planet, local actions, mission description and preview |
| Ship and destination missions | 2880d8, 2882d0 | Destination list and mission adapter |
| Conditional pause branch | 288698, 288a10, 288f70, 2891b8, 2894c8, 289758, 289a38, 289dc8 | Generic list or dynamic reader by focused widget |
| Other standalone list branch | 28a280, 28a4a0, 28a620, 28a880 | Generic list or dynamic reader by focused widget |
| Blocking questions | Parent state | Two selectable answers for save creation, starting without a save and quit. Single-action notices retain their button |

The vendor strip uses a separate in-world purchase loop outside this dispatcher. Its pointer mapping and purchase behaviour are unchanged. The in-game weapon wheel is also separate from the pause menu's Quick Select editor.

## Verification

Build and run `rac2-menu-tests` for synthetic MRP packets without game assets. It checks consumption before focus, classic pass-through, isolated preview and glyph extraction, and stale page rejection. Run `rac2-controls-tests` for the controller settings.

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

For continuous opening captures use [pad_hd_opening.txt](../tools/test/pad_hd_opening.txt) through frame 3770 with the MRP at 640×480, HUD 0 and a cadence of one starting at 3596. Run the checker with `--opening --pictures DIRECTORY`. It checks that the game's own pause page opens without a full picture, that Weapons keeps one from its first frame to its last over an unchanged scene, and that the pause page is back when it goes. The script checks the ground at Ratchet's feet against the last gameplay frames. The checker verifies the exposed pixels while Weapons is up. Check the images immediately before the freeze visually. Repeat with HD disabled for a visual comparison.

At higher resolutions use a cadence of ten and run `python3 tools/test/check_hd_menus.py LOG --pictures DIRECTORY --background 3650 3680`. The test checks the exposed margins pixel by pixel against the same frame after HD dimming. Use matching output and menu dimensions.

For a second opening use [pad_hd_reopen.txt](../tools/test/pad_hd_reopen.txt) through frame 4220 with `RAC2_GS_DEPTH=2` and 1280×720 output. Start at 600 and capture every 40 frames. Check `--background 800 3680 4120`. The two Weapons views at 3680 and 4120 must differ because the right stick moves the camera between them.

For a scaled classic comparison, repeat with `RAC2_RENDERER=replica RAC2_SCALE=3 RAC2_HD_MENUS=0` and inspect the scene at 3600 and 3620. With HD enabled, use the same scale, capture at 1536×1344 to match the replica output and check `--background 3650 3660 3680`. Verify that the weapon counter from the preceding gameplay frame is absent.

For mouse coverage of the inventory script set `RAC2_SIM_POINTER=3850:@1;3880:@0;5430:#4l` as one quoted value. The weapon selection must follow the first two targets and destination five must highlight on click.

A fresh save does not establish coverage of unlocked media, populated Monsterpedia entries, travel to additional planets, optional challenge pages, advanced weapon variants or purchases. Check those with a progressed save before treating the census as a complete playtest.
