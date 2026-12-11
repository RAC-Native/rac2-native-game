# The sky, the effects and the 2D drawn by the MRP

Step 3 of docs/mrp-parity.md's order from 2026-10-27: after the world (docs/mrp-world.md), the sky, then the effects back in
world space, then the 2D and the HUD at the window's resolution. Each has its switch; the replica's way stays behind it.

## The sky

`RAC2_MRP_SKY=native` (the default with `RAC2_RENDERER=mrp`; the debug menu's Rendering tab, "Sky: drawn natively by the MRP");
`RAC2_MRP_SKY=replica` (or 0) keeps the EE's triangles. `runtime/mrp/sky_native.{h,cpp}`.

### Where it came from before

The sky has no VU1 program: `sky_render` (L1:0x2f1f70) loops over the shells (L1:0x353150, Aranos its own loop), turns each of the
first 10 by its angles (`sky_shell_rotate` L1:0x353080: the angles advanced by their speeds, then `mat4_rotate_xyz` L1:0x2e3cf8, rows
Rz, then times Ry, then times Rx), and projects every vertex of a shell's visible clusters on the EE with VU0 macro code (L1:0x353a5c:
the shell's rotation times the sky's projection, camera +0x100; the screen's scale and offset, projection +0x190 x 0.25 and +0x1a0),
then writes A+D GIF packets: XYZF2 at 1/16 of a GS pixel with Z 0, ST from the clusters' s t words over 4096 with Q 1, RGBAQ 0x80
grey with the vertex's alpha (an untextured shell: its s t words are its vertices' colours), TEX0 when the texture changes (each sky
texture uploaded into a cache the pass manages, its TEX0 in the first doubleword of its entry). A triangle whose three vertices are
past one side of the clip volume (x, y or z against w, VCLIPW: the far side too) is left out, the rest drawn whole: the GS copes with
what lies past the screen.

### What the native sky does

- **The record** (the game's thread, `render_frame` after `sky_render`, `sky_record`): each shell's matrix as the pass used it -- the
  rotation from the angles the pass left (`sky_angles`, the first 10 shells; the others none), times the sky's projection, which
  is the widened view's while the frame is drawn (docs/widescreen.md) --, the screen's scale and offset, and each sky texture's TEX0
  this frame. It is noted with the packet buffer's range the pass wrote its chain into. Nothing of the game's is written. The last
  shell's rotation is checked once a level against the one the pass left (`sky_matrix`): levels 1, 4, 22 and Aranos, at most 6e-8.
- **The asset**: the level's `sky.mrps`, checked at its first sight against the sky in memory (the shells, the clusters, their
  vertex and triangle counts, every vertex): the same on the four levels (4, 8, 8 and 6 shells; 1,694 .. 4,416 triangles). Its
  textures are made from it (the palette applied); a texture whose decode by the replica this frame is not the asset's is drawn
  with the decode (said once; none seen).
- **The DMA's sink** (`rc_gpu.cpp`, `sky_mark`): the sky's chain met, a mark with the record through the stages (`Stage::kSky`), and
  one where it ends.
- **The GS stage** (`Gs::sky_mark`, `Gs::sink_prim`): the replica reads the sky's GIF data as before -- its register writes, the
  textures' uploads -- but its triangles are not drawn; the state of the first textured one and of the first untextured one is
  kept, and at the end the record's triangles are made from the asset (`sky_primitives`): primitives of type 3 with
  `Primitive::clip`, each vertex the GS pixel times w (XYOFFSET out, not snapped to 1/16) and w in Z's bits.
