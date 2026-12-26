# The MRP's own frame (phase 4 A): the design

Status: agreed with Matteo (it changes VkGs's presentation and how the 2D is drawn: his paths, docs/mrp-roadmap.md "Who does
what"); being built on our branches, step by step. Built on phase 3's assets (docs/formats/level-core.md) and the records of
phases 1, 2 and B.

## What it is

A Vulkan scene renderer next to VkGs, on its device and its drawing thread (`src/render/vk/vk_mrp.cpp`, `VkMrp`).
- **What it draws:** the 3D: the world (tfrags, ties, shrubs), the sky and the mobys, into one colour target and one
  depth target at the window's resolution (RGBA8, D32F with reversed Z).
- **Where the 2D comes from:** the GS replica's primitives, drawn on top.
- **What it shows:** this picture, in place of the replica's, when the renderer is the MRP.

The GS replica keeps running in MRP mode. It still serves the 2D, the effects not yet taken back, the render targets
the game reads (the frame's copies), and the textures of what has no asset.

As rac1-native's MRP (docs/rendering.md there): one projection, one float depth buffer for all the 3D, no 24-bit GS
Z (no mobys through the ground, no Z fighting), the window's resolution, the GS's texture function / alpha test / fog
in the fragment shader.

## Per frame: what it draws from

The frame's records, collected where the hand ports already make them, in the frame's order (vsync to vsync):

| What | Its record (today) | Its geometry |
|---|---|---|
| ties | `mrp::TieInstance` (rows, morph factor, fog, colours), `vu1_tie.cpp` | `world.mrpw`, by the template's content key |
| shrubs | the shrub port's instances (rows, colours, alpha, fog), `vu1_shrub.cpp` | `world.mrpw` |
| tfrags | `mrp::TfragRecord` (the start, the image: view matrix, colours; the constants) | `world.mrpw` (tfrag images) |
| mobys | the moby chunk records (rows, offset, Q's numerator, fogs, positions, colours), B2b-1 | `mobys.mrpm` |
| sky | the sky pass (its view rotation) | `sky.mrps` |

- **Matching a record to its geometry:** by content, at the class's first sight, as rac1-native does: a tie
  template's `tie_packet_key`, a tfrag image's header, a moby chunk's index block. This is exactly what
  `RAC2_MRP_ASSET_CHECK` already proves (every one found).
- **Textures:** from the `.mrpt` files, as Vulkan texture arrays by size, every mip. A strip's texture is its class's
  local texture, through the class's remap.

## The transform and the depth

A record's rows are the game's own object to clip space (its projection included): the MRP applies them as they are,
so the picture is the game's view.
- **x and y:** from the GS's screen to the window's viewport (4:3, centred, as the replica's picture is today).
- **The depth:** reversed Z from the clip w (near / w), in D32F.

Then (A4):
- **The camera:** from the game's memory (view and projection, as rac1-native's `render_view`).
- **The widescreen:** a wider tangent written for the game's projection setup and undone before the game reads it,
  so the game itself still sees 4:3 (rac1-native's `render_view_projection`).

## The 2D on top

In MRP mode VkGs draws the display frame's primitives that are not the 3D's into the MRP's target, after the 3D:
- **Which are the 3D's:** the VU1 programs whose records the MRP draws (`p.vu` with a known program).
- **The 2D:** the EE's GIF path and the HUD's.
- **How it is drawn:** with the GS's coordinates scaled to the viewport, as rac1-native's `gs::draw` with
  `prim_filter`.

The effects (particles: VU1 programs with no record yet) go the 2D's way at first, their GS Z mapped to the MRP's
depth by the frame's fit of z against q (z = a + b·q, from the 3D's own vertices). Then (A4) they are taken back to
world space, as rac1-native's `mrp_fx`.

## Steps (one PR each, each switchable in the debug menu, `RAC2_RENDERER=mrp`)

1. **A1**: `VkMrp`, its targets, its presentation in place of the replica's; the ties and shrubs from their records
   and the assets; the replica's 2D on top. The rest of the 3D still from the replica, as a picture behind the MRP's
   (no shared depth yet: the step proves the path, not the picture).
2. **A2**: the tfrags and the sky. Now the world is the MRP's; the replica's 3D is dropped from the picture.
3. **A3**: the mobys: from their chunk records first, then skinned on the GPU from the skinning records and
   `mobys.mrpm` (the EE / VU0 and the reference's skinning left out).
4. **A4**: the camera from the game's memory, the widescreen, the effects back to world space, the LOD.
5. **A5**: Options > Graphics > Renderer: GS replica / MRP (saved, as the other graphics options).

Each step is checked against the replica: the same frame drawn both ways, the MRP's picture compared where it should
agree (the geometry's coverage, the textures), and timed with the profiler.

## What it asks of VkGs (agreed)

- **The picture:** a hook at the vsync, where VkGs publishes its picture, so that the MRP's picture is published
  instead.
- **The 2D:** in MRP mode, the display frame's primitives routed by kind. The 3D's are dropped; the 2D's are drawn
  into the MRP's target (a second kind of target: the window's size, not the GS's memory).
- **A per-frame list of the records**, alongside the GS stage's queue (the sinks of phases 1 and B), in the frame's order.

## Where it stands

`RAC2_RENDERER=mrp` (the debug menu's Rendering tab shows it):
- **Which frame buffers are the MRP's:** those the 3D draws into (the game's back buffers) and those the display has
  shown. Every primitive into them goes to the MRP's target for that buffer (one per buffer, so the game's double
  buffering keeps its pictures). At the vsync that shows a buffer, its MRP target is the picture.
- **The game's copies:** the game draws its 3D into a back buffer, then copies it to the shown one with 2D sprites (its
  effects on the way). A texture read from a buffer the MRP draws is read from that buffer's MRP target
  (`mrp_source`), so the copies carry the MRP's 3D; the replica no longer decodes those textures at all (below, "The game's
  copies of its frame").
- **The world's EE side:** the three world passes are hand ports now (docs/image-table.md, "The world passes"), proved
  equal to the generated code; the MRP still takes the world from the VU1 stage (the tie / shrub hand ports' records,
  the tfrag records), not from the passes. The passes are where the MRP's own world decisions (rac1's `world_pass`,
  `WorldVisible`: LOD, draw distance, the instances drawn without their chains) can go next. What that would save now
  (`RAC2_PASS_STATS`, `RAC2_GPU_GS=1`, vsyncs 4,200 .. 4,900, ms a vsync): the world's three programs take 1.06 of the VU1
  stage's 4.4 and 0.50 of the replica's 5.2 on level 1, 1.01 and 0.96 (of 3.7 and 7.5) on level 22; their drawing (1.75,
  2.34) stays. The replica's heaviest is the EE's GIF path (3.5 / 5.8 ms: the 2D, the effects, the textures' uploads).
  By kind (`RAC2_PASS_STATS` now splits it: a packet with an IMAGE tag is an upload, one drawing a SPRITE by its tag or an
  A+D PRIM a copy or 2D, the HUD by rc::hud_side_at; vsyncs 4,200 .. 4,900, `RAC2_VCLOCK=1`, these runs' totals about twice
  the profiler's): level 1, uploads 0.27 ms (166 packets, 6,700 quadwords a vsync), sprites 5.20 ms (11 packets: the frame's
  copies and full-screen 2D), the rest 2.24 ms (475 packets, 48,800 quadwords); level 22, uploads 11.60 ms (113 packets,
  11,900 quadwords), sprites 0.73 ms, the rest 2.46 ms. The HUD's elements marked 0 here.
  **Level 22's uploads were a stall, not work** (`RAC2_THREAD_STATS`: about one transfer a vsync waited for the drawing, 50 % of
  the GS stage's time; `RAC2_XFER_WAIT_LOG=<n>` prints the first n that wait and why, `RAC2_REREAD_LOG=<n>` the first n textures
  kept for a download and decode again). What the level does each frame (seen with a probe in `VkGs::draw`): its T8 textures
  (256 x 256 at block 0x3147, 128 x 128 at 0x324b and 0x328f, 512 x 256 at 0x32d3, ...) are uploaded whole and sampled, and then
  16 sprites draw a reduced copy of the frame (512 x 416 at 0x1e80, CT32) as CT16, 256 x 256, at 0x3160 -- over that texture
  memory; the next frame reads the copy back (a CT16 texture at 0x3160) and uploads the textures again. No T8 texture ever held
  the GPU's pixels, and VkGs downloaded nothing; the waits were the GS stage's guess of what the drawing would read (rc_gpu.cpp,
  `note_reread`), three ways wrong:
  - an upload's rows carved out of a target's drawn bytes exactly, where VkGs reloads whole rows of pages: the textures ending at
    0x324700, inside a row the copy had been drawn into, were taken as running into drawn rows (a download, a decode again);
  - a texture inside a target in a layout VkGs samples from the target's image -- the copy read back (CT16 in CT16, VkGs's
    `sixteen`), a T8 at 0x31f7 inside the CT16 target (the T8 inside a frame, its CLUT from the memory) -- was taken as
    downloaded; now the backend says which it samples so (`Backend::frame_texture`), and only a T8's CLUT is kept;
  - a target's rows an upload marked were reloaded from the replica's memory when the drawing next read the target, so the next
    frame's upload of the same textures (already in the replica's memory while the drawing was a frame behind) had to wait for
    that read ("hot" rows). Now an upload into a target reaches the drawing as an item after its data, with its bytes
    (`gs::set_upload_done_hook`, `Backend::upload_bytes`): VkGs keeps its own copy of the memory where its targets are (the
    bytes when a target is made or grown, each upload's, each download's) and reloads the marked rows from it. No transfer waits
    for those rows any more. (The copy of the memory for the queued readers of hot rows tried before, alone, did not answer the
    other two.)
  Level 22, the same frames (vsyncs 4,200 .. 4,900, `RAC2_PASS_STATS`, two runs each, before / after): 137 -> 163 vsyncs a
  second; the GS stage 99 % -> 50 % busy, the drawing 92 % -> 99 % (now the bottleneck); transfers waiting 1.0 -> 0 a vsync; the
  uploads' GS time 4.2 -> 0.27 ms a vsync. Pictures (every 100 vsyncs from 3,300, levels 1, 4, 22 and level 4 at 32:9) 17 of
  17 the same each; `RAC2_RACE_CHECK=1` on levels 1 and 22: nothing.
  **The game's copies of its frame** (the sprites above: the frame's 512 x 448 read as a CT32 texture) cost the GS stage, not the
  drawing: the replica decoded the frame's texels at each copy's kick (`texture_at_kick`, 32 % of its thread's samples on level
  1), again whenever an upload had changed the memory -- and VkGs then read the copy from the target's image (`mrp_source`),
  never from that decode. Now the GS stage asks first (`gs::set_tex_frame_hook`, rc_gpu.cpp's `tex_frame`): a 32-bit texture
  from a 32-bit target's page, as wide as it or inside one page, not mipmapped, is left undecoded (`Primitive::tex_frame`), and
  VkGs reads it from the target's image (the MRP's for a frame it draws) whether the GPU drew its rows or not -- rows it did
  not draw hold the memory's bytes (VkGs's own copy of them, above). A texture so left that VkGs holds no such target for is
  decoded at the draw (said on stderr; not seen). Level 1, vsyncs 4,200 .. 4,900, two runs each: the sprites' GS time 2.1 ..
  2.5 -> 0.11 .. 0.15 ms a vsync, the GS replica's 4.2 .. 5.0 -> 2.3 .. 3.3; pictures (levels 1, 4, 22, 4 at 32:9) 17 of 17
  the same each; `RAC2_RACE_CHECK=1` on levels 1 and 22: nothing.
  **Both, before / after** (2026-10-27; rac2-boot, the scripted run, `RAC2_THREAD_STATS`, `RAC2_PASS_STATS`; levels 1 and 22
  vsyncs 4,200 .. 4,900, Aranos (level 0, no warp) 6,000 .. 7,000; two runs each, before then after, the ranges of the two --
  the machine's own spread between runs is as large as some of the gains, the stages' shares are steadier):

  | | level 1 | level 22 | Aranos |
  |---|---|---|---|
  | vsyncs a second | 131 .. 170 -> 151 .. 181 | 126 .. 163 -> 157 .. 164 | 180 .. 236 -> 189 .. 246 |
  | GS stage busy | 74 .. 80 % -> 51 .. 59 % | 98 .. 99 % -> 41 .. 52 % | 52 .. 56 % -> 49 .. 55 % |
  | drawing busy | 86 .. 91 % -> 85 .. 91 % | 90 .. 92 % -> 99 % | 66 .. 71 % -> 70 .. 74 % |
  | transfers waiting, a vsync | 0 -> 0 | 0.94 .. 1.03 -> 0 | 0 -> 0 |
  | GS replica, ms a vsync | 4.15 .. 5.00 -> 2.29 .. 3.30 | 5.71 .. 6.96 -> 2.09 .. 2.39 | 2.05 .. 2.89 -> 1.81 .. 2.70 |
  | EE GIF: uploads (IMAGE) | 0.12 .. 0.14 -> 0.13 .. 0.19 | 3.69 .. 4.25 -> 0.25 .. 0.28 | 0.26 .. 0.36 -> 0.29 .. 0.43 |
  | EE GIF: sprites (copies, 2D) | 2.09 .. 2.51 -> 0.11 .. 0.15 | 0.26 .. 0.35 -> 0.06 .. 0.07 | 0.54 .. 0.82 -> 0.17 .. 0.26 |
  | EE GIF: the rest | 1.00 .. 1.19 -> 1.09 .. 1.54 | 0.82 .. 1.14 -> 1.04 .. 1.15 | 0.80 .. 1.10 -> 0.87 .. 1.27 |

  Level 22's GS stage is no longer its bottleneck: the drawing is (99 %), as on level 1 (with the VU1 stage close behind).
