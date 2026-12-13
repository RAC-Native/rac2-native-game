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
1. **tfrag as records.** The terrain, the one world pass without a shortcut yet. Its VU1 program (micro image
   c7b7978a49046dbd) is Ratchet & Clank 1's tfrag program: `runtime/mrp/tfrag_mrp.{h,cpp}` is its reference, with
   rac2-native's VU arithmetic, from a record (the piece's input buffer and the pass's constants), and
   `src/game/render/vu1_tfrag.cpp` makes the records (the generated port still runs, so VU1's state stays the original's).
   `RAC2_MRP_TFRAG=2` checks every start's packets against the program's: on every level (the 24 that have
   tfrags; a scripted run of 4,400 vsyncs each), 0 differing starts out of 854,738 (128 million quadwords). `RAC2_MRP_TFRAG=1` hands the records to the GS
   stage, which makes the packets there (the default in the MRP's frame, which works the records out on the GPU: phase 4 B,
   "The tfrags on the GPU").
2. **Mobys on the GPU.** Going Commando's moby skinning is Ratchet & Clank 1's: the EE routine has the same shape and
   its VU0 program is the same, word for word (micro image 07da7819d543e9c4, the 274 instructions of the skinning), and
   the draw loop, the skinning record and the moby's fields are rac1's (the class id at +0xaa, the animation block
   0x10 lower). Two host calls in the skinning's loop (tools/recomp/fixes.py `_moby_skin`, every level and front:
   after a record's pose, after its skinning) give the record, its joints on the scratchpad and VU0's matrices;
   `runtime/mrp/moby_mrp` is rac1-native's skin_packet from the part's vertex data (Going Commando's header: no colour
   table, a tail of slots in the record's flat colour). `RAC2_MRP_MOBY=2` compares it with what the game's skinning
   writes into the moby's chain: on every level (a scripted run of 4,400 vsyncs each), 472,350 records, 3.1 million
   parts, 256 million vertices, every position and colour the same. The vertex shader that does it
   from the records, and the EE / VU0 skinning left out (rac1-native's g_moby_mrp_skip, proved by EE memory hashes),
   come with the MRP's own frame (phase 4), which draws the mobys.
3. **The level's data.** Going Commando's formats decoded (tfrag, tie, shrub, moby, sky, textures; src/formats/),
   and a setup step that writes each level's MRP assets, as rac1-native's export. Textures: every mip, by class.
   Agreed: this first, then the MRP's own frame (phase 4 A) on these assets, as rac1-native's.
   - *3.1 The textures* (done): the level's index, `gs_ram` and `core_data` decoded (docs/formats/level-core.md), each
     level's tfrag, moby, tie and shrub textures exported by the setup, and proved against the GS replica's decodes.
   - *3.2 The world's classes* (done): tie and shrub classes decoded from the disc as their programs have them in VU1
     memory (their lists, strips and textures), the tfrags as rac1-native's block (their images from their VIF lists),
     in each level's `world.mrpw`, proved against the hand ports' templates and the tfrag records.
   - *3.3 The mobys' classes* (done): each level's moby classes (every LOD's packets: the VIF list of the chunk, the
     skinning's vertex data), proved against the skinning's parts and the hand port's chunks.
   - *3.4a The hero and its gadgets* (done): `ARMOR.WAD`'s 15 armors (meshes, PIF2 textures) and `GADGET.WAD`'s 48
     classes, proved by the skinning's parts (every one now exported) and the armors' textures (decoded as 8H).
   - *3.4b The sky* (done): each level's sky (textures, shells, clusters) in `sky.mrps`; its textures proved against
     the replica's decodes, its geometry to be proved when the MRP draws it.
   - *3.4c The particles' and effects' textures* (done): from their banks, in each level's `textures_particle.mrpt` /
     `textures_effect.mrpt` (the effects: the fonts, the HUD's buttons too), proved against the replica's decodes.
4. **The MRP's own frame**, in two steps (agreed: B, then A).

   **B: the records drawn inside the GS replica's drawing (GsCore), as the ties are.**
   - *The moby skinning by the reference* (done): `RAC2_MRP_MOBY=1` replaces the game's skinning (rac1's 0x1ee858;
     every level's copy, listed in tools/recomp/overrides.txt: the copies differ in their globals) with
     `runtime/mrp/moby_mrp`'s reference (`src/game/ovl/moby_skin.cpp`), which writes the same chain data (the positions,
     the colours, the quadwords' padding the VIF reads as NOPs) and leaves VU0's matrices as the game's; the records
     with a shadow mesh (about 9 %) still go to the game's. `RAC2_MRP_MOBY=3` checks it: every level, about 470,000
     records, 0 differing in the chain data, VU0's matrices or the next record; the frames dumped with it on are the
     game's, byte for byte, where headless runs are deterministic. On level 22 (rac2-boot unpaced) the game's code
     went from 1.72 to 1.41 ms a vsync (the game's thread 68 % to 56 % busy): the EE's and VU0's emulation gone, the
     skinning itself still on the CPU.
   - *The skinning's vertices off the game's thread* (done, opt-in): `RAC2_MRP_MOBY=4` keeps on the game's thread only
     what the next records read (VU0's matrices: the joints' stored, the blends worked out) and makes each record a job
     (`moby_job_record`: per slot the matrix's rows, the bind position, the normal; the light rows) in a 64 MB ring; in
     the chain, for the parts the moby program's draw without clipping draws (start 0x00e), markers in place of the
     positions (the job, the part, the slot) and the words after the blocks as the game writes them (the VIF reads them
     as its codes). On the VU1 stage's thread a hook after each UNPACK (`vu1::g_unpack_hook`, `moby_job_unpack`) turns
     the positions' markers into the vertices and hands their colours to the colours' UNPACK after it, the game's
     rounding set there (`EeRounding`: toward zero, no denormals; without it the vertices differ). A job let go unread
     gets its positions back in the chain only where all its markers still are (the colours lie inside the chain, which
     the game may have built again over them: written over, the DMA looped). `RAC2_MRP_MOBY=5` checks it: every level
     (frames.py's 14 runs), 882,743 records, 312 million vertices worked out on the VU1 stage, 0 differing from the
     reference, VU0's matrices and the next record the same, no template refused. On level 22 (GS-bound there) the game
     waits 41 % of the time instead of 35 %, the VU1 stage busy 67 % instead of 60 %; the vsyncs a second do not rise
     there (230 against 235: the GS stage the bound). Opt-in for the levels the game's thread bounds.
   - *The skinning's lighting on the GPU* (done, opt-in: `RAC2_MRP_MOBY_LIGHT=1`, docs/mrp.md): the colours lit by
     tie.vert from per-vertex normals, bit for bit the game's (the rounding toward zero emulated); slower on level 22
     (224 vsync/s), kept for the MRP's own frame.
   - *The mobys' vertices on the GPU* (done: docs/mrp-frame.md, "The mobys drawn natively"; `RAC2_MRP_MOBYS`): the skinning, the lighting and the VU1 transform in GsCore's vertex
     shader from the records, the chain's positions and colours no longer written.
   - *The tfrags on the GPU* (done): in the MRP's frame the records' vertices worked out by a compute shader on the GS core's Vulkan device
     (`src/render/vk/vk_tfrag.cpp`, `shaders/mrp_tfrag.comp`, rac1-native's mrp_tfrag_gpu), the GS replica's packets left out:
     bit for bit the reference's on levels 1, 4 and 9 (`RAC2_MRP_TFRAG_GPU_VERIFY`); docs/mrp-frame.md, "The tfrags on the GPU".
     On the Radeon 890M (RADV) that held only from 13 December: the quotient's rounding came from GLSL's fma, which need not be
     fused, and 123,905 of 1,558,704 vertices of level 1 were a unit off; now from the mantissas' exact product, 0.

   **A: the MRP's own frame** (agreed with Matteo; the design: docs/mrp-frame.md, steps A1..A5). A Vulkan scene renderer next to GsCore: the world (ties, shrubs, tfrags), the sky and the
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