- **VkGs**: `gs_vert.glsl` (push flag 29) puts such a vertex in clip space as it is, homogeneous: the GPU clips the sky's triangles
  at the widened view's sides and at the camera. Its depth is the GS's Z 0 through the frame's fit (the far plane: what lies past it
  stays behind the sky, as on the GS); untested, drawn first. Its texture is its own (`p.tex`), never a target over its memory
  (level 22's frame copy is drawn where its sky textures are uploaded: its first texture's place had sent every sky texture to the
  target). With AFAIL (the textured shells' TEST: alpha GEQUAL 0x80, the failing pixels RGB only) each triangle's two halves are drawn
  in the GS's order, one triangle after the other: the halves of a whole shell, as a 3D batch draws them, put a cloud band's faded
  edge behind what it covers (level 22's cutscene at vsync 4,200: 13 % of the pixels).

### Kept as the EE has it

- **The choice of triangles**: the same triangles as the EE (the clip-volume test above; the clusters' own test is x and y only,
  which the triangles' covers): a shell past the far plane is left out as on the PS2.
- **The texture, affine on the screen** (Q 1, as the EE's): the shells' s t are laid out for it. Perspective-correct
  (`RAC2_MRP_SKY_PERSPECTIVE=1`, testing) put Barlow's two cloud shells out of register (a doubled edge along each cloud, 1.8 % of the
  pixels at vsync 4,050).

### How it was checked

The scripted run (`tools/test/pad_scripted_run.txt`, `RAC2_VCLOCK=1`, a fresh copy of the saves), the MRP's published picture
(`RAC2_DUMP_PICTURE`) at 16:9 (1920 x 1080) and 32:9 (2560 x 720), `RAC2_MRP_SKY=native` against `replica`: levels 1, 4 and 22 every
150 vsyncs from 3,900 to 4,500, Aranos (level 0, no warp) from 6,150 to 6,900. Every picture the same within 8 of 255 (0.00 % of the
pixels past it): the same triangles, at the same places (the first ones compared, within 0.05 of a GS pixel), the same textures and
blending. What the native sky changes is not seen in these frames: the positions are not snapped to 1/16 of a GS pixel (at 32:9 five
window pixels a GS pixel horizontally), and a triangle past the screen's side or with a vertex behind the camera is clipped by the GPU
instead of wrapping at 16 bits (none behind the camera in these runs).

A segfault at the run's end (vsync ~4,500, exit 139) came once in 9 runs of level 22 at 32:9 with the native sky and once in 4 with
the replica's: not the sky's (another session saw it before this work).

## The effects

`RAC2_MRP_FX=native` (the default with `RAC2_RENDERER=mrp`; the debug menu's Rendering tab, "Effects: in the widened view's
shape"); `RAC2_MRP_FX=replica` (or 0) as before. `runtime/mrp/fx_native.{h,cpp}`.

### The producers

`render_frame`'s effects part notes the packet buffer's range each producer writes (rac1-native's `mrp_fx_note`): the draw list
before the effects (d880), the lens flares, the decals, the particles (`particles_draw`: their VU1 program), the draw list after
them (da80), the sparkles, RC2's fifth list (callbacks), the screen effects. The DMA's sink (`rc_gpu.cpp`, `fx_mark`, beside the
HUD's mark) tells the GS replica the producer of the data it hands on (`Stage::kFx`, `Gs::set_fx_kind`), and every primitive
carries it (`Primitive::fx`). With the MRP the marks are made either way; `RAC2_MRP_FX_STATS=1` (testing) prints every 600 vsyncs,
per producer, its primitives (the VU1's, the EE's, sprites), those the 2D's rules narrowed, and the shape of their boxes.

On levels 1, 4 and 22 (vsyncs 3,600 .. 4,200) only the particles, the d880 list and the da80 list wrote into the frame's packets;
the lens flares, decals, sparkles and callbacks drew nothing there (they draw elsewhere, or nothing in these frames). None of the
producers' primitives was narrowed by the 2D's rules (`Gs::squeeze_2d`: they are VU1's, fogged or depth tested); with the native
effects a producer's primitive is never narrowed (all but the screen effects: they are the world's, projected in the widened view).

### What was wrong: the particles' size

The same frame at 4:3 and 32:9 (the game's state is the same, docs/widescreen.md: the k-th particle is the same particle), each
primitive's box in GS pixels, 32:9 over 4:3 (level 1, vsync 4,100; the medians):

| | width | height | centre (from the frame's middle) |
|---|---|---|---|
| a view widened 2.67 times should give | 0.375 | 1 | 0.375 |
| the particles' billboards, before | 0.375 | **0.375** | 0.375 |
| the particles' billboards, native | 0.375 | 1 | 0.375 |
| the particles' quads laid in the world (ripples) | 0.375 | 1 | 0.375 |
| the da80 list (level 1, 4), the d880 list's sprites (level 22) | 0.375 | 1 | 0.375 |

The particle program sizes its billboards with the projection's horizontal scale both ways (+0x100's x, which the widened view
divides by the widening: 19.3 at 4:3, 7.24 at 32:9), so a wide view shrank them vertically too: at 32:9 every glow, puff of smoke
and spark was 2.67 times smaller than at 4:3 and flattened into an ellipse in the window (1.33 times at 16:9). Their places were
right (the centres follow the widened projection).

The native effects (`Gs::sink_prim`): a billboard -- two triangles of the particle program sharing a diagonal, its four corners at
one depth -- has its vertices put the view's widening further from its centre vertically (the 2D's narrowing factor,
`gs::set_hud_squeeze`: the widening alone, not the field of view): its size is the 4:3 frame's at any shape. A quad whose corners
lie at several depths is laid in the world and projected already (level 1's ripples on the ground): left as it is, as is a lone
triangle. At 4:3 nothing changes.

### What is not done (rac1's mrp_fx)

The effects are still the replica's primitives at their GS positions (1/16 of a GS pixel, their depth from Q or through the fit,
docs/mrp-frame.md), drawn into the MRP's target at the window's resolution -- not taken back to world space and drawn from the
producers' own data as rac1-native's `mrp_fx` does. What that would add here: positions not snapped to 1/16 of a GS pixel (at 32:9
on a 5120 wide window, 10 window pixels a GS pixel across), billboards clipped by the GPU near the camera instead of by the program,
the depth from each vertex's w. The particle program's input (its records, its constants) would be read as rac1's chain reader does.

### How it was checked

The per-primitive comparison above (`RAC2_MRP_FX_STATS`, and a dump of the producers' primitives, testing, not kept), then the
pictures, `RAC2_MRP_FX=native` against `replica`, as the sky's (levels 1, 4, 22, Aranos; 16:9 and 32:9):

| | 16:9 | 32:9 |
|---|---|---|
| level 1 | 0 .. 0.35 % | 0 .. 0.26 % |
| level 4 | 0 .. 0.57 % | 0 .. 0.50 % |
| level 22 | 0 % | 0 % |
| Aranos | 0 .. 3.01 % | 0 .. 2.40 % |

of the pixels off by more than 8; in every crop of the worst tiles the difference is the billboards: round glows, sparks and puffs
of smoke where the replica's were flat (the blaster's muzzle flash on level 1, the lamps' halos on level 4, an explosion's fire and
smoke on Aranos at 6,150 and 6,450). Nothing moved; level 22's frames have no billboards in view.

## The particles from their records (2026-11-09)

`RAC2_MRP_FX_PARTICLES=1` (the default with the MRP's 2D reader) / `0` (the particle program's generated port, as before) /
`check` (testing). `runtime/mrp/fx_particles.h`, `src/game/render/vu1_particles.cpp`, the reader's side in `runtime/mrp/chain_2d.cpp`.

### The particle program

`particles_draw` (level 1's 0x325b58) culls the particles (64-byte records), sorts them into depth buckets on the scratchpad and
writes, per particle, a record of 4 to 6 quadwords for the particle VU1 program (`fe3067f86e1fab03`, micro image
`9c64d89c6204c25c`: docs/mrp.md's table), in batches of up to 0x700 bytes (each a DMA tag with an UNPACK, then MSCAL 0x15). The
program's start 0 loads its constants (the projection's rows, the depth scale, the screen's centre, the billboards' aspect, the
corners' STQ, a GIF tag per kind, the ALPHA / TEX0 A+D writes); start 0x15 draws a batch: per record a GIF packet, the batch's
packets kicked at once. A record's kind is its first quadword's w:

| kind | record | the program's packet |
|---|---|---|
| 0, a billboard | place, colour, half sizes (Q already in), TEX0 + ALPHA | ALPHA, TEX0, RGBAQ, a strip of 4 ST / XYZF2: the projected place ± the sizes (y by the aspect) and ± their quarter turn |
| 1, a quad in the world | place, colour, an offset, TEX0 + ALPHA | ALPHA, TEX0, 4 ST(Q) / RGBAQ / XYZF2: the place ± the offset and its quarter turn, each corner projected (perspective-correct STQ) |
| -1, a line | two places, two colours | ALPHA 0x44, 2 RGBAQ / XYZF2 |
| -2, a streak | two places, an offset (scaled by the second place's w), two colours, TEX0 + ALPHA | ALPHA, TEX0, RGBAQ, 2 ST / XYZF2, RGBAQ, 2 ST / XYZF2 |

There is no clipping in the program: the EE's cull leaves only particles whose place is in front.

### What the native path does

A hand port of start 0x15 (`vu1_particles`, docs/mrp.md's "Hand ports") reads the batch's records in VU memory where the VIF
unpacked them and works each particle's vertices out with the VU's arithmetic (`vu_lanes.h`: operands and results clamped,
single rounding, no fused multiply-add; the divisions as the EFU's), leaving every register as the program leaves it. With the
MRP's 2D reader it builds no packet and kicks nothing: it hands the batch's particles (`mrp::FxParticle`: the PRIM, the ALPHA and
TEX0 writes, the colours, ST and XYZF2 words) to the GS stage (`Stage::kParticles`), where the reader makes each particle's register
writes in its packet's order through the code that reads a packet's quadwords (`packed()`), with the kick's marks (PATH1, the
program's start, the effect producer). The primitives are the kick's, so everything after them is as before: the wide view's
billboards (`Gs::sink_prim`), the textures, the drawing.

What still runs: particles_draw itself (the game's code, its records and buckets), the VIF's unpack of the records into VU memory
(the batches' DMA), start 0 (the constants, once a frame). Without the reader (`RAC2_RENDERER=replica`, `RAC2_MRP_CHAIN=replica`)
the generated port runs as before; with `RAC2_VU1_HAND_VERIFY=1` the hand port writes the program's packet and kicks it, for the
verify.

### How it was checked

All against polish b054b6c's build, 2560 x 720, the standard pad script (vsyncs 3,300 .. 4,500: level 1's blaster fire, then the
warp's level):

- **The hand port** (`RAC2_VU1_HAND_VERIFY=1`, level 1 to vsync 4,300): 8,037 batches, the packet, the data memory, every vi and
  every vf register the same as the generated port's: 0 different.
- **The reader's side** (`RAC2_MRP_FX_PARTICLES=check`, level 1): the 242,106 primitives the reader made from the program's kicks
  compared with those of the particles' records (the state emit gives them, their vertices): 0 different. (Its first run found the
  packets' vertex register: XYZF2, the tags' descriptor 4, not XYZ2 -- Z is the word's bits 4 and up.)
- **The pictures**: levels 1, 4, 7 and 21, every 150 vsyncs from 3,300 to 4,500 (level 1 to 4,200): 34 pictures, the same byte for
  byte.
- **The EE's memory** (`RAC2_RAM_DUMP`): the same at level 1's 4,200 and level 7's 4,400. At 3,000 (both runs still on level 1) 18
  to 36 bytes differ, in 9 particle records at 0x1c5280 (their bytes 1 and 9) -- and they differ the same way between two runs of
  polish's build: not this.

The times (`RAC2_PASS_STATS=3000`, ms a vsync, VU1 / the GS stage's reader / the drawing, the particle program's line):

| | level 1 | level 4 | level 7 | level 21 |
|---|---|---|---|---|
| particles a vsync (primitives) | 286 | 25 | 62 | 57 |
| polish | 0.04 / 0.15 / 0.07 | 0.00 / 0.00 / 0.00 | 0.00 / 0.02 / 0.01 | 0.00 / 0.02 / 0.01 |
| native | 0.02 / 0.12 / 0.07 | 0.00 / 0.01 / 0.00 | 0.00 / 0.02 / 0.01 | 0.00 / 0.02 / 0.01 |

The VU1 stage's samples (`RAC2_SAMPLE_THREAD="VU1 stage"`, CPU clock, level 1 from 3,300): the program's generated port 1.0 % of
the thread, the hand port 1.0 % (its batch arithmetic 0.2 %; the samples are few, ~30 each). The particles were never a cost: at most
~0.2 ms a vsync, on level 1 while the blaster fires. What the native path gives is the particles drawn from their records, with
no VU1 program and no GIF packet between them and the reader.

## The 2D and the HUD

`RAC2_MRP_2D=native` (the default with `RAC2_RENDERER=mrp`; the debug menu's Rendering tab, "2D: at the window's resolution");
`RAC2_MRP_2D=replica` (or 0) as before.

### Where it stood

The 2D (the HUD, the menus, the text, the fades) is the GS replica's primitives, drawn into the MRP's target of the frame buffer
they go to, at that target's scale (docs/mrp-frame.md, "The 2D on top"): not at the GS's 512 x 448 stretched, but at the MRP's
resolution -- which was the 3D's: the window's picture box times Options > Graphics > Render Resolution. At 100 % (the default)
that is the window's; below it the HUD and the text were as soft as the 3D (at 50 %, every glyph drawn on a quarter of the pixels
and scaled up), above it drawn larger and scaled down. In a wide view the 2D keeps its 4:3 shape (docs/widescreen.md: narrowed about
the frame's centre, the side elements moved toward the picture's sides by Options > Graphics > HUD).

### What the native 2D does

As rac1-native's (its docs/rendering.md, "Render scale": the 3D at the Render Resolution, the effects and the 2D at the window's):
- the host gives VkGs the window's picture box and the Render Resolution apart (`set_output_size`, `set_render_scale`; headless
  `RAC2_MRP_OUTPUT` and `RAC2_MRP_RENDER_SCALE=<percent>`, testing);
- a frame buffer the 3D is drawn into (the game's back buffer, block 0x1e80 on the levels) has its MRP target at the 3D's scale, the
  box times the Render Resolution; every other one (the shown buffer: the game's copy of its 3D, then the 2D) at the window's. The
  game's copy samples the 3D's target at its own scale (bilinear, `rt_sx`), so the 3D is scaled to the window there and the 2D
  drawn after it at the window's pixels; the published picture is the shown target's, at the window's size.

A buffer the game draws 3D into and shows without a copy keeps the 3D's scale, its 2D with it (none such on the levels checked).
Above 100 % the 2D is no longer drawn larger and scaled down: it is drawn once at the window's pixels.

### How it was checked

`RAC2_MRP_2D=native` against `replica` at 100 %, levels 1, 4, 22 and Aranos, 16:9 and 32:9 (the scripted run, as the sky's): every
picture the same (0.00 % of the pixels off by more than 8). At 50 % (`RAC2_MRP_RENDER_SCALE=50`): the native pictures at the window's
size, their 2D as at 100 % (the hint box's text, the nanotech counter: the same crops), the 3D softer (mean difference with 100 %'s 0.5
.. 3 of 255, whole frames); the replica's way gives a picture of half the size, its text blurred once scaled to the window.

### What is not done

- **The weapon's icon** (a 3D model in the HUD's top right, from the 3D's packets): still not narrowed (docs/widescreen.md, Limits); it
  does not appear in the scripted run, so it was not looked at here.
- **The glyphs' sampling in their cells** (rac1-native's issue #76: a glyph scaled up blends the font texture's neighbours at its edges):
  not seen at 2560 x 720 or 1920 x 1080 (the text crops are clean); not done.
- The 2D is still the replica's primitives in the MRP's target, not read from the chain by an MRP 2D drawer of its own (rac1-native's
  `mrp_2d`).

## The 2D read by the MRP

`RAC2_MRP_CHAIN=mrp` (the default with `RAC2_RENDERER=mrp`; the debug menu's Rendering tab, "2D: read by the MRP");
`RAC2_MRP_CHAIN=replica` (or 0): the GS replica's primitives, as before. `runtime/mrp/chain_2d.{h,cpp}`. After rac1-native's
commit 2066123 ("The GS replica out of the modern renderer": its `mrp_chain` reads the frame's chain, its `mrp_2d` draws the 2D).

### What rac2's chain asks

rac2 hands the chain to its stages as the DMA sends it (docs/mrp-frame.md): the VU1 stage runs the VIF1 codes and the VU1 programs,
the GS stage reads every GIF datum -- DIRECT (path 2), path 3, the programs' kicks (path 1) -- and the records the hand ports made
(ties, shrubs, tfrags, mobys, the sky), and VkGs draws, in MRP mode into the MRP's targets at the window's resolution. The GS
replica (`gs::Gs`) there is both the local memory -- the uploads, which the game reads back, and the texture decodes from it -- and
the GS state machine every primitive is kicked with. The world's state is the MRP's already (docs/mrp-world.md, `world_state`); the
2D's was the replica's.

### What the reader does

- **Its own reader, beside the replica, on the GS stage**: a register file of its own (the GS's when the stage starts, then every
  register the GIF data write and the writes made other than by GIF data -- the records' A+D writes, the world's hand-off of its last
  registers: `Gs::write_reg` outside `Gs::gif`), its own parsing of the tags (PRE, PACKED's formats, REGLIST, A+D; an IMAGE's data
  left to the replica), its own vertex queue and primitive assembly (PRIM / PRMODECONT, the context's XYOFFSET, strips and fans, the
  flat colour). It reads the VU1 programs' kicks too, for the state they leave: the 2D after them draws with it, as on the GS (rac1's
  Vendor panels took their filter from the last moby program's kick; rac1's 96275ac).
- **When it reads**: `Gs::gif` hands it each GIF tag's span before reading it itself (`GifReader`), so at each of its primitives the
  local memory is as the replica sees it at the same primitive (the uploads of the tags before; an IMAGE is a tag of its own).
- **What it draws**: every primitive not kicked by a VU1 program -- the HUD, the text, the menus, the fades, the game's copies of its
  frame and its passes over it, the EE's 3D (water, the Z clears) -- with its state, its texture from the local memory
  (`Gs::kick_textures`), the wide picture's 2D rules (`Gs::squeeze`, docs/widescreen.md) and the effect producer's mark, into the
  drawing in the replica's place (`Gs::emit_2d`). The replica no longer makes those primitives (no state taken, no texture decoded).
- **The VU1 programs' kicks too** (the effects, the moby program's clipping start, the EE's 3D through VU1): drawn from the reader
  as well. A program's tag of ST, RGBAQ, XYZF2 triangles whole in its transfer is made at once, as the replica's `packed_tris` makes
  it (the same conditions; its textures decoded without the frame hook; the queue left as a slow kick leaves it). The particles'
  billboards (see "The effects") are the reader's primitives, through the same sink. The replica makes no kicked primitive any more.
- **The replica parses nothing** (with the MRP): `Gs::gif` hands the whole transfer to the reader, which makes on the replica's register
  file and local memory exactly the writes the replica's own parse made (`Gs::parsed_reg` where it called `write_reg`, without the
  vertices' kicks; PACKED RGBAQ stored as it stored it; an IMAGE's data to the upload, `parsed_image`). What is left of the replica:
  the local memory with its uploads, downloads and texture decodes (game state: the game reads it back, as rac1's `gs_memory`), and
  the register file the records are kicked with (ties, shrubs, tfrags, moby chunks: `Gs::tie_draw` / `tfrag_draw`; the world's own
  state is the MRP's, docs/mrp-world.md).

### The check

(Both checks went with rac2's own replica when rac2 moved to the engine's GS, 2026-12-11, rac-engine docs/gs-g6.md; their results below stand for the reader as it is.)

`RAC2_MRP_CHAIN_CHECK=1` (testing, rac1's `RAC1_MRP_CHAIN_CHECK`): the replica's primitives drawn, each kicked one compared with the
reader's next, field by field (type, the drawing state, every vertex, the texture -- the same decode or the same texels --, the mip
levels, the marks); a line every 600 vsyncs (the reader's left over counted), the first 20 differences printed.

| | vsyncs | the 2D's primitives compared | different | the replica's without the reader's |
|---|---|---|---|---|
| level 1 (the boot, the movies, the menus, the level) | 4,200 | 2,233,093 | 0 | 0 |
| level 4 | 4,500 | 2,250,571 | 0 | 0 |
| level 22 | 4,500 | 2,143,125 | 0 | 0 |
| Aranos (level 0, no warp) | 7,000 | 5,210,070 | 0 | 0 |

(32:9, 2560 x 720; the 2D alone.) With the VU1 programs' kicks:

| | vsyncs | kicked primitives compared | different | the replica's without the reader's / the reader's left |
|---|---|---|---|---|
| level 1 | 4,200 | 3,842,761 | 0 | 0 / 0 |
| level 4 | 4,500 | 3,152,611 | 0 | 0 / 0 |
| level 22 | 4,500 | 2,421,954 | 0 | 0 / 0 |
| Aranos | 7,000 | 8,741,123 | 0 | 0 / 0 |

`RAC2_MRP_CHAIN_CHECK=2` (testing): the replica parses as before, logging every register write and upload its parse makes (an upload
as its size and its bytes' hash), the reader logging those it would make; the two logs compared at each transfer's end:

| | vsyncs | writes and uploads compared | transfers different |
|---|---|---|---|
| level 1 | 4,500 | 17,110,747 | 0 |
| level 4 | 4,500 | 16,679,101 | 0 |
| level 22 | 4,500 | 15,696,821 | 0 |
| Aranos | 7,000 | 37,398,602 | 0 |

With the reader parsing in the replica's place, EE memory (`RAC2_RAM_DUMP`, the boot to Aranos) is the same byte for byte at vsyncs
1,500 (the save menu), 4,200 and 6,500.

The pictures, `RAC2_MRP_CHAIN=mrp` against `replica` (the scripted run, levels 1, 4, 22, Aranos, 16:9 and 32:9,
42 pictures): byte for byte the same -- the 2D alone, with the VU1 programs' kicks, and with the reader parsing in the replica's
place. The runs' times the same (level 1 16 s / 16 s, Aranos 31 s / 29 s).

### The 2D drawn as rac1-native's mrp_2d (with the reader; `RAC2_MRP_CHAIN=replica` as before)

rac1-native's `mrp_2d` is its own drawer; here VkGs's MRP paths already are the MRP's drawer at the window's resolution (its targets,
the copies from them, the in-place passes, the T8 textures inside a frame), so what `mrp_2d` adds was added to them:

- **The GS's own targets at the window's scale** (rac1's render targets at the window's height over the frame's, rounded up: 4 at
  1440 lines). The targets that are not the MRP's -- what the game draws and then draws onto the screen (the save menu's panel), the
  frames the MRP does not draw -- had the replica's whole multiple of 448 lines (1 headless, 3 in a 1440-line window), the window's
  `set_scale` ignored now: at 5120 x 1440 the save menu's text, drawn into its panel's target and scaled onto the screen, was
  pixelated. `RAC2_MRP_RT_SCALE=<n>` (testing, rac1's `RAC1_2D_RT_SCALE`) another. The targets take 16 times the memory of scale 1's
  (at 4: a 512 x 1024 target 2048 x 4096, 32 MB).
- **Glyph cells** (rac1's issue #76): a 2D sprite, or each triangle of a 2D run with UV coordinates (the font's glyphs are quads of
  two triangles, a 16 x 16 cell of the font drawn 6 x 16 GS pixels), is sampled only inside the box of its texel coordinates
  (REGION_CLAMP on its box: gs_main.glsl clamps each bilinear tap), when the box is inside the texture and its wrap mode is not a
  region already; not a texture from a target. Scaled up, the bilinear's outer half texel took in the next cells' rows: specks above
  and beside the letters (the save menu's figures, level 22's saving warning). `RAC2_MRP_GLYPH_CELLS=0` (testing) off.
- **The texture pool by size** (rac1's 3a68baf): VkGs has one already (`free_texture`: a replaced texture's image kept by size,
  refilled in place); the uploads on level 1 and its menus are 1 or 2 a vsync, the game's own. Nothing added.

Crops (headless at 2560 x 1440 for 16:9 and 5120 x 1440 for 32:9; the save menu at vsync 1,500, the HUD and the hint at 4,200, the
pause menu at 4,680 -- Start pressed at 4,620): the save menu sharp where it was pixelated (7.4 % / 6.1 % of the pixels: its text and
its pictures); the HUD and the hint the same but the glyphs' edges (about 200 pixels); the pause menu the same (it is drawn straight
onto the screen; 0 pixels). The four levels' scripted pictures (16:9 1920 x 1080, 32:9 2560 x 720) the same but level 22's saving
warning's text (0.01 .. 0.03 %).

**A difference kept**: a glyph's edge at its cell's border. At the window's resolution the replica sampled each pixel at its
centre, so the bilinear reached up to 40 % into the next cell's first row (VkGs's gs_vert.glsl: the GS samples at the pixel's corner);
the GS at 1:1 never reads that row. The descender of a "p" in the hint box ran on into the cell below with the replica; it ends at
its cell's border now, as at 1:1.

### What is not rac1's yet

- The records' state is still the replica's register file (written by the reader), not the reader's own.
- The 2D is drawn by VkGs's MRP paths with rac1's additions (above and "The 2D at the window's resolution, natively"), not by a
  drawer of its own.
- The effects are the reader's primitives at their GS positions, not taken back to world space (see "The effects").

## The 2D at the window's resolution, natively (2026-11-08)

`RAC2_RENDERER=mrp` draws the HUD, the text, the menus and the fades with the reader above, at the window's resolution. Two
changes make that drawing the GPU's own rather than the GS's one glyph at a time -- a string one draw, its letters crisp at the
window's resolution --, and a third makes the game's thread's lookups for the 2D cheaper. `RAC2_RENDERER=replica` (and
`RAC2_MRP_CHAIN=replica`) stay the reference.

### Where the 2D comes from: the chain, not hooks in the 2D routines

rac1-native reads its 2D from the frame's chain too (its docs/rendering.md, "The 2D"), and for the same reason it holds here: every
2D routine of the game (the HUD's slots and widgets, the fonts' print, the menus, the fades, the Vendor-like panels) ends in GIF
packets whose GS state -- the texture, its CLAMP and TEX1, the blending, the alpha test, the scissor, the target -- decides the
picture. A hook in each routine would still need that state, and the reader has it already for every primitive, checked against
the replica's (0 different, "The check"). What the game's own calls give that the packets do not is which HUD element a primitive
belongs to: that is taken from the game's calls already (`fixes.py` `_hud_sides`, `rc::hud_slot_in` .. `hud_model_out`: the
HUD's notes, docs/widescreen.md). There is no higher-resolution font or HUD art on the disc to draw from a hooked print routine:
crisp text is a question of how the GS-resolution textures are sampled at the window's, below.

### The glyph cells in the vertices: a string is one draw

The glyph cells ("The 2D drawn as rac1-native's mrp_2d") were REGION_CLAMP bounds in each draw's push constants: every glyph, every
piece of a HUD atlas, broke the batch (level 7's pause menu: 41 "region" batch breaks a vsync, `RAC2_GPU_STATS`). The cell is now
in the vertices -- in the fog's place, which the 2D does not use (`GsVertex::fog`'s bits: MINU 10 bits, MINV 10, the width - 1 6,
the height - 1 6) --, read by `gs_main.glsl` as a flat input (`v_cell`) when the push's `filter` has bit 30 (`GsCaps::cell_vertex`,
Vulkan's). A run of glyphs of one state is one draw. A fogged primitive, a cell wider or taller than 64 texels, or a device without
it (Metal) keep the cell in the push constants as before; `RAC2_MRP_CELL_VERTEX=0` (testing) too. The game's own REGION_CLAMP
on both axes (the menus' fonts set one a glyph) goes into the vertices the same way. The pixels are the same (the same bounds, the
same taps).

### Crisp text and sprites at the window's resolution

The 2D's textures are the GS's: a 16 x 16 glyph is drawn about 3.2 times larger at 1440 lines (3.75 across at 32:9 on a 5120-wide
window), and the GS's bilinear filter blurred each texel's edge over three or four of the window's pixels; the nearest filter would
show the texels' steps. `gs_main.glsl`'s `crisp()` (the push's `filter` bit 31) puts the bilinear's fraction through a smoothstep:
the colour still goes from texel to texel without steps, but over about a third of the distance, so the letters' and the icons'
edges are sharp. It is for the textures the game does not stretch -- at most 1.5 of its 4:3 frame's pixels a texel each way, the
wide picture's narrowing undone -- that the target magnifies at least 1.25 times each way (`crisp_scale` in gs_core.cpp): the
text, the HUD's numbers and icons, the menus' glyphs. A bar or a gradient stretched from a few texels keeps the plain bilinear
ramp; a frame's copy, a texture read from a target, the 3D, the effects, are not touched. `RAC2_MRP_2D_CRISP=0` (testing): the
bilinear as before.

### The game's thread: the sink's marks from a cache

The DMA's sink asks, for every VIF1 and GIF transfer, by its data's address and by its tag's, which HUD element, which effect
producer and which sky record the data belongs to (`rc_gpu.cpp`'s `hud_mark`, `fx_mark`, `sky_mark`; `rc::hud_side_at`,
`mrp::fx_at`, `mrp::sky_at`). Their own time was 0.22 .. 0.33 ms a vsync on level 7 (about 5 % of the game's thread's busy time).
Each lookup asks its page filter first (the sky's notes have one now) -- most transfers are a moby's model data a ref tag points
to, scattered, on pages no note touches --, then keeps its last answers on the notes' pages with the range of addresses they hold
for (`runtime/mrp/mark_cache.h`: between the notes' bounds around the address), valid while the notes and the vsync are the same;
an answer that rests on a note's first quadword being unchanged is checked again at each use. `fx_marks_on` and `sky_native_on`,
asked for every transfer, are inline (made at the first call: the host sets `RAC2_RENDERER` from its settings in `main`).
`RAC2_MRP_MARKS_CHECK=1` (testing) compares every cached answer with the scan's: levels 1, 7 and 22 to vsync 4,300 .. 4,500,
the HUD's 0.5 million answers from the cache, the effects' and the sky's 7 .. 19 thousand, 0 different.

A first version kept every answer, the scattered ones too: it missed nearly always and its bookkeeping cost more than it saved
(the sink 0.71 -> 1.03 ms a vsync). The page filter had done most of the work already: what is left is the calls.

### The costs, before and after

Level 7, 5120 x 1440, the scripted run; the game's thread sampled from vsync 3,000 to 4,500 (`RAC2_SAMPLE_PROF`), polish's binary
and this one run one after the other, four times (the machine's other sessions made the wall time 6.9 .. 12.7 ms a vsync, so each
pair is compared within itself):

| | polish | this |
|---|---|---|
| the marks' own time (hud_mark, fx_mark, the lookups, the filters, the switches), ms a vsync | 0.24, 0.23, 0.30, 0.33 | 0.19, 0.19, 0.26, 0.17 |
| the sink (`vif1_sink`, all of it), ms a vsync | 0.63, 0.54, 0.68, 0.72 | 0.56, 0.54, 0.69, 0.46 |

The 2D's draws (`RAC2_GPU_STATS`, the same run both ways; its GS threads off):

| | polish | this |
|---|---|---|
| level 7's pause menu (vsyncs 4,680 .. 4,740), draws a vsync | 59 | 18 |
| its "region" batch breaks a vsync | 41 | 0 |
| the 60 vsyncs Start is pressed in (4,620 .. 4,680), draws | 20,471 | 18,290 |
| level 7 in play (4,020 .. 4,260), draws a vsync | 2,600 .. 7,970 | 1 .. 5 fewer (the HUD's numbers) |

In play the 2D is small: about 230 of level 7's 15,000 primitives a vsync, the rest the 3D's (its "region" breaks, 270 a vsync,
are the world's textures with their own REGION_CLAMP, not the 2D's). The reader's thread (`MRP reader`) and the drawing thread do
the same work per 2D primitive as before (the reader's `emit` 8 % of its samples, the VU1 programs' kicks included; the drawing
thread's 2D one primitive in 65): what the 2D costs now is fewer draws and GPU state changes where there is text -- the menus, the
hints, the saving warning.

### The pictures

The scripted run (`RAC2_VCLOCK=1`, a fresh copy of the saves, `RAC2_LOD=100 RAC2_AO=2`, 32:9), at 5120 x 1440 and 2560 x 720:
level 1 at vsyncs 4,200 and 4,300 (the HUD, the "For a map press SELECT or R3" hint), level 7 at 4,200 .. 4,560 (the HUD) and
4,680 (the pause menu: Start pressed at 4,620), level 22 at 4,200 and 4,300 (the saving warning's box), the boot from 600 to 1,700.
The share of the pixels off by more than 8 of 255:

| | 5120 x 1440 | 2560 x 720 |
|---|---|---|
| level 1, against polish's (the 2D before this) | 0.103 %, 0.028 % | 0.070 %, 0.019 % |
| level 7, the HUD / the pause menu | 0.024 % / 0.169 % | 0.016 % / 0.089 % |
| level 22, the saving warning | 0.382 % | 0.240 % |
| the boot | 0 | 0 |
| level 7, `RAC2_MRP_2D_CRISP=0` against polish's | 0 (all five pictures) | |
| the replica's 2D (`RAC2_MRP_CHAIN=replica`) against this: level 7's pause menu, level 1 | 0.169 %, 0.103 % | 0.089 %, 0.070 % |
| the replica's 2D against polish's: level 7, level 1 | 0, 66 pixels (the glyph cells' edges, above) | 0, 16 pixels |

Every difference is the crisp filter: the letters' and the HUD's icons' edges, sharp where the bilinear spread them (crops in the
session's notes, `crops/native-2d/`). Without it the pictures are polish's to the pixel: the cells in the vertices draw what the
cells in the push constants drew. Nothing moved: the 2D's places, its 32:9 placement (docs/widescreen.md) and the HUD's sides are
the reader's and the squeeze's, unchanged. At 2560 x 720 the window magnifies the 2D 1.6 times, so the filter changes less.

(When this was written the headless front end showed the title's background from vsync 500 on and `RAC2_RENDERER=replica`'s
pictures were black: a fault of the Vulkan GS's own targets, found and fixed in the next section.)

## The front end and the menus, checked (2026-11-09)

### The GS's own targets drew nothing

The headless front end stayed on the title's background from vsync 500 (the menus never appeared), and `RAC2_RENDERER=replica`'s
pictures were black, on every level. One cause: since 09543a6 (the MRP targets' first 512 rows) a primitive's vertical scale was
`2 * rt->sy / image height`, and a target that is not the MRP's -- the GS's own, at the scale `scale_` -- has `sy` 0: every vertex at
the top row, nothing drawn. On the title the game uploads its background into 0x1e80 every frame, darkens it and draws the menus
there, then copies 0x1e80 onto the shown buffer: the upload landed, the darkening and the menus did not. In a level the MRP draws
nearly everything into its own targets, so the levels' scripted pictures did not show it. The scale is `rt_sy` now (`scale_` for a GS target), as `rt_sx` already was. The software GS
(`RAC2_GPU_GS=0`) had the menus all along: it was the reference here.

### The screens in scripted runs

Each with an empty memory card (a fresh empty `RAC2_SAVE_DIR`), `RAC2_MRP_ASSETS`, 2560 x 720 at 32:9:

| Screen | How | Pictures |
|---|---|---|
| the title's menu (New Game, Load, Options) | no warp, the scripted run's pad: from vsync 500 | 500 .. 1,000 |
| the memory card's questions | the scripted run's cross at 1,000, triangle at 1,200 | 1,050 .. 1,400 |
| Options (its pages, Controls) | `tools/test/pad_front_end.txt`: down, down, cross at 700, its rows | 725 .. 1,150 |
| the pause menu | `tools/test/pad_pause_map.txt` with `RAC2_WARP=1`: Start at 3,600 | 3,625 .. 3,800 |
| the map | the same: Select at 3,900 | 3,925 .. 4,000 |
| the vendor | `tools/test/pad_vendor.txt`, `RAC2_WARP=1`, `RAC2_DEVTOOLS_SCRIPT="2900:near 11 2.5"` (a teleport in front of level 1's vendor, moby class 11), triangle at 2,950, its rows | 3,000 .. 3,250 |

`near <class> <metres>`, `goto <x> <y> <z>` and `mobys <metres>` are the debug tools' script commands (src/_devtools/README.md);
class 11 is the Gadgetron vendor on every level that has one.

### Native 2D against `RAC2_MRP_2D=replica`

The share of the pixels off by more than 8 of 255 (2560 x 720):

| | |
|---|---|
| the title's menu | 1.6 .. 1.7 % |
| the memory card's questions | 3.5 .. 3.8 % |
| Options | 2.5 .. 2.7 % |
| the pause menu | 0.09 % |
| the map | 0.20 % |
| the vendor | 0.10 .. 0.15 % |
| the level, menus closed | 0.03 % |

Every difference is the text and the icons: on the title and in Options the game draws its menus into 0x1e80, a GS target, which
`RAC2_MRP_2D=replica` draws at the 3D's scale and then stretches -- its letters smeared, the button icons' shapes lost --, the
native 2D at the window's height (`RAC2_MRP_RT_SCALE`'s rule) with the crisp filter. Places, colours and the 32:9 placement are the
same. The pause menu, the map and the vendor are drawn onto the shown buffer itself: there the difference is the crisp filter's
edges alone.


## The 2D from the game's calls (2026-11-09)

`runtime/mrp/d2_native.{h,cpp}`, `runtime/recomp/rc_2d.cpp`, `tools/recomp/fixes.py` `_d2_rect`. `RAC2_MRP_2D_CALLS=1` (the default
with the MRP's 2D reader) / `0` / `check`; `RAC2_MRP_2D_CALLS_STATS=1` (testing): what the 2D still reads from packets, by form.

### What it does

A 2D call of the game's is hooked at its start and its return (as the HUD's are): its primitive is made there from the call's own
arguments, with the EE's arithmetic for them (`rc_ops.h`'s `mul.s`, `add.s`, `cvt.w.s`), and noted with the place of the packet the
call wrote. The DMA's sink, when it meets that packet's data (its DMA tag a DIRECT of exactly it, the memory still as the call left
it: a hash of its bytes), hands the call's primitive to the GS stage in the data's place, and the MRP's 2D reader draws it -- its
state set, its triangles emitted from the call's vertices -- and leaves its register file and vertex queue as the packet would have.
The packet is still written, so the game's memory is the game's (the EE RAM byte for byte the same as polish's at vsyncs 1,100 --
the title --, 3,000, 3,700 -- the pause menu -- and 3,950 -- the map --, level 1).

The first call so far: **the textured rectangle** (level 1's 0x2dd870, found in all 28 images by its register list and its PRIM):
a0 / a1 the first texel, a2 / a3 the texels across and down, t0 four colours, t1 TEX0, f12 .. f15 the place and size. Its packet is
CLAMP_1 (REGION_CLAMP on the rectangle's texels), TEX0_1, PRIM 0x15c (a strip: textured, blended, UV), four RGBAQ / UV / XYZ2
vertices, CLAMP_1 back to CLAMP: the HUD's and the menus' icons and panels, the vendor's pictures.

`check`: the packets read as before, and each call's triangle compared with the reader's from its packet, field by field (the
state the call's writes set, every vertex: place, depth, UV, colour, Q, fog): 39,998 triangles on level 1 to the vendor's screen,
79,998 on level 7 to its pause menu and about 19,000 on level 22 (the scripted run), 0 different. With the calls' primitives drawn, the pictures are the same as without, byte for byte (level 1 and the vendor's
screen, 14 pictures).

### How much of the 2D that is

What the MRP's reader still reads from packets on level 1 around the vendor (vsyncs 2,400 .. 3,000, by GIF tag form; quadwords):

| | |
|---|---|
| the texture uploads (IMAGE) | 44.7 M |
| A+D state (the uploads' set-up, the 2D's registers) | 1.13 M |
| the text (a batch of glyphs copied from the scratchpad, level 1's 0x350848: a REGLIST tag, ST / XYZ2 pairs) | 0.94 M |
| quads with ST (TEX0, PRIM, four RGBAQ / ST / XYZ2: tag form 0xe4..., its register list not built in level 1's code) | 0.45 M |
| the rest (fades, lines, the effects the EE draws, the save warning's box) | about 0.25 M |
| handed on by the calls (the textured rectangles) | 0.05 M |

So the calls hand on about 2 % of the 2D's primitive data so far. What is left, in the order it pays:

- **the text**: 0x350848 only copies glyph vertices the text layout left in the scratchpad (0x70000000) into the packet; the
  primitives must be made where the layout makes them, the routine that fills the scratchpad;
- **the ST quads** (the e4 form): their writer not found yet (the tag comes from data, not from immediates in level 1's code);
- level 1's code has 76 functions that touch the 2D packet cursor (about 50 that write it), each image its own copy: the screen
  effects (0x3cb668's wave, the fades), the HUD's bars and models, the menus' lines. Each is a port of its own, as this one, with
  its check.

The reader's own cost for a 2D primitive is small (the 2D is about 230 of level 7's 15,000 primitives a vsync): the gain of the
calls is not time but the 2D's own description -- the call's place, size and texels -- for what the MRP does with it next.

## What still goes through the GS replica (2026-11-09)

With `RAC2_RENDERER=mrp` (the reader drawing the 2D, the world, the mobys, the sky and the effects natively):

- **The local memory** (`gs::Gs`): every upload (IMAGE transfers, 45 M quadwords in 600 vsyncs on level 1 with the vendor's screen)
  and download, the CLUT loads, and the decodes of the 2D's and the effects' textures from it (`Gs::kick_textures`): game state,
  the game reads it back (the pause menu's picture, `store`).
- **The register file the records are kicked with** (ties, shrubs, tfrags, moby chunks: `Gs::tie_draw` / `tfrag_draw`), written by
  the reader in the replica's place (`parsed_reg`).
- **The GS's own targets**: a frame buffer the MRP neither shows nor draws 3D into -- the title's and Options' 0x1e80 (the game
  uploads its background there, draws its menus, then copies it onto the screen), the save menu's panel -- is drawn by the Vulkan GS
  at the window's height (`RAC2_MRP_RT_SCALE`'s rule), then copied: not an MRP target at the window's resolution.
- **Nothing of the 2D's drawing**: the 2D's and the effects' primitives are the reader's (or a call's), drawn by VkGs's MRP paths.