- **The faint grid over the picture** (2026-10-27, seen at 32:9 in the window, with the replica too). Measured on the pictures
  (the second derivative across rows and across columns, strong edges clipped, averaged, its autocorrelation), at 5120 x 1440
  on level 4: rows repeating every 14 pixels (0.24 at 14, 28, 56) and columns every 320 (0.06 at 320, 640); the replica's
  picture, 3x, the same rows (0.40). `RAC2_MRP_SKIP2D=<prim>/<fbp>,...` (testing: the EE's sprites of that PRIM into that frame
  buffer not drawn) found each:
  - **the rows:** the game draws its 3D on 416 rows (0x1e80) and copies it onto the display's 448 (block 0, sprites 32 wide,
    bilinear): at the window's scale 1,337 rows resampled onto 1,440, 13 onto 14 -- a beat of the GS's 4-bit bilinear fraction
    every 14 rows. Now the MRP learns the stretch from that copy (a sprite from an MRP target onto another, a texel a pixel
    across, 0.75 .. 0.99 down, 128 rows or more: `MrpTarget::ky`) and draws the source that much taller from the next frame on
    ("[mrp] the buffer at block 1e80 copied onto 0 stretched by 1.0769"), so the copy is pixel for pixel: the 3D on 1,440 real
    rows, not 1,337 stretched;
  - **the columns:** an in-place pass on level 4 (PRIM 0x116 into 0x1e80: the frame blended with itself half a texel over, in
    strips 32 wide) read each strip's edge from what the strip before had already rewritten -- as the GS does, a column at every
    strip, 10 pixels wide at the window's scale. Now the MRP's in-place strips read the frame as the pass found it (the copy made
    for its first strip: `mrp_pass_key_`, until any other draw).
  After (the same frames): the rows' 0.24 -> -0.05 .. 0.05, the columns' 0.06 -> 0.00 .. 0.01 (levels 1, 4; level 22 at 32:9
  had neither); the pictures otherwise the same within the resampling (mean difference under 1.3 of 255, no row moved), the
  last rows' dark edge gone. Still the replica's own way: that in-place pass's half-texel offset, 5 pixels at the window's
  scale, draws a faint double edge where the GS's 1-pixel blur was meant.
