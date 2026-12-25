# Widescreen and field of view

Options > Display > Aspect Ratio (4:3, 16:9, Fill Screen: the window's shape from 4:3 to 32:9) and Field of View
(75 % .. 150 % of the original's, both angles; `fov=` in settings.ini). As rac1-native's (its docs/rendering.md,
"Widescreen and render scale", `src/game/render/render_view.cpp`): **the game only ever sees its own 4:3 view**; a
wider one exists only while the frame is drawn. Testing: `RAC2_ASPECT=<w/h>` and `RAC2_FOV=<percent>` for rac2-boot.

## The picture

The GS frame stays the game's (512 x 448 in the levels); the 3D is projected wider into it (Hor+) and the picture is
shown at the view's shape (with the MRP, drawn at the window's resolution from the GS's coordinates). The 2D the EE
draws (the HUD, the menus, the text) is narrowed about the frame's centre by the view's widening, so that it keeps its
shape once the picture is widened (`gs::set_hud_squeeze`, `Gs::squeeze_2d`). Full-screen 2D (fades, fills, the frame's
copies and post effects) is left as it is: it reaches the picture's edges.

Pictures keep their 4:3 shape, black at the sides, as rac1-native's: the movies, the front end's pages (the legal
screen, the intro's text), what the game loads as a picture. A picture is told from a copy of a drawn frame (both are
textured from a screen's memory) by how it got there: host -> local transfers this frame or the last, in a frame's
format (32 or 24 bits), loaded as the texture reads it (the same width), covering together at least a quarter of a
512 x 448 screen (the first movie arrives in 16 x 16 macroblocks, a row of them per transfer), with no 3D drawn into
that memory since (`Gs::sq_uploads_`). The first movie's pictures loaded straight into the frame (the host's type-7
primitive) are narrowed while a movie plays; the game's own player's strips are narrowed as the 2D. Before this the
movies were zoomed by the view's widening (2.67 at 32:9: cut and blurred; `RAC2_MOVIE_FILL=1` still does that), the
front end's pages were stretched. The main menu (its 3D behind the boxes) and the space flight to a planet stay wide.

**The game's own 16:9 option** (Options, its byte 0x1a7bb1; `RAC2_GAME_WIDE=1` sets it in a test run) makes the
game's frame 16:9 squeezed into 4:3, for a 16:9 TV: its view cropped vertically (the projection's +0xb4 times 0.75),
its movies zoomed to fill the frame; its 2D (the HUD, the menus) is still drawn for 4:3 (it looked stretched on such a
TV). With it the widened copy widens the view from 16:9 (the view's aspect over 16:9, not 4:3), the moby pass's own
vertical test takes the game's 0.75, and the pictures keep a 16:9 box (`gs::set_picture_squeeze`: the view's aspect
over the game's, polled at each frame drawn and each movie); the 2D keeps its 4:3 shape as without it. So at 32:9 the
movies are pillarboxed 16:9, at 16:9 they fill the picture. There is no host setting for the movies' shape: it is the
game's option, whose movies are made for it. Checked at 32:9 and 16:9 (the title loop, the main menu, level 1): every
`rand` call the same in the two (424,356 to vsync 3,600).

The HUD's 3D models (the health frame's icon, the weapon's icon, the pause menu's buttons) have a projection of their
own, drawn by the EE as 2D, depth tested at depths the world's effects use too. Their horizontal scale is the game's
own (`rc::wide_hud_scale`), and their primitives are narrowed with the 2D: what the model draw appends to the HUD's
packets, between a host call at its start and one at its return (`fixes.py` `_wide_hud`, `rc::hud_model_in / out`),
is the HUD's (`Gs::set_hud_side` 3), found by the chain tag too for the data a `ref` tag points to elsewhere
(`rc::hw_dma_tag`). Every HUD slot and widget notes its packets so (a side element's note wins). The weapon's icon is
not one of them yet (see Limits).

## The projection: the game's, and a widened copy while drawing

The camera's projection function (one per image; `fixes.py` `_wide_view` finds it by its derivation of the vertical
view scale +0xb4 from the horizontal +0xb0, camera 0x1bd9c0 on the levels) is the game's own. The frame's drawing (the
function that draws the world, the mobys and the HUD and moves the camera between them, level 1's 0x2db388; found by its
start in every image, `_render_window`) is bracketed by `rc::view_window_open / close`. While it runs:

- at its start, and after each of the game's own projections inside it (a host call at the projection's return), a
  widened copy of the projection runs (`view_shadow`): the whole function again, on a copy of the context, with +0xb0
  times the view's widening and the field of view, +0xb4 times the field of view (`wide_view_out`);
