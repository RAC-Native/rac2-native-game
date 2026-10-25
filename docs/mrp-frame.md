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

**A1** (done, `RAC2_RENDERER=mrp`): the ties' and shrubs' type-9 primitives, drawn by VkGs's own path (the records, the
replica's decoded textures, `gs.frag`). They go into the MRP's target for their frame buffer, not the GS's.
- **The vertex shader:** `mrp_tie.vert` is `tie_main.glsl` with `MRP`, so x and y are tie.vert's arithmetic; the depth
  is 1 / w × 0.125, reversed, in a D32F buffer of its own.
- **The targets:** one per frame buffer, so the game's double buffering keeps its pictures. Each is cleared at its
  first draw after it was shown.
- **The composite:** at the vsync that shows a frame buffer, `mrp_composite` lays its MRP target over the replica's
  picture, where the MRP's depth says it drew (one triangle at depth 0, compare LESS).

What A1 leaves:
- **No shared depth yet:** the rest of the 3D is still the replica's, under the MRP's ties.
- **The CPU fallback:** ties that go through it (textures from a target, AFAIL's two passes) still draw in the
  replica's frame.
- **The display offset:** a frame shown with one (DISPLAY's DBX / DBY) is left without the MRP's picture.
- **The resolution:** the replica's (RAC2_SCALE), not yet the window's.

`RAC2_DUMP_PICTURE=<dir>` (every `RAC2_DUMP_EVERY` vsyncs) writes the published picture: the window's, the MRP's
included.

The scripted runs diverge between two runs after about vsync 3,300 (even with `RAC2_GS_THREAD=0`), so a frame of the
MRP cannot yet be compared with the replica's frame of another run there.

**Next, A2:** the tfrags (their program's primitives, the depth from their Q, which is 1 / w) and the sky (drawn
first, at the far plane). With them the world is the MRP's, and the replica's 3D leaves the picture.