- **The 3D:** the VU programs' primitives and the type-9 records (ties, shrubs, moby chunks). Their depth comes from
  1 / w, reversed, in a D32F buffer of their own.
  - Ties, shrubs and moby chunks: `mrp_tie.vert` (`tie_main.glsl` with `MRP`).
  - The other VU primitives: `mrp_gs.vert` (`gs_vert.glsl` with `MRP`), the depth from their Q (1 / w).
  - The mobys: their Q is num / w (num is negative and small: -0.0156, -0.0120), so their depth is divided by the
    record's num. The ones from the moby's VU1 program instead of a record (the clipping program's) take their depth
    from their GS Z through the frame's fit, as the EE's 3D: with the last record's num (each moby has its own), crates
    showed through the wall in front of them (`RAC2_MRP_MOBY_Q=1`: as before). `RAC2_MRP_PROGS=1` showed why: the moby
    program's primitives already have the world's 1 / w as Q (their Q over the Q their Z gives: 0.999), so dividing it
    by num put them 64 times nearer.
  - Any VU1 primitive whose Q is not the world's (that ratio outside 0.8 .. 1.25) takes its depth from its GS Z too:
    program fe3067f86e1fab03's Q is 270 to 840 times the world's (the sky's shells and their mountains: they were drawn
    in front of the ship's inside on Aranos). In MRP mode the moby records are on by default
    (`RAC2_MRP_MOBY_DRAW`).
- **The EE's 3D** (water, the swamp's liquid, some effects, and the Z clears), drawn with GS Z by the EE: its Z goes
  to the MRP's depth through the last frame's fit of Z against q over the tfrags' vertices (`mrp_gsz.vert`).
  - On level 1 the fit is Z = -480 + 1.677·10⁷ q (b ≈ 2²⁴, the world's projection), the same every frame.
  - Any primitive that tests Z (GEQUAL / GREATER) or writes it goes this way.
- **The 2D** (no Z) is drawn over the 3D, depth test off, in the frame's order.
- **The resolution:** the window's, times Options > Graphics > Render Resolution (50% .. 200%, rac1-native's). The
  window gives VkGs its picture box in pixels times that (`set_output_size`, every frame); the replica draws at the
  whole multiple of the GS's 448 lines nearest the box;
  the MRP's targets take their own scale from it, the box over the display's size (x and y apart, not whole numbers:
  on a 1920 x 1080 window in 4:3, 1440 x 1080 over the levels' 512 x 448, 2.81 x 2.41), whatever `RAC2_SCALE` the
  replica has.
  - A new box, or a new display size, is taken once it has held for 15 vsyncs (a window being resized does not remake
    the targets every frame).
  - Seen on levels 1 (1440 x 1080) and 4 (1920 x 1080) with `RAC2_MRP_OUTPUT`.
  - The picture is the MRP target's region at that scale, so the window shows it pixel for pixel; a frame the MRP did
    not draw (the replica's) is scaled to the same size.
  - A texture read from an MRP target (the game's copies) is read at its scale: `gs_main.glsl` takes the image's scale
    as two floats (`toff.zw`), for the replica's targets the whole `RAC2_SCALE`, as before.
  - `RAC2_MRP_OUTPUT=<w>x<h>` (testing, no window) gives the box; `RAC2_SCALE` still fixes the replica's.
- **A frame shown twice** (the game's 30 frames a second: a buffer shown 2 vsyncs): its MRP picture again, not the
  replica's (which has no 3D any more: the picture flickered between the two in the window).
- **The textures** (rac1-native's "full texture"): the 3D's T8 / 8H textures are the exported ones, every mip, in place
  of what the GS holds (the PS2 streamed far objects' small mips only): `runtime/mrp/texture_assets` indexes every
  `.mrpt` image by its content (a thread at the start: 16,420 distinct images), and VkGs swaps a decode that is an
  exported texture's mip m for that texture's levels in one image (bilinear, two levels blended). The level is chosen
  from the screen (`gs_main.glsl` flag 26: the texels a pixel covers), not by the GS's formula from Q. Level 1: about
  84% of the 3D's textured primitives get the full texture (the rest: effects, the HUD's 3D, textures not exported).
  `RAC2_MRP_MIP=faithful` keeps the GS's textures and its mip choice.
  - The levels below level 0 are made from it (each texel the average of four), not taken from the export (a
    texture's exported smaller levels are not always its own); a decode that is a smaller level of an export takes the
    levels above it only when level 0, scaled down, looks like it.
  - The level from the screen only for the full textures: the GS's own mipmapped textures (their levels from MIPTBP,
    not always a chain) keep the GS's LOD (the crates of level 4 came out as noise).
  - No integer steps in the 3D's fragment shader (flag 27: the GS's bilinear with 4 fraction bits, its colours rounded
    at each step): at a high resolution they showed as a faint pattern of blocks.
  - The replica draws at the whole multiple of the GS's resolution nearest the window's in MRP mode too: what it
    draws into textures (the menus' pictures) and the frames the MRP does not draw (the main menu) were pixelated at
    1x.
- **Unchanged:** blending, alpha test and fog are VkGs's (`gs.frag`); the geometry is the records'
  (proved against the assets: docs/formats/level-core.md).

**Performance** (level 1, headless at 3360 x 1440, `RAC2_PROFILER_DUMP`; the drawing thread was the bottleneck, sampled
with `RAC2_SAMPLE_PROF`, docs/profiler.md):
- a texture the game reads from a frame buffer the MRP draws, in a format the MRP's target cannot give (a T8 inside the
  24-bit frame: a colour effect), was downloaded from the replica's target, and each download waited for the whole GPU:
  41% of the drawing thread. The replica's pixels there are not the picture any more (its 3D is the MRP's), so in MRP
  mode they are read from the local memory as they are, without a download;
- the ties with AFAIL (an alpha test whose failing pixels still write colour or depth) were made on the CPU, each pixel
  checked against the batch's (`cover`), to draw the two halves in the GS's order: 51% of what was left. The MRP's 3D
  has a depth buffer of its own: its batches draw the two halves one after the other, as rac1-native's;
- from 45 to 60.5 vsyncs a second (the drawing thread 87% -> under 60% busy);
- the game's thread: a quarter of it was the moby skinning on the emulated EE and VU0. In MRP mode the skinning is the
  reference's by default (`RAC2_MRP_MOBY=1`, proved the same as the game's, docs/mrp-roadmap.md phase 2): the game's
  code from about 18 to 14.5 ms a vsync on level 1. Level 4 at 2560 x 1080: 64 vsyncs a second headless.

`RAC2_MRP_STATS=1` prints every 300 vsyncs the primitives that went to the MRP (3D, the EE's 3D, 2D) and the fit (level
1: about 4 million primitives every 300 vsyncs, 200,000 of them the EE's 3D).

Seen on levels 1 and 4 (`RAC2_DUMP_PICTURE`): the menus, the space flight, the levels with the hero, the enemies,
the swamp, the walls and fences in front of the hero and behind him, the HUD on top.

## The tfrags on the GPU

In MRP mode the terrain's records (docs/mrp-roadmap.md phase 1, `runtime/mrp/tfrag_mrp.h`; `RAC2_MRP_TFRAG=1`, now the default
there) are worked out by a compute shader on VkGs's device, as rac1-native's `mrp_tfrag_gpu` (its docs/rendering.md, "tfrag on a
compute shader"): the GS replica no longer reads their packets, and VkGs no longer draws their triangles one run at a time.

- **The GS stage** (`rc_gpu.cpp`, `Gs::tfrag_draw`): from a record only what is no arithmetic -- the strip list, the texture table,
  the two GIF tags (`mrp::tfrag_layout`): the texture switches' A+D writes and the strips' PRIM go to the GS's registers as the
  packets would write them, and each group of strips (from one texture switch to the next) is a primitive of type 10 with the
  drawing state, the texture and the record. The mip levels a group may pick come from its record's bounds of w (its records'
  positions through the view's w row: `mrp::tfrag_w_bounds`), as a tie group's.
- **VkGs** (`src/render/vk/vk_tfrag.{h,cpp}`, a narrow hook in `vk_gs.cpp`): each record once per command buffer slot (its image
  and constants in the slot's host buffer), its triangles' room in the slot's output; one dispatch per slot, a workgroup a record,
  in the upload command buffer that the queue runs before the drawing. A group is one draw of its triangles from that output, with
  the drawing state worked out as for any primitive (`mrp_gs.vert`, `gs.frag`: the depth from Q, the texture function, fog,
  alpha test). A group's full texture is tried first, its level from the screen (a group spans a whole record's levels, where the
  replica's triangles each took one; the atlas when the texture is not exported).
- **The shader** (`shaders/mrp_tfrag.comp`): the image in shared memory; the program's steps for its start (T, M / MS, F, as
  `tfrag_expand`), each step's iterations in parallel unless one of them reads or writes a quadword another one writes (checked in
  the shader: then in order, on one thread); then the strips: per sent vertex its position, colour, s t q, fog and ADC (the far
  starts' clip flags: the last three tests of its strip, the first vertex after a strip change not counting its own), written into
  the triangles it belongs to as `GsVertex`. A triangle whose last vertex has ADC is degenerate (its last vertex thrice); flat
  shading takes the last vertex's colour. The arithmetic is the VU's as `tie_main.glsl`'s: IEEE single, no fused multiply-add
  (`precise`), operands and results clamped, Q's division correctly rounded (the estimate's neighbours, the least `fma` residual).
- **Where it is not used**: a group whose texture lies in a 32-bit or 16-bit target the GPU drew (its texels decide the copy: the
  replica's triangles needed), a group drawn outside the MRP's 3D with AFAIL or reading its target (the coverage check), a record
  without room: its triangles made on the CPU from `tfrag_expand` (`tfrag_triangles`), drawn as before. On levels 1, 4 and 9 none.
  The 8H textures inside the 24-bit frame (the levels' terrain) are the replica's decodes, as before.
- **The fit** of the EE's Z against q (the MRP's depth for the EE's 3D) takes its samples from each record's first records, as the
  replica's tfrag triangles gave them (level 1: still Z = -480 + 1.677·10⁷ q).

`RAC2_MRP_TFRAG_GPU=0`: the records' packets made on the GS stage's thread and read by the replica, as before (`RAC2_MRP_TFRAG=0`:
the generated port's kicks, as `mrp/frame` was). `RAC2_MRP_TFRAG_GPU_VERIFY=1`: the output read back once the slot's fence passed
and compared, vertex by vertex and bit for bit, with the CPU reference's triangles (`tfrag_expand`'s packets as the GS reads them;
an ADC triangle as the shader makes it); each Q checked against its record's bounds too. Scripted runs of 4,800 vsyncs: level 1
5,449,440 vertices, level 4 3,408,264, level 9 15,085,866, 0 differing, 0 outside the bounds. `RAC2_MRP_STATS=1` adds a line every 300
vsyncs: the records, the triangles, the groups made on the CPU and why.

The pictures: the same frames as `RAC2_MRP_TFRAG=0`'s (levels 1, 4, 9, `RAC2_DUMP_PICTURE`), as far as two runs agree (they
diverge before the levels start: the rain, the enemies, the camera).

**Performance** (headless at 3360 x 1440, `RAC2_PROFILER_DUMP`, host frames 4201..4500, ms a vsync, `RAC2_MRP_TFRAG=0` -> now):

| level | vsyncs a second | VU1 stage | GS replica | drawing | GPU (the GS) |
|---|---|---|---|---|---|
| 1 | 68.4 -> 85.8 | 8.35 -> 6.39 | 11.85 -> 8.76 | 11.96 -> 9.00 | 12.07 -> 9.78 |
| 4 | 82.1 -> 100.2 | 5.92 -> 5.17 | 5.14 -> 4.78 | 8.75 -> 8.85 | 9.12 -> 8.57 |

(The two runs of a level are not the same frames: level 4's camera looked elsewhere.) The tfrags are gone from the GS replica's
and the drawing thread's samples (`RAC2_SAMPLE_PROF`); on the VU1 stage the program still runs (its generated port: VU1's state
stays the original's), 5.6 % of that thread on level 1. The busiest is now the GPU (89 % on level 1); the drawing thread's largest
part is the ties made on the CPU (`draw_tie_cpu`, 30 % on level 4: a texture inside a target, the 8H textures of the 24-bit frame
among them, sends a tie group to the CPU even when the replica's decode is the texture).

What is left:
- **The camera, the widescreen** (A4).
- **The assets:** the geometry is still the records', and the textures the replica's decodes. The switch to
  `world.mrpw` / `mobys.mrpm` and the GPU skinning come later.
- **Effects that read the frame by downloading it** (another format than the 32-bit copy) read the replica's
  memory, which no longer gets the MRP's 3D.

`RAC2_DUMP_PICTURE=<dir>` (every `RAC2_DUMP_EVERY` vsyncs) writes the published picture: the window's, the MRP's
included. The scripted runs diverge between two runs after about vsync 3,300 (even with `RAC2_GS_THREAD=0`), so an
MRP frame cannot yet be compared with the replica's frame of another run there.

## The mobys drawn natively

In MRP mode every moby the draw loop drew is skinned, lit and transformed on the GPU (`RAC2_MRP_MOBYS=native`, the default;
`=replica` the chunks' records with the CPU reference's vertices, as before; the debug menu's Rendering tab). rac1-native's
`mrp_moby_renderer` is the model: its vertex shader is the VU0 skinning plus the VU1 program, its fragment side the GS's. Here the
fragment side is VkGs's own (`gs.frag`: the texture function, the mip from the screen with the `.mrpt` full textures, fog, alpha test,
blending), and the draws are VkGs's type-9 batches (the ties' path): consecutive groups of one state are one draw.

**What each thread does** (`runtime/mrp/moby_native.h`):
- **The game's thread** (`src/game/ovl/moby_native.cpp`). The draw observer (chained after the moby scene's) gives each moby's chain
  range and ring record. The pose observer (`moby_joints.cpp`) gives, per record, the joints on the scratchpad, the light rows
  (+0x40..+0xbf), the flat colour (+0xac) and the normal table (the scratchpad's 0x3800). Each part's vertex data is matched by
  content with its class's packet in `mobys.mrpm`, the armors' or the gadgets' (an index of the parts' hashes, the files read when a
  part is first met) and resolved into slots: the bind position, the normal, the VU0 matrix the slot is skinned with as one joint or
  a blend of two or three, through the stores of the record's parts before it (rac1-native's `resolve_lod`), the vertex cache's
  duplicates, the tail's flat colour. A record's resolution is kept by its parts.
- **The mark.** When the DMA sends a moby's chain to VIF1 (`rc_gpu.cpp` `vif1_sink`, by the data's address or its REF tag's), a mark
  goes ahead of it to the VU1 stage. The moby program's starts after it (0x00e and 0x00a) are the moby's parts, in order. An MSCAL in
  the DMA tag that carries the mark is the moby before's last start: the mark counts from the start after it. Without that, about
  one moby in ten took its predecessor's last chunk.
- **The VU1 stage** (`vu1_moby.cpp`). A chunk of a marked moby goes on as its record (`mrp::TieDraw`) with the moby's pose and, per
  occurrence (a vertex as the program works it out), its slot's geometry (two quadwords). Start 0x00a (the clipping start) uses
  0x00e's template for the same chunk (built by running the generated port from 0x00e, `vu1::run_original_at`): the chunk drawn
  natively, its strips clipped by the GPU, then the generated 0x00a run on VU1's state with its kicks dropped. The chunks after a
  moby's last part (the effects the draw lists send through the moby program) stay the replica's.
- **The drawing thread** (`vk_gs.cpp` `tie_record`, `tie_main.glsl`). The pose is written once a slot per moby (the light rows, the
  joints), the normal table once; a native record's header (bit 30) points at it and at the occurrences' geometry. The shader:
  - the matrix (a joint, or `M[j0] w0 + M[j1] w1 (+ M[j2] w2)`), the position `((R0 x + R1 y) + R2 z) + R3` truncated to 16 bits;
  - the lighting: the normal from the table through rows 0..2, per light `max(d, d -|row 6|)`, rows 3..5 over `|n'|`, plus the tint
    row 7, the float's low halfword times 0x80;
  - all of it with the CPU reference's arithmetic: the game's thread rounds toward zero and flushes denormals, so each product and
    sum is the round-to-nearest result stepped toward zero by its exact error (`fma`, the two-sum), the division and the square root
    the largest value whose product does not pass the operand;
  - then the moby program's transform as for the records (the products' order, `Q = num / w`, the fog), the depth from 1 / w;
  - a clipping chunk's vertex in homogeneous coordinates (`w' = w / num`), its x y from FTOI4's 32 bits (not the GS's 16: a vertex
    far past the screen's side wraps there -- in a 32:9 view a moby near the camera covered the whole screen), and 0x00a's clip
    planes as GPU clip distances: 0x00a clips with CLIP the clip vector times the chunk's B+650, `|x k.x|`, `|y k.y|`, `|z k.z|`
    against `|w k.w|`; for a vertex in front w's sign is num's, so each plane is linear (`sign(num k.w) w k.w -+ x k.x`).
    (`RAC2_MRP_MOBYS_CLIP=0`, testing: the clipping starts the generated port's.)
    The depth of a vertex behind the camera, or nearer than the depth's near plane, is the homogeneous one too, `(clip.z +
    (offset.z - a) w') k / b`: from its GS Z clamped to 0 .. 1 the triangle's depth bent, and a pane with a corner behind the
    camera fell to the far end, behind the sky. Aranos's windows and glass floor went so: at 16:9, vsyncs 1,800 .. 7,000, the
    pictures against `RAC2_MRP_MOBYS=replica` had up to 212,426 pixels more than 32 off, now 156 (but two frames, 502 and 646
    pixels, as before).

**Proof** (scripted runs of 5,000 vsyncs, `RAC2_MRP_TIE_VERIFY=1`: every vertex the shader made read back and compared with the
CPU's, x y z fog s t q and colour, bit for bit; `mrp_tie_check.vert` in the MRP's frame; the native chunks' CPU vertices are the
reference's skinning in VU1's memory):

| level | vertices checked | different | chunks | drawn natively | clipping starts | left to the records |
|---|---|---|---|---|---|---|
| 1 | 137,173,626 | 0 | 204,278 | 195,713 (95.8 %) | 2,568 | 8,565 after a moby's last part |
| 4 | 103,928,586 | 0 | 255,595 | 245,130 (95.9 %) | 10,863 | 10,204 after the last part, 261 parts not resolved |
| 22 | 58,640,337 | 0 | 305,505 | 304,646 (99.7 %) | 11,581 | 859 after the last part |

`RAC2_MRP_MOBYS_CHECK=1` checks the resolution on the game's thread: the resolved slots skinned there (the EE's rounding) against
`skin_packet` from VU0's memory as it is: levels 1, 4, 22, 10.9 / 10.4 / 16.8 million slots, 0 differing. The vertices a part does
not send (its positions' UNPACK) would be VU1's memory's, taken from the record (`kFromMemory`): none met.

**Pictures** (1280 x 960, every 100 vsyncs from 3,300, native against replica): the scripted runs diverge between two runs, so only
frames whose scene agrees compare. Where they do (level 4 at vsync 4,300 and 4,700: 0.3 % and 0.2 % of the pixels off by more than
8; level 22 at 4,300..4,700: 0.5 %), the differences are the run's own (a scrolling sign's text, rain, a spinning bolt, the saving
icon); the mobys are the same.

**Time** (`RAC2_PROFILER_DUMP=600`, host frames 4,201..4,800, ms a vsync, replica -> native; the runs' frames differ):

| level | vsyncs a second | game code | VU1 stage | GS replica | drawing | GPU |
|---|---|---|---|---|---|---|
| 1 | 136.9 -> 144.1 | 5.67 -> 6.03 | 4.41 -> 4.35 | 5.22 -> 4.91 | 5.97 -> 5.29 | 5.07 -> 4.65 |
| 4 | 148.5 -> 123.6 | 6.43 -> 7.05 | 4.38 -> 4.53 | 3.64 -> 3.90 | 5.26 -> 6.33 | 4.90 -> 5.75 |
| 22 | 137.0 -> 141.5 | 2.78 -> 2.88 | 3.11 -> 3.34 | 7.25 -> 7.02 | 6.76 -> 6.41 | 4.97 -> 4.95 |

About the same: the CPU reference's skinning still runs (its chain data is the checks' reference and VU1's state), and the game's
thread adds the pose's capture. The gain is the skinning's skip (`RAC2_MOBY_SKIP=1`, the next step), now possible since nothing
drawn reads the skinned chain data. The resident memory: 516..596 MB.

What is left:
- **The skinning's skip** with the native mobys, proved by EE memory hashes as rac1-native's `g_moby_mrp_skip`.
- **Back faces**: 0x00a culls them, the native clipping chunks draw them. Seen in a 32:9 view on level 4: a slab at the screen's
  corner shows its inside where the replica shows what is behind it. The winding is not a strip's plain parity (tried: per GIF
  strip, per index strip from its ADC vertex, carried across the buffers' kicks; each culled faces the replica draws).
- **Batching**: VkGs's batches, not one multi-draw-indirect per frame with the textures in arrays (rac1-native's); the textures are
  VkGs's decodes with the full `.mrpt` textures in their place.
- **The parts not resolved** (level 4: 261 chunks, a slot reading a matrix or a cache entry of another record): the records' path.

### The views and the field of view

Levels 1, 4 and 22, the scripted run to vsync 4,900, 4:3 (1280 x 960), 16:9 (1920 x 1080, `RAC2_ASPECT=1.7778`), 32:9 (2560 x 720,
`RAC2_ASPECT=3.5556`) and 16:9 with `RAC2_FOV=130`: every native vertex the CPU's (`RAC2_MRP_TIE_VERIFY=1`: 58 to 244 million a run,
0 different, the clipping starts' too), and the pictures every 200 vsyncs from 4,000 seen next to the replica's (the same scenes; the
differences are the runs' own). Before the fix above, level 4 at 32:9 was a flat brown screen from vsync 4,200.

### The skinning skipped (the default with the native mobys; `RAC2_MOBY_SKIP=0` keeps it)

With the mobys native, nothing drawn reads the skinned chain data, so the EE's skinning is skipped (rac1-native's
`g_moby_mrp_skip`): by default when `RAC2_RENDERER=mrp` with `RAC2_MRP_MOBYS=native`, the skinning's part only (the texture
slots stay, below); `RAC2_MOBY_SKIP=0` keeps it; with the replica drawing the mobys it is never skipped (its VU1 moby program
would read vertices never written: the 40 GB runs). What it took:
- **The chain's NOPs**: the skinning writes, after each part's positions and colours, the rest of their quadword (`moby_mrp`
  `pad_after`), which the VIF reads as its codes. Skipped, those bytes were the last frame's data, read as VIF commands: render
  targets out of nowhere, the process past 4 GB. `mrp::moby_skin_pads` writes them for each skipped record.
- **What is still skinned** (`MobySkip::next`, `moby_native_record_drawable`): a record with a part not resolved (it reads a VU0
  matrix or a vertex the record before wrote: level 4's crates' pieces), and the record before it; every record until the assets'
  index is read; a record whose shadow mesh the reference does not do (+0x14: the skinning writes that mesh into the chain too; until
  2026-11-09 every record with a shadow mesh: "Every record skipped", below).
- **The shadow meshes' chunks**: they come between their record's parts. A chunk is a part's when its index block (the VIF list's
  V4-8 UNPACK at kHead, the asset's) is the part's (`MobyNativePart::head`); otherwise it is drawn from its record, without moving
  on to the next part. (Without this, the hero's parts after its shadow's chunks were drawn with the parts before them: the
  shadow chunks shifted the count. They show in the groups made on the CPU: below.)
- **The groups VkGs makes on the CPU** (a texture inside a target: `draw_tie_cpu`): a skipped moby's vertices skinned there by
  `mrp::moby_native_cpu`, the shader's arithmetic with the EE's rounding set for it (MXCSR toward zero, FTZ, DAZ). Without it,
  level 22's giant robot was not drawn with the skip. `RAC2_MRP_TIE_VERIFY=1` compares them with the record's when not skipped:
  levels 4 and 22, 14.9 and 22.0 million, 0 different; level 1, 6,947 of 17.3 million different, all the hero's in a few frames (a
  record with a shadow mesh, which is never skipped: its groups made on the CPU take the record's vertices).
- **VU1's memory**: a skipped moby's part has its vertices filled with a fixed pattern before its chunk's template is looked up
  (stale, often degenerate vertices made the templates' marked runs refuse 22 structures on level 1, and the generated port kicked
  their packets); the clipping start's generated 0x00a then runs on those (its kicks dropped).
- **A moby marked again each vsync**: a frame the game does not draw (a pause) sends the chain before again; its mobys stay native.
- **A mark only from this frame's chains or the last's** (`at`, `Entry::frame`): a chain's ref into the tail of its packet buffer,
  past where this frame's chains end, found the entry of a moby two frames before (the same buffer's), and its mark took the place
  of the hero's: the hero's 63 parts were counted past a 9-part moby's, drawn from records never skinned -- a frame's flash of grey
  ears and legs, now and then, turning the camera (level 0, vsync 3,511; 6 such frames from 3,000 to 3,900, none since; the marks
  66,188 -> 65,633, the parts not resolved 211 -> 0).