- what that copy changed is noted byte by byte with the game's value: the pages it wrote in its first runs (the whole
  RAM compared, 4 times per projection function; level 1's writes 2 pages), the scratchpad, the stack below the caller;
- when the drawing ends every such byte still holding the widened value gets the game's back (a byte written since by
  anything else is left), as rac1-native's `render_view_projection_undo`.

So the game's update, which runs between two drawings, reads the game's own projection, its frustum and its view
scales. With the frame's drawing not seen for 4 vsyncs (none known so far) the game's own projections are widened
themselves, as before this (the picture right, the state not kept).

The camera's logic reads +0xb0 to derive the next frame's scale before some projections (`jal <projection>` with
`swc1 fX,0xb0(rY)` in its delay slot): a host call before each such read puts the game's value back
(`rc::wide_view_in`).

## The culling, and what it leaves in the game's state

The world's and the mobys' passes cull with the widened projection, so objects in the side bands (and, with a field
of view above 100 %, in the bands at the top and bottom) are drawn. The moby pass also notes in each moby whether it
drew it (+0x31), and the mobys' updates read that the next frame (their effects, their sounds, random numbers: Oozla's
plants spawned particles with `rand` only when drawn). On the path that draws a moby (`bne t0,zero,+3` before
`sb at,0x31(s8)`, rac1-native's 0x255d18 loop) a host call does the pass's side test again, x and y, with the game's
own scales (+0xb0 / +0xb8, +0xb4 / +0xbc, the side scales derived by the game's own two functions:
`side_scale`), as the VU computes it; a moby inside the widened view only is drawn but its +0x31 is left as the game's
own view leaves it (`fixes.py` `_moby_side`, `rc::moby_side_in / out`).

## How it is checked

Headless runs were not deterministic (the EE's Count register, its timers and the CD's clock follow the host's clock).
`RAC2_VCLOCK=1` (testing) makes that clock virtual: the vsyncs' 1/60 s, plus 1 us at each read; the clock date fixed.
Two runs of the same input are then the same run: their EE memory identical byte for byte (level 1 to vsync 3,100,
`RAC2_RAM_DUMP`), with the scripted run's saves copied with their dates (`cp -a`).

4:3 against 32:9, the same input (`RAC2_VCLOCK=1`, `RAC2_RAND_LOG=1` lists every call of `rand` with its caller), level 1:

| | the first `rand` call that differs |
|---|---|
| before (the widened projection left in memory) | vsync 2,252 (a moby update): the runs then diverge, other scenes |
| the moby pass's +0x31 as the game's | vsync 2,556 (a moby update reading the frustum) |
| the widened projection only while drawing | none: 715,049 calls the same to vsync 5,000 |

Then, 4:3 against 32:9 to vsync 3,600 (the scripted run: a new game warped to the level, the pad script of
`tools/test/pad_scripted_run.txt` with circle at 1,600 to skip the save), every `rand` call the same:

| Level | `rand` calls | the pictures |
|---|---|---|
| 1 Oozla (the swamp's water, rain, a fight) | 420,885 | the same frames; the ship, plants, fences and enemies in the bands; 16:9, 21:9 too |
| 1 Oozla, 32:9 and Field of View 150 % | 420,885 | wider both ways; the sky and the ground in the top and bottom bands |
| 3 Endako | 266,590 | the same frames; buildings, crates, ships in the bands |
| 4 Barlow | 217,447 | the same frames |
| 5 Feltzin (space flight) | 663,770 | the same frames; asteroids in the bands, the HUD and the target box in place |
| 1 and 5 with the MRP (`RAC2_RENDERER=mrp`, 5120 x 1440) | | the same as the replica's |

What still differs in EE memory is the drawing's own data: the DMA packets (double-buffered, about 1.5 MB), the
mobys' lighting colours (+0x80 .. +0xdc) and +0xa0 of the mobys drawn in the side bands, matrices the drawing builds
from the widened projection and keeps between frames (0x1b93c0 on level 1). None of it changed the game's course in
those runs. What is not checked: every level's update for what else it reads of the drawing.

Found and fixed in the pictures:
- Maktar's arena's challenge menu (its panels, its texts: "Prize", "prev." / "next") was stretched with the picture at 32:9: the
  level draws it from RC2's fifth draw list (`callbacks_draw`; level 2's menu 0x3fe250, registered by 0x2ea180 into the list at
  0x1bf800), whose primitives were taken as the world's effects (`mrp::fx_world`) and never narrowed. The list draws nothing in
  play on levels 2 and 11 (`RAC2_MRP_FX_STATS=1`, to vsync 4,300): it now takes the 2D's rules, which leave the fogged and the
  depth-tested at the world's depths to the world.
- That was not all of it (the menu, the battle's panels and the doors' hacking puzzle stayed stretched): the levels draw such 2D
  from the d880 draw list too, also taken as the world's. An effect list's primitive is now the 2D's when it is a HUD element's
  (noted) or the EE's, not fogged, its depth test off or always passing, all of it at the front. Measured with a counter of the
  2D rules' reasons (scripted runs to vsync 4,600): the world's effects of levels 1, 2, 4 and 22 are VU1's, fogged or depth
  tested, but for level 22's 32,192 EE primitives that always pass, at the world's depths; the puzzle's banners were HUD-noted
  models (23,460) and front-depth texts (12,240). Checked on the puzzle (the user's save on Maktar, class 3168): banners and
  texts in the 4:3 box; tours 1, 2, 22 the same traces.
- Feltzin's ship's shield (a fogged strip the EE draws in the world's projection) was narrowed with the 2D: a fogged
  primitive is the world's (the 2D has no fog), left as it is unless it is a HUD element's.
- The vendor's bolts (the counter's and the one beside the price, issue 62) stayed stretched: their texture, loaded with the
  level, is T8H in the high byte of the 24-bit depth buffer (block 0x17d0, the depth's at 0x1180 .. 0x1e80), and a texture read
  from a screen's or its depth buffer's memory was taken as a frame copy. One of those formats (T8H, T4HL, T4HH) with another
  width than the screen's is a texture now; the game reads the frame's own alpha as T8H as wide as the screen.
- The space battles' mines' box (x 12 .. 137, y 50 .. 97, the same on levels 5, 10, 15 and 25; issue 62) was split with the
  HUD at the sides: only what ends by y 80 was the top bar's. What lies wholly at the left down to y 100 goes left too.

## Limits

- The weapon's icon in the HUD's top right (a 3D model, fogged and depth tested, in the 3D packets at 0x44c000 ..
  0x480000 on level 1, not from the HUD's model draw) is not narrowed: in a wide picture it sits at the right edge,
  stretched. It was so before this work; its draw is not found yet. (The vendor's bolts above may be what was seen: look again.)
- The GS replica draws the frame at its own resolution, horizontally stretched to the view: at 32:9 a frame
  `RAC2_SCALE` times 512 pixels wide fills 3.6 times the 4:3 width. The MRP draws at the window's resolution (headless
  at 5120 x 1440 its picture was 4096 x 1440, x scale 8: the MRP's own limit, shown in the 32:9 box).
- Options > Display > HUD still offers 4:3, 16:9, 21:9 and Fit Screen (32:9 is Fit Screen on a 32:9 display); the
  Field of View has no menu row yet (the Graphics page's work).
