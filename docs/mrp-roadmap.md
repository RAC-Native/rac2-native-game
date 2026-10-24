# The MRP: the road to a native renderer

Where rac2-native's MRP is going: from the GS replica's shortcuts (docs/mrp.md) to a renderer of its own, as
rac1-native's MRP (its docs/rendering.md), selectable in Options > Graphics > Renderer: **GS replica** (the PS2's way,
exact; Matteo's) or **MRP** (native: the 3D drawn by the GPU from the game's decisions, the GS replica kept for the 2D).
The two stay side by side, as rac1-native's OpenGL and Vulkan: the GS replica is the reference the MRP is checked
against.

## What the MRP is

The game's own code still decides everything: which objects are visible, their levels of detail, the animation poses,
the lights. The MRP draws those decisions natively instead of through an emulated GS:

- **one projection and one depth buffer** for the whole 3D (the world, the mobys, the effects), at the window's
  resolution, with a float depth (no 24-bit GS Z, no mobys showing through the ground);
- **the geometry and the textures from the level's own data** (decoded once per level, not streamed into an emulated
  GS memory each frame), with every mip level kept;
- **per frame, records only**: an instance's matrix, its colours, a moby's joints; the vertices worked out by shaders;
- **the GS replica for the 2D**: the HUD, the menus, the text, and the effects the game builds as GS packets (taken
  back into the 3D's projection, as rac1-native's mrp_fx).

What it gives: a frame much lighter than the replica's (no VU1 packets built and parsed again for the 3D, no GS
state machine), and the ground for the options (level of detail, full textures, field of view, widescreen without
the replica's narrowing) and, later, the modern lighting.

## Where it starts from

| | rac1-native | rac2-native now |
|---|---|---|
| the game's code | ported by hand (hooks anywhere) | recompiled (hooks: tools/recomp/fixes.py, overrides.txt) |
| the level's formats | decoded (src/formats/: tfrag, tie, shrub, moby, sky, textures) | the disc and the WAD streams only |
| world | the VU1 chain walked on a private VU1, matched against the setup's assets | ties, shrubs: templates and records, vertices on the GPU, through the GS replica |
| tfrag | a compute shader, the VU's rounding exact | the generated VU1 port, through the GS replica |
| mobys | observers on the moby pass; skinning, lighting, VU1 in the vertex shader | the VU1 program by hand (templates per chunk), through the GS replica |
| effects, sky | taken from the replica into the 3D / decoded | the GS replica |
| textures | the setup's, every mip, one array per size | decoded from the GS memory at each kick |

## The phases

Each phase is a branch and a pull request, checked against the GS replica before it is used.

0. **Tools** (done: PR #6, branch mrp/graphics): the profiler and the debug tools, to measure each step; Options >
   Graphics as pages from a table of options, where the Renderer and the MRP's options go.
1. **tfrag on the GPU.** The terrain, the one world pass without a shortcut yet: its VU1 program's work (the levels of
   detail morphed, the boundary vertices, the lists) as a compute shader from per-piece records, as rac1-native's
   mrp_tfrag_gpu, its arithmetic the VU's (toward zero, exact). Drawn through the replica first, as the ties are,
   and proved vertex for vertex against the generated port.
2. **Mobys on the GPU.** Records instead of packets: the joints (the VU0 skinning's input), the model's chunks once
   per class; the skinning, the lighting and the VU1 transform in the vertex shader (rac1-native's
   mrp_moby_renderer). Proved against the hand port's packets.
3. **The level's data.** Going Commando's formats decoded (tfrag, tie, shrub, moby, sky, textures; src/formats/),
   and a setup step that writes each level's MRP assets, as rac1-native's export. Textures: every mip, by class.
4. **The MRP's own frame.** A Vulkan scene renderer next to VkGs: the world (ties, shrubs, tfrags), the sky and the
   mobys from their records into one color and one depth target at the window's resolution, the GS's texture
   function, alpha test and fog in the fragment shader; the effects taken back from the replica; the 2D on top.
   Options > Graphics > Renderer: GS replica / MRP.
5. **The options.** Level of detail, texture detail (every mip at every distance), field of view, the widescreen
   without the 2D narrowing; Original / Modern presets.
6. **The modern lighting**, as rac1-native's (sun cascades, point lights, ambient occlusion, sun rays), on the MRP's
   frame.

Phases 1 and 2 keep drawing through the replica, so each lands on its own and is proved bit for bit; phase 4 is where
the picture becomes the MRP's. The profiler (docs/profiler.md) measures each phase against the replica.

## Who does what

The GS replica and its shortcuts (docs/mrp.md: the ties, the shrubs, the moby hand port, the GS threads) are
Matteo's. The MRP's phases above build on them: a phase that changes one of his paths is agreed first, and lands as
its own pull request.