- **The texture slots** (`RAC2_MOBY_SKIP_PARTS` bit 2) must stay: the native chunks' textures are the class packets' TEX0, which they
  patch.

**Proof** (`RAC2_VCLOCK=1`, the scripted run to vsync 5,000, 1280 x 960; native against native with the skip; a run with the skip
is the same byte for byte run to run):

| level | RAM at 3,600 / 4,000 / 4,500 / 5,000 | pictures every 100 vsyncs from 3,300 |
|---|---|---|
| 1 | different only in the two packet buffers' moby chains | 17 of 17 the same |
| 4 | the same | 17 of 17 the same |
| 22 | the chains; at 4,000 and 4,500 also 0x5aa000 / 0x76a000 (skinned positions and colours: the work of the 67-part boss's records) and 0x5ac130 (floats), and two halfwords 0x0080 at 0x1b264c; at 5,000 the chains only | 16 of 17 the same; at 4,100, 18 pixels in a 5 x 5 square, by at most 10 of 255 |

**What it saves** on the game's thread (`RAC2_PROFILER_DUMP=600`, the same frames, ms a vsync, native -> native with the skip):

| level | host frames 3,601..4,200 | 4,201..4,800 |
|---|---|---|
| 1 | 2.89 -> 2.75 | 6.00 -> 5.99 |
| 4 | 3.42 -> 3.32 | 6.68 -> 6.54 |
| 22 | 2.19 -> 1.68 | 2.96 -> 2.47 |

**As the default** (2026-10-27; `RAC2_GPU_GS=1 RAC2_RENDERER=mrp RAC2_SCALE=2`, `RAC2_VCLOCK=1`, the scripted run, the MRP's
published picture every 100 vsyncs from 3,300, `RAC2_DUMP_PICTURE`; skipped against `RAC2_MOBY_SKIP=0`): levels 1 and 4, 18 of
18 the same; level 22, 16 of 18 the same, 12 pixels by at most 16 at vsync 4,100 (the robot's records, as above); level 4 at
32:9 (`RAC2_ASPECT=3.5556 RAC2_MRP_OUTPUT=2560x720`, the picture 2560 x 720), 17 of 18 the same, 92 pixels by at most 3 at 4,000.

On Aranos (level 0, the game thread sampled from vsync 6,000 to 7,500): the MRP's reference skinning 0.39 -> 0.23 ms a vsync; the
game's own skinning 1.11 .. 1.27 either way: it is the records with a shadow mesh (`rec + 0x14`), the hero's among them.

**The shadow meshes by the reference** (2026-10-27). The game's skinning has a second phase for a record with a shadow mesh
(`+0x14` the colours' alpha, `+0x16` its header's quadwords, right after the parts: `moby_mrp.cpp`, "The shadow mesh"): per entry of
its header's list a block of vertices skinned by one or two joints by VU0 (micro 0x12d / 0x121; three, 0x111, never met), lit by
the record's light rows and the header's, written as positions, colours and a word of the header's rows by the normal, then sent
by fromSPR into the moby's chain. Its VU0 light rows vf25 .. vf27 are the record's at that point (checked with `RAC2_SHADOW_PROBE`,
a probe in level01's skinning: 1,294 of 1,294). The reference does both phases now (`RAC2_MRP_SHADOW=0`: the game's, as before):
- `RAC2_MRP_SHADOW_CHECK=1` (the reference before the game's skinning, compared after): levels 1, 4, 22, 1,369 / 1,721 / 207
  records, every byte of their chain data (3.06 / 3.94 / 0.55 million) and their next record the same, and the VU0 registers the
  phase leaves (the last vertex's, a vertex of zeros after each entry's): 1,721 of 1,721 on level 4. `RAC2_MRP_MOBY=3` now checks
  those records' parts too: every one the same on the three levels.
- The registers matter: without them the hero's colours were off at 32:9 on level 4 (the next frame's code reads some).
- Pictures (`RAC2_DUMP_PICTURE`, against `RAC2_MRP_SHADOW=0`): levels 1, 4, 22 and level 4 at 32:9, 18 of 18 the same each.
- Aranos's game thread: the game's skinning (with VU0's program on the interpreter: 0.94 ms) 1.76 ms a vsync -> 0; the reference
  0.28 -> 0.30; the overlay's main loop 8.07 -> 6.48.
- **The skip** of those records (their parts not skinned, the shadow's chain data and the next record from the reference): the default
  since 2026-11-09 (`RAC2_MOBY_SKIP_SHADOW=0` skins them); below. The break once seen at 32:9 on level 4 (the screen covered by stretched
  polygons from vsync 4,500) no longer shows on the same run: it was most likely the stale mark fixed since (a mark taking the hero's
  place, above).

### Every record skipped (2026-11-09)

Before, the game's thread still skinned (by the MRP's reference, `moby_skin_record`: `skin_packet`, `skin_light`, `light_colour`) the
records with a shadow mesh -- the hero's among them -- and the records with a part not among the assets, and the one before such a
record. On level 7 that was 18 % of the frame's render (`f_002dc320`) and 6 % of the thread. Now every record is skipped but those of
two kinds (the skip's report at exit, `[moby-skip] records skipped ...`, counts them):
- **The shadow meshes' records** are skipped by default, their second phase written by the reference (`moby_shadow_prepare` /
  `moby_shadow_commit`, as before). Its three-joint vertices (VU0's micro 0x111) are not the reference's: those records are still skinned
  (level 22: 116 of 24,669 records to vsync 4,800, two records of 44 parts each, in both packet buffers; none on levels 1, 7, 17).
- **The parts not among the assets** (level 7: 19,787 chunks to vsync 4,800, about 6 %: meshes the game makes or changes itself, the same
  structure with other contents each time, not in `mobys.mrpm`) are decoded from EE memory (`skin_decode`, the reference's decoder, as
  its skinning did each frame), by content (at most 4,096 kept; an address's part checked by its whole content's hash). Their index block
  is not known, so a record with a shadow mesh -- whose parts must be told from the shadow's chunks -- leaves such a part to its record.
  `RAC2_MRP_MOBYS_RAM=0` (testing) leaves them all to their records, as before.

A record's parts are resolved once a frame by its place in the ring (`record_parts`; the skip asks for a record and the one after it, the
pose observer for each), and a moby holds its record's parts by one shared pointer.

**Three faults of the skip, there before this work** (found on level 17, at 32:9: a platform near the camera drawn as black and green
spikes over the screen, `polish` e08f3a5 the same; the pictures without the skip were right):
- **A part sent again.** Level 17's 5-part platform sends its 5 parts twice (a second pass of the same vertices, after the parts). The
  second pass counted as chunks past the moby's parts, drawn from records never skinned. A chunk whose index block is an earlier part's
  is now that part, drawn natively (`part_of_chunk`; `parts sent again` in the counts: 435 on level 17 to vsync 4,600, none on 1, 4, 7, 22).
  The same function now tells which chunks get `fill_unwritten`'s pattern: a shadow mesh's chunk keeps the vertices the reference wrote.
  (2026-11-09, later) A part decoded from EE memory has no index block of its own (its VIF list is not among the assets), so its second
  pass was not told: level 22 with an empty memory card, vsync 3,900, a 1-part moby made by the game sends its part twice, and the second
  pass was drawn from a record never skinned -- large stretched green triangles on the road. Such a part's chunk now leaves its index
  block in the mark's copy (`MobyNativeMoby::heads_seen`), and a later chunk with it is that part's again: 452 parts sent again on
  level 22 to vsync 3,900, the picture the same as `RAC2_MOBY_SKIP=0`'s.
  (2026-12-26) The index block is the chunk's own, read from the class packet its chain sends (`chunk_head`, moby_native.cpp), not the
  one of the asset with the same vertices: Notak's mannequin (class 2322) has a piece, its packet 25, with the vertices of its body's
  packet 12 and other triangles. Its chunk was taken for no part and drawn from vertices never written: colours at random, spikes, for as
  long as the piece flew (#28). Among the assets themselves only one pair differs so; the pieces' packets are not in them.
- **The mip levels.** The GS stage picks a moby group's mip levels by its vertices' Q (`mrp::moby_group_q`), which it works out from the
  record's positions -- with the skinning skipped, VU1's memory's pattern. A far pod's texture one level too sharp or too blurred (about
  a few hundred pixels a frame on level 17).
- **The alpha test's half.** The GS stage bounds the alpha test by the record's colours' alphas (`TieDraw::col_alpha`, `gs_core`'s
  "one half"; polish 2d2cb07 / fd2f78c): the pattern's 0x80, not the moby's alpha.

`mrp::moby_native_fill` (the VU1 stage, a skipped moby's native chunk) makes the record's alphas the shader's (the light rows' alpha,
rows 3..5's w zero in every record seen, or the flat colour's for the part's tail; else the vertices lit), and its positions where a
group may be mipmapped (the chunk's A+D list writes TEX1 with MXL above 0, or its first group writes no TEX1): the shader's skinning,
on four lanes, each lane the scalar operations in their order under the EE's rounding. `RAC2_MRP_MOBYS_FILL_CHECK=1` (with
`RAC2_MOBY_SKIP=0`) compares them, positions and colours, with the skinning's: levels 1, 7, 22, 72.6 million occurrences, 0 different.

**The port checker** (`RAC2_PORT_CHECK=moby_skin_all`, level 1, `RAC2_LOD=100`: 53 of 300 calls the same, the front end's menus' and the level's): the
differing words are the chains' vertex colours (`80494b4b` against the port's stale `30000003`, ...) and VU0's data (the matrices the
skinning stores): the generated function skins every record, the port skips it -- the skip's GS-only output, not the port's logic. The
skip is now off when the checker checks a port the skinning runs in (`moby_skin_all`, `moby_joints`, `moby_pass`, `moby_pass_end`,
`render_frame`; `RAC2_MOBY_SKIP=1` forces it): 300 of 300.

**Proof** (`RAC2_VCLOCK=1`, the scripted run, 2560 x 720 at 32:9, `RAC2_LOD=100`, the MRP's picture every 100 vsyncs from 3,300, the
skip against `RAC2_MOBY_SKIP=0`):

| level | pictures | records skipped (of them with a shadow mesh) | checks with the skip off |
|---|---|---|---|
| 1 | 18 of 18 the same (and 26 of 26, every 50) | 39,408 (12,911) | |
| 4 | 18 of 18 the same | 56,094 (9,550) | |
| 7 | 18 of 18 the same | 90,241 (8,007) | `RAC2_MRP_TIE_VERIFY=1`: 418.6 million vertices, 0 different; `RAC2_MRP_MOBYS_CHECK=1`: 24.6 million slots, 0 different |
| 17 (to vsync 4,600) | 14 of 14 the same (and 26 of 26, every 50; every 20 from 4,000) | 29,232 (4,626) | `RAC2_MRP_TIE_VERIFY=1`: 103.9 million vertices, 0 different |
| 22 | 18 of 18 the same | 30,878 (4,756) | |

Level 17, EE memory at vsyncs 3,990 and 4,010 (`RAC2_RAM_DUMP`): the skip against the skinning differs only in the two packet buffers'
moby chains; every `rand` call (187,633 to vsync 4,030, `RAC2_RAND_LOG=1`) the same.

Level 17 stops at vsync 4,650 on the scripted run (the game's thread and the VU1 stage spinning, the vsync never moving), `polish`'s
build too: not this work's; its runs here stop at 4,600.

**Time** (`polish` e08f3a5's build against this one; the test settings: `RAC2_VCLOCK=1 RAC2_GPU_GS=1 RAC2_RENDERER=mrp
RAC2_MRP_OUTPUT=5120x1440 RAC2_ASPECT=3.5556 RAC2_LOD=100 RAC2_AO=2`, the scripted run, `RAC2_PROFILER_DUMP=600`, host frames 4,201 ..
4,800 -- level 17 3,601 .. 4,200 --; three runs each, the builds taking turns; ms a vsync, the mean; the skinning's share of the game's
thread from `RAC2_SAMPLE_PROF`, the same frames: `skin` and `moby_skin_record` below `moby_skin_all`):

| level | vsyncs a second | game code | the skinning's share of the game's thread | VU1 stage | GS replica (MRP reader) | drawing | GPU |
|---|---|---|---|---|---|---|---|
| 1 | 58.7 -> 60.0 | 12.11 -> 11.31 | 5.0 % -> 0 | 12.70 -> 12.88 | 14.67 -> 14.22 | 12.93 -> 13.12 | 14.75 -> 14.70 |
| 7 | 84.9 -> 84.5 | 8.53 -> 8.05 | 5.6 % -> 0 | 8.03 -> 8.43 | 7.26 -> 7.42 | 6.22 -> 6.21 | 10.55 -> 10.59 |
| 17 | 127.4 -> 126.9 | 4.69 -> 4.44 | 4.4 % -> 0 | 4.07 -> 4.36 | 4.15 -> 3.99 | 3.42 -> 3.51 | 6.91 -> 6.89 |
| 22 | 71.8 -> 71.8 | 7.32 -> 6.92 | 5.0 % -> 2.5 % | 8.16 -> 8.86 | 9.79 -> 9.97 | 8.50 -> 8.54 | 13.78 -> 13.78 |

The game's code is 0.25 .. 0.8 ms a vsync lighter; the VU1 stage 0.2 .. 0.7 heavier (`moby_native_fill`: a skipped chunk's positions,
most moby groups being mipmapped; on level 22 about 6 % of that thread before it went to four lanes). At 5120 x 1440 the GPU and the
drawing set the pace, so the vsyncs a second do not move (the runs vary by +-3). Level 22's 2.5 % is its 116 records with three-joint
shadow vertices, skinned by the game's own code (VU0's programs on the interpreter).

What is left of the mobys' PS2 path in the MRP's frame: the draw loop still writes each moby's chain (the REF tags to its class's
packets, the record), the DMA sends it to the VU1 stage, the VIF unpacks it and each chunk's template is looked up by its structure; the
GIF packets the moby program would kick are not made (the records go to the GS stage instead), and nothing is skinned on the CPU. Drawing
the mobys straight from the moby scene (rac1-native's `mrp_moby_renderer`: the parts and their textures from the assets, the poses and
lights from the observers, the chain not walked for them) is the next step; what it must keep: the order of the mobys among the frame's
other draws (the effects through the moby program, the shadows, the 2D), the class packets' GS state (TEX0 as the texture slots patch it,
the alpha test and blend), the mip levels by Q, and VU1's state for the chunks still drawn by the program.

### The mobys straight from the chain (2026-11-09)

`runtime/mrp/moby_direct.{h,cpp}`, `src/game/render/vu1_moby.cpp` (`direct_run`, `learn`). As the world's instances (docs/mrp-world.md, "The
instances straight from the chain"), the DMAC's walk of the frame's VIF1 chain asks at each tag (`rc_gpu.cpp` `vif1_chain`: the mobys
first, then the world's walk). At the first tag of a moby's chain (the draw observer's range, its mark not sent yet, its pose taken) it
reads the whole chain of the moby and puts one item in the VU1 stage's queue in its place; none of its tags reaches the VIF:
- **per chunk** (a start, in the chain's order): its template (learnt, below), its rows (the CNT's four quadwords, the last one unpacked
  in its half of the VIF's double buffer), the A+D list its walk reads, and what the native draw needs -- which part it is, by the same
  rule as the VU1 stage's `part_of_chunk` (its index block's hash from its class packet's V4-8 UNPACK): a part drawn natively (its
  vertices the pose's; the record's positions VU1's memory's pattern, as for a skipped moby), a chunk drawn from the vertices the chain
  holds (a shadow mesh's, the reference's; a record the game's code skins -- the V3-16 positions and V4-8 colours copied, the s t's too
  when the chain sends them, a masked V2-16 whose q is the mask's), or a part VU1 would drop (native()'s `kNotDrawn` for a skipped moby);
- **the tags that leave VU1 as it was**, in their place: waits (FLUSH, FLUSHA, NOP) and the GS's path 2 (a CNT's DIRECT of its own data);
- **a clipping chunk the native draw does not draw** (a shadow mesh's chunk at 0x00a: the generated program clips it and kicks its
  packets) is handed on to VU1 as the chain has it, the VU1 stage's moby cursor set before it as the moby's mark and its starts before
  would have left it (`moby_native_cursor`). This is the hero's, and the mobys near the camera with a shadow mesh. Since 2026-11-10
  only one whose winding can cull by facing (below, "The clipping chunks from the chain").

The VU1 stage (`direct_run`) does per chunk the start's double buffer swap (`start_program`'s TOPS / TOP / XTOP / data_gen), writes the
chunk's rows and its class packet's A+D lists where its UNPACKs would (what a chunk handed on to VU1 after it reads), and makes the record
native() makes -- the same template, constants (B+647 .. 652 from VU1's memory, checked against the template's), geometry, positions and
colours -- and hands it to the GS stage. What the starts would leave besides (the program's registers, the chunks' positions, colours,
s t's and index blocks in VU1's memory) is not made: each start reads its own chunk, the records do not read the registers.

**Learning.** A moby with a chunk whose key is not known goes through VU1 as before, its chunks' keys with its mark; the VU1 stage learns
each from its chunk (`learn`: the template's packets, its occurrences, their s t q, which A+D quadwords its walk reads and where the
packet holds their data). A key is the chunk's class packet's shape (its bytes, the A+D lists' data words as zero), the shape of the A+D
lists this moby's class packets unpacked in the chunk's half (their places and register / chaining words), and its start. The texture
words the game patches into the lists every frame (animated textures) are not in the key: the template's packet gets them (`variant`,
its quadwords holding list data found when it was learnt -- a list holding the same data twice told apart by order: the program writes
the list's quadwords into its packets in order --, the variant interned by `moby_intern`). A key whose walk reads an A+D quadword not
this moby's (VU1's memory from before) is not taken.

Three faults met on the way, each shown by the shadow check below: a key `mix(x, y)` with `y == x` (a chunk's own A+D list) is the
same for every texture (the XOR cancels): the keys are seeded first; the A+D lists are not at one place (each class packet's V4-32 UNPACK
lands right after its index block, `kHead + h0[1]`); and the texture words change every frame on animated classes (the shape keys and
variants above).

**The shadow meshes' three-joint vertices** (VU0's micro 0x111, the 116 records on level 22 left to the game's skinning). The micro
image's code (07da7819d543e9c4, tools/codegen/vu/vu0.txt) is the boot ELF's `.vutext` from 0x818 for micro 0x100 on; 0x111 .. 0x120 was
never in a capture run's cover. It does what 0x121 does for two joints, with a third: vf9 ITOF12, then per row MULA j0 w0, MADDA j1 w1,
MADD j2 w2 into vf18 .. vf21 -- `shadow_vertex` now does it (`moby_mrp.cpp`). `RAC2_MRP_SHADOW_CHECK=1` (`RAC2_MRP_MOBY=3`,
`RAC2_MOBY_SKIP=0`), level 22 to vsync 3,900: 15,904 records with a shadow mesh, none refused, 36.5 million bytes and VU0's registers
the same as the game's skinning's. Every record's skinning is now skipped on level 22 too.

**The records handed to the GS stage by their pointer** (`rc_gpu.cpp` `moby_put`): a moby's record was copied into the GS stage's queue
(its occurrences and colours, 36 bytes an occurrence) and out of it into a pooled record again; it is now a record from the VU1 stage's
own pool, its alpha bounds worked out there, given back by the GS stage once drawn.

Switches: `RAC2_MRP_MOBYS_DIRECT=0` (as before); `RAC2_MRP_MOBYS_DIRECT_SHADOW=1` (testing: each moby's item made and its records kept by
the VU1 stage, the moby drawn through VU1 as before and each of its records compared with the item's -- template, constants, rows,
geometry, s t q, positions and colours); `RAC2_MRP_MOBYS_DIRECT_WHY=1` (testing: why a moby went through VU1; the keys learnt);
`RAC2_MRP_MOBYS_DIRECT_MAX=<n>` (testing: the first n mobys only).

**Proof.** The scripted run, an empty memory card, `RAC2_MRP_ASSETS`, 2560 x 720 at 32:9, against polish (a712f87):
- pictures (`RAC2_DUMP_PICTURE`): levels 1, 4, 7, 17 every 300 vsyncs from 600 to 3,600, level 22 to 3,900 (the vsync of the green
  triangles among them), level 0 (Aranos, no warp) every 150 from 6,150 to 7,000: 62 of 62 the same, byte for byte;
- `RAC2_MRP_MOBYS_DIRECT_SHADOW=1`: levels 1, 7, 17, 22 (and 1 with `RAC2_MOBY_SKIP=0`, every chunk's vertices the chain's): every
  record made from the chain the same as VU1's (131,072 on level 22 to vsync 3,900, 0 different);
- EE memory (`RAC2_RAM_DUMP`, level 22 at 3,000 / 3,300 / 3,600 / 3,900): different in the packet buffers (the moby chains, the
  skinned positions and colours of the records the game's code no longer skins) and, at 3,000 .. 3,600, the two halfwords at 0x1b264c
  the game's skinning of a shadow mesh writes (0x0080; the skip's, as above: the three-joint records are skipped now) -- the same
  elsewhere.

**Time** (5120 x 1440, 32:9, LOD 100, MXAO 1/2, the scripted pad, an empty memory card, host frames 2,401 .. 3,000,
`RAC2_PROFILER_DUMP=600`; polish a712f87 against this, run after run, two pairs a level, the machine shared with other sessions' runs --
level 19's vsyncs a second are low in both; ms a host frame):

| level | VU1 stage | MRP reader | game's code | vsyncs a second |
|---|---|---|---|---|
| 1 | 12.21 -> 10.12 | 24.05 -> 22.63 | 13.69 -> 12.73 | 41.5 -> 44.1 |
| 7 | 13.85 -> 11.50 | 15.15 -> 15.09 | 14.68 -> 14.21 | 55.1 -> 55.3 |
| 12 | 13.12 -> 10.64 | 21.24 -> 21.30 | 14.67 -> 14.42 | 46.7 -> 46.7 |
| 17 | 18.67 -> 12.25 | 18.70 -> 16.28 | 13.65 -> 13.47 | 50.8 -> 55.0 |
| 19 | 10.53 -> 9.39 | 14.45 -> 14.43 | 12.50 -> 12.64 | 34.5 -> 33.6 |

The VU1 stage is 1.1 .. 6.4 ms lighter (on level 17, which it bound, a third); the MRP reader, which binds levels 1, 7, 12 and 19, does
the same work for the records as before (a record by its pointer saves its copies: level 1 about 1.4 ms, within the machine's spread
elsewhere). On level 17 the moby work in the VU1 stage went from about half of it (the moby program's draw 41 %, the chains' unpacks) to
a quarter (`direct_run`: the records, the positions for the mip levels, the geometry once per template and part).

The share of the mobys straight from the chain: 98 .. 99.9 % (levels 0, 1, 4, 7, 17, 22); the rest are mobys met with a class packet not
learnt yet (each class once, the next frame's are taken).

What is left: the draw loop (`moby_draw.cpp`) is still the game's hand-written assembly kept instruction for instruction, and it still
writes each moby's chain -- which the walk now reads back for the rows, the class packets and the texture words. Drawing from the
moby scene itself (the draw loop as native code that hands the MRP the moby, its LOD's parts and its constants, no chain) needs that
loop rewritten with its side effects kept (the skinning ring's records, the scratchpad, the zones and the deferred list): not done. The
GS stage (the MRP reader) still turns each record into primitives through the GS replica's state (`Gs::tie_draw`: A+D writes, the
texture lookup, the mip levels by Q); the levels it binds (1, 7, 12, 19) are not faster.

**EE memory against the game's own skinning** (2026-11-09, polish b054b6c; empty memory card, scripted pad, 5120 x 1440, `RAC2_RAM_DUMP`
at 3,000 / 3,600 / 3,900, the packet buffers 0x480000 .. 0x540000 and 0x640000 .. 0x700000 left out):
- `RAC2_MRP_MOBY=0 RAC2_MOBY_SKIP=0` (the game's skinning everywhere) against a712f87 run the same way: the same on levels 1, 7, 22
  (level 22 at 3,600 but 5 stack bytes at 0x1fffc3b); level 17 cannot run so -- the process passes 12 GB by vsync 2,900 on a712f87 too.
- The default against a712f87's default: the same on levels 1, 7, 17; on level 22 different only where the three-joint shadow records,
  which a712f87 left to the game's skinning and which are now skipped, no longer run the game's code (below).
- The reference (`RAC2_MRP_MOBY=1`, the MRP's default) against the game's code, both without the skip, and the skip against the game's
  code: the reference never wrote these, a712f87's neither (its `RAC2_MRP_MOBY=0` and `=1` runs differ in the same places):
  - **the skinning's staging buffer**, 0x2000 bytes before the frame's skinning ring (level 22 0x5ea000 / 0x7aa000, level 1
    0x5ac000 / 0x72c000, level 7 0x584000): each vertex's skinned position and colour, a quadword each, which the game's skinning
    writes at the start of each record and packs into the chain -- written before it is read within the call, by every call;
  - **the positions' padding**: a part whose vertex count is 4 modulo 8 leaves 8 bytes after its V3-16 positions in the quadword;
    the game leaves there 01 00 ..., zeros or the bytes that were there, by its packing registers. They are VIF codes after the
    UNPACK's data (NOP for the first two), never read by the EE;
  - the chains' colour arrays outside the packet buffers (level 22 0x8ede30 .., 0x916d.., REF'd by the chain: VU1's data), a 32-byte
    field of some ring records (level 22 0x5ac140 .. every 0x220, level 1 0x5650.., not written within the skinning call), the two
    halfwords a shadow mesh's skinning sets (level 22 0x1b264c, level 7 0x1b280c), stack bytes.
  In every run pair the values there differ for the whole run (from the level's first frame, 2,000 vsyncs and more) while the rest of
  EE memory stays byte for byte the same and the pictures are the same: no read of them reaches the game's state. Writing them would
  mean skinning the skipped records on the game's thread again (0.4 .. 0.8 ms a vsync, "Every record skipped" above).

### The clipping chunks from the chain (2026-11-10)

A moby chunk at the clipping start 0x00a that the native draw does not draw -- a shadow mesh's (its vertices the reference's), a record
the game's code skins -- was handed back to VU1 and the generated 0x00a drew it: on level 21 190 starts a vsync, 5.3 ms of the VU1
stage. The walk now draws it as it draws a 0x00e chunk from the chain's vertices (the same template, rows, constants, positions,
colours and s t's), as 0x00a draws it. What 0x00a does that 0x00e does not (the micro image 06ed22432b54ec4b from 0x049, read with
the generated port's counters on level 21):
- **Its order**: the clip vector worked out as x y z with row 3 last (MULAx, MADDAy, MADDAz, MADDw), its first two vertices row 3 first;
  0x00e's x y z or z y x, row 3 first. One ulp in z and in s t q on most vertices: `kMobyRow3Last`, set per occurrence
  (`clip_flags`), in `moby_through` and `tie_main.glsl`; s t q times Q once (0x00e twice on some).
- **Its fog per vertex**: w plus the offset's w, MAX B+647.x, MINI 255 -- 0x00e's is the chunk's, row 3's w. `tie_main.glsl` works it out
  per vertex for these records (bit 1 of the second header quadword's w; the least in the quadword after the clip scale).
- **Its clipper**: a strip triangle with a vertex outside the box B+650 scales the clip vector to (CLIP against |w|) is not drawn in the
  strip (ADC) but handed to the clipper, which rejects it when its three vertices lie outside one plane of the box B+649 scales that to
  (B+649 is 4 4 1 1 on the levels seen: a quarter of the B+650 box in x and y), and otherwise clips it and draws the polygon itself. Here: the triangles it rejects are left out of
  the GS stage's references (`clip_culled`, `MobyNativeChunk::cull`), the others clipped by the GPU against the B+650 planes (the native
  clipping chunks' way, homogeneous). A chunk with no vertex outside the B+650 box -- nearly all: on level 21 56 of 102,230 have one --
  is drawn as a 0x00e record (the GS's pixel, w 1), not homogeneous.
- **Its back faces**: with B+657.x (the winding, `vi10`) 0 or 2 -- or a positive even value its A+D list's entries bring there --
  0x00a culls a strip's triangles by the sign of their screen area (`fsand` of the cross product's sign against `vi10`). A negative
  winding never culls: 0x00a's fast path then never takes that branch (counted in the generated port on level 21 to vsync 2,400: the
  four places that add the ADC there ran 0 times, the first of the four tests 1.1 million times). Only chunks with
  a negative winding are taken (`MobyDirectTemplate::winding`, learnt); the others are handed to VU1 as before. Every such chunk on
  levels 21 and 22 has one (-2), most on level 7, about half on level 1.
- **VU1's state after it**: its positions and colours unpacked into VU1's memory (the two UNPACKs handed on), the VU1 stage's moby cursor
  after it (`moby_native_cursor`, as the start left it), and the program tag the records after it carry -- `moby_put` stamps each record
  with the program started last (`vu1::g_last_start`), and the GS stage's runs (`Gs::tie_draw`) are told apart by it. Without the tag the
  pictures differed (level 21, vsync 1,500: 1,163 pixels on the hero's ship) though every record was the same, word for word, as the one
  drawn the old way (60 records compared at vsyncs 1,495 .. 1,500).

`RAC2_MRP_MOBYS_CLIP_DIRECT=0`: handed to VU1, as before.

**Proof.** The scripted run, an empty memory card, `RAC2_MRP_ASSETS`, 2560 x 720 at 32:9, against polish b054b6c:
- pictures every 300 vsyncs from 600 to 3,600 (level 22 to 3,900), MXAO on (`RAC2_AO=2`): level 22 the same, byte for byte, and levels
  1, 7, 21 but for:
  - level 1, vsync 3,300: one pixel, 1 in one channel (the AO off too). The fog per vertex: drawn with the chunk's fog instead, 461
    pixels differ there, this one among them -- one fog step at it;
  - level 7, vsync 3,600: three pixels, 1 in one channel (the AO off too), on one edge of the hero's ship (its white panel against the
    red hull): not the fog (the same without the fog per vertex), not a clipped triangle (none shows in that frame); a pixel's
    coverage at the edge, not traced further;
  - level 21, vsync 2,400: 64,665 pixels by at most 5, spread over the scene; with the AO off (`RAC2_AO=0`) none -- the colours
    drawn the same, the depth of some pixels not, which only the ambient occlusion reads.
  The homogeneous way for every such chunk gave the other picture: level 21 the same everywhere, levels 1, 7, 22 up to 18, 8 and 79
  pixels a frame (none where a clipped triangle shows: leaving them out changed none of those pixels).
- EE memory (`RAC2_RAM_DUMP` at 3,000 and 3,600, the packet buffers left out): levels 1 and 7 the same.
- The chunks handed to VU1 at 0x00a (`RAC2_MRP_MOBYS_DIRECT_WHY=1`, reason 8): level 21 102,188 -> 0, level 22 36,186 -> 0, level 7
  15,198 -> 260, level 1 31,039 -> 13,592.

**Time** (level 21, 5120 x 1440 at 32:9, the scripted pad, an empty memory card; polish b054b6c against this, run after run):
`RAC2_PASS_STATS=2400` (vsyncs 2,400 .. 3,010) -- the moby program on VU1 4.63 -> 1.36 ms a vsync (189 -> 113 starts, 10,605 -> 847
primitives: the starts left are 0x00e's, the mobys through VU1 and the effects sent through the moby program), VU1 in all 7.54 ->
4.91 ms; the profiler (host frames 2,401 .. 3,000, four runs each, the machine shared): the VU1 stage 14.0 -> 11.9 ms, the MRP reader
13.8 -> 11.3 ms, the game's code the same (9.8 / 9.7 against 10.4 / 9.8 in the two pairs run alone). More in docs/mrp-performance.md.

**The moby hand port against the generated one with the skinning skipped** (`RAC2_VU1_HAND_VERIFY=1`, asked 2026-11-10: 14,446 of
121,949 runs differ on polish b054b6c). Level 1 to vsync 1,500: 527 of 1,958 starts at 0x00e differ, in kicks and VU1 memory only (vi
and the kept vf the same) -- every one a skipped moby's part: the hand port writes `fill_unwritten`'s fixed pattern (position i:
i x 16, i x 48, 1000 + i x 8; colour 0x80) where the never-written vertices are, before its template, and the generated program runs on
the bytes VU1's memory held. With the skinning run (`RAC2_MOBY_SKIP=0`, or `RAC2_RENDERER=replica`) 0 of 1,958 differ. Not a fault: the
pattern is there so that the template is made as with written vertices (stale ones are often degenerate, and their marked runs were
refused); nothing drawn reads them (the native draw skins the part on the GPU), and VU1's memory is not the EE's (EE memory and the
pictures above the same).
