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
  (`mrp_source`), so the copies carry the MRP's 3D.
- **The 3D:** the VU programs' primitives and the type-9 records (ties, shrubs, moby chunks). Their depth comes from
  1 / w, reversed, in a D32F buffer of their own.
  - Ties, shrubs and moby chunks: `mrp_tie.vert` (`tie_main.glsl` with `MRP`).
  - The other VU primitives: `mrp_gs.vert` (`gs_vert.glsl` with `MRP`), the depth from their Q (1 / w).
  - The mobys: their Q is num / w (num is negative and small: -0.0156, -0.0120), so their depth is divided by the
    record's num; the clipped ones' by the last record's. In MRP mode the moby records are on by default
    (`RAC2_MRP_MOBY_DRAW`).
- **The EE's 3D** (water, the swamp's liquid, some effects, and the Z clears), drawn with GS Z by the EE: its Z goes
  to the MRP's depth through the last frame's fit of Z against q over the tfrags' vertices (`mrp_gsz.vert`).
  - On level 1 the fit is Z = -480 + 1.677·10⁷ q (b ≈ 2²⁴, the world's projection), the same every frame.
  - Any primitive that tests Z (GEQUAL / GREATER) or writes it goes this way.
- **The 2D** (no Z) is drawn over the 3D, depth test off, in the frame's order.
- **The resolution:** the window's, times Options > Graphics > Render Resolution (50% .. 200%, rac1-native's). The
  window gives VkGs its picture box in pixels times that (`set_output_size`, every frame); the replica draws at 1x in
  MRP mode (its frames are no longer the picture), else at the whole multiple of the GS's 448 lines nearest the box;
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

What is left:
- **The camera, the widescreen** (A4).
- **The assets:** the geometry is still the records', and the textures the replica's decodes. The switch to
  `world.mrpw` / `mobys.mrpm` and the GPU skinning come later.
- **Effects that read the frame by downloading it** (another format than the 32-bit copy) read the replica's
  memory, which no longer gets the MRP's 3D.

`RAC2_DUMP_PICTURE=<dir>` (every `RAC2_DUMP_EVERY` vsyncs) writes the published picture: the window's, the MRP's
included. The scripted runs diverge between two runs after about vsync 3,300 (even with `RAC2_GS_THREAD=0`), so an
MRP frame cannot yet be compared with the replica's frame of another run there.
