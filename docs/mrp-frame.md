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
- **The frame buffers:** every primitive of a frame buffer the display has shown goes into the MRP's target for that
  buffer (one per frame buffer, so the game's double buffering keeps its pictures). At the vsync that shows a buffer,
  its MRP target is the picture.
- **The 3D:** the VU programs' primitives and the type-9 records (ties, shrubs, moby chunks). Their depth comes from
  1 / w, reversed, in a D32F buffer of their own.
  - Ties, shrubs and moby chunks: `mrp_tie.vert` (`tie_main.glsl` with `MRP`).
  - The other VU primitives: `mrp_gs.vert` (`gs_vert.glsl` with `MRP`), the depth from their Q (1 / w).
  - The mobys: their Q is num / w (num is negative and small: -0.0156, -0.0120), so their depth is divided by the
    record's num; the clipped ones' by the last record's. In MRP mode the moby records are on by default
    (`RAC2_MRP_MOBY_DRAW`).
- **The 2D** (the EE's GIF path) is drawn over the 3D, depth test off, in the frame's order.
- **Unchanged:** the textures, blending, alpha test and fog are VkGs's (`gs.frag`); the geometry is the records'
  (proved against the assets: docs/formats/level-core.md).

Seen on levels 1, 4 and 22 (`RAC2_DUMP_PICTURE`): the menus, the space flight, the levels with the hero, the enemies
and the HUD on top. The 3D shares one depth, so no mobys through the ground.

What is left:
- **The EE's 3D:** primitives drawn with GS Z by the EE (water, some effects) are taken as 2D, so they cover the
  3D (seen on level 1). Next: their GS Z mapped to the MRP's depth (the frame's fit z = a + b·q, from the VU
  primitives), then the effects taken back to world space (A4).
- **Reads of the frame:** the replica's frame buffers no longer get the 3D. Effects that read the frame (copies, the
  frame's pixels as a texture) and the EE's reads of the frame (the save menu's picture) see the replica's empty
  frame.
- **The resolution:** the replica's (RAC2_SCALE), not yet the window's. **The camera, the widescreen** (A4).
- **The assets:** the geometry is still the records', and the textures the replica's decodes. The switch to
  `world.mrpw` / `mobys.mrpm` and the GPU skinning come with A3 / A4.
- **The display offset:** a frame shown with one (DISPLAY's DBX / DBY) gets its MRP picture from the same offset.

`RAC2_DUMP_PICTURE=<dir>` (every `RAC2_DUMP_EVERY` vsyncs) writes the published picture: the window's, the MRP's
included. The scripted runs diverge between two runs after about vsync 3,300 (even with `RAC2_GS_THREAD=0`), so an
MRP frame cannot yet be compared with the replica's frame of another run there.
