# The MRP's performance (step 4 of docs/mrp-parity.md)

The goal: a steady 60 vsyncs a second in the user's window (5120 x 1440, 32:9, a Radeon 890M) on every level, with room to
spare, and Level of Detail as rac1-native has it. Where the time went first: docs/profiler.md, "At 5120 x 1440 with the MRP".
How each cut is checked: the scripted run (`tools/test/pad_scripted_run.txt`, `RAC2_VCLOCK=1`, a fresh copy of the saves:
two runs of the same build give the same pictures, byte for byte), the MRP's published picture (`RAC2_DUMP_PICTURE`) against
the switch that undoes the cut, and `RAC2_PROFILER_DUMP` at 5120 x 1440 (`RAC2_MRP_OUTPUT`, `RAC2_ASPECT=3.5556`, host frames
4,201 .. 4,800; Aranos 6,001 .. 6,500). The machine's own spread between runs is a few vsyncs a second (other builds ran
beside these runs): the drawing thread's busy time is the steadier figure.

## The native mobys' chunks with a texture inside a target, on the GPU

A native moby's chunk whose texture lay inside a target (any target's memory range: a texture uploaded over rows the GPU never
drew counts) was made on the drawing thread (`draw_tie_cpu`: skinned and lit by `moby_native_cpu`, cut into triangles, each
drawn as the replica's at its GS position), 37 .. 46 % of that thread on every level. The world's ties already went to the GPU
in that case unless their texels are a copy of the target's (docs/mrp-world.md); now the native mobys' chunks do the same
(`RAC2_MRP_MOBY_RT_CPU=1`: as before, testing). `RAC2_MRP_STATS`, level 1: 114,533 chunk groups on the CPU every 300 vsyncs ->
2,676 (the copies').

The pictures change, and for the better: the CPU's triangles were the replica's, at the GS's positions, so
- at 32:9 the mobys in the side bands were lost (the GS's 16-bit positions past the screen's sides): level 1 at vsync 4,200, a
  ship and its pilot at the left, a plant and a lamp at the right, only in the new picture;
- at 4:3 (1280 x 960) the differences (0.5 .. 2.7 % of the pixels) are the hero's visor and his hand: the CPU's drew the
  visor opaque and a pale shape at his hand where the GS replica (`RAC2_RENDERER=replica`, the same frame) and the new
  picture show his eyes behind the visor and no shape.

Times (ms a vsync, before -> after; the game's vsyncs a second):

| | level 1 | level 4 | level 22 | Aranos |
|---|---|---|---|---|
| drawing busy | 19.7 -> 15.9 | 24.5 -> 19.1 | 27.8 -> 17.1 | 11.2 -> 6.9 |
| vsyncs a second | 47.3 -> 51.3 | 39.6 -> 40.5 | 34.1 -> 43.4 | 67.0 -> 54.6 |
| GPU | 19.3 -> 17.9 | 21.6 -> 21.8 | 22.8 -> 22.8 | 14.7 -> 15.2 |

The GPU is now the bottleneck on every level (Aranos's vsyncs a second fell with the GPU and the game's thread busier in that run:
the APU's shared power budget, docs/profiler.md).

## The GPU's bilinear filter for the MRP's 3D

`gs_main.glsl` filters bilinearly by reading the four texels itself (`texel_mip` each: the wrap modes, the atlas's level, the
clamp to the image) and mixing them: 4 fetches a fragment, 8 when two mip levels are blended. On level 22 at 5120 x 1440 a
single nearest fetch instead (testing, not kept) took the GPU from 24.7 to 17.1 ms a vsync (the sky 7.0 -> 3.5, the world's
ties 7.6 -> 4.8: `RAC2_GPU_PASSES`). In the MRP's own precision (flag 27, `smooth_mrp`: no GS integer steps, the weights the
fraction itself) that mix is the GPU's filter's: now, for a texture of its own image (not a frame read as a texture, nor a T8
inside one, the image's scale 1), where the four texels lie inside the level -- REPEAT's first texel wrapped first, CLAMP's not
past an edge -- one `textureLod` through the descriptor's sampler, made linear (`texelFetch`, the other reads, ignores it), reads
them; at an edge, a wrap between the four, a REGION mode, the four are read as before. `RAC2_MRP_GPU_BILINEAR=0`: the shader's own
always (testing; flag 30).

The pictures (2560 x 720 at 32:9, against `RAC2_MRP_GPU_BILINEAR=0`; levels 1, 4, 22 every 300 vsyncs from 3,900, Aranos from
6,300): 0.3 .. 1.5 % of the pixels differ, by 1 of 255 (the GPU's weights are 8-bit fractions); a few isolated spots of 2 x 3
pixels by more (at most 14 pixels a picture, 32 of 255): an alpha-tested edge whose alpha lands the other side of the test.

Times (ms a vsync, the shader's own -> the GPU's; the machine loaded, load 10): the GPU 17.9 -> 17.6 (level 1), 24.0 -> 21.0
(level 4), 23.5 -> 22.2 (level 22), 15.7 -> 14.4 (Aranos); `RAC2_GPU_PASSES` on level 22, 24.7 -> 19.5 (the sky 7.0 -> 3.9, the
world's ties 7.6 -> 6.6). The world's ties gain less than the nearest fetch did: most of their texels' fours are not inside one
level (wraps, edges), or their cost is elsewhere (the alpha test's late depth, the blending).

## The 3D read from its own image by the copy onto the shown buffer

The game draws its 3D into a back buffer and copies it onto the shown one with sprites (docs/mrp-frame.md, "The game's copies").
A texture inside a target was always read from the target's copy (`refresh_copy`: the drawn rectangles copied into a second
image first, so that a primitive may read the target it draws into), so every frame the 3D's 5120 x 3545 target was copied
before the sprites read it; then the shown picture was cleared and the region copied onto it. `RAC2_GPU_PASSES` now splits the
work outside an instance: level 1, the 3D's copy 1.44 ms a vsync (two a vsync), the shown picture 1.15 ms.

Now an MRP target read by a primitive drawn into another is read from its own image, made a texture (its layout) until it is
next drawn (`RAC2_MRP_READ_COPY=1`: the copy always, testing); the copy remains for a target that reads itself (the one left on
level 1: 0.70 ms). And the shown picture is not cleared when the MRP's region covers it (`RAC2_MRP_CLEAR_SHOWN=1`: always,
testing): 1.15 -> 0.67 ms. Level 1's GPU, `RAC2_GPU_PASSES`, 17.2 -> 15.7 ms a vsync.

The pictures: the same, byte for byte (2560 x 720 at 32:9, levels 1, 4, 22 every 300 vsyncs from 1,800, the menus and the
loading included, and Aranos at 4:3, 1280 x 960, every 600 from 1,200; both switches against both on).

## Level of Detail

rac1-native's Options > Graphics > Level of Detail (its `mrp_lod.cpp`): Original, Low, Medium, High and Maximum, 0 / 25 / 50 /
75 / 100 on a slider, the distances the passes read scaled by 16^(v / 100) (1, 2, 4, 8), no limit at 100. Here: the same row
(`Settings::lod`, `lod=` in settings.ini, `RAC2_LOD=<0..100>` wins), and the debug tools' Rendering tab has the slider itself,
live (`game::set_lod`). It works with either renderer: it changes what the game's passes send, not how it is drawn.

rac1-native runs each pass a second time, its distances scaled in EE memory inside a journal (a shadow run), and draws the
shadow's chain. RC2's widened view already works on the real passes (docs/widescreen.md), and so does this: the passes read
their distances into registers, and there, where each was just read, the host scales it (`src/game/ovl/moby_lod.cpp`,
`src/game/ovl/world_lod.cpp`, hooks in the hand ports `moby_draw.cpp`, `world_tie.cpp`, `world_shrub.cpp`, `world_tfrag.cpp`); EE
memory is not written.

| what | where the pass reads it | scaled |
|---|---|---|
| the ties' levels of detail | the class's +0x10 (near, mid, far: `vf16`), the tie cull 0x361474 | by the slider, at most x4 |
| the ties' draw distance | the instance's +0x1c (a byte, the minimum with the pass's `s1`, << 4), 0x3614b0 | by the slider; no limit at 100 |
| the shrubs' draw distance | the instance's +0x10 (a float, the minimum with the pass's `t7`), 0x35116c | by the slider; no limit at 100 |
| the shrubs' far variant | the class's +0x1c (`t6`, 0x3510f4) and the instance's +0x17 (a byte, `at`, 0x3512c4) | by the slider up to 255; far variant off at 100 |
| the tfrags' draw distance and LOD bands | `G.tfrag_word` (`vf23.y`, 0x35f740) and `G.tfrag_qword` (three 32-bit ints, 0x35f750) | by the slider; no limit at 100 |
| the mobys' near mesh | the moby's +0x62 (<< 10 against the depth: past it the far mesh) and +0x63 (the class's levels), 0x30e198 | by the slider; no limit at 100 (0: the far mesh always, kept) |

What is not scaled, and why:
- **The mobys' draw distance** (+0x32, the minimum with the loop's `s7`, 0x30df04): scaled (`RAC2_LOD_MOBY_DIST=1`, testing) the
  game's state differs -- on level 1 two more calls of `rand` at vsync 4,007 from the level's own code, with no moby drawn past the
  game's distance (the distance less the depth is also the moby's fade). Keeping it would take rac1-native's shadow run (the moby
  pass again in a journal, its chain in place of the real one's in `dma_send`, the moby scene from the shadow): not done.
- **The ties' levels past x4**: at x16 and x32 VU1's tie program never ended on Aranos (vsync 4,500: more instances at their
  nearest level in a class than its batches hold); x8 ran. `RAC2_LOD_CLASS_MAX` (testing) sets the cap.
- **The second list of the moby loop** (0x30ec18, its own depths): the game's.

**The game's state** (`RAC2_RAND_LOG=1`, every call of `rand` with its vsync and caller: docs/widescreen.md): Original against
Maximum, the same calls, the scripted run.
Levels 1, 4 and 22 to vsync 4,600 and Aranos to 6,600: 310,256 / 209,668 / 185,280 / 879,168 calls, the same each (their
hashes), and no pass that does not end (`RAC2_LOD_PARTS=<hex>`, testing: 1 the mobys' near meshes, 2 the ties' levels, 4 the ties'
draw distances, 8 the shrubs' draw distances, 0x10 the tfrags', 0x20 the shrubs' far variants; 0x3f by default).

**What it shows** (2560 x 720 at 32:9, Original against Maximum): level 4 from vsync 4,200, 13.5 .. 25.2 % of the pixels differ
-- the distant mobys with their near meshes (a group on the ledge at the left that was a blur), the ties and tfrags at their nearer
levels, the shrubs past their draw distance and without their far variants (6,598 pixels at vsync 4,400 from the tfrags and the
shrubs' far variants alone, `RAC2_LOD_PARTS=30`); Aranos (a corridor) 0.03 .. 0.4 %. Crops: the shared notes'
`crops/lod/l4_4200_town_original_top_maximum_bottom.png`, `l4_4400_town_...` (Original above, Maximum below).

**What it costs** (5120 x 1440, ms a vsync, Original -> Maximum; the game's vsyncs a second):

| | level 4 (before cuts below) | level 4 (after cuts below) | level 22 | Aranos |
|---|---|---|---|---|
| vsyncs a second | 40.5 -> 29.4 | 70.8 -> 60.4 | 49.5 -> 39.1 | 61.8 -> 51.7 |
| drawing busy | 20.3 -> 32.9 | 10.1 -> 14.0 | 16.5 -> 15.8 | 5.8 -> 6.6 |
| GS replica busy | 14.5 -> 24.9 | 9.5 -> 12.6 | 13.2 -> 12.2 | 7.3 -> 7.5 |
| VU1 stage busy | 16.9 -> 22.3 | 11.9 -> 13.2 | 12.1 -> 11.1 | 9.5 -> 9.4 |
| GPU | 18.5 -> 18.7 | 12.4 -> 13.4 | 17.6 -> 18.0 | 11.7 -> 11.6 |

The cost is on the CPU's side: more of the world's and the mobys' chains for the VU1 stage, the replica's register work and the
drawing thread. (rac1-native's table, docs/rendering.md there: 5120 x 1440 at the highest level of detail, 40 to 60 fps.)

**The packet buffer's room** (2026-11-06): the mobys' far meshes scaled with no check made the moby loop fill the frame's packet buffer
to its own limit (64 KB before the end), the nearer meshes larger and their textures others to upload; the texture uploads' chain
after it then ran past the buffer's end -- a DIRECT's IMAGE tag with its data never sent, the GIF reading what followed as pixels and
the pixels as tags. Level 17 at Maximum (the ship's pad, vsync 3,034): the GS's memory garbage, then length_error; levels 3 and 6
froze. The far meshes now keep the game's distances past the room the draw distance already kept (`kRoom`, 256 KB); levels 3, 6 and
17 at Maximum run on (`RAC2_LOD_STATS`: on level 17, 30,786 far meshes scaled and 14,022 not, for the room, in 600 vsyncs). The GIF
now keeps a tag in progress per path (`Gs::gif_tag_path`: a VU1 kick, VIF1's DIRECT, the GIF channel), as the GIF does, and an upload
whose bytes fall outside the memory is not handed to the drawing.

## The VU1 stage and the MRP reader (2026-11-02)

In the MRP's frame the GS replica draws nothing: the GS stage's thread is the MRP's reader (the GIF data read by `chain_2d`, the
uploads into the local memory, the records made primitives), named so in the profiler now. What it and the VU1 stage spent their
time on was found with a sampler of the threads (SIGPROF, the interrupted stacks), and cut:

| cut | where | before -> after (level 4, 640 x 448, ms a vsync) |
|---|---|---|
| the ports' code matched by bytes once known; an MPG of the same code no longer a change | `vu1.cpp` `code_is`, VU0's and VU1's MPG | about a tenth of the VU1 stage |
| the mobys' records: the template's output buffers not written (never kicked, never read; `RAC2_MRP_MOBY_BUFFERS=1` writes them) | `vu1_moby.cpp` | the moby program 2.3 .. 2.7 -> 1.7 .. 1.8 |
| a skipped moby's drawn clipping chunk leaves VU1's state as 0x00e's template, not by the generated 0x00a (`RAC2_MRP_MOBYS_CLIP_STATE=original`: as before) | `vu1_moby.cpp` `draw_a` | small (the clipping chunks are few) |
| the ties' and shrubs' class keys in four mixes side by side, the classes in an open-addressed table | `vu1_mrp.*` `ClassTable` | ties 1.17 -> 0.85, shrubs 0.32 -> 0.22 |
| the T8 uploads a column (4 rows of 16 pixels, 64 bytes) at a time, by byte shuffles | `gs_emu.cpp` `image_data_fast` | the uploads 0.53 -> 0.17 |
| the records' TieDraws from a pool | `rc_gpu.cpp` `TieDrawPool` | the reader 3.18 -> 3.05 |

Each was checked by the pictures (levels 1, 4, 22 at 32:9, every 100 vsyncs from 3,300: 18 of 18 the same) and the uploads by
`RAC2_GS_CHECK=2` (levels 4 and 22: 262,144 transfers, 0 different).

The first of them broke the mobys at some cameras (fixed 2026-11-03): the ports found per pc were a table per thread, and the
world's chain runs on a VU1 of its own (`set_vu1_instead`) whose tfrag program has its starts at the mobys' addresses (0x00a,
0x00e). With every MPG a change, each frame's MPGs emptied the table between the two; with the same code no longer one, the mobys'
starts found the tfrag port the world's VU1 left in it, and a frame's mobys -- the hero, the glass -- were not drawn, for a frame
or for seconds (level 0, the camera low, looking up: vsync 4,152, and 4,185 onwards). The table and the hand ports' memo are now
per VU1 (`port_at`, `hand_port_for`). Levels 1, 4 and 22 at 32:9: 54 of 54 pictures the same as before.

At 5120 x 1440 (level 4, host frames 4,201 .. 4,800, the machine loaded unevenly): 70.1 -> 82.7 vsyncs a second; the VU1 stage
busy 10.6 -> 6.6 ms, the GS stage / MRP reader 8.8 -> 5.9, the drawing 8.9 -> 7.6; the game's thread (96 %) is now the bound.

Then the game's thread, now the bound: the DMA's sink asked the world's, effects' and sky's chain notes for each VIF1 transfer
under three locks (about 6 % of that thread); every caller is on the game's thread, so they take none now. The rest of that thread
is the game's own code: the recompiled EE, VU0 through its pipeline (the ties' lighting's microprogram, `world_tie_lighting`,
about 6 %), the DMA's copies into the stages' queues.

**The world, against rac1-native's.** rac1-native does not take the world from the passes' visible lists on the game's thread: it
walks the passes' chain on a private VU1 on a worker (its docs/rendering.md, "World and sky: the pass's own VU1 chain"), the
set-up programs run, the drawing programs' starts matched against the assets. That is what the world's chain on a VU1 of its own
does here (docs/mrp-world.md), on the VU1 stage. Taking the instances on the game's thread instead would move that work onto the
bound. The generated tfrag program no longer runs where its record is handed on (`vu1_tfrag.cpp`): what it leaves that the next
starts read is its input buffer -- its transform, morphs and fixes write into it, and the next records read what their unpacks do
not write over (the image's quadwords 0x1c .. 0x10b: skipped without a model, the records differed from the 15th on and 11 of 18
pictures with them). The reference makes that buffer (`mrp::tfrag_after`: tfrag_expand's steps without the emission) and it is
written into VU1's memory; the output buffers and registers no start reads (the records alone make the packets bit for bit).
`RAC2_MRP_TFRAG_RUN=2` runs the program and compares: levels 1, 4, 22, 65,536 .. 131,072 starts, 0 different. The records the
same, record for record (level 4: 127,954); the world's primitives the same every vsync (`RAC2_MRP_WORLD_STATE_CHECK=1`, levels 1,
4, 22); the pictures 18 of 18 the same each. The tfrag program on the VU1 stage 0.36 -> 0.13 ms a vsync (level 4, 640 x 448).
`RAC2_MRP_TFRAG_RUN=1` (testing): the program runs as before.

What is left of the PS2's way in the MRP's frame: the world's chains still go through VU1 (the instances' hand ports, the class
starts as the generated ports; docs/mrp-world.md, "What is not the MRP's yet"), the mobys' chains are still unpacked into VU1's
memory (their programs no longer run for the native chunks), and the reader's state lives in the GS replica's `Gs`.

## Where it stands (2026-10-28)

At 5120 x 1440 (the same runs as above, Original; the machine loaded by other builds), before this work -> after it:

| | level 1 | level 4 | level 22 | Aranos |
|---|---|---|---|---|
| vsyncs a second | 41.1 -> 50.2 | 38.6 -> 40.5 | 39.5 -> 49.5 | 64.8 -> 61.8 |
| drawing busy | 22.4 -> 16.4 | 25.4 -> 20.3 | 24.3 -> 16.5 | 11.6 -> 5.8 |
| GPU | 19.8 -> 17.6 | 23.1 -> 18.5 | 23.0 -> 17.6 | 15.3 -> 11.7 |

Not yet 60 a second at 5120 x 1440: the GPU (17 .. 19 ms on levels 1, 4, 22) and the drawing thread (16 .. 20 ms) are both
past a vsync's 16.7, with the game's thread and the VU1 stage close behind (the APU's shared power: what one saves, the others
gain). What is left, largest first (docs/profiler.md's tables):
- **the GPU's fragments**: the sky's shells over the whole screen under the world (16 .. 70 million fragments a frame, 2.4 ..
  4 ms after the filter), the world's ties with the alpha test's late depth and their blending, the EE's 3D (water, the Z clears:
  2.7 ms, 23 million fragments on level 1, 64 barriers a frame for its reads of the target);
- **the drawing thread**: the triangles still cut on the CPU (`draw_split`, 26 .. 34 % of its samples), the per-primitive state
  (`add_units`, the texture lookups);
- **the VU1 stage** (the world's and the mobys' programs) and the game's own thread;
- **Level of Detail**: the mobys' draw distance needs rac1-native's shadow run to keep the game's state; the ties' levels are
  capped at x4 until the tie program's batches are understood.

## The overdraw: the sky, and the depth test before the shader (measured, not kept)

The 3D target shades about 12 fragments a visible pixel (docs/profiler.md); the sky's shells alone 16 .. 70 million a frame,
drawn first, under the world. Two ways were measured on level 22 (`RAC2_GPU_PASSES`, 5120 x 1440):
- **The sky after the opaque world, depth tested** (rac1-native's order). Its bound, the sky not drawn at all: 3.7 ms a vsync. But
  the order does not allow it here: every world tie is drawn with the GS's blending on (`ABE`; an opaque texel's As 0x80 gives
  the source alone, an edge's less blends with what is behind -- the sky), and with the alpha test's failing half drawn colour
  only and no depth (`AFAIL` FB_ONLY / RGB_ONLY: 1,768 of level 22's 1,800 tie groups at vsync 4,200). Drawn later, the sky would
  either cover those pixels (no depth there) or not be behind their blending. Not done.
- **The depth test before the fragment shader too** (`VK_AMD_shader_early_and_late_fragment_tests`, which RADV 26.0 has; the GS's
  depth only grows -- GEQUAL / GREATER --, so the early test drops only what the late one would). With it on every draw the world's
  ties shaded 33.3 -> 14.2 million fragments, 6.6 -> 3.4 ms. But the pictures lost pixels (level 1, vsync 4,500: 5 % of the
  picture, a window's inside behind a facade showing the sky), and only from one kind of draw: the alpha test's passing half (it
  writes the depth and may discard). On the draws that write no depth, or cannot discard, and on the failing halves, the pictures
  were the same byte for byte -- and the fragments too (33.3 million): the hidden fragments are the passing halves'. A barrier
  after the game's Z clears (their depth written untested, lower) changed nothing. Not kept; to try again with another driver.

## The mip atlases shared by their content, dead with their decodes

A mipmapped GS texture is drawn from an atlas of its levels (`mip_atlas`), keyed by its levels' decodes. A decode made again
(the game's uploads: level 4, 5 .. 8 a vsync) made a new atlas -- a new Vulkan image, its memory allocated (`make_image`: 7 % of
the drawing thread's samples on level 4, `mip_atlas` and `new_texture` 8 % more) -- even with the same texels, and the old one lived
240 vsyncs unused before its image went back to the pool. Now an atlas is found by its texels (a hash of its levels, once per new
set of decodes: `atlas_alias_`), and an atlas whose decode is replaced is dead with it, as a texture is (its image back to the pool
once the GPU is done). `RAC2_MRP_ATLAS_BY_ID=1`: as before (testing).

The pictures: the same, byte for byte (2560 x 720 at 32:9, levels 1, 4, 22 every 300 vsyncs from 3,600). The drawing thread's
samples on level 4: `mip_atlas` 7.7 -> 1.8 %, `make_image` 7.1 -> 1.3 %; what it then waits for is the GPU (the fence, in
`begin_slot`). Times (5120 x 1440, the switch on -> off): level 4, 43.0 -> 51.3 vsyncs a second, the drawing 20.3 -> 15.7 ms, the
GPU 21.5 -> 18.9; level 1, 62.6 -> 59.8 (the drawing 14.1 -> 14.2, the same within the runs' spread).

## The drawing thread: the ties' vertex refs, the runs not cut

Its samples on level 1 after the cuts above (from vsync 4,200): `memcpy` 16 %, `draw_split` 6 %. Both were per-element costs:
- **The ties' vertex refs** (`draw_inner`, `tie.vert`'s 8 bytes a vertex: the instance's record, the vertex | its colour's vertex):
  written with a `memcpy` of the run-time size `tie_unit()` (12 with `RAC2_MRP_TIE_VERIFY`), a library call a vertex -- 455,000 a
  frame on level 1. Now a constant 8 bytes (stores) when the size is 8: `memcpy` 16.3 -> 2.4 % of the samples.
- **A run of triangles with a texture in a target's memory** was drawn triangle by triangle (`draw_split`), so that each one's copy
  of the target covered its texels after the triangles before it. That matters only when the run reads the target it draws into;
  from another target, one copy (or the target's own image, above) serves the whole run, its texels' box now taken over all its
  triangles. `RAC2_MRP_SPLIT_ANY=1`: as before (testing). `draw_split` 5.4 -> 3.8 % (what is left reads its own target).

The pictures: the same, byte for byte (2560 x 720 at 32:9, against `RAC2_MRP_SPLIT_ANY=1`: levels 1, 4, 22 every 300 vsyncs from
3,600, Aranos from 6,300). The drawing thread on level 1 is now waiting 19 % of its samples (for its work).

Times now (5120 x 1440, the machine at load 3 .. 7; ms a vsync):

| | level 1 | level 4 | level 22 | Aranos |
|---|---|---|---|---|
| vsyncs a second | 62.9 | 51.9 | 52.2 | 74.6 |
| game busy | 14.4 | 16.2 | 10.9 | 12.7 |
| VU1 stage busy | 13.0 | 16.5 | 11.5 | 9.3 |
| GS replica busy | 12.0 | 13.9 | 13.2 | 7.5 |
| drawing busy | 13.0 | 15.0 | 16.9 | 5.8 |
| GPU | 15.1 | 18.3 | 18.9 | 12.6 |

## The EE's 3D and its barriers

`RAC2_GPU_PASSES` now splits the EE's 3D (not sprites) by kind: its depth only (the colour masked), DATE, blended, the rest. On
level 1 (vsyncs 4,201 .. 4,800) all of it in the 3D target is blended: 86 draws a vsync, 23.3 million fragments (3 screens), 2.7 ms,
64 barriers -- the draws that read their own pixel (`gs_fetch.frag`, the in-place passes), not DATE. On level 22 the same kind,
15.9 million fragments, 1.3 ms, 3 barriers. Without the barriers (testing, the pictures then wrong) the 3D target's time was the
same (14.5 against 14.6 ms): what costs is the fill of the game's own full-screen blended layers, each of them seen. No cut.

## Single-pass sky shells, true Early-Z on non-discarding draws, and precomputed SSE2 tie vertex refs (2026-10-29)

Three further cuts, all with byte-for-byte identical pictures (`0 px differ`, `max 0` at `2560 x 720` across vsyncs 3,900 .. 4,800
on levels 1 and 22 against `RAC2_MRP_SKY_TWO=1 RAC2_MRP_EARLY_Z=0`):

1. **The sky's textured shells in a single pass (`RAC2_MRP_SKY_TWO=1` to restore).**
   The sky's textured shells (`p.clip && atst != 0 && (afail == 1 || afail == 3)`) write no depth (`ZTE=1, ZTST=1 (ALWAYS),
   ZMSK=1` on the first pass and `ZMSK=1` on the second). Splitting each sky triangle into a passing half (`k`) and a failing half
   (`k2`) with a `flush_batch()` per triangle shaded all 70 million sky fragments on level 22 twice and broke every sky shell into
   1-triangle draws. Drawing `p.clip` primitives in a single pass without the `AFAIL` split halves the sky's fragment shading and
   batches each shell into one draw.
2. **True Early-Z (`gs_early.frag`, `kPipeEarlyZ`) on draws that never `discard` (`RAC2_MRP_EARLY_Z=0` to disable).**
   Because `gs_main.glsl` contains an `if ((flags & 64u) != 0u) ... discard;` branch, SPIR-V's `OpKill` forces the hardware into
   Late-Z for *every* pipeline compiled from `gs.frag` -- including opaque tfrags, mobys, shrubs, `ATST=ALWAYS` draws, and the
   second half of `AFAIL` splits (`one_half == 2`). A second fragment shader (`src/render/vk/shaders/gs_early.frag`) with
   `layout(early_fragment_tests) in;` and `#define NO_DISCARD` omits the `discard` block and is bound (`kPipeEarlyZ`, key bit 22)
   whenever `(k.push.flags & 64u) == 0 && !fetch && !dstread` (with `one_half != 0` also clearing `64u | (1u << 18)` whenever
   `ate_on`). Unlike `VK_AMD_shader_early_and_late_fragment_tests` on discarding draws, `gs_early.frag` is only used when the shader
   never discards, so RADV 26.0 produces byte-for-byte identical images (0 pixels differ on level 1 at vsync 4,500, including the
   window).
3. **Precomputed tie vertex references (`TiePlanRef`) and SSE2 interleaving on the drawing thread.**
   Each `world.mrpw` tie template's packed `uint32_t` vertex reference (`uint32_t(g.v0 + k) | (uint32_t(g.c0 + k) << 16)`) depends
   only on the template (`plan_id`), not on the instance (`ib`). Precomputing `tie_plan_ref` once when `world.mrpw` loads and
   writing 2 vertices (16 bytes) at a time with SSE2 (`_mm_unpacklo_epi32` / `_mm_unpackhi_epi32`) in `VkGs::draw_inner` cuts the
   drawing thread's busy time by 4.5 .. 6.4 ms per vsync on levels 1, 4 and 22.

Also fixed at shutdown (`runtime/recomp/rc_gpu.cpp`, `gpu_stop()`): `g_gs_thread.stop()` now drains and joins the `VU1 stage`,
`GS replica` and `drawing` threads *before* clearing `mrp::g_tie_sink`, `mrp::g_tfrag_sink` and `mrp::g_moby_sink`, eliminating the
end-of-run `SIGSEGV` (`exit 139`) when `gpu_stop()` raced with an in-flight VU1 program on the last vsync.

Times at `5120 x 1440` (`100 %` Render Resolution, Original LOD, host frames 4,201 .. 4,800 on levels 1, 4, 22 and 6,001 .. 6,500 on
Aranos; before -> after these three cuts):

| | level 1 | level 4 | level 22 | Aranos |
|---|---|---|---|---|
| **vsyncs a second** | 62.9 -> **79.4** (69.5 loaded) | 51.9 -> **70.8** | 52.2 -> **76.0** | 74.6 -> **96.8** |
| **game busy (ms)** | 14.4 -> **11.9** (13.3 loaded) | 16.2 -> **13.2** | 10.9 -> **8.8** | 12.7 -> **10.3** |
| **VU1 stage busy (ms)** | 13.0 -> **10.9** (12.2 loaded) | 16.5 -> **11.9** | 11.5 -> **9.5** | 9.3 -> **7.5** |
| **GS replica busy (ms)** | 12.0 -> **9.5** (10.9 loaded) | 13.9 -> **9.5** | 13.2 -> **10.0** | 7.5 -> **6.0** |
| **drawing busy (ms)** | 13.0 -> **8.5** (9.2 loaded) | 15.0 -> **10.1** | 16.9 -> **10.5** | 5.8 -> **3.7** |
| **GPU (ms)** | 15.1 -> **11.3** | 18.3 -> **12.4** | 18.9 -> **12.6** | 12.6 -> **9.3** |

Every tested level now runs well past 60 vsyncs a second at native `5120 x 1440` (`100 %` Render Resolution), with 4 .. 7 ms of GPU
and CPU headroom per vsync.

## The game's thread and the 3D's shader (2026-11-06)

Measured at the player's settings (5120 x 1440, 32:9, Level of Detail 100, MXAO 1/2), the machine idle, level 4 host frames 3,001 ..
3,600: about 60 vsyncs a second, every thread close to a vsync (the game's code 14.9 ms, the drawing 14.6, the GPU 15.3), and the
game's thread the one whose frames ran to 25 ms (the 1 % low 30 .. 36 frames a second). Cut:

| cut | where | before -> after |
|---|---|---|
| the chains' notes asked for each VIF1 transfer (the HUD's, the effects', the world's, the mobys'): a filter of the 1 KB pages they touch answers most at once, and the mobys' chain marked this vsync is remembered | `runtime/kernel/ee_page_filter.h`; `rc_game.cpp` `hud_side_at`, `fx_native.cpp`, `world_chain.cpp`, `src/game/ovl/moby_native.cpp` `at` | `vif1_sink` 20 -> 10 % of the game's thread |
| the generated code at -O2 (as rac1-native's), not -O1: 13 against 11 s for a 3 MB file, the same memory | `CMakeLists.txt` | the game's code 14.9 -> 13.2 ms |
| the EE's COP2 FMAC ops on four lanes (the fast VU ports' form, `fin_flags`), not lane by lane (`macw`, `status`: about a tenth of the game's thread) | `tools/recomp/recomp.py` `cop2_fast` | the game's code 13.2 -> 12.0 ms |
| the ambient occlusion's `getenv` a primitive (3 % of the drawing thread) | `gs_core.cpp` | |
| the MRP's 3D with a texture of its own image (or none) drawn by `gs_simple.frag`: the frames read as textures, the T8s inside them and the GS's integer steps compiled out (the SPIR-V 321 -> 105 KB). `RAC2_MRP_SIMPLE_FRAG=0`: `gs.frag` always (testing) | `gs_core.cpp`, `vk_gs_device.cpp` | the GPU 15.4 -> 14.7 ms |

The four-lane COP2 ops were checked against the VU interpreter (`tools/recomp/cop2_check.py`'s harness on every FMAC op of the
encoding, each dest mask, 3,000 random states with special floats each: 1,575 ops, 0 different, at -O1 and -O2). The pictures: the
same, byte for byte, as the commit before (2560 x 720 at 32:9, LOD 100, AO 2: levels 1, 4, 22 every 300 vsyncs from 3,600, Aranos
from 6,300; 15 of 15). Level 4 now: the drawing thread is the busiest (91 %), the GPU 14.7 ms, the game's code 12.0 ms.

**The ties' templates' buffer, then** (`gs_core.cpp` `tie_base`): the world's templates on the GPU (`tie_tpl_`, 32 MB) were never
taken out -- the templates are never freed, the levels' all add up --, and once it was full every template not in it was drawn on
the CPU (`draw_tie_cpu`) for the rest of the session. Level 4 at LOD 100 filled it by vsync 3,900: its ties then made the drawing
thread's spikes (that function 34 % of its samples between vsyncs 3,960 and 4,140, 6 % on average). Now 64 MB, and a slot that
finds it full has it emptied at the next slot's start (the GPU idle, at most once in 120 slots). Level 4, host frames 3,601 ..
4,200, the same load: 63.0 -> 69.0 vsyncs a second, the drawing's primitives 14.2 -> 12.4 ms (their worst frame 36.8 -> 28.4).
`RAC2_MRP_TIE_TPL_MB=32 RAC2_MRP_TIE_TPL_EMPTY=0`: as before (its pictures the same as the commit before's, byte for byte). The
pictures from vsync 3,900 on level 4 differ from before where those ties were the CPU's (6 .. 8 % of the pixels, by 16 or more
0.01 .. 0.19 %: the thin edges' coverage); the other levels' are the same. A TieDraw's colours' alpha range is worked out once
(`col_alpha`), not by each of its primitives.

**The instances' records let go where they are made** (2026-11-06): the drawing's thread released each primitive's TieDraw (its
MobyLight, its vectors) and TfragDraw after drawing it, freeing on its own thread what the GS stage's thread had allocated: about a
quarter of the drawing thread's samples on level 1 (`_int_free_chunk`, the shared pointers' counts, the pool's lock, the heap's lock
between the two). They now stay in the item until the GS stage fills it again (`it.p = ...`), released on that thread; the pool of
TieDraws keeps a list of its own for that thread, no lock. Level 1 at 5120 x 1440 (LOD 100, MXAO 1/2), host frames 2,401 .. 3,000:
43.5 -> 48.8 vsyncs a second; every thread and the GPU now between 18 and 19.5 ms (the APU's shared power). The pictures the same.

All levels but 18 (its GPU hang), the player's settings, the scripted pad, host frames 2,401 .. 3,000 (vsyncs a second): 1 48.8,
2 69.9, 3 62.5, 4 57.0, 5 77.8, 6 81.6, 7 56.1, 8 83.8, 9 61.6, 10 102.7, 11 60.7, 12 48.8, 13 63.4, 14 82.9, 15 96.6, 16 69.6,
17 55.6, 19 54.7, 20 78.1, 21 58.1, 22 65.3, 23 94.1, 24 109.9, 25 145.7, 26 85.7 (level 1's after the change above, the rest
before it; the machine not idle: another project's code generation beside the runs).

**The MRP's targets: their first 512 GS rows** (`gs_core.cpp` `mrp_target`, 2026-11-06): a target was made as the GS's 1024 rows at
the MRP's scale -- 5120 x 3545 at 32:9, its copy and its depth as large --, though the game draws a frame buffer's first 448 at most
(416 the 3D, 256 the ship's monitor: levels 1, 17, Aranos). Now its image holds the first 512, at the same scale (the vertices'
`target.y` from the image's rows). Level 4 at 5120 x 1440: this process's VRAM 879 -> 675 MB (the device's 1,792 -> 1,572 of 2,048);
the GPU 14.72 -> 14.65 ms. The pictures: 0.002 .. 0.065 % of the pixels differ (the ambient occlusion's images' sizes), none visibly.
`RAC2_MRP_ROWS=1024`: as before (testing).

**The tfrags' alpha test decided per group** (`tfrag_mrp.cpp` `tfrag_alpha_bounds`, 2026-11-06): a tfrag group's colours are
mrp_tfrag.comp's, so `draw_inner` took their alpha as anything (0 .. 255): every group was drawn as the alpha test's two halves, the
passing one able to discard, so never with the depth tested before the shader -- level 21 (indoors, rooms drawn behind rooms) shaded
36.5 million fragments a frame for them, 6.9 ms of the GPU. Now `tfrag_layout` bounds the alphas: the records' own colours' (the
morph mixes a vertex's and its parents' with factors f0, f0, f1 summing to 1 -- 0x29c / 0x29d's c and 0x29a / 0x29b's k checked to
make it so, the colour scale 0x298 1); one less where a record's w meets a band's ramp (the mix's sum rounded under 1, its alpha
truncated one under). With the texture's alphas known, a group's test then passes (or fails) whole: one half, its depth tested
first. Level 21 at 5120 x 1440: the tfrags 6.9 -> 2.2 ms, 36.5 -> 16.4 million fragments, the GPU 17.2 -> 12.3 ms, 53 -> 65 vsyncs a
second. The pictures the same, byte for byte (levels 1, 4, 22, Aranos, 21).

**The tie records owned once, held by plain pointers** (2026-11-06): each tie or moby chunk's TieDraw was a shared pointer copied
into every group's primitive (type 9) and counted down where the drawing's items were filled again, the record emptied on its way
back to the pool -- cold memory the drawing's thread had last read, and a control block made per record: on level 1 about half of
the GS stage's (the MRP reader's) samples were Gs::tie_draw's handing on. Now the pool hands out unique pointers (TieDrawPtr, no
control block); a primitive holds its record by a plain pointer (Primitive::tie); the GS stage keeps the records until the drawing
has drawn their items (`tie_keep`, by the items' count) and gives them back there; a record is emptied when it is taken again (one
cache miss, not two). Level 1, the reader's samples: Gs::tie_draw 55 -> 33 %, the record's release 12 -> 3 %; the reader now waits
15 % of the time. The pictures the same, byte for byte.

**The drawing thread's shared lines** (2026-11-06, level 1's drawing thread, shares of its samples): what the two threads both
wrote, each item or group, went back and forth between their caches. Cut:
- the textures' counts: the GS stage counted a primitive's texture up, the drawing's thread down after drawing it (16 %): the item
  keeps its references until the GS stage fills it again (`it.p = ...`), counted down there;
- the item counter `done_`: stored with a full fence each item (12 %, the fence waiting for the item's writes into the GPU's
  buffers) -- a release store now (a waiter missed is woken at the batch's end, under the lock) --, and read by `tie_keep` for each
  record (13 %) -- now once in 256;
- `world_group_texture`'s lock, each group (8 %, shared with the templates' geometry the VU1 stage loads): its texture found once per
  template and group (`TieTemplate::group_tex_found`);
- a record's colours' alpha bounds worked out by the GS stage as it copies them in (`tie_col_alpha`), not by the drawing's first
  primitive.
The pictures the same, byte for byte. (Times not measured: the machine was loaded by other projects' code generation, load 20 .. 29.)

**The game's thread on level 7** (2026-11-06, the machine idle): the last COP2 ops lane by lane -- OPMULA through rc::cop2, OPMSUB
with `macw` -- now on four lanes too (`cop2_fast`; OPMULA keeps w's MAC flags, `fin_flags_keepw`; an OPMSUB into vf0 as before:
the interpreter sets no flags there), proved against the interpreter (724 ops, 3,000 states each, 0 different at -O1 and -O2). And
the image the game reads back each frame from the memory -- the lens flares' depth test, 16 x 8 of the Z buffer (`f_00126730`) --
waited for the drawing and the GPU (the store hook, xfer_wait_idle) and again in the game's read (`drain`): memory no target
holds is not the drawing's to write, so neither waits for it now (`g_store_drawn`); the game's thread waits for the GS stage alone
(3.8 -> 3.4 ms a frame on level 7). The level's vsyncs a second the same within the machine's spread (56.0 both, three runs
each); the pictures the same, byte for byte. Left on that thread: the GS stage's catch-up for that read, the DMA path, the
hand ports' lane-by-lane VU0 code (`collision.cpp`, the world culls, `moby_joints.cpp`: `macw` / `status` 6 %), the skinning.

**The hand ports' VU0 code on four lanes** (2026-11-08): the ports port_body.py wrote instruction for instruction (the world
passes' culls and lighting, `world_shrub.cpp`, `world_tie.cpp`, `world_tfrag.cpp`; `moby_draw.cpp`, `moby_joints.cpp`,
`collision.cpp`) kept the recompiler's lane-by-lane VU0 form (`macw`, `status`) from before cop2_fast. `tools/recomp/port_cop2.py`
rewrites them: each statement's level01 word found from its comment (the delay slot's from its branch's), the statement checked
to be what the recompiler emits lane by lane for that word, and replaced by its four-lane form -- 1,540 statements, none left;
the generated code's own form, so the proof is cop2_check.py's. The port checker (docs/oracle.md) on levels 1 and 7 for the
32 ports.

**The world's instances straight from the chain** (2026-11-09, docs/mrp-world.md, "The instances straight from the chain"): the DMAC's
walk makes the tie and shrub instances' records itself where their class's template is known; VU1 runs only each block's class
and its last instances (what decides its memory), told how many it left out. Measured at the player's settings (5120 x 1440, 32:9,
LOD 100, MXAO 1/2), the scripted pad, an empty memory card, host frames 2,401 .. 3,000, the build before against this one run
after run (one pair a level, the second for level 7; the machine was shared with other sessions' runs and another project's game,
so the vsyncs a second spread by several between identical runs -- the VU1 stage's time is the steadier figure), ms a host frame:

| level | vsyncs a second | game's code | VU1 stage | MRP reader | drawing |
|---|---|---|---|---|---|
| 1 | 39.5 -> 41.7 | 17.6 -> 14.3 | 21.0 -> 12.1 | 24.3 -> 23.8 | 22.0 -> 21.7 |
| 7 | 59.9 -> 56.1; 57.6 -> 60.4 | 12.2 -> 14.3; 13.1 -> 13.5 | 12.7 -> 11.8; 13.9 -> 10.1 | 12.3 -> 14.8; 13.2 -> 12.9 | 10.2 -> 12.0 |
| 12 | 45.4 -> 56.0 | 15.9 -> 13.7 | 20.7 -> 10.8 | 19.5 -> 17.3 | 16.3 -> 15.5 |
| 17 | 59.2 -> 69.6 | 13.0 -> 11.6 | 15.1 -> 12.5 | 15.8 -> 13.5 | 13.1 -> 11.0 |
| 22 | 67.2 -> 69.8 | 13.1 -> 12.7 | 9.9 -> 8.0 | 11.8 -> 11.2 | 9.8 -> 9.2 |

On the game's thread the walk costs about what the DMA no longer spends on the instances' tags (level 7, samples of the game's
thread from vsync 2,300: `dma_send` 24.7 % -> 27.9 % before the walk kept a class's bytes to compare instead of hashing them each
frame and left the blocks with nothing to leave out alone); the gain is VU1's, and the reader's where VU1 held it back. Left: a
tie block of two instances or fewer goes to VU1 whole (about half of the blocks on levels 4, 7 and 17), the tfrags still go
through VU1, and the walk still reads the chain the passes build.

**The four native branches merged** (2026-11-09, polish 332fc33: native-update, native-world, native-mobys with its level 22
fix, native-2d). The game's RAM outside the packet buffers the same as before at level 22's vsyncs 3,000 .. 3,900; the pictures
the same with the moby skip as without it. Every level but 18, the machine idle (load 2), vsyncs a second 2401 .. 3000 against
the sweep of 2026-11-07: 1 43.4 -> 51.3, 2 73.9 -> 82.7, 3 65.1 -> 75.7, 4 58.0 -> 67.4, 5 81.9 -> 93.3, 6 78.4 -> 86.7,
7 47.7 -> 64.5, 8 79.1 -> 99.3, 9 55.2 -> 75.7, 10 96.8 -> 103.2, 11 57.7 -> 64.5, 12 44.4 -> 60.6, 13 59.3 -> 73.1,
14 80.9 -> 91.2, 15 92.0 -> 99.8, 16 68.9 -> 75.5, 17 48.7 -> 68.1, 19 52.0 -> 58.6, 20 82.7 -> 80.7, 21 72.5 -> 70.1,
22 60.8 -> 62.0, 23 79.6 -> 83.4, 24 91.3 -> 108.7, 25 136.2 -> 143.9, 26 83.3 -> 81.6 (the machine's spread about +-5).
Left bound by: the MRP reader on 1, 7, 12, 19; the VU1 stage on 17; the GPU elsewhere.

**Where the bounds' time goes, and the tfrags straight from the chain** (2026-11-09, after the four branches merged; samples of
the thread's own CPU time, host frames 2,401 .. 3,000 at the player's settings):
- the MRP reader (the bound on levels 1, 7, 12, 19): `Gs::tie_draw` 31 / 38 / 36 % (the ties' records and the moby chunks', type 9:
  their primitives' state, textures' counts, mip levels, w bounds), the GIF path (`Reader::data`, `Gs::gif`: the 2D, the effects,
  the uploads) 15 .. 20 %, the tfrags 1.5 .. 3 % (`Gs::tfrag_draw`, `tfrag_layout`, the record's copy);
- the VU1 stage on level 17: the mobys about 60 % (`moby::draw_e`, their unpacks), the world about 15 % (`vu1_tfrag` 3.4 %, the tie
  and shrub hand ports, the class programs);
- the game's thread on level 17: `dma_send` 43 % (`vif1_sink`, `Stage::put`, the copies into the stages' queues), the walk
  (`world_direct_chain`) 9 %, `world_tie_cull` 1 %, `world_tfrag_cull` 0.2 % -- the world passes' culls are not where that thread's
  time goes; the DMA's copies of the chain are.

The tfrags' records made on the game's thread (docs/mrp-world.md, "The tfrags straight from the chain", `RAC2_MRP_WORLD_TFRAG=1`) are
exact but move the work rather than cut it: the game's thread +0.3 .. +2.0 ms a frame, the VU1 stage 0 .. -1.8 ms (levels 1, 7, 12,
19, 17), the vsyncs a second within the machine's spread -- off by default. A tie record's colours are no longer zero-filled whole
before being copied (`tie_get`). The build against the one before, both with the walk's tfrags off (one pair a level, the machine
shared by other sessions' runs), ms a host frame:

| level | vsyncs a second | game's code | VU1 stage | MRP reader | drawing |
|---|---|---|---|---|---|
| 1 | 45.6 -> 46.8 | 14.1 -> 13.9 | 13.0 -> 13.3 | 21.5 -> 21.2 | 20.2 -> 19.5 |
| 7 | 51.2 -> 51.6 | 14.8 -> 15.4 | 13.3 -> 12.9 | 15.1 -> 16.2 | 13.0 -> 12.7 |
| 12 | 48.9 -> 48.5 | 15.0 -> 13.9 | 13.9 -> 11.4 | 19.7 -> 20.4 | 17.6 -> 17.9 |
| 19 | 53.1 -> 54.7 | 13.8 -> 14.3 | 10.5 -> 11.4 | 18.5 -> 16.8 | 13.2 -> 12.7 |
| 17 | 55.8 -> 52.9 | 12.1 -> 11.8 | 15.6 -> 14.9 | 16.1 -> 17.6 | 11.5 -> 12.9 |

No change beyond the spread. What would move the reader: the tie and moby chunks' primitives (a primitive per group, each with its
state and texture references, made and copied per record); what would move the VU1 stage on level 17: the mobys; what would cut the
tfrags' share everywhere: their pieces' images resident (a record reads only its own piece's data, the view and the constants).


## The second round merged (2026-11-09)

polish d32231b: the four branches' second round -- the collision tests and the local pose native (native-update 3a003c0), the
tfrags straight from the chain, off by default (native-world 1a06b26), the mobys straight from the chain with no VU1 unpacks nor
moby microcode, the shadow meshes' three-joint vertices by the reference (native-mobys 466a779 .. 0c8a6d3), the GS's own targets
drawn again, the front end in scripted runs, the textured rectangle from the game's calls (native-2d 6cc97d5 .. cc49b96).

Checks (an empty memory card, the scripted pad, 5120 x 1440, LOD 100):
- EE memory outside the packet buffers (0x480000 .. 0x540000, 0x640000 .. 0x700000) at vsyncs 3,000 / 3,600 / 3,900: levels 1 and 7
  the same as a712f87's. Level 22: 919 .. 5,908 bytes differ, all in what the reference's skinning writes in the game's place -- the
  skinned positions and colours (0x5ea020.., 0x7aa020..), two V4-8 colour arrays the chain points at (0x8ede88, 0x916df8), the two
  halfwords at 0x1b264c, the skinning's stack. With the game's own skinning everywhere (`RAC2_MRP_MOBY=0 RAC2_MOBY_SKIP=0`) both
  builds are the same but for 5 bytes of the stack at 3,600; `RAC2_MRP_SHADOW=0` does not take the differences away, so the
  reference's records differ from the game's skinning beyond the shadow meshes. a712f87 run twice: the same.
- Pictures (2560 x 720, levels 1, 4, 22 from 3,600 and Aranos from 6,300, every 300): 15 of 16 the same as a712f87's; level 4 at
  4,500 the same as the first round's merge (1e95896), a frame that differed between the earlier builds too.
- The front end (`tools/test/pad_front_end.txt`, Options) and the pause menu and map (`tools/test/pad_pause_map.txt`) against
  `RAC2_MRP_2D=replica`: 2.5 .. 2.7 % and 0.03 .. 0.20 % of the pixels off by more than 8, as docs/mrp-sky-fx-hud.md has them.

Vsyncs a second, host frames 2,401 .. 3,000, the idle machine (load 2 .. 3), a712f87 -> d32231b, and the busiest thread now:

| level | | busiest | level | | busiest |
|---|---|---|---|---|---|
| 1 | 51.3 -> 52.5 | MRP reader | 14 | 91.2 -> 92.1 | GPU |
| 2 | 82.7 -> 88.4 | GPU | 15 | 99.8 -> 100.0 | GPU |
| 3 | 75.7 -> 79.2 | GPU | 16 | 75.5 -> 77.6 | GPU |
| 4 | 67.4 -> 68.5 | GPU | 17 | 68.1 -> 74.8 | GPU |
| 5 | 93.3 -> 89.4 | GPU | 19 | 58.6 -> 66.2 | GPU |
| 6 | 86.7 -> 87.5 | GPU | 20 | 80.7 -> 90.7 | GPU |
| 7 | 64.5 -> 62.8 | GPU | 21 | 70.1 -> 80.2 | VU1 stage |
| 8 | 99.3 -> 100.0 | GPU | 22 | 62.0 -> 67.6 | GPU |
| 9 | 75.7 -> 78.6 | game | 23 | 83.4 -> 96.6 | GPU |
| 10 | 103.2 -> 103.3 | GPU | 24 | 108.7 -> 111.3 | GPU |
| 11 | 64.5 -> 64.7 | GPU | 25 | 143.9 -> 147.0 | GPU |
| 12 | 60.6 -> 57.7 | MRP reader | 26 | 81.6 -> 90.6 | GPU |
| 13 | 73.1 -> 74.6 | GPU | | | |

The VU1 stage is no longer the bound on level 17, the MRP reader no longer on 7 and 19; the 1 % lows rose on most levels (level 22
39.5 -> 52.9, 19 35.8 -> 47.9). Levels 1 and 12 are still the MRP reader's (`Gs::tie_draw`, the ties' and mobys' primitives).

## The moby clipping chunks from the chain (2026-11-10)

On level 21 the VU1 stage bound the frame, and the moby program's clipping start 0x00a was most of it: 190 starts a vsync, the
chunks the native draw does not draw (the mobys' shadow meshes, at 0x00a near the camera) handed back to VU1 and drawn by the generated
0x00a. They are now drawn from the chain's vertices by the walk, as 0x00a draws them (docs/mrp-frame.md, "The clipping chunks from the
chain"; `RAC2_MRP_MOBYS_CLIP_DIRECT=0`: as before).

Level 21, 5120 x 1440 at 32:9, the scripted pad, an empty memory card, polish b054b6c against this, run after run:

| | polish | this |
|---|---|---|
| the moby program on VU1 (`RAC2_PASS_STATS=2400`, ms a vsync) | 4.63 | 1.36 |
| its starts a vsync / its primitives a vsync | 189 / 10,605 | 113 / 847 |
| VU1 in all (`RAC2_PASS_STATS`, ms a vsync) | 7.54 | 4.91 |
| the VU1 stage (profiler, ms a host frame, four runs) | 14.0 | 11.9 |
| the MRP reader (profiler) | 13.8 | 11.3 |
| the game's code (profiler; the two pairs run alone) | 10.4 / 9.8 | 9.8 / 9.7 |

The chunks handed to VU1 at 0x00a (`RAC2_MRP_MOBYS_DIRECT_WHY=1`, to vsync 3,600; level 22 3,900): level 21 102,188 -> 0, level 22
36,186 -> 0, level 7 15,198 -> 260, level 1 31,039 -> 13,592 -- the ones left have a winding 0x00a culls back faces with, which the
native draw does not do (the next step for level 1).

## The world off VU1 (2026-11-10)

docs/mrp-world.md, "The world off VU1" (`RAC2_MRP_WORLD_RESIDENT`, 3 by default, 0 the path before): the known tie and shrub classes'
blocks taken whole by the walk (no class unpack or class start on VU1: per frame only the instances' records, the templates the GPU's
already), the tfrag records made by the walk lean (no `tfrag_after`, nothing of the pieces' memory handed on). Polish b054b6c against it,
two interleaved runs a level, the shared machine, the VU1 stage's ms a frame and the world's programs' VU1 ms a vsync:

| level | VU1 stage | shrubs | ties | tfrags | the game's thread |
|---|---|---|---|---|---|
| 1 | 10.67 -> 7.56 | 1.40 -> 0.15 | 0.92 -> 0.08 | 0.11 -> 0.00 | 13.20 -> 13.11 |
| 7 | 11.35 -> 9.07 | 0.88 -> 0.04 | 2.18 -> 1.37 | 0.09 -> 0.00 | 14.25 -> 14.55 |
| 21 | 14.64 -> 9.98 | 0.29 -> 0.01 | 0.72 -> 0.18 | 1.77 -> 0.00 | 10.04 -> 11.05 |
| 4 | 11.46 -> 8.41 | 1.02 -> 0.08 | 2.96 -> 1.93 | 0.12 -> 0.00 | 13.72 -> 13.54 |
| 22 | 8.31 -> 6.79 | 1.15 -> 0.01 | 1.32 -> 1.19 | 0.05 -> 0.00 | 11.00 -> 10.56 |

Level 21, the VU1 stage's in the idle sweep above, 64.0 -> 67.5 vsyncs a second on the shared machine; the others are bound by the MRP
reader or the GPU and moved with the machine. Pictures (levels 1, 4, 7, 21, 22) and the EE's memory (1, 7) the same as polish's.

Then the near-camera variants (bit 4, the default 7): world_tie_chain_b's ties (736ffd33c9602310) and the near shrubs (202c265b05300479)
drawn as the plain programs' records, their clip-space rows turned to the GS's by the programs' viewport, the GPU clipping them. VU1 ms a
vsync, polish -> this: level 1 736ffd33 0.81 -> 0.11, 202c265b 0.98 -> 0.39, the VU1 stage 10.49 -> 6.34 ms a frame; level 7 1.35 ->
0.27, 0.48 -> 0.00, 11.51 -> 7.56; level 4 1.08 -> 1.02, 0.17 -> 0.15, 13.32 -> 8.87. The tfrags' clipping program (2a1b011291666a63,
0.08 .. 0.34 ms) is still VU1's. The pictures differ on the nearest objects only (docs/mrp-world.md).

## The third round merged (2026-11-10)

Polish 59c85ce: the mobys' clipping chunks from the chain (`RAC2_MRP_MOBYS_CLIP_DIRECT`), the world off VU1 with its near-camera
variants (`RAC2_MRP_WORLD_RESIDENT`, 7 by default), the particles from their records (`RAC2_MRP_FX_PARTICLES`).

Checks, against polish b054b6c (round 2):
- EE memory on levels 1, 7, 22 at vsyncs 3,000, 3,600, 3,900: the same (outside the packet buffers).
- Pictures (levels 1, 4, 22 every 300 vsyncs from 3,600, Aranos from 6,300, 2560 x 720): Aranos the same; levels 1, 4, 22
  0 .. 13 % of the pixels off, 0 .. 0.27 % by more than 8 -- level 22 at 3,600 67 % off by 1, the camera against a tie wall. With
  `RAC2_MRP_WORLD_RESIDENT=3` (the near-camera variants off) all 12 the same byte for byte: the differences are the GPU's clipping of
  the nearest ties and shrubs, nothing else.

Vsyncs a second, host frames 2,401 .. 3,000, 5120 x 1440, the two builds run back to back per level on a **busy** machine (load 7 .. 11,
RAC1 builds alongside: the absolute numbers are lower than the idle sweep above; compare the pairs only):

| level | round 2 -> 3 | busiest (3) | level | round 2 -> 3 | busiest (3) |
|---|---|---|---|---|---|
| 1 | 36.6 -> 38.0 | MRP reader | 14 | 74.2 -> 61.6 | GPU |
| 2 | 63.3 -> 70.5 | game | 15 | 76.3 -> 87.8 | GPU |
| 3 | 44.8 -> 51.7 | MRP reader | 16 | 58.4 -> 63.4 | GPU |
| 4 | 48.2 -> 51.9 | MRP reader | 17 | 59.4 -> 62.8 | MRP reader |
| 5 | 64.1 -> 78.1 | game | 19 | 53.8 -> 53.8 | GPU |
| 6 | 72.1 -> 73.4 | game | 20 | 76.4 -> 75.4 | GPU |
| 7 | 50.1 -> 57.2 | GPU | 21 | 64.6 -> 71.8 | game |
| 8 | 72.6 -> 78.3 | GPU | 22 | 56.9 -> 53.7 | GPU |
| 9 | 58.6 -> 56.0 | game | 23 | 64.9 -> 78.0 | GPU |
| 10 | 79.9 -> 90.1 | GPU | 24 | 97.3 -> 95.1 | GPU |
| 11 | 58.2 -> 54.7 | GPU | 25 | 122.1 -> 123.8 | GPU |
| 12 | 46.7 -> 49.0 | MRP reader | 26 | 71.8 -> 72.6 | GPU |
| 13 | 61.3 -> 65.0 | GPU | | | |

The VU1 stage is the busiest thread on no level any more (level 21 was its). What binds now: the MRP reader on levels 1, 3, 4, 12, 17,
the game's thread on 2, 5, 6, 9, 21, the GPU on the rest. Single runs on a loaded machine: drops like level 14's are within its noise
(the round-2 sweep's pairs moved by as much).

## The ties and shrubs batched for the MRP reader (2026-11-10)

docs/mrp-world.md, "The ties and shrubs batched for the MRP reader" (`RAC2_MRP_TIE_BATCH`, 1 by default): consecutive records of one
template drawn as one type-9 primitive per group (and run of instances with the same mip levels). Polish 52625d5 -> this, the MRP
reader / the drawing in ms a frame, vsyncs a second: level 1 30.8 / 25.1 -> 13.8 / 11.6, 32.1 -> 59.6; level 12 24.5 / 20.8 -> 14.1 /
13.2, 40.5 -> 57.6; level 4 (two pairs) 17.1 / 17.0 -> 14.9 / 12.7, 42.3 -> 45.9 and 19.5 / 20.4 -> 14.2 / 12.4, 46.0 -> 47.4 (the
GPU its bound now); levels 3 and 17, where the ties were little of the reader, within the machine's spread.

## The mobys on the MRP reader (2026-11-10, fourth round)

**Where the reader goes.** `RAC2_PASS_STATS` now has a line per kind of record the GS stage turns into primitives (`Gs::tie_draw`),
whatever program tag they carry (`moby_put` stamps a moby's record with the program VU1 ran last, so the per-program rows put most of them
under the shrubs'). Polish 52625d5, vsyncs 2,400 .. 3,010, ms a vsync:

| level | the MRP reader | the mobys' records | the ties' and shrubs' |
|---|---|---|---|
| 1 | 14.95 | 1.06 (330 records, 447 groups) | 10.70 (15,513 records, 17,571 groups) |
| 12 | 13.00 | 1.84 (477, 770) | 8.55 (11,952, 14,959) |
| 17 | 11.48 | 5.09 (1,216, 2,129) | 3.77 (4,867, 6,813) |

A moby's group cost the reader four times a tie's (2.4 against 0.55 us on level 17): `moby_group_q` -- the mip levels a group may pick,
by its vertices' |Q|, every occurrence of the chunk through the rows -- was about a quarter of the reader there (`RAC2_SAMPLE_PROF`,
`RAC2_SAMPLE_THREAD="MRP reader"`, `RAC2_SAMPLE_CLOCK=cpu`).

**The groups' |Q| where the record is handed on.** `moby_put` (the VU1 stage's thread) works out every group's bounds once a record
(`moby_groups_q`, the same arithmetic) into `TieDraw::group_q`, for a template a group of which can be mipmapped (`moby_native_fill`'s
rule); `moby_group_q` reads them. `RAC2_MRP_MOBY_GROUP_Q=0`: on the GS stage, as before. The mobys' records on the reader
(`RAC2_PASS_STATS`): level 1 1.06 -> 0.35 ms, level 12 1.84 -> 0.64, level 17 5.48 -> 1.49 (the reader 12.41 -> 8.25 there). The
work moved to the VU1 stage, which has room: level 17 (one pair, the profiler, ms a host frame) the reader 16.2 -> 13.0, the VU1
stage 6.7 -> 11.2, 57.5 -> 66.6 vsyncs a second; levels 1 and 12 within the machine's spread in single pairs (the per-kind lines above
are the measure there). Pictures every 300 vsyncs from 600 (levels 1, 4, 7, 12, 17, 21 to 3,600, 22 to 3,900) the same as polish's
but level 7 at 3,600: 50 pixels, which two runs of polish's own binary differ by as well. EE memory on levels 1 and 7 (3,000, 3,600)
the same.

**What one record a moby still needs** (not done: at most the 0.35 / 0.64 ms above on levels 1 and 12, the rest is the ties'). Per group
the reader still writes the template's A+D list into the replica's registers, makes the group's state (`fill_state`), looks up its
texture and mip levels, and hands the drawing thread a primitive (`note_target`, `note_reread`, the item's copy). One record a moby would
take: a primitive kind carrying every group of a chunk (or of the moby) with its state and textures, made once; the drawing thread's
`tie_record` / references loop over the groups from it; the replica's registers left as the last group's writes leave them (the EE's
GIF data after the moby reads them). The GPU side is there already: the template's references and the record's instance data
(`tie_main.glsl`) are resident per template and per record.

**The clipping chunks 0x00a culls back faces in** (B+657.x 0 or 2: level 1 13,592 to vsync 3,600, still the generated 0x00a). Not done.
A check mode (the generated 0x00a's packets, as `vu1.cpp`'s kick tap hands them to the GS, against a rule per triangle of the
template's plan) showed, level 1 to vsync 2,400:
- winding -2 chunks too: 0x00a leaves 127,408 of 611,125 strip triangles undrawn (ADC) that 0x00e's template draws -- every one with a
  vertex outside about the screen (2,433 of 2,447 on level 21's sample; no drawn triangle has one). Drawing them changes no picture
  (the round-3 chunks are drawn so). Where 0x00a sets their ADC is not found: the generated port's counters put the ADC adds of
  0x00a's fast path (0x08f, 0x0a1, 0x0b3, 0x0c5) at 0 and its clipper's (0x1cf ..) at about 4,000 on level 21, against far more
  triangles; the B+650 box (CLIP) leaves those vertices inside (a guard band of about +-1,200 pixels);
- winding 0 chunks: 58,876 of 79,370 undrawn; the screen-area sign against `vi10` with the strip's parity agrees on 57,696 (73 %),
  the rest mixed with the off-screen ones above.
The rule needs those two separated first (where the off-screen triangles' ADC comes from), then the parity per processing slot (the
kicks' two copies, the A+D list entries that flip `vi10`). The check code is kept outside the branch.

## The GPU's frame at 5120 x 1440 (2026-11-10)

At the user's settings (`RAC2_MRP_OUTPUT=5120x1440`, `RAC2_ASPECT=3.5556`, `RAC2_LOD=100`, `RAC2_AO=2`) the GPU binds most levels.
Where its time goes, by `RAC2_GPU_PASSES` (Vulkan timestamps, `vk_gpu_timer.h` `GpuPassTimer`), which now gives the ambient occlusion's
passes a segment each (its pyramid, the occlusion, the blur across and down, the upsample: they were inside "outside an instance").
Vsyncs 4,201 .. 5,400 of the scripted run, the base (polish 52625d5 with the passes' marks) and this branch run back to back per level,
ms a vsync:

| pass | level 11 | level 14 | level 22 | level 24 | level 1 | level 7 |
|---|---|---|---|---|---|---|
| the world's ties and shrubs | 3.46 -> 3.63 | 0.43 -> 0.46 | 3.55 -> 3.84 | 0.69 -> 0.75 | 4.94 -> 4.55 | 2.24 -> 2.16 |
| the tfrags | 0.23 -> 0.23 | 0.75 -> 0.78 | 0.66 -> 0.65 | 0.18 -> 0.20 | 0.58 -> 0.58 | 0.37 -> 0.36 |
| the mobys | 1.04 -> 1.04 | 1.20 -> 1.21 | 0.82 -> 0.84 | 0.71 -> 0.72 | 0.98 -> 0.94 | 0.74 -> 0.73 |
| the sky | 1.13 -> 1.11 | 1.39 -> 1.37 | 2.19 -> 2.06 | 1.47 -> 1.50 | 0.67 -> 0.64 | 1.25 -> 1.21 |
| **the ambient occlusion (MXAO 1/2)** | **2.35 -> 1.89** | **2.23 -> 1.72** | **2.47 -> 2.08** | **2.21 -> 1.86** | **2.45 -> 1.98** | **2.37 -> 1.76** |
| the EE's 3D (the game's full-screen passes, the water, the Z clears) | 2.39 -> 2.34 | 2.08 -> 2.06 | 1.78 -> 1.81 | 2.07 -> 2.04 | 2.49 -> 2.32 | 2.06 -> 1.99 |
| the EE's sprites on the 3D | 0.01 -> 0.01 | 0.16 -> 0.16 | 0.81 -> 0.83 | 0.04 -> 0.04 | 0.05 -> 0.05 | 0.03 -> 0.03 |
| the effects, the other VU1 programs' | 0.57 -> 0.59 | 0.73 -> 0.75 | 0.21 -> 0.22 | 1.06 -> 1.15 | 0.99 -> 0.97 | 0.33 -> 0.32 |
| the replica's targets | 0.00 -> 0.00 | 0.00 -> 0.00 | 0.45 -> 0.47 | 0.00 -> 0.00 | 0.00 -> 0.00 | 0.00 -> 0.00 |
| the 2D target (the 3D copied onto it, then the HUD) | 0.71 -> 0.66 | 0.70 -> 0.68 | 0.77 -> 0.71 | 0.72 -> 0.69 | 0.76 -> 0.70 | 0.76 -> 0.68 |
| the 3D's copy for its own reads | 0.63 -> 0.61 | 0.57 -> 0.57 | 0.62 -> 0.63 | 0.57 -> 0.56 | 0.65 -> 0.60 | 0.59 -> 0.57 |
| the picture shown (its copy) | 0.61 -> 0.60 | 0.54 -> 0.55 | 0.58 -> 0.59 | 0.55 -> 0.56 | 0.63 -> 0.58 | 0.59 -> 0.57 |
| the rest outside an instance | 0.02 -> 0.02 | 0.02 -> 0.02 | 0.30 -> 0.33 | 0.02 -> 0.02 | 0.02 -> 0.02 | 0.02 -> 0.02 |
| **all** | 13.14 -> 12.74 | 10.81 -> 10.33 | 15.24 -> 15.06 | 10.29 -> 10.09 | 15.22 -> 13.93 | 11.38 -> 10.41 |

The machine was shared: rac1-native and rac3-native ran beside these runs on the same GPU, outside the runs' lock. The passes' times
move by 0.1 .. 0.3 ms between the two runs of a pair where nothing changed (the world's ties); only the ambient occlusion's change is
the code's, and it is the same on every level. The vsyncs a second of those runs (28 .. 51) say more about the other programs than
about these; on the quieter machine earlier the same day the base ran levels 11, 14, 22, 24 at 64 .. 67, 74 .. 82, 57 .. 62, 69 .. 88
vsyncs a second, the GPU 10.3 .. 15.6 ms a vsync. The GPU is the bottleneck there: 0.4 .. 0.6 ms less of 10 .. 15 is 3 .. 5 % more
vsyncs a second where it binds. The window's own pass (the picture onto the swapchain with FXAA, the UI) is not in these runs
(headless): its time is the profiler's "GPU: the window" in `rac2-native` with `RAC2_PROFILER_DUMP`.

**What every level pays**, whatever it draws, about 6.5 ms of the 10 .. 15: the ambient occlusion (2.2 .. 2.5 before), the game's
full-screen passes over its 3D (1.8 .. 2.5: the frame's clear, an alpha written over all of it, the DATE darkening, a copy of the 3D
onto itself stretched 416 rows onto 415 -- sprites 32 GS pixels wide, each a full-screen pass at 7.4 million pixels), the 3D's copy for
that last pass (0.6), the 3D copied onto the display's buffer (0.7), the picture shown copied for the window (0.6). Then the world
(ties and shrubs up to 4.9 on level 1), the sky (0.7 .. 2.2, its shells 2.5 .. 5.3 fragments a pixel), the mobys (0.7 .. 1.2).

**The cut: the ambient occlusion's blur at its own size** (docs/mrp-ao.md; `RAC2_AO_BLUR_FULL=1` as before). Its two passes ran at
the target's size, each reading the depth 9 times a pixel: 1.3 of its 2.4 ms. Now the occlusion's pass writes the pixel's distance
beside the occlusion (RG16F), the blur's two passes run at the occlusion's size reading only that, and one upsample multiplies the
target. Level 22 with the two by turns in one run (`RAC2_AO_BLUR_FULL=2`): 1.34 -> 0.90 ms an application; the series above, 0.35 ..
0.61 ms a vsync on every level. The pictures (levels 1, 7, 11, 14, 22, 24, vsyncs 4,200 .. 5,400 every 300, 30 pictures): 0 .. 0.12 %
of the pixels off by more than 8 (max 44), all of them a line 1 .. 3 pixels wide along silhouettes where the occlusion's darkening
meets a nearer surface: the half-size texels straddle the edge and the upsample's weights, from the distances at those texels, not
at each of the target's pixels, place the edge of the darkening a pixel or two apart. Elsewhere 3 .. 27 % of the pixels off by 1 or
2 (0 .. 1.9 % by more than 2): the reach down 8 of the target's rows, as across, not 4, and the distances in 16 bits. `RAC2_AO_BLUR_FULL=1`: the pictures before's, byte for byte.

Looked at, not kept:
- **The 3D's copy for its own reads** (0.6 ms): one copy of the whole 3D a vsync, for the game's pass that copies the 3D onto itself
  416 rows onto 415. The pass reads other rows than its own pixel's, so the target cannot be read in place; the copy is needed.
- **A texture that cannot change what is written** (alpha 0 modulated, the blend's C that alpha): drawn untextured it would skip the
  copy. It caught only faded glows on level 22, not that pass (its blending off: the texture is what it writes). Not kept.
- **The ambient occlusion's multiply skipped where the occlusion is 1** (no read nor write of those pixels): the same 0.74 ms, by
  turns in one run. The pass is bound by its reads, not by its writes. Not kept.
- **The picture shown without its copy** (0.6 ms on every level): the 2D target's image handed to the window and a ring image put in
  its place, cleared at its next first draw as now. The target is 1,646 rows to the picture's 1,440, so the window (Vulkan and Metal)
  and the picture dumps would sample a part of the image. Left for later.
- **The sky and the world's overdraw**: the earlier section ("The overdraw") still holds; the world's renderer is the other sessions'.

## The game's thread on levels 2, 5, 9, 21: the update's VU0 code native (2026-11-10)

On the levels where the game's thread is the busiest (above), its own CPU (`RAC2_SAMPLE_CLOCK=cpu`, vsyncs 4,300 .. 5,410) is
4.9 .. 5.4 ms a vsync: the frame's drawing 47 .. 60 % (render_frame), the DMA end handler's transport 13 .. 38 % (dma_send; on
level 5 most of it runtime/mrp's tfrag_direct_tag and world_direct_chain, about 3 % of the thread vectors resized and
zero-filled), the update 10 .. 24 %. (The profiler's "busy" for that thread, 9 .. 12 ms, is wall time: the thread is preempted on
the loaded machine.) The update's hottest generated code was VU0 code: the angle program's Euler rows (0.7 .. 3.1 % of the
thread), the engine's small VU0 helpers (vector length, add, sub, scale, matrix times vector, matrix product, atan2: 2.4 .. 5.9 %,
the drawing's calls included), the capsule test. docs/native-update.md, "Fourth round": the angle program on four lanes, the
capsule and 21 helpers native (proved against the generated code call by call; EE memory and pictures the same as polish's on
levels 1, 7, 21 at 3,000 / 3,600 / 3,900, EE memory on levels 2 and 5 at 4,600 / 5,000).

Back to back, polish 52625d5 -> this branch (5120 x 1440, the scripted run; the machine loaded):

| | level 2 | level 5 | level 9 | level 21 |
|---|---|---|---|---|
| the game thread's CPU, ms a vsync | 5.39 -> 5.49 | 5.26 -> 5.15 | 5.33 -> 4.74 | 5.50 -> 5.80 |
| of it the ported code (euler rows, helpers, capsule) | 0.364 -> 0.277 | 0.386 -> 0.266 | 0.264 -> 0.172 | 0.120 -> 0.102 |
| the update driver | 1.322 -> 1.222 | 0.527 -> 0.430 | 1.045 -> 0.915 | 0.792 -> 0.852 |
| the game thread busy (profiler, ms a host frame), 4,801 .. 5,400 | 11.0 -> 10.4 | 11.5 -> 11.5 | 10.6 -> 9.3 | 12.1 -> 12.6 |
| vsyncs a second, 4,201 .. 4,800 | 75.9 -> 74.7 | 65.1 -> 77.2 | 66.5 -> 75.7 | 54.7 -> 56.2 |
| vsyncs a second, 4,801 .. 5,400 | 74.2 -> 85.4 | 65.8 -> 73.2 | 56.2 -> 78.3 | 47.3 -> 49.3 |

The ported code is 0.09 .. 0.12 ms a vsync cheaper on levels 2, 5, 9 (2 % of the thread); the totals and the vsyncs a second move
more than that between the two runs of a pair (the untouched dma_send by up to 13 %): within the load's noise. What is left of the
thread is the drawing's: the next cuts there are the MRP's (moby_skin_all 12 .. 20 %, the DMA end transport, world_tie_lighting
with VU0's micro program interpreted under it on level 2).

## The fourth round merged (2026-11-10)

Polish c0a4c05: the ties and shrubs batched for the MRP reader (`RAC2_MRP_TIE_BATCH`), the mobys' groups' |Q| on the VU1 stage
(`RAC2_MRP_MOBY_GROUP_Q`), the ambient occlusion's blur at the occlusion's size (`RAC2_AO_BLUR_FULL=1`: as before), the update's VU0
code native (capsule_collide_v and the rest: `RAC2_GENERATED=<name>`).

Checks, against polish 52625d5 (round 3):
- EE memory on levels 1, 7, 22 at vsyncs 3,000, 3,600, 3,900: the same.
- Pictures (levels 1, 4, 22 every 300 vsyncs from 3,600, Aranos from 6,300, 2560 x 720): 0.6 .. 29 % of the pixels off, 0 .. 0.16 %
  by more than 8 -- the ambient occlusion's blur, faint and everywhere. With `RAC2_AO_BLUR_FULL=1 RAC2_MRP_TIE_BATCH=0` all 15 the
  same byte for byte; with the blur alone back (`RAC2_AO_BLUR_FULL=1`) 0 .. 0.03 % off (the batches' order of groups).

Vsyncs a second, host frames 2,401 .. 3,000, 5120 x 1440, the two builds back to back per level, the machine busy (load 3 .. 10):

| level | round 3 -> 4 | busiest (4) | level | round 3 -> 4 | busiest (4) |
|---|---|---|---|---|---|
| 1 | 42.2 -> 67.1 | GPU | 14 | 69.4 -> 72.9 | GPU |
| 2 | 77.0 -> 80.7 | game | 15 | 97.3 -> 102.2 | GPU |
| 3 | 62.8 -> 62.9 | game | 16 | 67.6 -> 72.9 | GPU |
| 4 | 56.0 -> 55.2 | GPU | 17 | 69.1 -> 57.8 | game |
| 5 | 85.9 -> 69.2 | GPU | 19 | 53.6 -> 69.8 | GPU |
| 6 | 53.3 -> 86.5 | GPU | 20 | 89.4 -> 74.0 | GPU |
| 7 | 45.3 -> 56.0 | game | 21 | 80.8 -> 67.7 | GPU |
| 8 | 72.6 -> 96.4 | GPU | 22 | 42.9 -> 42.4 | GPU |
| 9 | 60.2 -> 65.2 | game | 23 | 81.7 -> 88.0 | GPU |
| 10 | 67.0 -> 89.3 | GPU | 24 | 105.1 -> 100.3 | GPU |
| 11 | 37.4 -> 38.3 | GPU | 25 | 135.4 -> 154.4 | GPU |
| 12 | 45.0 -> 44.1 | game | 26 | 81.7 -> 65.4 | game |
| 13 | 53.9 -> 79.0 | GPU | | | |

The MRP reader is the busiest thread on no level any more (level 1: 42 -> 67). Single runs on a busy machine move by 15 .. 20 % either
way (level 5's round-3 run was 78 in the round-3 sweep, 86 here); the drops on 5, 17, 20, 21, 26 want an idle sweep before they are
read as anything. What binds now: the GPU on most levels, the game's thread on 2, 3, 7, 9, 12, 17, 26.

## The world's walk and the ties' lighting on the game's thread (2026-11-10, fifth round)

docs/mrp-world.md, "The world's walk on the game's thread": `RAC2_MRP_WALK_FAST` (3; 0 as before) -- the walk's per-block lookups in one
flat table, the instances' tags read once, the records written straight into the VU1 stage's batch (the stages' batches no longer
zero-filled), the lean tfrag walk's unpacks and records moved to the VU1 stage; and world_tie_lighting's VU0 micro program native on
four lanes (`src/game/ovl/world_tie_light.cpp`, `RAC2_GENERATED=world_tie_light` for VU0's). The game thread's CPU a vsync (samples of its
own CPU time, 2,400 .. 3,010): level 2 5.90 -> 5.79 ms, 3 6.80 -> 6.44, 5 5.08 -> 4.25, 7 6.44 -> 6.09, 12 6.58 -> 6.22; of it the DMA end
handler (`dma_send`) 1.73 -> 1.36, 2.25 -> 1.89, 1.90 -> 1.34, 2.13 -> 1.85, 2.50 -> 2.10. Vsyncs a second on the loaded machine: level 7
up in both pairs (62 -> 68 .. 70), 2, 5, 12 within the noise, 3 down in both (77 -> 71 .. 72; its CPU time down, its wall time up). EE
memory (levels 1, 7, 22) the same; pictures the same but one of level 5's (by 1 on 0.9 % of a cutscene's pixels: the VU1 stage's batch
cuts). What is left of `world_direct_chain` (0.5 .. 1.2 ms; level 5's lines): the class table's one probe a block (a miss of the cache, 3.9 %
of the thread), the class data compared with the frame before's (1.8 %), the instances' matrices and colours read from the chain.

## The mobys on the game's thread, one item a moby, the back-face clipping chunks (2026-11-10, fifth round)

**moby_skin_all on the game's thread.** Its own CPU (`RAC2_SAMPLE_PROF`, `RAC2_SAMPLE_THREAD="game (rac2-boot)"`,
`RAC2_SAMPLE_CLOCK=cpu`): level 7, vsyncs 2,000 .. 3,010, 4.9 % of the thread; level 9, vsyncs 4,300 .. 5,410, 4.2 % (the 12 .. 20 %
above is the profiler's wall time). With the skinning skipped the posing is a small part of it: half of it was the host's bookkeeping --
`MobySkip::next` asks `record_parts`, whose `part_of` hashed (FNV, a byte at a time) the whole of every part decoded from EE memory each
frame --, the allocations a record (the moby's copy to mark it skipped, its vectors), and the shadow meshes' reference skinning (the
real work left, about 0.6 % of the thread). The skinning itself is not done for the records the MRP draws, so it has nothing left to
move to the GPU or to workers. `RAC2_MRP_MOBYS_FAST_RECORDS` (0: as before): such a part checked by its bytes (`memcmp` against a copy),
a skipped record's moby marked in place. Level 9: `MobySkip::next` 2.3 -> 1.1 % of the thread, `moby_skin_all` 4.2 -> 3.7 %. EE memory on
levels 1, 7, 22 (3,000, 3,600, 3,900) the same as polish b3b3aac's; pictures (levels 1, 7, 9 to 3,600, 22 to 3,900, every 300 vsyncs)
the same but level 22 at 2,700 in one run (331,123 pixels by at most 6, the ambient occlusion's), which a second run of the same build
did not show. The game thread busy and the vsyncs a second (host frames 3,601 .. 4,200, one pair a level, back to back): level 2 12.4 ->
9.1 ms, 72 -> 103; level 7 9.6 -> 9.2, 92 -> 94; level 9 11.3 -> 11.6, 82 -> 81; level 12 9.4 -> 10.2, 83 -> 83; level 17 10.3 -> 9.4,
84 -> 85 -- the pairs move more than the 0.1 ms saved; the thread's time is elsewhere (render_frame, dma_send).

**One item a moby** (`RAC2_MRP_MOBY_BATCH`, 0: one item a record): `direct_run` gathers a moby's records and hands them on as one stage
item (`Stage::kMobyBatch`), drawn under one lock of the memory. `RAC2_PASS_STATS` (vsyncs 2,400 .. 3,010), the mobys' records on the
reader: level 17 1.39 -> 1.38 ms, level 1 0.33 -> 0.32, level 12 0.51 -> 0.49 -- nothing: the reader's cost is per group (the A+D
list into the replica's registers, the group's state, its texture and mip levels, a primitive handed to the drawing), not per record.
One primitive a moby would have to carry every group's state and textures and have the drawing loop over them (the notes of the
fourth round); with the reader binding no level now (the fourth round's merge) and the mobys 0.3 .. 1.4 ms of it, not done.

**The clipping chunks 0x00a culls back faces in** (level 1 13,592 to vsync 3,600: still the generated 0x00a). The check mode (kept
outside the branch: the generated 0x00a's packets as the kick tap hands them to the GS, against a rule per triangle of the template's
plan, x and y checked equal slot by slot: every one of 690,495 triangles), level 1 to vsync 2,400, winding 0 chunks (79,370
triangles; their meshes are triangles each its own strip):
- in the chunk's first packet (before the first kick, its first A+D list) 0x00a's rule is the screen area's sign against `vi10` (0)
  with the processing slot's parity: 95.6 % of the triangles agree, the others tiny (|area| 0.1 .. 2 pixels: the products' rounding,
  to be done with VU1's operations);
- after it 0x00a leaves out 94.8 % (second packet) and 100 % (third) of the triangles, whatever their sign: neither `vi10` 0 nor 2 nor
  either parity explains it (about 50 %). The A+D list entries flip `vi10` (0x0fc .. 0x0fe), but what culls everything there is
  something else -- the status flag `fsand` reads after the kick's and the list's paths, whose stalls change which FMAC result it sees, is
  the lead. A native rule needs that cycle timing worked out (the generated port's `status_ring` / `rc*` bookkeeping in those paths);
- winding -2 chunks: 20 % left out in every packet; drawn natively since round 3 with the pictures the same.
Not done: an exact rule needs the pipeline's timing of that status flag, not a sign and a parity.

## The game's full-screen passes and the copies (2026-11-10, round 5)

What every frame of a level does, after its 3D (one vsync of level 11, every primitive traced in order; the same on levels 1, 7, 14,
22, 24):
1. the last frame's 3D copied onto the display's buffer: 16 sprites 32 GS pixels wide, 416 rows onto 448, tinted (its vertices'
   colour 176, 240, 240 modulating the texels);
2. the 3D's clear: 16 untextured sprites, its colour (54, 42, 54) and Z, every pixel;
3. the sky, the world, the mobys, the effects;
4. its alpha 127 everywhere: 16 sprites blended to the frame's own colour (C FIX 0), writing only their alpha in effect;
5. the shadows' volumes: triangles writing the alpha alone (the frame's colour masked), 130 for their front faces and 127 for their
   back faces, modulated by the alpha already there, so a pixel inside a shadow's volume ends at 128 or above;
6. the darkening: 16 untextured sprites with DATE on the alpha's top bit 1, the colour times 0.75 (C FIX 0x20);
7. the 3D copied onto itself, 416 rows onto 415, decal (texel and alpha the texture's), the alpha test NEVER with AFAIL FB_ONLY;
8. the HUD's few 3D pieces (the glows), then the next vsync's 1.

`RAC2_GPU_PASSES` gives those sprites kinds of their own ("EE full-screen": untextured, blended, DATE, textured: a sprite the frame's
height), and a batch is now timed as its own kind (before, a batch drawn when the next primitive arrived went to the next one's kind:
the self-copy's 1.7 ms were half under "EE, not sprites, blended").

The cuts (the pictures against all four switches off: levels 1, 7, 11, 14, 24 byte for byte the same, vsyncs 4,200 .. 5,400 every 300,
25 pictures at 5120 x 1440; level 22 below):
- **The alpha test NEVER drawn as its failing half only** (`RAC2_MRP_NEVER_HALF=0`: both). A primitive whose texture's alpha range is
  not known -- a frame read as a texture -- was drawn as both halves of AFAIL, the passing one a whole screen of fragments all
  discarded. The self-copy (7.) 1.37 .. 1.55 -> 0.72 .. 0.80 ms.
- **The darkening only where an alpha may be 128 or above** (`RAC2_MRP_DATE_BOX=0`: the whole sprite). Each target keeps a rectangle
  every pixel of which a sprite set to an alpha below 128 (4., per strip, joined) and inside it the rectangles written since with an
  alpha that may not be (5.: up to 32, the two whose box adds the fewest pixels joined). A DATE sprite on the top bit 1 inside the
  first (the pixels a sprite covers: their centres inside it) is drawn only over the second's box with it, not at all where none: 0.30
  .. 0.64 -> 0.01 .. 0.02 ms.
- **The self-copy without the copy** (`RAC2_MRP_SELF_PASS=0`: the copy). The 3D's sprites reading their own target a texel a pixel
  across (U the same as X at both corners), writing every pixel they cover whatever was there (no blending, no channel masked, no
  DATE, the depth test always passing, the alpha test's failing half writing the colour), draw into the target's copy image while
  reading the target: at the pass's first sprite the two swap images, so the reads see the target as it was -- as the copy made for
  the pass's first strip did --, and at its end (any other state, a download, an upload, the vsync) the pixels the strips did not
  cover are copied in from the image they read. Which pixels a sprite covers is known exactly: their centres from (x + 0.5) times the
  scale (`gs_vert.glsl`) up to the far edge's, no centre within 0.001 of an edge or the pass is not taken. At 5120 x 1440 the strips
  cover columns 5 .. 5,119 and rows 2 .. 1,437: the border copied is 5 columns and 4 rows. The whole target's copy, 0.4 .. 0.6 ms, gone
  (level 22 keeps one: an effect's triangles read the 3D too). An MRP target's copy image is now an MrpTarget image when it is as large
  as the target (the 3D's and the 2D's are: 5120 x 1,773).
  **Level 22 changes, for the better**: 0.01 .. 0.9 % of the pixels, up to 255 -- a red light's glow on the wall above it. The glow is
  an effect drawn onto the 3D from a smaller buffer (the 3D copied into block 3160 and drawn back, `fx`) just before the self-copy.
  The copy the self-copy read before missed it (stale where the glow was drawn), so the self-copy wrote the 3D back without it; reading
  the target itself, the glow stays. The GS replica (`RAC2_RENDERER=replica`, the same vsync) shows the glow.
- **The picture shown without its copy** (`RAC2_MRP_PRESENT_VIEW=0`: copied). When the MRP's 2D target holds the picture at its place
  and width, its image itself is published (`GsCore::present_view`): the target takes the image of the next of a ring of 3 holders --
  published 3 pictures ago, as a copy would overwrite it now -- at its next draw, which clears it as before; until then the target and
  the picture share its image (the game may read its picture back: an upload into it first copies the picture into the image it
  takes). The image is the target's
  height (1,646 rows to the picture's 1,440): `GpuPicture::v1` is the picture's share, the window's `picture.vert` maps the quad to
  those rows and `picture.frag` keeps every sample (FXAA's, the supersampling's) above the last row's centre, as an image of the
  picture's height would clamp them; the picture dumps write the top rows. Only on Vulkan (`GsCaps::present_view`); Metal copies, as
  before. 0.55 .. 0.62 -> 0.01 ms. In the window (3440 x 1440, the front end), the swapchain's image the same byte for byte with and
  without it.

Looked at, not kept: the blended alpha pass (4.) drawn with the colour masked and no blending (a blend whose colour is Cd whatever the
source): 0.38 -> 0.37 ms, nothing.

Times, all four switches off -> on (the same build back to back per level, vsyncs 4,201 .. 5,400, `RAC2_GPU_PASSES`, ms a vsync; the
GPU and the vsyncs a second the profiler's, host frames 4,201 .. 5,400, 5120 x 1440 headless; the machine shared, load 6 .. 9: pairs
compare, absolute vsyncs a second do not):

| pass | level 11 | level 14 | level 22 | level 24 | level 1 | level 7 |
|---|---|---|---|---|---|---|
| the world's ties and shrubs | 3.26 -> 3.06 | 0.43 -> 0.44 | 4.18 -> 3.77 | 0.87 -> 0.70 | 3.36 -> 3.38 | 2.29 -> 2.18 |
| the tfrags | 0.12 -> 0.12 | 0.56 -> 0.57 | 0.27 -> 0.26 | 0.09 -> 0.08 | 0.40 -> 0.42 | 0.26 -> 0.25 |
| the mobys | 0.53 -> 0.57 | 0.70 -> 0.70 | 0.57 -> 0.54 | 0.22 -> 0.24 | 0.41 -> 0.47 | 0.32 -> 0.37 |
| the sky | 0.82 -> 0.86 | 1.22 -> 1.33 | 2.00 -> 2.29 | 1.40 -> 1.25 | 0.35 -> 0.38 | 0.94 -> 0.94 |
| the ambient occlusion | 1.96 -> 1.97 | 1.73 -> 1.83 | 2.16 -> 2.08 | 1.96 -> 1.83 | 1.95 -> 2.06 | 1.77 -> 1.86 |
| full-screen: the clear (2.) | 0.48 -> 0.47 | 0.42 -> 0.42 | 0.53 -> 0.46 | 0.45 -> 0.39 | 0.46 -> 0.47 | 0.43 -> 0.43 |
| full-screen: the alpha (4.) | 0.38 -> 0.39 | 0.26 -> 0.28 | 0.57 -> 0.57 | 0.27 -> 0.26 | 0.33 -> 0.34 | 0.24 -> 0.24 |
| full-screen: the darkening (6.) | 0.55 -> 0.01 | 0.53 -> 0.02 | 0.30 -> 0.01 | 0.64 -> 0.01 | 0.54 -> 0.02 | 0.43 -> 0.01 |
| full-screen: the self-copy (7.) | 1.54 -> 0.80 | 1.40 -> 0.74 | 1.50 -> 0.79 | 1.55 -> 0.74 | 1.43 -> 0.79 | 1.37 -> 0.72 |
| the EE's 3D, the rest | 0.23 -> 0.13 | 0.28 -> 0.20 | 0.26 -> 0.18 | 0.29 -> 0.14 | 0.28 -> 0.16 | 0.14 -> 0.10 |
| the effects, the other VU1 programs' | 0.61 -> 0.59 | 0.73 -> 0.75 | 0.21 -> 0.20 | 1.26 -> 1.08 | 1.12 -> 1.18 | 0.38 -> 0.38 |
| the replica's targets | 0.00 -> 0.00 | 0.00 -> 0.00 | 0.31 -> 0.30 | 0.00 -> 0.00 | 0.00 -> 0.00 | 0.00 -> 0.00 |
| the 2D target: the 3D copied onto it (1.) | 0.80 -> 0.80 | 0.70 -> 0.79 | 0.69 -> 0.75 | 0.82 -> 0.87 | 0.70 -> 0.93 | 0.67 -> 0.76 |
| the 2D target: the HUD | 0.00 -> 0.00 | 0.00 -> 0.00 | 0.00 -> 0.00 | 0.00 -> 0.00 | 0.00 -> 0.00 | 0.01 -> 0.01 |
| the 3D's copy for its own reads | 0.58 -> 0.00 | 0.39 -> 0.00 | 0.58 -> 0.56 | 0.37 -> 0.00 | 0.50 -> 0.00 | 0.43 -> 0.00 |
| the picture shown (its copy) | 0.62 -> 0.01 | 0.55 -> 0.01 | 0.59 -> 0.01 | 0.56 -> 0.01 | 0.58 -> 0.01 | 0.56 -> 0.01 |
| the rest outside an instance | 0.02 -> 0.04 | 0.02 -> 0.04 | 0.35 -> 0.34 | 0.04 -> 0.04 | 0.02 -> 0.05 | 0.02 -> 0.04 |
| **all** | 12.50 -> 9.82 | 9.93 -> 8.12 | 15.07 -> 13.13 | 10.79 -> 7.64 | 12.44 -> 10.64 | 10.28 -> 8.30 |
| GPU, profiler (ms a host frame) | 12.52 -> 9.84 | 9.95 -> 8.14 | 15.08 -> 13.14 | 10.81 -> 7.66 | 12.46 -> 10.67 | 10.30 -> 8.32 |
| vsyncs a second | 50.4 -> 55.6 | 60.1 -> 66.6 | 41.7 -> 50.2 | 49.3 -> 62.1 | 48.3 -> 53.0 | 58.1 -> 64.2 |

The GPU 1.8 .. 3.1 ms a vsync less on every level (the effects' and the world's rows move by 0.1 .. 0.4 between two runs of a pair
where nothing changed). What every level still pays, about 4.5 ms: the ambient occlusion 1.8 .. 2.1, the self-copy's draw 0.7 .. 0.8,
the 3D copied onto the display's buffer 0.75 .. 0.95, the clear 0.4 .. 0.5, the alpha pass 0.25 .. 0.6.

**The window's pass** (`rac2-native`, its GPU time "GPU: the window": the picture onto the swapchain and the UI). No display is
reachable from the sessions' shell here (X reports 0 x 0, Wayland no output), so not at 5120 x 1440 full screen: a 3440 x 1440 window
on X11 (`SDL_VIDEO_DRIVER=x11`, the user's settings copied, `fps_cap=0`), the front end -- the movies play in `rac2-native`
and its pace is the display's, so the scripted pad does not reach a level; the window's pass does not depend on what the picture
shows. Host frames 1 .. 1,200, ms a host frame:

| | the window | the GS |
|---|---|---|
| AA off (the user's), the picture shown as is | 0.32 .. 0.33 | 1.22 .. 1.45 |
| AA off, `RAC2_MRP_PRESENT_VIEW=0` (copied) | 0.44 | 2.65 .. 3.01 |
| FXAA on | 1.07 .. 1.12 | 1.85 .. 2.14 |

At 5120 x 1440 (1.49 times the pixels) about 0.5 ms with AA off, 1.6 with FXAA. The swapchain's image read back (a test build) at
the same host frame with and without `RAC2_MRP_PRESENT_VIEW`: the same byte for byte.

Not done: the sky's overdraw (0.35 .. 2.3 ms, its shells 2.5 .. 5.3 fragments a pixel; "The overdraw" above still holds: drawn first
and blended, nothing culls it without changing the picture), the clear as a clear (its depth the EE's Z through the frame's fit:
the value a draw would write is not known here), the self-copy's draw (0.75 ms: the general shader's path for a frame read as a
texture, its own bilinear).


## The game thread, fifth round (native-update, 2026-11-10)

On polish b3b3aac, for the levels where the game's thread binds (3, 7, 12, 17, 26; 2 and 9 were the fourth round's):
docs/native-update.md, "Fifth round". The sky's and the shadow volumes' VU0 routines native (sky_project, sky_cull,
shadow_project, shadow_clip: `RAC2_GENERATED=draw_vu0`), the VU1 stage's batches grown without a zero fill, the overlay's
fingerprint compared instead of hashed at each FlushCache, the scratchpad's DMA copied in runs. EE memory at 3,000 .. 5,000 and the
pictures the same as polish's on levels 1, 7, 21, 3, 12, 26 and 17 (to 4,500).

The game thread's CPU, ms a vsync (sampled; polish then this build, back to back, the machine loaded by other sessions' runs), and
vsyncs a second:

| level | thread, ms | of it: the four, ms | vsyncs a second (4,801 .. 5,400; 17: 3,601 .. 4,200) |
|---|---|---|---|
| 3 | 8.17 -> 7.93 (6.65 -> 6.33) | 0.173 -> 0.105 (0.156 -> 0.085) | 56.4 -> 57.7 (71.1 -> 75.2) |
| 7 | 5.76 -> 4.33 (the polish run slowed by the load) | 0.195 -> 0.086 | 45.4 -> 91.8 (the load, as the thread's) |
| 12 | 4.90 -> 4.75 (5.36 -> 5.32) | 0.139 -> 0.083 (0.145 -> 0.080) | 85.4 -> 84.4 (79.9 -> 76.8) |
| 17 | 3.50 -> 3.28 | 0.079 -> 0.064 | 121.7 -> 116.3 |
| 26 | 5.76 -> 5.73 | 0.173 -> 0.094 | 86.2 -> 83.9 |

(In brackets the second pair of runs, the stage's final buffer.) What this round's changes save is 0.15 .. 0.25 ms a vsync of a
4 .. 8 ms thread (3 .. 4 %), less than two runs of the same build differ on this machine: the vsyncs a second do not show it. The
rest of the thread is the drawing (the MRP's skinning records, the world's passes and the DMA end handler's MRP transport: the
other sessions') and a flat update of level code, its generated functions each below 1 % (docs/native-update.md, "Where the game
thread's time is now", fifth round, and "Not done").

## The fifth round merged (2026-11-10)

Polish 986ccb1: the world's walk and the ties' lighting cheaper on the game's thread (`RAC2_MRP_WALK_FAST`; the stage batches without
their zero-fill: the world's `NoFill` allocator kept, the update branch's `StageBytes` doing the same left out at the merge), the mobys'
bookkeeping (`RAC2_MRP_MOBYS_FAST_RECORDS`) and one item a moby (`RAC2_MRP_MOBY_BATCH`), the game's full-screen passes and copies
(`RAC2_MRP_NEVER_HALF`, `RAC2_MRP_DATE_BOX`, `RAC2_MRP_SELF_PASS`, `RAC2_MRP_PRESENT_VIEW`), the sky's and shadows' VU0 routines native.

Checks, against polish b3b3aac (round 4): EE memory on levels 1, 7, 22 at 3,000, 3,600, 3,900 the same; the 15 pictures (levels 1,
4, 22, Aranos) the same byte for byte, with the new switches on and with them all off.

Vsyncs a second, host frames 2,401 .. 3,000, 5120 x 1440, back to back per level, the machine quieter than for rounds 3 and 4 (load
3 .. 4):

| level | round 4 -> 5 | busiest (5) | level | round 4 -> 5 | busiest (5) |
|---|---|---|---|---|---|
| 1 | 66.5 -> 66.9 | drawing | 14 | 95.6 -> 116.4 | GPU |
| 2 | 87.5 -> 103.9 | game | 15 | 105.3 -> 134.3 | GPU |
| 3 | 79.7 -> 89.4 | game | 16 | 81.2 -> 102.4 | GPU |
| 4 | 74.2 -> 88.5 | GPU | 17 | 75.5 -> 95.9 | drawing |
| 5 | 102.9 -> 126.2 | GPU | 19 | 67.2 -> 86.9 | GPU |
| 6 | 95.0 -> 109.4 | game | 20 | 88.2 -> 116.5 | GPU |
| 7 | 66.5 -> 74.9 | GPU | 21 | 88.3 -> 110.0 | drawing |
| 8 | 93.7 -> 114.1 | GPU | 22 | 67.5 -> 82.0 | GPU |
| 9 | 70.9 -> 99.2 | game | 23 | 99.0 -> 121.6 | GPU |
| 10 | 108.6 -> 133.9 | GPU | 24 | 116.4 -> 156.3 | GPU |
| 11 | 64.2 -> 84.8 | GPU | 25 | 138.2 -> 201.3 | GPU |
| 12 | 64.0 -> 77.3 | drawing | 26 | 93.7 -> 119.1 | GPU |
| 13 | 78.9 -> 88.5 | GPU | | | |

Every level but 1 is 10 .. 45 % faster; every level now runs above 66 vsyncs a second at 5120 x 1440 on this run. What binds: the GPU on
most, the game's thread on 2, 3, 6, 9, and a new one, the drawing thread (the Vulkan recording), on 1, 12, 17, 21.

## The world's ties and shrubs drawn indexed (2026-11-10, sixth round)

docs/mrp-world.md, "The ties' and shrubs' GPU pass": the pass split on level 4 (vertices 17 %, textures 24 %, AFAIL's second half 16 %,
the alpha test's late depth 10 %; level 1's vertices 31 %, level 22's 5 %), read against a pass of fixed work in the same run because
the GPU's clocks move with the machine's load. `RAC2_MRP_TIE_INDEXED` (the template groups' distinct references once, indexed draws)
and `RAC2_MRP_TIE_VS_FAST` (tie.vert's world vertex without the GS's position): the pass 5 .. 11 % less on levels 1, 4, 7, nothing on
11 and 22; pictures (levels 1, 4, 7, 11, 22) and EE memory (1, 7) the same; the drawing thread's CPU the same.

## The drawing thread (2026-11-10, round 6)

The drawing thread (`GsCore`, the Vulkan recording) bound levels 1, 12, 17 and 21 after round 5. Its samples (`RAC2_SAMPLE_PROF`,
`RAC2_SAMPLE_THREAD=drawing`, `RAC2_SAMPLE_CLOCK=cpu`, from vsync 4,000; level 17 to 4,600), the polish build:

| | level 1 | level 12 | level 17 | level 21 |
|---|---|---|---|---|
| `draw_inner`'s own | 24 % | 28 % | 27 % | 31 % |
| `memcpy` (93 % of it in `tie_record`: the instances' colours into the GPU's buffer) | 23 % | 19 % | 16 % | 13 % |
| `tie_record`'s own | 13 % | 10 % | 5 % | 3 % |

The Vulkan calls themselves are small: `VkGsDevice::draw` (the state already bound skipped, the push constants compared) 0.6 % of
the samples, `vkCmd*` and the driver's `ioctl` under 3 %. What costs is getting each world instance's record ready:
- **the instances' records and colours, cold**: the GS stage writes them on its own thread; the drawing thread's first reads of
  each (its colours' alpha range for the alpha test's halves, then the copy into the instances' buffer) waited for memory. The
  `memcpy` was not the write: non-temporal stores into the write-combined buffer (`copy_wc`) moved the same samples into the copy,
  and a prefetch of the instances ahead took them away.
- **the destination alpha's rectangles** (round 5's `RAC2_MRP_DATE_BOX`): past 32, the pair whose box adds the fewest pixels joined,
  a search over all pairs at every primitive that writes an alpha -- the world's thousands on the 3D, whose rectangle of low alphas
  lives from one frame to the next: 8 % of the thread on level 1.

The cuts (`RAC2_MRP_DRAW_FAST=0`: the code before; the pictures cannot change, none of them decides what is drawn):
- a batch of instances prefetches the record 4 ahead and the colours 2 ahead (`draw_inner`'s batch loop), the alpha range's loop
  the record 8 ahead;
- the colours' alpha range in SSE2 (`col_alpha_range`: 16-bit lanes, four colours a step);
- the copies of 256 bytes or more into the instances' buffer with non-temporal stores (`copy_wc`; one `sfence` before the slot's
  submit);
- a rectangle inside one already kept is not added; past 32 the new one joins its best partner, one pass.

The drawing thread's CPU time (its samples on the thread's own clock, 0.5 ms each, over vsyncs 4,001 .. 5,420 -- level 17 to 4,600 --,
`RAC2_MRP_DRAW_FAST=0` -> on, the same build back to back; the CPU clock does not grow with the other programs' load):

| | level 1 | level 12 | level 17 | level 21 |
|---|---|---|---|---|
| ms a vsync | 6.70 -> 5.61 | 5.62 -> 3.87 | 2.62 -> 2.35 | 5.52 -> 3.37 |

The profiler's wall-clock figures and vsyncs a second, host frames 4,201 .. 5,400 (level 17 3,601 .. 4,200), the same switch, another
series: the machine was loaded (load 6 .. 10, rac1-native, rac3-native and builds beside the runs, the GPU shared), so these move by
more than the change on level 1 -- where every thread, not only the drawing, ran slower in the second run of its pair:

| level | drawing thread (ms a host frame) | vsyncs a second | GPU | game | MRP reader | VU1 stage |
|---|---|---|---|---|---|---|
| 1 | 18.71 -> 18.87 | 49.7 -> 44.3 | 11.38 -> 11.90 | 9.96 -> 11.06 | 9.91 -> 11.17 | 6.39 -> 6.92 |
| 12 | 17.44 -> 13.95 | 49.6 -> 54.6 | 11.10 -> 10.20 | 9.89 -> 9.62 | 9.19 -> 8.19 | 5.79 -> 5.52 |
| 17 | 3.65 -> 3.39 | 136.7 -> 136.2 | 5.88 -> 5.86 | 4.86 -> 4.99 | 3.21 -> 2.78 | 3.55 -> 3.80 |
| 21 | 17.34 -> 14.33 | 52.9 -> 57.3 | 9.20 -> 9.16 | 8.84 -> 8.19 | 7.03 -> 6.94 | 7.18 -> 6.86 |
| 7 | 14.54 -> 12.92 | 57.4 -> 57.0 | 8.93 -> 8.83 | 8.34 -> 8.49 | 6.19 -> 6.09 | 6.09 -> 6.30 |
| 22 | 18.51 -> 16.67 | 44.2 -> 43.5 | 14.40 -> 14.75 | 8.70 -> 8.29 | 8.94 -> 9.36 | 7.59 -> 7.32 |

The pictures: levels 1, 7, 12, 17 (vsyncs 4,200, 4,500), 21 and 22, every 300 vsyncs from 4,200: the same byte for byte.

Not done:
- **The sky's overdraw** (round 5's numbers stand: 0.35 .. 2.3 ms on the GPU, 2.5 .. 5.3 fragments a pixel). Its shells are drawn
  first and blended, and the world's edges blend with them (the ties' ABE, the failing halves without depth): no fragment of a shell
  can be dropped without knowing what the world will cover. Dropping only the shells' fully transparent fragments would not save
  either: the cost is the shader's texture reads (the ambient occlusion's multiply skipped where it changes nothing was measured the
  same, round 4).
- **Recording in parallel**: the Vulkan calls are under 3 % of the thread; the time is the records' preparation, in order.


## The back faces of the clipping chunks, the mobys on the drawing thread (2026-11-10, sixth round)

**0x00a's back faces** (`RAC2_MRP_MOBYS_BACKFACE`, 0: as before, such a chunk handed on to VU1). A clipping chunk whose winding
(B+657.x, `vi10`) is 0 or 2 culls a strip's triangle by the status flag `fsand vi1,2` reads at 0x08a. That flag is visible four cycles
after the FMAC that set it (the generated port's fast form: `c0 + 4 <= c1 ? ss0 : rc3 + 4 <= c1 ? sw3 : ...`), so which result it
is depends on the loop's timing: where nothing stalls, the cross product's `MSUBy` (the screen area's sign); after a kick's or an A+D
list's stalls, another FMAC's (the add of `vf22`). The rule kept per template: once a key, the VU1 stage runs the generated 0x00a twice
on copies of the chunk handed on -- the vertices as they are, and the rows' x negated (every area's sign the other way, no clip flag
changed) -- and keeps a class per triangle of the template's plan: never, always, if the area is negative, if positive; the walk then
takes such a chunk and `direct_run` culls by the class and the area worked out with VU1's roundings (`plan_signs`).
`RAC2_MRP_MOBYS_CULL_CHECK=1` (testing): every such chunk through VU1, its classes checked against the run's.

Not exact, so off by default. The branch at 0x08d (`vi1 != vi10`) skips 0x08f (the ADC bit's add) for a culled triangle, so every cull
moves the next triangles' timing by a cycle, and with it which FMAC's status the next `fsand` reads: the flag's source follows the
vertices through the culls before it, which a class per triangle cannot hold. Checked: level 1 to vsync 3,600, 370,822 triangles,
3,148 differing (in 193 of 13,653 chunks); level 7, 3,915 of 24,346 (257 of 259 chunks). Exact would mean the loop's cycles simulated
per chunk -- the generated program's work. Left on VU1 (the generated 0x00a, `RAC2_MRP_MOBYS_DIRECT_WHY=1`, reason 8): level 1 13,592
chunks to vsync 3,600 (3.8 a vsync), level 7 260 (0.07 a vsync), levels 21 and 22 none.

**The mobys on the drawing thread.** `RAC2_PASS_STATS` now times the records' primitives on the drawing thread by kind (the drawing
side of `[pass] records`): vsyncs 2,400 .. 3,010,

| level | mobys drawing | primitives a vsync | drawing busy | mobys on the reader |
|---|---|---|---|---|
| 1 | 0.80 ms | 372 | 12.45 ms | 0.29 ms |
| 12 | 1.16 | 632 | 12.37 | 0.44 |
| 17 | 2.98 | 1,710 | 10.79 | 1.31 |
| 21 | 1.32 | 596 | 9.49 | 0.53 |

The mobys are 6 .. 28 % of the drawing thread; the rest is the world, the 2D and the passes (the 2D session's). Level 17's drawing
(`RAC2_SAMPLE_PROF`, the drawing thread): `GsCore::tie_record` 18.7 % (two thirds `memcpy`: each record's matrices, colours and
geometry into the frame's instance buffer), `draw_split` 18 %, the recording ~10 %, `VkGsDevice::draw` ~10 %. Its core stats over 60
vsyncs: 287,969 primitives -> 186,707 draws; what breaks a batch, the descriptor set (the texture) 95,811 times, the pipeline 5,400.

Tried, kept out (no gain): the mobys' matrices and the clip-free chunks' geometry uploaded once a moby part and shared by its records
(the shader reading the block's offset from the record's header) -- level 17's pictures the same to 3,600, its mobys' drawing 3.33 ->
3.54 ms: the copies saved are small next to the per-record bookkeeping. Instanced draws per class: one item a moby already batches a
moby's records (batches of 23 records on level 17), and what splits them is the texture each group binds; consecutive records of one
template (what could share an instanced draw without reordering, which the GS order forbids across textures and blending): level 17
to vsync 2,410, 7,433 runs holding 19,358 of 310,979 records (6 %). Instancing per class needs the draws reordered across classes --
a depth-sorted or bindless path for opaque mobys --, not a change on the mobys' own path; not done.

Checks against polish 8c79917, everything off by default (the default path changed only by the walk's look at the winding and the
cursor's key): EE memory on levels 1 and 7 at 3,000 and 3,600 the same; the pictures (levels 1, 7, 12, 21 to 3,600, 22 to 3,900, every
300 vsyncs) the same byte for byte but level 21 at 3,000 in one run (37,675 pixels by at most 2), which a second run of the same build
did not show (the ambient occlusion's, as before).

Vsyncs a second and the threads busy (ms), host frames 3,601 .. 4,200, 5120 x 1440, back to back per level -- the machine busy with
another session's build (load 8 .. 11), so the vsyncs a second move by up to 25 % from run to run:

| level | vsyncs a second, 8c79917 -> round 6 | game | VU1 stage | MRP reader | drawing | GPU |
|---|---|---|---|---|---|---|
| 1 | 76.5 -> 78.8 | 11.0 -> 10.0 | 6.4 -> 5.7 | 10.2 -> 9.3 | 11.7 -> 12.0 | 10.7 -> 10.8 |
| 12 | 69.2 -> 65.6 | 10.0 -> 9.7 | 5.6 -> 5.6 | 9.8 -> 9.4 | 10.9 -> 10.2 | 10.1 -> 10.3 |
| 17 | 103.1 -> 97.9 | 8.9 -> 8.5 | 7.3 -> 7.3 | 5.4 -> 5.8 | 7.8 -> 8.5 | 9.1 -> 8.9 |
| 21 (3 pairs) | 120.9 -> 93.7 (125/129/109 -> 79/104/99) | 7.2 -> 7.1 | 5.4 -> 5.8 | 4.7 -> 5.1 | 6.5 -> 7.0 | 7.8 -> 7.9 |

Nothing on the default path is meant to be faster this round; the threads' busy times are the same within the runs' spread. Level
21's vsyncs a second came out lower in all three pairs while no thread's busy time moved by more than 0.5 ms, and level 21's walk
does not take the new branch (no chunk there has a winding that culls); to be measured again on a quiet machine before reading
anything into it.

## The game thread, sixth round (native-update, 2026-11-10)

On polish 8c79917, for the levels where the game's thread binds (2, 3, 6, 9): docs/native-update.md, "Sixth round". The effect
quad and the shadow strips native (`effect_quad`, `shadow_strip`: `RAC2_GENERATED=<name>` or `draw_vu0` keeps the generated
copies), the IOP's sound rendered beside the game thread up to its next sound command (`RAC2_SOUND_SYNC=1` keeps it on the
thread). EE memory at 3,000 .. 5,000 and the pictures the same as polish's on levels 1, 7, 21, 2, 3, 6 and 9.

The game thread's CPU, ms a vsync (sampled; polish then this build, back to back, load 8 .. 13), and vsyncs a second (one binary,
the three off and on, alternated twice, host frames 4,201 .. 5,400, the mean of four blocks):

| level | thread, ms | of it: the three, ms | vsyncs a second |
|---|---|---|---|
| 2 | 3.60 -> 3.75 | 0.197 -> 0.089 | 85.2 -> 97.1 |
| 3 | 5.90 -> 5.81 | 0.342 -> 0.116 | |
| 6 | 5.30 -> 5.50 | 0.154 -> 0.070 | |
| 9 | 4.71 -> 5.54 (the new run at a busier time) | 0.239 -> 0.075 | 67.0 -> 69.6 |

0.08 .. 0.23 ms a vsync off the thread (2 .. 4 %); the totals and the vsyncs a second move with the load by more (a run's blocks
spread 10 .. 20 %). What binds on these levels is the other sessions' code: the mobys' skinning records (`moby_skin_all` 20 ..
26 % of the thread, runtime/mrp's records and lighting most of it), the DMA end handler's `world_direct_chain` (3 .. 12 %), the
world's culls (`world_shrub_cull` 12 % on level 6), and the VU1 stage's copy of the VIF1 data (2.6 .. 2.8 %).

## The sixth round merged (2026-11-11)

Polish 4442dc0: the world's ties and shrubs drawn indexed (`RAC2_MRP_TIE_INDEXED`, `RAC2_MRP_TIE_VS_FAST`, both on by default), the
drawing thread's records prefetched and copied non-temporal, the destination alpha's rectangles in one pass (`RAC2_MRP_DRAW_FAST`),
0x00a's back faces per template (`RAC2_MRP_MOBYS_BACKFACE`, off: not exact), the mobys' share of the drawing thread measured
(`RAC2_PASS_STATS`), the effect quad and the shadow strips native and the IOP's sound rendered beside the game's thread
(`RAC2_SOUND_SYNC=1` renders it in place). `tools/recomp/overrides.txt` changed: `tools/setup.py --no-play` run before the build.

Checks, against polish 8c79917 (round 5): EE memory on levels 1, 7, 22 at 3,000, 3,600, 3,900 the same; the 15 pictures (levels 1,
4, 22, Aranos) the same byte for byte, with the new switches on and with `RAC2_MRP_TIE_INDEXED=0 RAC2_MRP_TIE_VS_FAST=0
RAC2_MRP_DRAW_FAST=0 RAC2_SOUND_SYNC=1`.

Vsyncs a second, host frames 2,401 .. 3,000, 5120 x 1440, back to back per level, the machine busier than for round 5 (load 4 .. 7,
other sessions building):

| level | round 5 -> 6 | busiest (6) | level | round 5 -> 6 | busiest (6) |
|---|---|---|---|---|---|
| 1 | 60.7 -> 75.8 | MRP reader | 14 | 111.0 -> 113.7 | GPU |
| 2 | 92.2 -> 101.0 | game | 15 | 121.4 -> 125.7 | GPU |
| 3 | 84.8 -> 94.0 | game | 16 | 96.2 -> 99.0 | GPU |
| 4 | 82.3 -> 85.5 | GPU | 17 | 82.4 -> 87.7 | VU1 stage |
| 5 | 113.0 -> 104.2 (*) | game | 19 | 79.1 -> 84.9 | GPU |
| 6 | 103.1 -> 109.0 | game | 20 | 113.0 -> 117.0 | GPU |
| 7 | 77.6 -> 78.3 | game | 21 | 95.5 -> 100.4 | GPU |
| 8 | 104.3 -> 125.7 | GPU | 22 | 75.1 -> 75.9 | GPU |
| 9 | 82.5 -> 85.0 | game | 23 | 122.0 -> 129.8 | GPU |
| 10 | 119.1 -> 121.8 | GPU | 24 | 147.0 -> 147.9 | GPU |
| 11 | 82.1 -> 82.1 | GPU | 25 | 201.1 -> 200.6 | GPU |
| 12 | 68.2 -> 79.0 | MRP reader | 26 | 114.0 -> 91.0 (*) | game |
| 13 | 88.4 -> 94.8 | GPU | | | |

(*) Repeated twice each, round 6 first: level 5 97.8 / 98.8 and 112.9 / 103.2, level 26 98.1 / 98.1 and 93.4 / 97.3 (round 6 /
round 5) -- the same within the load's noise, the first pair's gap not.

The drawing thread no longer binds any level: levels 1 and 12 (+25 %, +16 %) are now bound by the MRP reader, 17 by the VU1 stage,
21 by the GPU. The game's thread binds 2, 3, 5, 6, 7, 9, 26; the GPU the rest. No level slower.

## The VU1 stage on level 17, the world's chain b classes (2026-11-11, seventh round)

Asked: the VU1 stage, which bound level 17 (87.7 vsyncs a second, busiest 90 %), its VU1 programs per vsync, the biggest taken
native (2a1b0112, the tfrags' clipping program, first if it dominates), then the world's leftovers. On polish 82a3265:

**What the VU1 stage spends on level 17** (its own CPU time sampled, vsyncs 3,200 .. 4,200; a sample to the first of these its stack
holds): the mobys' native path 74 % (`moby_put` 30 %, `direct_run`, `skin_into`, `moby_groups_q`, copies, the templates' maps), the
generated VU1 programs 8.6 % (the moby program's second range 3da36d8b 3.7 %, 2a1b0112 2.3 %, 736ffd33's second range 6d1a5829
1.6 %, 202c265b 0.7 %), the VIF's commands 6.7 %, the walk's tfrag tags 2.3 %, the hand ports 2.0 %. `RAC2_PASS_STATS` (3,000 ..
4,500): all VU1 programs 1.48 ms a vsync -- the moby program 0.94, the tie instance draw 0.16, 2a1b0112 0.14, 736ffd33 0.12. No VU1
program binds the stage: taking 2a1b0112 native would save at most ~0.1 ms of a 6 .. 9 ms stage. The mobys' path went to the mobys'
session (two writers on `moby_put` / `moby_draw` would collide); this round stayed on the world (docs/mrp-world.md, "The VU1 stage on
level 17, and the classes seen only near the camera").

**Kept**: `RAC2_MRP_TIE_B_LEARN` (1 by default; 0 as before; 2 testing): a `world_tie_chain_b` class chain a never showed is learnt on
the VU1 stage from its own class part, replayed on a copy of VU1 that still holds chain a's program; its blocks are then the walk's
whole. Checked with `=2` on level 4: 175 templates learnt so, each the same as chain a's. Level 4: chain b whole in 508 of 512 frames
(0 before), 736ffd33 0.89 -> 0.01 ms of VU1 a vsync, its GS replica 0.40 -> 0.00, all VU1 programs 3.95 -> 3.13; the VU1 stage 8.74
-> 7.69 and 8.57 -> 8.08 ms a frame. Level 17: 736ffd33 0.12 -> 0.01.

**Not done**: 2a1b0112 native (its program read: the plain far emitter with a real clipper; an exact hand port for ~0.1 ms, or its
pieces drawn as far records clipped by the GPU -- the pictures would change, `mrp_tfrag.comp` would need the clip vector out); the
templates at load (the class keys hold the frame's texture addresses); chain a's blocks before a blended tie (level 4: 270 of 512
frames, 1.63 ms of VU1 -- a record of the previous class with the blending patched in would take them).

**Checks** against polish 82a3265 (2560 x 720 at 32:9, every 300 vsyncs, an empty memory card): levels 1 (2,400 .. 3,600) and 17
(2,400 .. 4,200) the same byte for byte, level 4 the same with the switch at 0; with it on, level 4 at 2,400 and 2,700 (8.4 / 9.2 %
of the pixels, 0.05 / 0.07 % by more than 8: the near rock wall, a chain b class now clipped by the GPU), level 17 at 4,500 (0.18 %),
level 22 at 3,600 (0.14 %, its top rows) -- the nearest ties, as for chain b's classes before; level 22 at 2,700 and Aranos at 6,300
differed once by 6 and 2 at most all over the picture and were the same on a second run. EE memory on levels 1, 7, 22 at 2,200,
2,500, 2,700: the same.

Vsyncs a second (5120 x 1440, base / new interleaved, two pairs, load 3 .. 4):

| level | 1st pair | 2nd pair | busiest |
|---|---|---|---|
| 1 | 85.6 / 82.7 | 87.2 / 86.7 | GPU / MRP reader |
| 4 | 88.6 / 88.5 | 91.0 / 90.0 | GPU (95 %) |
| 7 | 86.5 / 88.5 | 86.0 / 81.8 | GPU / game |
| 17 (host frames 1,801 .. 3,000) | 112.8 / 106.0 | 109.3 / 108.2 | GPU (90 .. 96 %) |
| 17 (3,301 .. 4,500) | 138.4 / 139.7 | 136.9 / 137.7 | GPU (99 %) |

On these runs (the machine less loaded than round 6's: load 3 .. 4 against 4 .. 7) level 17 is bound by the GPU, not the VU1 stage,
in both windows; no level moved beyond the pairs' spread.

## The MRP reader (2026-11-11, round 7)

After round 6 the MRP reader (the GS stage's thread: the GIF data read, the uploads, the world's records made into primitives and
handed to the drawing thread) bound levels 1 and 12. Its samples (`RAC2_SAMPLE_PROF`, `RAC2_SAMPLE_THREAD="MRP reader"`,
`RAC2_SAMPLE_CLOCK=cpu`, from vsync 4,000 to 5,420), polish 82a3265:

| | level 1 | level 12 |
|---|---|---|
| a tie record's colours' alpha range (`tie_col_alpha`, over the colours just copied) | 16 % | 18 % |
| a tie record taken from the pool (`TieDrawPool::get`: the record's first touch, its emptying; the owner's locked exchange) | 12 % | 13 % |
| the colours' copy into the record | 3 % | 3 % |

So close to a third of the thread was getting each world instance's record ready (`tie_get`), and most of that waited for memory:
- **the colours read twice**: once by the copy (the stage's buffer, written by the VU1 stage's thread), then again for their alpha
  range -- the copy's large stores had left them out of the cache. The loop is already vectorised; the time is the reads.
- **the pool's records cold**: a record comes back to the pool once the drawing thread has drawn it, so its lines are in that core's
  cache, and the take writes every one of them. Newest first, the take always found the record most recently drawn.
- **the pool's owner set by a locked exchange at every take**: a full fence, waiting for the copy's stores before it.

The cuts (`RAC2_MRP_READER_FAST=0`: the code before):
- the alpha range read from the stage's buffer before the copy (`col_alpha_of`: SSE2, the bytes' min / max, eight colours a step):
  the copy then reads them from the cache, and the copied colours are not read again;
- the pool taken oldest first (`head_`), so the records to come are known: the sixteenth one's lines asked for to be written
  (`prefetchw`: `__builtin_prefetch`'s write hint is a plain `prefetcht0` without `-mprfchw`, and a shared line written asks the other
  core again), the eighth one's colours' first lines; newest first, the records given back in a burst every 256 went on top of those
  asked for, and the prefetch found nothing (measured: no change);
- the owner set once (a load, then the exchange only while none); a batch's first record keeps its list's storage;
- a texture decode's counts on a cache line of their own (`new_tex_image`: `make_shared` put them beside the image's first fields,
  which the drawing thread reads for each primitive);
- the world's batches' mip levels (`Gs::mip_level_c`): `mip_level`'s arithmetic with TEX1's fields worked out once a group, no memo (a
  batch's instances' Qs differ: it seldom hit). The same level as `mip_level` for 10,000,000 random TEX1 / Q pairs.

Tried and left out: the drawing thread's item slots prefetched to be written four ahead (the move into them, `Primitive::operator=`,
did not change).

What the thread does now (level 1, its samples): the world's batches made into primitives 29 % (`tie_batch_flush`: their groups'
states, mip levels, textures, handing on), the 2D's GIF data read 26 % (`Reader::emit` 21 %: the textures at the kick, the wide
picture's rules, handing on), the uploads 7 %, the records taken 8 % (the prefetches do not hide all of it: `prefetch_w` shows the
eighth record's read).

The series: per level polish 82a3265 then this branch, back to back, 5120 x 1440, the scripted pad. The MRP reader's CPU time is its
samples (0.5 ms each) over vsyncs 4,001 .. 5,420 (Aranos to 6,620); the profiler's figures (ms a host frame) and vsyncs a second over
host frames 4,201 .. 5,400 (Aranos 6,001 .. 6,600):

| level | MRP reader CPU (ms a vsync) | MRP reader busy (ms a host frame) | vsyncs a second | drawing | GPU | game | VU1 stage |
|---|---|---|---|---|---|---|---|
| 1 | 4.56 -> 3.76 (-18 %) | 8.90 -> 7.34 | 59.4 -> 60.3 | 14.27 -> 13.57 | 10.17 -> 10.14 | 8.33 -> 8.63 | 5.46 -> 5.65 |
| 12 | 3.75 -> 2.90 (-23 %) | 7.09 -> 5.60 | 63.6 -> 63.6 | 12.11 -> 12.26 | 9.34 -> 9.36 | 7.42 -> 7.63 | 4.65 -> 4.61 |
| 7 | 2.69 -> 2.35 (-13 %) | 5.11 -> 4.36 | 68.1 -> 67.4 | 11.35 -> 11.15 | 8.17 -> 8.22 | 6.54 -> 6.94 | 4.91 -> 5.24 |
| 4 | 3.92 -> 3.32 (-15 %) | 7.91 -> 6.75 | 57.0 -> 56.4 | 14.53 -> 14.89 | 11.03 -> 11.11 | 9.77 -> 9.24 | 7.58 -> 7.81 |
| 21 | 2.91 -> 2.89 (-1 %) | 5.68 -> 5.57 | 67.1 -> 67.0 | 11.76 -> 11.83 | 8.59 -> 8.57 | 6.56 -> 6.59 | 5.76 -> 5.80 |
| 22 | 3.10 -> 2.55 (-18 %) | 6.79 -> 5.56 | 52.1 -> 52.3 | 12.34 -> 12.27 | 12.90 -> 12.83 | 6.06 -> 6.10 | 5.74 -> 5.65 |
| Aranos | 1.53 -> 1.51 (-1 %) | 3.33 -> 3.35 | 71.9 -> 71.9 | 9.43 -> 9.56 | 7.76 -> 7.78 | 5.74 -> 5.50 | 4.41 -> 4.33 |

The thread's own time fell 18 % on level 1 and 23 % on level 12, 13 .. 18 % on levels 4, 7 and 22; levels 21 and Aranos draw few
world batches (the same). The vsyncs a second did not move in this series: over these host frames (the scripted pad's scenes past
4,200) the MRP reader is not the busiest -- 8.9 ms of level 1's 16.8 ms host frame, the drawing thread's 14.3 (its waits for the
GPU's slots included) --, every level ran at 52 .. 72 vsyncs a second, and the machine was loaded (load 3.5 .. 5, two other
sessions' log readers spinning at 150 % of a core). Where the reader binds (polish's figures for host frames 2,401 .. 3,000: level 1
at 75.8, level 12 at 79.0, the reader at 92 / 94 %), its 1.6 / 1.5 ms less a host frame is what there is to win.

Checks, against polish 82a3265:
- EE memory on levels 1 and 7 at vsyncs 3,000, 3,600, 3,900: the same, packet buffers included, but for the memory card
  directory's dates (36 bytes at 0x1c5281 ..: the host clock's time of the run).
- The pictures, every 300 vsyncs from 4,200 (Aranos from 6,000): levels 1, 4, 12, 21, 22 and Aranos the same byte for byte (28 of
  28). Level 7: 4 of 5 in the series; at 5,400 13 % of the pixels differed, by 1 .. 17 (the world's textured surfaces). Not
  reproduced: this build run again three times with the series' variables and without, and three times with parts of
  `RAC2_MRP_READER_FAST` off, gave polish's picture each time; polish's own build twice the same. Level 7 has differed between two runs
  of one build before ("The mobys on the MRP reader", 3,600: 50 pixels).
- `RAC2_MRP_READER_FAST=0`: level 7's pictures the same as polish's.

Not done:
- **The sky's overdraw** (as round 6: no fragment of a shell can be dropped without knowing what the world will cover -- the world's
  edges blend with the sky --, and a depth-only pass of the world's opaque parts first would change the order of the depth writes the
  sky and the effects test against).
- **Handing the world's records to the drawing thread without a primitive each group**: the batches' primitives (29 % of the thread)
  are built through the replica's registers, textures and the wide picture's rules, as the drawing thread expects them; a direct
  path would be a new interface between the two threads.

## The GPU frame by pass, the mobys drawn indexed, the mobys off the VU1 stage (2026-11-11, seventh round)

**The GPU frame by pass** (`RAC2_GPU_PASSES`, polish 82a3265, vsyncs 4,201 .. 4,800, 5120 x 1440, ms a vsync). Each pass is read
against a pass of fixed work in the same run -- the 3D's untextured clear (7.37 million pixels, 0.43 .. 0.64 ms) or the ambient
occlusion's pyramid -- because the 890M's clocks move with the machine's load (the same pass 0.43 .. 0.64 ms from run to run):

| pass | level 4 | level 11 | level 22 | level 24 |
|---|---|---|---|---|
| the world's ties and shrubs (the world session's) | 3.77 | 4.80 | 3.75 | 0.78 |
| the sky | 1.70 | 1.30 | 3.75 | 1.83 |
| the ambient occlusion (pyramid, occlusion, two blurs, upsample) | 2.34 | 2.83 | 2.79 | 2.60 |
| full-screen, textured: the self-copy and the display's copy | 1.66 | 2.13 | 2.54 | 2.23 |
| full-screen: the clear, the alpha pass | 1.02 | 1.15 | 0.94 | 0.94 |
| the mobys | 0.91 | 0.63 | 1.54 | 0.39 |
| the other VU1 programs, the effects | 0.42 | 0.55 | 0.99 | 1.27 |
| the tfrags | 0.37 | 0.13 | 0.33 | 0.07 |

The 3D target (5120 x 1773, RGBA8) has DCC and its depth HTile (`RADV_DEBUG=img`): nothing to win from compression. The full-screen
passes and the sky run at the memory's speed (the clear 7.4 million pixels' colour and depth in 0.45 ms; the sky's 35 million blended
fragments on level 22 in 3.75 ms, about 75 GB/s): what remains is the fragments themselves -- the sky's shells drawn first and
blended (docs above, "The overdraw"), the occlusion (an option: Off / MXAO / MXAO 1/2).

**The mobys drawn indexed** (`RAC2_MRP_MOBY_INDEXED`, 1 by default; 0: as before). The mobys' groups went to the GPU as triangle
lists, tie.vert run once a triangle's corner; now as the world's (round 6): a group's distinct references once, the triangles as
indices into them (the template's `uref` / `uidx`, made for every template already). The mobys' pass, against the clear in the same
run, two pairs each: level 22 0.93 -> 0.62 ms, level 4 0.97 -> 0.63 (1.8 -> 1.2 times the clear). Pictures the same (levels 1 and 22,
3,000 .. 4,200).

**A scaled frame's bilinear reads only the taps it weighs** (`RAC2_MRP_FRAME_TAPS`, 1 by default). The game's two full-screen copies
-- the 3D onto itself, the 3D onto the display's buffer -- read the 3D as a texture with the bilinear on, which `gs_main.glsl` does
itself for a frame at the window's scale: four taps a pixel. Their pixels' centres fall on the frame's pixels' (x always, y on the
self-copy's other rows), and `mix(a, b, 0.0)` is `a` exactly: the taps of weight 0 are not read. Five pairs (levels 4, 11, 22): the
self-copy 0.75 -> 0.70 ms, the display's copy 0.75 -> 0.66.

Not done: the sky (blended, drawn first: unchanged from "The overdraw"), the ambient occlusion's passes (reads and writes at the
memory's speed; fewer taps change the picture), the clear as a clear (the 2D session's notes, round 5).

**The mobys on the VU1 stage's thread** (level 17, which it bound: polish 82a3265 87.7 vsyncs a second, the VU1 stage busiest).
Samples of its CPU (`RAC2_SAMPLE_CLOCK=cpu`, vsyncs 3,200 .. 4,210): the mobys' path 55 % (`direct_run`), of which the records'
mip bounds (`moby_groups_q`: every occurrence's Q through the rows with VU1's roundings, a group's least and greatest) 24 %, the
skipped skinning's fill feeding them (`moby_native_fill`, the positions skinned on the CPU where a group may be mipmapped) 9 %, the
records copied into the pool's (`moby_put`: the occurrences, the colours, the pool's reset) 12 %. Now:
- **a worker** (`RAC2_MRP_MOBY_WORKER`, 1 by default; 0: as before): `moby_put` hands the pool's record on to the GS stage at once
  and its fill, mip bounds and alpha bounds to a thread of its own ("moby worker"), run with the VU1 stage's MXCSR; the GS stage
  waits for the record's `pending` to fall before it draws it (it never waited measurably: the worker is ahead);
- **the record's vectors taken** (`RAC2_MRP_MOBY_TAKE`, 1 by default): the moby draw's own record is remade for each chunk, so the
  pool's record swaps its occurrences and colours with it instead of copying them;
- the template's occurrences as a record's kept with the template (`MobyDirectTemplate::mv_made`), not looked up in a map each chunk.

The VU1 stage's CPU on level 17, the same vsyncs: 5,421 -> 3,054 samples (-44 %); `direct_run` 55 % -> 25 % of what is left. Its busy
time 6.3 -> 4.0 ms a vsync: it no longer binds level 17.

**Checks**, against polish 82a3265, everything on by default: EE memory on levels 1 and 7 at 3,000 and 3,600 the same; pictures at
5120 x 1440 (levels 1, 4, 11, 22 at 3,600, 3,900, 4,200; Aranos at 6,000, 6,300, 6,600) the same byte for byte; also levels 17, 22, 1
at 2560 x 720 (3,000 .. 4,200) with the worker.

Vsyncs a second and the threads busy, host frames 3,601 .. 4,200, 5120 x 1440, two pairs per level interleaved (polish, this round,
polish, this round), load 2 .. 5:

| level | vsyncs a second | GPU (ms) | VU1 stage (ms) |
|---|---|---|---|
| 4 | 98.3 -> 98.9 | 9.74 -> 9.37 | 6.93 -> 5.17 |
| 11 | 98.0 -> 97.9 | 9.94 -> 9.56 | 5.47 -> 3.61 |
| 17 | 117.7 -> 123.3 | 8.24 -> 7.87 | 6.33 -> 3.97 |
| 22 | 92.7 -> 94.7 | 10.73 -> 10.42 | 6.55 -> 4.36 |
| 24 | 135.3 -> 139.8 | 7.36 -> 7.12 | 4.85 -> 4.16 |

The GPU 0.25 .. 0.4 ms a vsync less on every level, the VU1 stage 0.7 .. 2.4 ms less. Levels 4 and 11 do not move: there the GPU's
time is the world's ties and shrubs, the sky and the ambient occlusion, and the game's thread is next (9.3 .. 10.1 ms).

## The game thread, seventh round (native-update, 2026-11-11)

On polish 82a3265, for the levels where the game's thread binds (2, 3, 5, 6, 7, 9, 26): docs/native-update.md, "Seventh round".
Sampled from vsync 3,600 (the thread's CPU), what binds them is still the other sessions' code: the mobys' skinning
(`moby_skin_all` 16 .. 30 %, the most on level 26; runtime/mrp's records and lighting most of it, its vectors' allocations 2 % more),
the DMA end handler's world walk (`world_direct_chain` 5 .. 21 %, level 5 21 %, level 7 13 %), the world's passes (`world_tie_pass`
5 .. 12 %, `world_shrub_pass` up to 10 % on level 6), the classes' update code (4 .. 11 %), and the VU1 stage's copy of the VIF1
data (`Stage::put`, 5 .. 7 %: about 1.2 MB a vsync, three quarters of it REF tags' model data). Levels 7 and 26 have nothing of
their own: 7 is the world's, 26 the mobys'. No generated function is above 1.5 % by its own time (`coll_moby_test` the most).

Changed: the widened view's undo notes by page instead of a map of bytes (`RAC2_VIEW_UNDO_MAP=1`: as before), a cache of the
dispatch's last 1,024 lookups (`RAC2_LOOKUP_CACHE=0`: none), the WAD unpacker native (`RAC2_GENERATED=wad_unpack`; it runs at loads,
not in the frames), the VIF1 copy's size by tag printed with `RAC2_VIF1_STATS=<vsyncs>`; the sampler drops a walk that faults
instead of crashing (`RAC2_SAMPLE_FAULT_STOP=1`: stops). Non-temporal stores for the VIF1 copy were tried and dropped (no cheaper:
glibc's memcpy already skips the reads).

The game thread's CPU, ms a vsync, one binary, old and new paths (level 2 back to back, level 26 an hour apart, load 3 .. 5):

| | level 2 | level 26 |
|---|---|---|
| view_shadow | 0.055 -> 0.029 | 0.065 -> 0.035 |
| rc::lookup (its own) | 0.028 -> 0.023 | 0.027 -> 0.018 |
| the game thread | 2.88 -> 2.95 | 3.58 -> 3.54 |

0.03 .. 0.04 ms a vsync, 1 % of the thread, below the runs' noise. Vsyncs a second (one binary, old and new alternated twice, host
frames 4,201 .. 5,400, the mean of four blocks; blocks spread 10 .. 20 %): level 2 133.9 -> 139.3, level 26 106.7 -> 111.7, level 7
116.2 -> 116.7, level 5 105.3 -> 105.2. EE memory and pictures: as polish's (docs/native-update.md).

What would move these levels: the mobys' skinning records on the game thread (runtime/mrp: `moby_skin_record`, `skin_light` /
`light_colour`, their vectors resized per record), the world walk in the DMA handler (runtime/mrp's `world_direct_chain`:
`tie_parse` / `class_slot`, its memcmp 0.8 %), the world's culls and passes; and the VIF1 copy only if the EE's writes to the
REF'd model data were tracked (or the game thread waited for the stage).

## The seventh round merged (2026-11-11)

Polish e782706: the world's tie clipping program (736ffd33) native with the classes it clips learnt (`RAC2_MRP_TIE_B_LEARN`), the MRP
reader's records and batches cheaper (`RAC2_MRP_READER_FAST`), the mobys drawn indexed (`RAC2_MRP_MOBY_INDEXED`), the frame copies
with fewer taps (`RAC2_MRP_FRAME_TAPS`), the mobys' records' heavy work off the VU1 stage's thread (`RAC2_MRP_MOBY_WORKER`,
`RAC2_MRP_MOBY_TAKE`), and on the game's thread the widened view's undo by page (`RAC2_VIEW_UNDO_MAP=1` is the old map), a cache for
the dispatch's lookups (`RAC2_LOOKUP_CACHE=0`: none), the WAD unpacker native. All on by default. `tools/recomp/overrides.txt` changed:
`tools/setup.py --no-play` run before the build.

Checks, against polish 82a3265 (round 6): EE memory on levels 1, 7, 22 at 3,000, 3,600, 3,900 the same. The 15 pictures (levels 1, 4,
22, Aranos): with every new switch off the same byte for byte (Aranos at 6,900 once 1.09 % of the pixels by 2 at most, the run-to-run
difference seen before); with `RAC2_MRP_TIE_B_LEARN=0` alone, all 15 the same; with everything on, level 22 at 3,600, 4,200, 4,500
0.14 / 1.54 / 4.07 % of the pixels, 0.011 / 0.005 / 0.022 % by more than 8 -- the nearest ties, now clipped by the GPU (the world's
section above) -- and Aranos at 6,300 1.76 %, none by more than 8.

Vsyncs a second, host frames 2,401 .. 3,000, 5120 x 1440, back to back per level, the machine busy (load 6 .. 10, other sessions'
builds): read the gaps, not the levels against round 6's table.

| level | round 6 -> 7 | busiest (7) | level | round 6 -> 7 | busiest (7) |
|---|---|---|---|---|---|
| 1 | 81.0 -> 83.2 | game | 14 | 84.1 -> 89.1 | game |
| 2 | 99.3 -> 103.7 | game | 15 | 88.3 -> 106.6 | GPU |
| 3 | 79.1 -> 91.8 | game | 16 | 74.0 -> 82.1 | game |
| 4 | 74.7 -> 78.0 | game | 17 | 74.6 -> 80.9 | drawing |
| 5 | 99.3 -> 103.3 | drawing | 19 | 78.2 -> 84.0 | game |
| 6 | 105.5 -> 114.7 | game | 20 | 103.4 -> 107.5 | GPU |
| 7 | 75.5 -> 79.5 | game | 21 | 87.9 -> 93.2 | game |
| 8 | 127.9 -> 127.0 | GPU | 22 | 70.0 -> 70.4 | GPU |
| 9 | 86.5 -> 86.5 | game | 23 | 112.7 -> 116.5 | GPU |
| 10 | 114.5 -> 118.9 | GPU | 24 | 110.2 -> 137.8 | GPU |
| 11 | 69.1 -> 64.7 (*) | GPU | 25 | 184.4 -> 191.0 | GPU |
| 12 | 63.6 -> 65.1 | game | 26 | 99.9 -> 99.6 | game |
| 13 | 73.4 -> 76.9 | GPU | | | |

(*) Level 11's round 7 run had the GPU at 84 %, not bound; the mobys session's pairs on a quieter machine (load 3) had level 11 the same.

The MRP reader binds no level now (1 and 12 moved to the game's thread), the VU1 stage none (17 moved to the drawing thread). Under this
load the game's thread binds most levels; the GPU the fast ones and 22.

## The drawing thread: the world's ties instanced (2026-11-11, eighth round)

Asked: the drawing thread (`GsCore`, the Vulkan recording), busiest on level 17 (80.9 fps, 96 %) and level 5 under load (91 %); the
world's share of it. On polish 926c4f2, its own CPU time sampled (`RAC2_SAMPLE_THREAD=drawing`, `RAC2_SAMPLE_CLOCK=cpu`; level 17
vsyncs 3,600 .. 4,590, level 5 2,400 .. 3,010), put on source lines (the first frame in gs_core.cpp / vk_gs_device.cpp):

| | level 5 | level 17 |
|---|---|---|
| `draw_inner`'s own (each primitive's key, texture, state) | 28 % | 20 % |
| the Vulkan calls with the driver under them: `vkCmdDrawIndexed` 9.7 %, `vkCmdBindPipeline` 3.6 %, `vkCmdBindDescriptorSets` 1.9 % | ~18 % | |
| `tie_put_indexed` (each instance's refs and indices) | 10 % | 6 % |
| the instances' colours copied (`tie_record`) | 8.7 % | 1.8 % |
| `tie_base` / `tie_plan_ref`'s maps, and the template read cold | ~13 % | ~5 % |
| `copy_wc` (on level 17 the mobys' occurrences: their path, not this round's) | 2 % | 13 % |

Counted (`RAC2_MRP_TIE_STATS=1`, testing; vsyncs 2,400 .. 3,000): level 17 641 batch primitives a vsync (10 instances each), 298
one-instance ones, 1,583 indexed draws; level 5 524 (7 each), 2,206, 2,757. Level 17's batches broken (`RAC2_GPU_STATS`): by the
descriptor set (the texture) 5,700 times a vsync, by the pipeline 1,100, of 8,100 draws.

**Kept** (each with its switch, 1 by default, 0 as before):
- **The world's batch primitives drawn instanced** (`RAC2_MRP_TIE_INST`; shader `mrp_tie_inst.vert`, renderer `draw_instanced` /
  `kGsPipeInst`): a batch primitive's instances become one word each -- their record -- in the slot's vertex chunk; the template
  group's refs and indices are put once in two buffers kept across slots (emptied as the templates' buffer is), and the batch is one
  `vkCmdDrawIndexed` with an instance count. An indexed batch is now a list of parts (its index ranges and instanced draws), drawn in
  order with the first key and then with the second: the same order of halves as one range. One-instance primitives stay as they were
  (merged into ranges: instanced, each would be a draw of its own).
- **A template's place and refs kept in the template** (`RAC2_MRP_TIE_TPL_CACHE`): `tie_base` and `tie_plan_ref` no longer search their
  maps for every primitive (the template's own fields, for the core that found them, with the templates' buffer's generation).

**Measured** against polish 926c4f2 (5120 x 1440, base / new interleaved, two pairs; the profiler's host frames 2,401 .. 3,000, level
17 3,301 .. 4,500; load 2.4 .. 5.4):

| level | drawing thread, ms a frame | vsyncs a second | busiest |
|---|---|---|---|
| 5 | 7.31 -> 6.60, 6.75 -> 6.71 | 114.8 -> 117.7, 120.8 -> 130.0 | game / GPU |
| 17 | 4.04 -> 3.71, 4.66 -> 3.65 | 141.2 -> 144.9, 137.5 -> 145.3 | GPU (94 .. 100 %) |
| 1 | 9.11 -> 8.37, 9.11 -> 9.19 | 91.0 -> 91.7, 88.3 -> 81.4 | GPU / game |
| 4 | 8.54 -> 7.45, 10.89 -> 10.52 | 93.4 -> 89.1, 78.9 -> 73.7 | GPU / game (95 %) |

The drawing thread's time went down in 7 of 8 pairs; its CPU time alone (samples, 0.5 ms each, the same windows as above) moved by
-3 .. -5 % on level 17 and within the noise on level 5 (4.05 -> 4.33, 4.41 -> 4.20 ms a vsync, load 7 .. 9). Level 4's vsyncs were
lower in both pairs with the game's thread binding it (not touched here). Level 17's draws of the world went up by about 11 % (the
ranges split where an instanced part comes between).

**Checks**: the pictures (2560 x 720 at 32:9, every 300 vsyncs, an empty memory card) on levels 1, 4, 22 (2,400 .. 3,600), 17 (2,400 ..
4,500) and Aranos (6,000 .. 7,800) the same as polish's, byte for byte, 34 of 34; level 4 with both switches at 0 too. EE memory on
levels 1, 7, 22 at 2,200, 2,500, 2,700: the same.

**What is left on the thread**: the draws themselves. With the texture breaking most batches, each draw's recording and the driver
under it are about a fifth of the thread on level 5. A descriptor array alone would not merge them: the texture's own push constants
(size, region, offset, mip levels, TEXA) change with it, so the batches would break on the push instead. They would need the texture's
index per draw or per instance and its parameters read from a buffer in `gs_main.glsl` (shared with the 2D). Also left: each
primitive's key and texture (`draw_inner`'s own 20 .. 28 %), the instances' colours copied from records the GS stage wrote on its own
thread (cold), and the one-instance primitives' refs and indices.

## The game thread's world culls (2026-11-11, round 8)

The game thread on levels 12, 13, 14, 16, 19, 21 and 26 (`RAC2_SAMPLE_THREAD="game (rac2-boot)"` -- in `rac2-boot` the thread is not
named `game` --, `RAC2_SAMPLE_CLOCK=cpu`, vsyncs 3,601 .. 5,000, polish 926c4f2): 3.3 .. 4.2 ms of CPU a vsync. The generated code (with
its memory and VU0 helpers) is 20 .. 26 % of it, spread over hundreds of functions: no level's own function above 0.5 %; the engine's
own, the same in every image, at most `coll_moby_test` (L1 0x30b358, 1.0 % on average) and `particles_draw` (0.5 %), both the update
session's this round. The rest is ports and the runtime: the world culls (`world_shrub_cull` up to 7 % on level 12, `world_tie_cull` up
to 4.8 %, `world_tfrag_cull` up to 5.9 % on level 21), the MRP's chains (`tfrag_direct_tag` 7 % on level 21, `moby_direct_chain` up to
7.6 %), `moby_pose` (up to 5 %), libc 14 .. 17 % (the copies of `Stage::put`, `world_direct_chain`, `dma_spr`; `class_slot`'s memcmp;
the mobys' allocations).

The culls are the generated code's statements kept one for one (port_cop2.py's four-lane VU0 ops). Their VU0 registers live in
VU0's state, in memory, and the game's stores (through a char pointer) may alias them: every op loads its operands and stores its
result again.

**Their VU0 registers the function's own** (`RAC2_WORLD_CULL_FAST`, 1 by default; 0: the statements on VU0's state as before).
`tools/recomp/promote_vu.py` writes a copy of each cull (`world_*_cull_vp`, a block at the file's end, made again from the original
on each run) whose statements work on a local array (vf0 .. vf31, ACC: `src/game/vu_promote.h`), loaded on entry and written back
whole -- every lane, w too -- before a generic COP2 op (`rc::cop2`; VDIV / VSQRT / VRSQRT only the registers they read; VWAITQ / CFC2 /
CTC2 nothing), the level of detail's hook on VU0 (`world_lod_tie_class`), a return; loaded again after. The original takes the copy at
its first line when no micro program is running (`vp_can`: none starts inside a cull, the transform refuses a VCALLMS); so the copy's
syncs have nothing to end.

The proof:
- the port checker against the generated functions, with VU0's registers now compared too (`RAC2_PORT_CHECK_VU=1`: vf / ACC every
  lane, vi, Q / I / R / P, the MAC / status / clip flags) and the game's level of detail (`RAC2_LOD=0`: at 100 the culls' hooks change
  what they draw by design), vsyncs 3,700 .. 4,300: every call the same on level 21 (332 each) and on level 12 (330 each), there with the
  guard band's change off (`RAC2_MRP_WORLD_SIDES=0`: with it an instance crossing only the band's sides goes to list a, not the
  clipping program's list b -- docs/mrp-world.md, "The tie cull against the original" --, and level 12's tie cull differs from call 37
  on, vsync 4,007, the switch on or off);
- the series below: EE memory and the pictures the same as polish's.

The culls' samples (two pairs a level, `RAC2_WORLD_CULL_FAST=0` then 1, one build, interleaved):

| level | the three culls, ms of CPU a vsync | the game thread |
|---|---|---|
| 12 | 0.707 / 0.714 -> 0.529 / 0.544 (-25 %) | 4.02 / 4.19 -> 3.86 / 3.84 |
| 19 | 0.622 / 0.604 -> 0.534 / 0.546 (-12 %) | 4.07 / 3.78 -> 4.28 / 4.34 |
| 21 | 0.398 / 0.373 -> 0.312 / 0.315 (-19 %) | 3.40 / 3.48 -> 3.41 / 3.56 |

The thread's own total moves by more than the culls' cut between runs (level 19: every other function 15 % slower in one run of its
pair, unrelated code); the culls' figure is the steady one. Vsyncs a second within the machine's spread (load 4 .. 5).

The series, per level polish 926c4f2 then this branch, back to back (5120 x 1440, the scripted pad; the game thread's samples over vsyncs
3,601 .. 5,000, the profiler's figures over host frames 3,601 .. 4,800; the machine loaded, load 4 .. 6):

| level | game thread CPU (ms a vsync) | game busy (ms a host frame) | vsyncs a second | drawing | MRP reader | GPU |
|---|---|---|---|---|---|---|
| 12 | 4.46 -> 4.09 (-8 %) | 9.31 -> 8.36 | 63.0 -> 68.2 | 14.49 -> 11.13 | 6.97 -> 6.14 | 9.33 -> 8.08 |
| 13 | 4.34 -> 4.04 (-7 %) | 8.35 -> 7.81 | 73.9 -> 62.0 | 11.59 -> 12.70 | 5.62 -> 5.71 | 7.50 -> 7.54 |
| 14 | 3.84 -> 3.70 (-4 %) | 7.45 -> 7.20 | 75.6 -> 76.1 | 10.12 -> 10.76 | 4.58 -> 4.59 | 6.94 -> 6.90 |
| 16 | 3.42 -> 3.33 (-3 %) | 6.49 -> 6.74 | 69.4 -> 66.7 | 10.40 -> 10.79 | 4.46 -> 4.58 | 7.49 -> 7.45 |
| 19 | 4.29 -> 4.31 (+0 %) | 8.70 -> 8.56 | 66.4 -> 60.7 | 11.43 -> 11.00 | 6.59 -> 6.46 | 8.84 -> 8.85 |
| 21 | 3.67 -> 3.49 (-5 %) | 7.22 -> 6.99 | 63.4 -> 76.7 | 11.11 -> 10.50 | 5.65 -> 5.52 | 7.50 -> 7.31 |
| 26 | 3.92 -> 3.78 (-4 %) | 7.58 -> 7.40 | 82.2 -> 80.4 | 10.13 -> 9.96 | 7.63 -> 7.85 | 7.10 -> 6.93 |

EE memory at vsyncs 3,900, 4,500, 5,000 on the seven levels the same, but for the memory card directory's dates at 3,900 (the host
clock's time of the run); the pictures at 4,200, 4,500, 4,800 the same byte for byte (21 of 21).

Tried and left out (to not try them again):
- **The culls' VU0 flags put off**: each FMAC op rebuilds the MAC and status flags from its result (`fin_flags`), which the culls never
  read; the ops only kept their lane sets and the flags were written once before anything that may look at them. Exact (147 M ops on
  levels 12 and 21 compared op by op, 0 different; the port checker the same), but no faster: the culls' samples the same
  (950 -> 927, 623 -> 730 on level 12), moved from `fin` to `cop4` -- the flags' arithmetic was not the cost, the registers' round
  trips through memory were.
- **`tfrag_direct_tag`'s lean tags copied once** (straight into the stage's batch, not through a buffer first): about 0.3 % of level
  21's thread. The cost is the first read of the game's data, which the single copy makes too.
- A first form of the copies synced with a running micro program at every statement (`vp_sync`, two 512-byte copies inlined at ~460
  sites): its cold path made the functions bigger and level 21's culls slower; the copy is now taken only when nothing runs.
- **Not mine, found here**: `dma_spr`'s copies are the scratchpad transfers themselves, already in runs; the allocations on this thread
  are the mobys' records (`moby_skin_all`, `on_draw`, `direct_at`); `Stage::put`'s copy and `world_direct_chain` (`class_slot`'s
  memcmp) are the update session's.

## The VIF1 chain's REF data by address (2026-11-11, round 8)

`Stage::put`'s copy of the VIF1 chain's data for the VU1 stage was 3 .. 4.5 % of the game thread on levels 12, 19, 21: about 1.2 MB a
vsync, three quarters of it behind REF tags -- the levels' models (`RAC2_VIF1_STATS`; a one-off count of the REF data by 256 KB block of
RAM against EE memory dumped at 4,200, 4,500, 4,800: on level 12, 891 of 1,030 KiB a vsync in blocks no page of which the game wrote,
0xb80000 .. 0x12c0000).
Non-temporal stores did not make the copy cheaper (round 7).

**By address** (`RAC2_VIF1_REF_PTR`, 1 by default on Linux and macOS; 0: every piece copied as before; Windows: copied). A REF piece
(16 quadwords or more, whole pages inside EE memory) is handed to the VU1 stage by its address (`Stage::kVif1Ref`, the tag's quadword
beside it) when the memory it lies in cannot have changed since -- known, not guessed: the pages a REF reads are made read-only
(`mprotect`; the first time the piece is copied as before), and a page still read-only has not been written. A write into such a page
faults (`ref_fault`, chained to the handler before it): it waits until the VU1 stage has read every piece handed on from that page
(on the game's thread it first hands on what it gathered), then makes the page writable for good: pieces from it are copied from then
on, the game's per-frame buffers among them. At each change of the overlay (a level's code loaded) the stage is drained and every page
made writable and unknown again; and before the stages stop. The VU1 stage reads the tag's codes, then the code at 12 with its data
from the address (`Gs::vif1_packet_split`: `vif_stream`'s step now `Gs::vif_code`; a tag whose code at 8 has data put together, as
before -- not seen in RC2's chains).

The check (`RAC2_VIF1_REF_CHECK=1`): each piece's bytes hashed when handed on and when read. 0 changed on levels 12, 13, 14, 16, 17
(to 4,600), 19, 21, 26 (300,000 .. 600,000 pieces each by vsync 4,800), and on the scripted run from the front end into Aranos to vsync
9,000 (the overlay changing from the front end's to level 0's at 3,600 .. 4,200; 915,687 pieces). About 1.1 MB a vsync goes by address on
level 12 (vsyncs 4,200 .. 4,800); 1,000 .. 1,400 pages turn writable after being read-only by 4,800.

The game thread's samples under `Stage::put` (one build, `RAC2_VIF1_REF_PTR=0` then 1, two interleaved pairs; `ref_by_address` with its
`mprotect`s is the new cost):

| level | under `Stage::put` | `ref_by_address` | ms of CPU a vsync saved |
|---|---|---|---|
| 12 | 340 / 300 -> 92 / 74 | 20 / 26 | 0.075 |
| 19 | 454 / 448 -> 138 / 149 | 26 / 30 | 0.100 |
| 21 | 339 / 349 -> 93 / 98 | 21 / 23 | 0.080 |

Checks against polish 926c4f2: EE memory at 3,900, 4,500, 5,000 the same on the eight levels (but the memory card's dates at 3,900);
the pictures at 4,200, 4,500, 4,800 the same byte for byte (level 17 to 4,500), with the check on, and on levels 12 and 21 with it off.
The series' own times are not the measure here: with the check on, the hash at the handing on reads every REF byte on the game's
thread, the work the copy did.

## Level 22's GPU frame, the sky's hidden triangles (measured, not kept), what is left (2026-11-11, eighth round)

**Level 22's GPU frame** (polish 926c4f2, `RAC2_GPU_PASSES`, vsyncs 4,201 .. 4,800, 5120 x 1440, ms a vsync, two runs; in brackets the
pass against the 3D's untextured clear of the same run, whose work is fixed -- the GPU's clocks move with the load):

| pass | level 22 | level 25 | level 8 |
|---|---|---|---|
| all | 10.3 .. 11.2 | 4.6 .. 4.8 | 6.8 |
| the world's ties and shrubs | 2.57 .. 2.82 (5.3 .. 5.6) | 0.12 (0.27) | 0.29 (0.63) |
| the sky | 2.01 .. 2.15 (4.0 .. 4.3) | 0.94 .. 1.0 (2.0 .. 2.3) | 0.77 (1.69) |
| the ambient occlusion | 1.80 .. 1.93 (3.6 .. 3.9) | 1.44 .. 1.50 (3.1 .. 3.4) | 1.69 (3.71) |
| the self-copy, the display's copy | 1.29 .. 1.41 | 1.21 .. 1.25 | 1.25 |
| the clear, the alpha pass | 0.70 .. 0.82 | 0.43 .. 0.49 | 0.67 |
| the mobys | 0.54 .. 0.58 (1.1 .. 1.2) | 0.20 .. 0.21 (0.45) | 1.05 (2.30) |
| the effects, the other VU1 programs | 0.55 .. 0.60 | 0.10 | 0.41 |

The 890M runs these at its memory's speed: the clear writes 7.4 million pixels' colour and depth in 0.45 .. 0.5 ms; the sky's 35 million
blended fragments on level 22 (3.8 a pixel) take 2.0 .. 2.2 ms, at the same rate a fragment as the clear's. What is left to cut is the
fragments themselves.

**The sky's shells on level 22** (a probe of each shell's state, vsyncs 3,000 .. 4,300): eight shells, each a primitive, all textured
(modulate, TCC), blended (Cs - Cd) As + Cd, writing no depth into the 24-bit 3D (its alpha not stored); five textures, three of them
opaque (every texel's alpha 0x80), two with clear texels. The last shell covers the whole screen with an opaque texture, its vertices'
alpha 0 .. 128: opaque where its triangle's three vertices are at 128, faded towards its edges.
- **A shell's triangle wholly under a later shell's opaque triangles not drawn** (commit 85c5384, reverted by 66263b2:
  `RAC2_MRP_SKY_CULL`, `runtime/mrp/sky_native.cpp` `sky_cull`). A fragment of As 128 through (Cs - Cd) As + Cd writes Cs whatever was there, so every pixel
  the hidden triangle would write is written again. Which triangles: GS pixels (x / w), tiles of 8 x 8; a tile is covered when it, grown by
  0.05 of a GS pixel on every side (past the GPU's rounding of the vertices), lies in the union of the later shells' opaque triangles --
  each cut away from it, convex pieces, until nothing is left (pieces under 1e-9 square GS pixels: the rounding along an edge two of them
  share, which the GPU fills from one or the other) --; a triangle is dropped when every tile its box meets is covered. Only triangles that
  write no depth are dropped, only states whose As-128 fragments write their colour whatever is there make the cover (no blend or that one,
  every colour bit written, the alpha test passing 128, no DATE), and no triangle with a vertex at w <= 0 takes part. Level 22: 2 .. 4 % of
  the sky's triangles (7,000 .. 16,000 of 400,000 in 600 vsyncs) -- the earlier shells' triangles are large and most reach under the last
  shell's faded border. Exact: EE memory on levels 1 and 7 (3,000, 3,600) and the 15 pictures at 5120 x 1440 (levels 1, 4, 11, 22 at
  3,600 .. 4,200, Aranos 6,000 .. 6,600) the same as polish 926c4f2's. But not worth it, two pairs per level interleaved (load 7 .. 8),
  vsyncs 4,201 .. 4,800: level 22's sky 4.07 -> 3.97 times the clear (about 0.05 ms), levels 25 and 8 nothing, while the MRP reader's
  thread, which builds the sky's primitives, took 0.4 .. 1.0 ms more a vsync (level 22 7.75 -> 8.78 ms, level 25 1.89 -> 2.25, level 8
  1.83 -> 2.31). Reverted.

**Tried, not kept** (the pictures the same, nothing measured):
- the sky's fragments of As 0 discarded (a blend (A - B) As + Cd writing no depth nor alpha leaves the pixel as it is): the sky's pass the
  same -- its time is the blend's reads and writes of the fragments that are not clear;
- the ambient occlusion's multiply onto the target not drawn where its factor is exactly 1 (the sky, nothing occluded): the upsample the
  same, 0.46 ms on level 22, 0.31 .. 0.34 on level 25.

**Not done**:
- the world's ties and shrubs, level 22's largest pass: the world session's notes (docs/mrp-world.md) rule out early depth for the
  discarding draws, near-to-far order and a depth pre-pass, and leave the textures (GPU mips change the picture) and the second AFAIL
  half open;
- the ambient occlusion (an option; its passes read and write at the memory's speed, fewer taps change the picture);
- level 8's mobys: at vsync 4,800 a cutscene's ship and mountains (mobys) shade 16 million fragments from 16,000 triangles (1.8 a pixel),
  layers of closed meshes drawn in the game's order; culling their back faces or reordering them is not exact.

## The game thread, eighth round (native-update, 2026-11-11)

On polish 926c4f2, levels 1, 2, 3, 4, 6, 7, 9 (the 2D session the others): docs/native-update.md, "Eighth round". The mobys'
skinning on the game thread cheaper, the same results, behind `RAC2_MRP_SKIN_FAST` (1 by default; 0 as before): the parts' packets
decoded once and kept while their bytes are the same, `skin_packet` and `light_colour` on four lanes, the lighting's lengths four
vertices at a time. Checked call by call against the scalar code (`RAC2_MRP_SKIN_CHECK=1` / `2`: none different in 262,144 packets and
33.5 million lightings on level 2); EE memory at 3,000 .. 5,000 and the 49 pictures the same as polish 926c4f2's on all seven levels.

moby_skin_record 0.976 -> 0.643 ms a vsync on level 2 (one binary, back to back), about 7 % of the thread. Vsyncs a second (one binary,
old and new alternated twice, host frames 4,201 .. 5,400, load 4 .. 9): level 2 111.5 -> 126.7, level 1 87.2 -> 96.4, level 3 84.3 ->
86.8, level 9 100.2 -> 109.5.

What is left on these levels' game thread: the skinning still 13 .. 20 % (its packets' memcmp, skin_packet4, the shadow records), the
DMA end handler's world walk (`world_direct_chain` 6 .. 20 %: each class's data compared once a walk, no repeats to save), the VIF1
copy (4 .. 8 %), the world's passes and the classes' update code, `particles_draw` 2.7 % on level 1 alone.

## The eighth round merged (2026-11-11)

Polish fc7bc54: the world's tie batches drawn instanced (`RAC2_MRP_TIE_INST`) with each template's place kept
(`RAC2_MRP_TIE_TPL_CACHE`); the world culls' VU0 registers their own (`RAC2_WORLD_CULL_FAST`, `tools/recomp/promote_vu.py`); the
VIF1 chain's REF data handed to the VU1 stage by address (`RAC2_VIF1_REF_PTR`; `RAC2_VIF1_REF_CHECK=1` hashes it at the hand-over and
at the use); the mobys' skinning on the game's thread decoded once and on four lanes (`RAC2_MRP_SKIN_FAST`). All on by default. The
sky's hidden triangles (`RAC2_MRP_SKY_CULL`) measured and reverted. `tools/setup.py --no-play` run before the build.

Checks, against polish 926c4f2 (round 7): EE memory on levels 1, 7, 22 at 3,000, 3,600, 3,900 the same. The 15 pictures (levels 1,
4, 22, Aranos) the same byte for byte, with the new switches on and with `RAC2_MRP_TIE_INST=0 RAC2_MRP_TIE_TPL_CACHE=0
RAC2_VIF1_REF_PTR=0 RAC2_WORLD_CULL_FAST=0 RAC2_MRP_SKIN_FAST=0`, but for Aranos at 6,300 (1.76 % of the pixels, none by more than 8)
-- the same picture with every switch off too, and round 7's own reference was the one that moved: the run-to-run difference of
Aranos's pictures seen in rounds 6 and 7.

Vsyncs a second, host frames 2,401 .. 3,000, 5120 x 1440, back to back per level, the machine busy (load 5 .. 8):

| level | round 7 -> 8 | busiest (8) | level | round 7 -> 8 | busiest (8) |
|---|---|---|---|---|---|
| 1 | 66.9 -> 69.2 | game | 14 | 98.2 -> 110.3 | GPU |
| 2 | 84.6 -> 97.3 | game | 15 | 118.3 -> 118.0 | GPU |
| 3 | 80.1 -> 90.1 | game | 16 | 92.9 -> 96.3 | GPU |
| 4 | 80.7 -> 80.4 | game | 17 | 84.0 -> 79.1 (*) | drawing |
| 5 | 99.6 -> 108.0 | GPU | 19 | 75.9 -> 73.7 (*) | game |
| 6 | 98.1 -> 100.8 | game | 20 | 104.9 -> 107.4 | GPU |
| 7 | 70.0 -> 71.2 | GPU | 21 | 92.1 -> 91.3 | game |
| 8 | 106.2 -> 104.2 | GPU | 22 | 70.4 -> 69.9 | GPU |
| 9 | 71.4 -> 86.7 | game | 23 | 114.1 -> 117.3 | GPU |
| 10 | 118.9 -> 115.1 | GPU | 24 | 138.8 -> 135.8 | GPU |
| 11 | 73.4 -> 72.8 | game | 25 | 192.2 -> 196.5 | GPU |
| 12 | 68.9 -> 75.4 | GPU | 26 | 106.7 -> 107.6 | GPU |
| 13 | 81.6 -> 83.1 | game | | | |

(*) Repeated twice each, round 8 first (load about 5): level 17 88.5 / 86.0 and 86.8 / 82.7, level 19 80.2 / 77.5 and 77.6 / 77.9
(round 8 / round 7); level 17 with `RAC2_MRP_TIE_INST=0` 85.2 (round 7's build) and 84.0 (round 8's). The first pair's gaps were the load.

Levels 2, 3, 9 (the game's thread) 12 .. 21 % faster, 12 and 14 10 %; the rest within the load's noise. The game's thread binds about
half the levels, the GPU the other half; level 22 has not moved since round 6 (its GPU frame by pass: the mobys session's section).

## The frame-time spikes, ninth round (native-update, 2026-11-12)

For release 0.1.0 (60 frames a second at the floor): docs/native-update.md, "Ninth round". Every level headless with
`RAC2_PROFILER_CSV`: the slow frames are in the levels (frames 2,401 .. 3,000 fast on all but level 1), of five kinds: the GPU's
throughput (level 22 the most), the level's load (one frame of 240 .. 620 ms), the drawing thread's spikes, the MRP reader's and the VU1
stage's throughput. The drawing's spikes were the textures' images: 1,400 .. 2,000 small ones made every 4 s in play, each with its
own `vkAllocateMemory`, dearer as they piled up (0.8 s of the drawing thread every 4 s on level 4). They now take their memory from
shared 32 MB blocks (`RAC2_TEX_SUBALLOC`, 1 by default; 0: an allocation each): 808 -> 2.5 ms of every 4 s.

1 % lows, frames 4,201 .. 5,400, one binary, before and after per level (load 6 .. 14): level 1 27.4 -> 35.1, 2 41.8 -> 46.8, 3 29.8
-> 40.9, 4 21.1 -> 41.5, 7 40.6 -> 39.1, 9 12.1 -> 31.8, 13 27.3 -> 47.2; the worst frames 140 -> 81 ms (level 9), 74 -> 31 (level 4).
EE memory and the pictures the same as polish e42754a's on levels 1, 4, 7, 9, 13, 22. `RAC2_IMAGE_STATS=1` and `RAC2_PIPE_STATS=1`
(testing) count the images and the pipelines made.

## Level 18's GPU hang (2026-11-12, ninth round)

The note of 2026-10-24 (level 18, the scripted pad: the AMD GPU hung around vsync 4240, a ring gfx timeout, a MODE2 reset, also
on clean main 79a129e) checked again on polish e42754a:

- **The MRP's renderer** (the default, what 0.1.0 ships): level 18 runs clean to vsync 6,010 -- four runs, at 2560 x 720 and at 5120 x
  1440 with the test settings (`RAC2_LOD=100 RAC2_AO=2`) and with the tours' (2560 x 720, the original graphics): no ring timeout, no
  reset, no failed submit; host frames 5,401 .. 6,000 at 89 fps (5120 x 1440) and 138 fps (the tours'). The process's VRAM 810 MB at
  5120 x 1440 (the device's 1,552 of 2,048 with the desktop).
- **The replica renderer** (`RAC2_RENDERER=replica`; the Graphics menu's other choice then -- since this round only the debug
  tools' and the variable's, docs/graphics.md) hangs the GPU every time between vsync 2,440 and
  2,550 (2,410 and 2,440 clean; three hangs, the last at 11:15 took the desktop down): a ring gfx timeout in the drawing thread, the
  ring's reset failing (`MES failed to respond to msg=RESET`), a MODE2 reset; no VM fault. Then `vkQueueSubmit` returns
  `VK_ERROR_DEVICE_LOST` and the game goes on without pictures.
  - With `RAC2_GPU_PASSES=1` it does not hang (clean to 2,460): its timestamps (`BOTTOM_OF_PIPE`, inside the rendering instances too)
    and pipeline statistics queries make the GPU finish each segment's work before the next -- so the hang wants work that overlaps.
  - On lavapipe (`VK_DRIVER_FILES=.../lvp_icd.json`, 2560 x 720) it runs clean to 2,600, with a check of every draw (vertices and
    indices inside their buffers, no huge count: none caught): no shader loop, no bad count or index. Lavapipe runs the commands in
    order, which hides a race.
  - Not found yet. Without the Khronos validation layer (not installed) the synchronisation could only be read. What looks wrong:
    the textures' uploads go to the slot's upload command buffer (`s.up`), submitted before the drawing one (`s.cmd`), while the
    images' layouts are tracked as if in one stream -- an upload of a pooled image the same slot's earlier draws still read, or an
    `oldLayout` that is not the image's when `s.up` runs; `to_layout` emits nothing when the layout does not change (two transfers
    into the same image, a draw after a transfer in the same layout); and the replica's reads of its own target (`gs_fetch.frag`,
    `gs_dst.frag`: the input attachment in `RENDERING_LOCAL_READ`) are ordered by a by-region barrier between draws but not between
    the primitives of one draw. Next: the validation layer's synchronisation checks on lavapipe, or one run on the GPU with
    `RADV_DEBUG=syncshaders` (both the user's call).

**The validation layer** (vulkan-validationlayers 1.4.341, installed by the user; `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`,
`VK_KHRONOS_VALIDATION_VALIDATE_SYNC=1`, on lavapipe at 2560 x 720, level 18 to vsync 2,600) found:
- the replica: two **WRITE_AFTER_WRITE** hazards, the only ones -- `present_copy`'s clear of the picture shown and then its copy into it,
  and two `vkCmdCopyBufferToImage` of a target's rows into the same image (`upload_rows`), both with no barrier between them because
  `to_layout` put none when the layout did not change. **Fixed** (`RAC2_VK_TRANSFER_BARRIERS`, 1 by default; 0 as before): a transfer
  write after another into an image already in `TRANSFER_DST_OPTIMAL` is ordered by a barrier, and the clear before the copy. The
  replica's run again: no hazard to 2,600. A run on the GPU past 2,440 to confirm it waits for the user's say.
- the MRP's renderer (that run stopped with a segfault near vsync 2,048, past those errors): the shown target's **clears recorded inside
  another target's rendering instance** (`VUID-vkCmdClearColorImage-renderpass`, a layout transition and an `ALL_COMMANDS` barrier inside
  a render pass) -- **fixed** (`RAC2_MRP_CLEAR_OUTSIDE`, 1 by default: the rendering ended first, the next draw begins it again); and the
  MRP's reads of its own target (`gs_fetch.frag`, `gs_dst.frag`) reading **a descriptor never written** -- an MRP target's set has no
  input attachment at binding 1 (`VUID-vkCmdDraw-None-08114`; its `RENDERING_LOCAL_READ` layout wants that usage, `...-09550`).
  `RAC2_VK_MRP_INPUT_ATT=1` (testing, off by default) makes the MRP targets input attachments and writes it: then the pictures change
  (levels 1, 7, 22: 0.05 .. 0.85 % of the pixels) -- level 1 at 3,600, Ratchet's blob shadow on the water, absent until now, drawn but in
  blocks: a draw's primitives read what its earlier ones wrote, the by-region barrier being between draws only. Those draws need their
  primitives ordered (one a draw, or the rasterization order's attachment access) before it can be on. With the two fixes on by default
  the MRP's run goes to its end with no hazard.
- left: `VUID-VkGraphicsPipelineCreateInfo-layout-10069` (gs_main.glsl's push block declares the 1,024-byte CLUT; the layout's range is
  96 bytes where `maxPushConstantsSize` is 256, RADV's and lavapipe's -- never read there: `pal_ok_` is false) and `vkDestroyDevice`'s
  objects not destroyed at the exit.

Checked against polish e42754a with the defaults (the MRP's renderer, 2560 x 720, every 300 vsyncs from 2,400 to 3,600): levels 1, 7, 22
the same byte for byte (15 of 15), EE memory at 2,200, 2,500, 2,700 the same (9 of 9); level 18 at 5120 x 1440 to 6,010 on the GPU:
no reset, no failed submit, 108 fps over host frames 5,401 .. 6,000.

0.1.0 ships the MRP's renderer, so level 18 does not block it; the replica's hang is confirmed fixed only on lavapipe so far.

## The verification harness (2026-11-12, ninth round)

Towards 0.1.0 (the game playable from start to end at 60 vsyncs a second or more, full resolution, original graphics; not all native):
a check that does not depend on the PS2's memory layout and covers every level. EE memory dumps and pictures break as soon as code
stops writing that layout, and covered a few levels. rac1-native's stage 1 (RAC-Native/rac1-native-game issue 146) is the model.

What it is (docs/verify.md):
- `RAC2_BEHAV_TRACE=<file>` (`src/host/behav_trace.{h,cpp}`, R2BT): at the end of each vsync the game ran, the level, the game's mode,
  the random number generator's state, the bolts; the hero's position, angles, velocity, nanotech, item in hand and ammo, his moby's
  state and animation; every live moby (class, uid, state, position, angles, scale, animation; sorted by uid); the camera's position
  and rows and the view's tangents; the 989snd commands that start, stop or pause a sound or a stream (`snd989_set_trace_hook`). It
  reads EE memory only: level 12 to vsync 4,000 with and without it, EE memory the same byte for byte.
- `tools/test/verify_trace.py`: two traces compared frame by frame, field by field, the first differing frame, entity and field
  named (a byte flipped in a moby's animation position was found and named so).
- `tools/test/run_tours.py`: boot (front end, new game, Aranos to 6,600) and levels 1 .. 26 by `RAC2_WARP` to 5,000 (17 to 4,500, 18
  left out: their GPU hangs; `--software 17,18` runs their whole tours on lavapipe), one at a time through `run_guarded.sh`, an empty
  memory card each, 2560 x 720, the original graphics; before each run no game of the tours may be left and the GPU's memory
  (`mem_info_gtt_used`, `mem_info_vram_used`) must not have grown by more than 512 MB (after the desktop froze twice this round: GPU
  memory run out, then another session's level 17 run past 4,600 resetting the GPU).

The gate: polish e42754a (with the harness, no game code changed) run twice, back to back: 26 of 26 tours' traces the same bit for
bit (5,000 .. 6,600 frames each, up to 1,260 mobys a frame), and the 104 pictures the same byte for byte. With an empty memory card
the level's overlay is in from vsync 2,040 (the new game's path; the old scripted runs with a saved card reached it at about 3,960).
The golden traces and pictures: `assets/verify/polish-e42754a/` (outside git, 142 MB; zstd, 0.8 .. 4.9 MB a trace).

Nondeterminism: none between these two passes. What earlier rounds saw at the user's settings (5120 x 1440, `RAC2_LOD=100`,
`RAC2_AO=2`) stays to be traced: Aranos at 6,900 (1.09 % of the pixels by 2 at most, seventh round), level 7 at 3,600 (50 pixels)
and 5,400 (13 %, by 17 at most), level 26 at 4,500 (by 1 .. 3) -- pictures only, once each, EE memory the same each time: the
drawing's side, not the game's.

Not yet: level 17 past 4,500 and level 18 (on lavapipe: `--software 17,18`, not run this round); the hero's movement state (rac1's
`hero_state`; not identified in Going Commando's player block: his moby's state and animation stand for it); the pause menu's page.

## Level 17's hang: a texture upload left waiting at a chain's end (2026-11-12, ninth round)

The scripted run on level 17 (the test settings, the MRP renderer) stopped around vsync 4,650 (later builds: 5,200), the game's thread
and the VU1 stage waiting, the resident memory climbing by about 500 MB a second until a guard killed it.

**Not the GPU.** On lavapipe (`VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json`, 1280 x 360) it stops at the same vsync with the same
memory: a CPU-side fault. The threads' stacks at 2.5 GB (a debug build's in-process watchdog: past a resident size every thread prints its
stack, then the process exits): the game's thread waiting for the vsync, the drawing thread and the VU1 stage idle, the GS stage busy in
`Gs::texture_at_kick` from the MRP reader's (or, `RAC2_MRP_CHAIN=replica`, the replica's) GIF parsing -- a texture decode at every vertex
kick, each kept (`tex_snaps_`), 1 to 4 MB a TEX0. From vsync 5,200 the TEX0s are texel bytes (`e5e5dfdfdfdfdfe3`, `2c2c2c2c2c2c2c2c`): the
GIF data of PATH2 (VIF1's DIRECT) read out of step.

**What the game sends there.** A ring of the game thread's VIF1 pieces (the tag's codes, the size, the first data) and one of the GS stage's
PATH2 tags: texture uploads as pairs -- a DIRECT of 5 quadwords (a GIF tag of 3 A+D writes, then an IMAGE tag of 64 quadwords) and a REF
piece holding the 64 quadwords of texels. Once, at vsync ~5,200, the A+D and IMAGE tag piece is followed by a zero tag (no codes, no data:
REFE, the chain's end) instead of the texels. The IMAGE tag then took the next chain's DIRECTs (9, 41 and 9 quadwords of other packets, and 5
of a fourth) as its 64 quadwords; at the next tag's place it read an XYZ2 pair as a REGLIST tag of 458,624 registers, which then took every
later PATH2 transfer -- A+D lists, IMAGE tags and texels alike -- as register writes: garbage TEX0s, primitives, decodes, the frame never
finished. The game does not reset the GIF or VIF1 there (GIF_CTRL and VIF1_FBRST are written twice, at the boot): on the PS2 such a dangling
tag would do the same, so the zero entry is likely a state the emulation reaches and the console does not; why it is zero is not known.

**The guard** (`RAC2_GIF_CHAIN_END`, 1 by default; 0: as before; `Gs::gif_chain_end`, the MRP reader's `drop_image`): at the end of a VIF1
chain (the DMA's REFE / END, `kDmaChainEnd` through the stages in the data's order), a PATH2 IMAGE tag still waiting for its data is
dropped, in the replica's parser and in the MRP reader's. Level 17 on lavapipe then runs to 6,010; the guard fires once (vsync ~5,200).

**Checks** against polish e42754a: EE memory on levels 1 and 7 at 3,000 and 3,600 the same; pictures at 2560 x 720 every 300 vsyncs from
3,000 -- levels 1, 7, 22 to 4,200 the same byte for byte, level 17 to 4,500 the same but 4,200 in one run (82,966 pixels by at most 3; a
second pair the same byte for byte: the ambient occlusion's run-to-run spread; the guard fired in none of these runs). Level 17 past 4,600 on the real GPU: not run here (the user's rule until the
fix is confirmed).

Also found on the way (lavapipe with the validation layer; fixed by the world session, its round 9): the MRP targets' set 0 binding 1 (the
input attachment of the fetch draws) never written and their RENDERING_LOCAL_READ layout without input-attachment usage -- lavapipe faults
on it at vsync ~2,000 of level 17 --, and a shown target's clears recorded inside another target's rendering.

## Level 17's stall at vsync 4,662: the level of detail's mobys past the packet buffer (2026-11-12, ninth round, follow-up)

The one real-GPU run of level 17 the user allowed (the guard's build, 5120 x 1440) stopped at vsync 4,650: the resident memory flat
(616 MB), the guard silent, nothing from amdgpu in the kernel's log. gcore could not take a core (`ptrace_scope` 1: no attaching to a
process that is not a child).

**The stall dump** (`RAC2_STALL_DUMP=<seconds>`, off by default, Linux; `src/profiler/stall_dump.cpp`): when the game's vsync count stays
the same that long, every thread's stack (each takes a signal and runs backtrace(3); the executable's frames go through addr2line, so no
ptrace is needed), what each thread waits on (the stages' queues, the drawing's room and items, the moby worker's records, the GS device's
and the window's fences with `vkGetFenceStatus`, the Vulkan queue's lock, the swapchain's image), the last 16 Vulkan submits, then
`_exit(86)`. `RAC2_STALL_TEST=<vsync>` stops the game's thread at that vsync, to check the dump itself.

**Not the GPU, not the resolution.** On lavapipe level 17 stops at vsync 4,662 at 5120 x 1440 and at 2560 x 720 alike. The dump: the VU1
stage, the MRP reader and the drawing thread idle, waiting for work; the game's thread running, inside the game's VIF1 DMA interrupt
handler (L17 0x37f3e8). The handler reads D1_CHCR and D1_TADR and restarts the chain while TADR is not 0 and the last tag was not END. The
chain stops on an all-zero quadword (a REFE of 0 quadwords) at 0x7b80a0; the DMA model leaves TADR on it; the handler restarts it, the
same tag ends it again -- forever, no time passing between.

**Why the chain reads zeros.** A trace of the chain's steps (a ring, printed when it reaches 0x7b80xx) shows the frame's texture-upload
list: CNT 5 (the A+D writes and the IMAGE tag) then REF (the texels by DIRECT), pair after pair, up to 0x7b8050, where the memory holds
(1.0, 1.0, 0, 1.0). A write watch on 0x7b80a0 (mprotect, then a single step; temporary) names the writers: at vsync 4,661 the moby pass's
end builds the list there (L17 0x318418, from 0x312208), and then `moby_pose` writes its joints' (1.0, 1.0, 0, 1.0) over it -- the moby
work buffer just past the packet buffer's end.

**The cause is the level of detail at Maximum** (`RAC2_LOD=100`, the test settings). Runs on lavapipe to 6,010, no stall: every hand port
replaced by its generated copy (`RAC2_GENERATED=...`); `moby_draw_loop` alone generated; `RAC2_LOD=0`. The packet cursors at the moby
pass's end (vsync 4,661): the loop's limit 0x7a8000, the buffer's end 0x7b8000 (64 KB kept for the uploads), the uploads' list from
0x7b76b0 to 0x7b9350 -- the loop ran 62 KB past its limit, the 7.3 KB of uploads past the buffer's end into the work buffer. `moby_lod_far`
stops scaling a moby's far-mesh distance when less than 256 KB (`kRoom`) is left, but the mobys after it, at the game's own distances,
still need more than what is left: the game's loop does not stop at the limit (moby_pass prints a message after it).

**The round-9 guard** (`RAC2_GIF_CHAIN_END`) was the same fault seen later: the upload list's tail overwritten, an IMAGE tag left without
its texels. With the level of detail at 0 the guard never fires; with the TADR fix tried here (`RAC2_DMA_REFE_TADR`, a REFE leaving TADR
past the tag: tried, not kept) the chain goes on but the GIF desync comes back without the guard (killed at 8 GB).

Fixed by the room budget below.

### The level of detail's room budget (2026-11-17)

`RAC2_LOD_ROOM` (1 by default; 0: `kRoom` alone, as before), `src/game/ovl/moby_lod.cpp`. Two parts:

- **The budget.** The draw loop's hooks count each drawn moby's bytes in the packet buffer, from one moby's far-mesh hook to the
  next one's. A moby drawn at the game's distances leaves its bytes in a table (by its address); a scaled moby counts what it was last
  seen at, or its scaled bytes while never seen (more: the nearer mesh). A moby is scaled only while the room left keeps `kRoom` (256 KB)
  plus what the previous pass's mobys needed at the game's distances after the same point. The estimate does not depend on what was
  scaled, so the decisions do not swing from one frame to the next. A pass after a gap of 30 vsyncs (a load) scales nothing; a pass that
  still ends within 64 KB of the limit stops the scaling for 60 vsyncs.
- **The backstop.** The budget comes from the previous pass, and a cut to a heavier view outruns it: on level 17 at vsync 4,483 a pass
  scaled 940 KB of mobys after a light one. So from a pass's first scaled moby on, the loop's own limit (sp's high half, a register:
  EE memory untouched) is lowered by 128 KB. The game's check before each moby then stops the pass with room for one more moby's chain
  (62 KB at most seen), the shadows' pass and the texture uploads. The mobys after it are not drawn in that frame, as at the game's
  own limit, instead of the buffer being overrun.

A fixed room on the cursor alone (what `kRoom` was) cannot work. At Maximum almost every moby is scaled; once the room runs out, the rest
are drawn at the game's distances, and one pass then needed 778 KB of them, more than any room that would leave the level of detail
something to do.

**The check** (`moby_pass_end`, after the texture uploads; always on, one compare a frame): a `[moby-pass]` line on stderr, at most
one every 10 s, when the cursor came within 16 KB of the buffer's end or past it, with the moby pass's start and its scaled bytes.
`RAC2_LOD_STATS=1` adds per 600 vsyncs the passes' bytes, the least left before the limit and the passes the backstop stopped.

Level 17, `RAC2_LOD=100`, lavapipe, 2560 x 720, to 6,010:

| build | end | guard | near-end lines | least left before the limit | backstop stops |
|---|---|---|---|---|---|
| budget from the mobys at the game's distances only | 6,010 | 0 | 2 (vsync 4,483, 5,221; 3 KB and 2.4 KB from the end) | 0 | – |
| per-moby estimate, no backstop | 6,010 | 0 | the same 2 | 0 | – |
| per-moby estimate and backstop (committed) | 6,010 | 0 | 0 | 77 KB | 7 passes |
| `RAC2_LOD=0` | 6,010 | 0 | 0 | – | – |

The one real-GPU run the user allowed (2026-11-23, polish 008ced7's build, 5120 x 1440, `RAC2_STALL_DUMP=20`): level 17 at
`RAC2_LOD=100` to 6,010 in 26 s, the guard silent, no `[moby-pass]` line, at least 77 KB left before the limit, the backstop
stopping 7 passes (the same counts as on lavapipe: the moby pass is the same on both), nothing from amdgpu in the kernel's log,
GTT and VRAM the same before and after (80 MB, 254 MB).

L1, L7 and L22 at `RAC2_LOD=100` on the real GPU to 4,500: the guard silent, no `[moby-pass]` line. At `RAC2_LOD=0` against polish
6d7fe3d: EE memory the same on L1, L7 and L22 at vsync 3,000, 3,600 and 3,900; the 15 pictures (3,000 to 4,200, every 300) the same
to the pixel.

**`RAC2_GIF_CHAIN_END` stays on, as a safety net.** What it caught was a symptom: an IMAGE tag left without its texels because the
uploads' list had been overwritten past the buffer's end. With the budget it does not fire.

## The ninth round merged (2026-11-12)

Polish 3c39924 merges the ninth round's four branches on e42754a:

- update: textures' memory comes from shared blocks (`RAC2_TEX_SUBALLOC`).
- world: the Renderer row is gone from Options > Display, and the level-18 synchronisation fixes are in (`RAC2_VK_TRANSFER_BARRIERS`, `RAC2_MRP_CLEAR_OUTSIDE`).
- 2D: the behaviour trace, `verify_trace.py` and the tours, documented in docs/verify.md.
- mobys: a VIF1 chain's end now drops a PATH2 IMAGE still waiting for its data (`RAC2_GIF_CHAIN_END`). This was taken for the cause of the level-17 hang near vsync 5,200; it was a symptom of the level of detail overrunning the packet buffer ("Level 17's stall at vsync 4,662", fixed by the room budget). The guard stays on as a safety net.

The checks were against round 8 (boot_r8 against boot_r9):

- **EE memory:** levels 1, 7 and 22 at vsync 3,000, 3,600 and 3,900 are identical at every bit.
- **Pictures:** the 15 pictures on levels 1, 4, 22 and Aranos are identical, with the new switches both on and off.
- **Speed:** a sweep at 5120x1440, host frames 2,401..3,000, alternating the two builds level by level.
  - Averages are as round 8's, or 3–8 % faster on levels 1, 2, 19 and 23.
  - The 1 % lows of levels 4, 6, 8, 12, 16, 20, 22 and 24 rise by 3–12 fps, from the texture blocks.
  - Levels 5 and 26 were 10 % slower and level 13's 1 % low fell 55 → 38 in the first pass. Two more pairs in the opposite order put round 9 equal or ahead on all three (L5 125/112 against 101/107, L13 1 % low 51 against 40), so those were load noise.

Level 17 now runs to 6,010 on lavapipe with the guard. That run has not yet been made on the real GPU.

## 0.1: solid 60 (2026-11-17)

The goal for release 0.1: a solid 60 at 5120 x 1440 with the original graphics (Options > Graphics = Original: `RAC2_AO=0`,
`RAC2_LOD=0`). On a quiet machine the averages were above 60; the 1 % lows were not (40 .. 55 on many levels at the test settings).
Branch `claude/solid60`, on polish dca5cba.

### How the slow frames were found

Headless, the scripted run, `RAC2_PROFILER_CSV`, frames 4,201 .. 5,400 (the level in play). The machine was loaded throughout (load
9 .. 18: six `ovl_oracle` processes, other sessions' builds), and that load is most of what a 1 % low measures here: in most frames
over 16.7 ms every stage of the pipeline is slower at once, and twice a whole-machine stall of 100 ms .. 2 s held every thread
together. So the CSV alone could not tell the game's own spikes from the machine's. Two testing switches did:

- `RAC2_VSYNC_RUSAGE=<ms>`: a vsync of the game's thread longer than `<ms>` prints its wall time, its CPU time (user, system), its page
  faults and its context switches (voluntary: it waited; involuntary: it was preempted). A spike with its CPU time is the game's own;
  a spike without is a wait or the machine.
- `RAC2_SAMPLE_VSYNCS=<a>-<b>,<c>,...`: the sampler (`RAC2_SAMPLE_PROF`) only during those vsyncs, so one spike's own stacks.
  (`prof::vsyncs_total()` is one behind `kernel_vsyncs()` during a vsync: vsync 4,933's code is sampled as 4,932.)

What made the slow frames, by cause:

| cause | thread | where | fix |
|---|---|---|---|
| the moby scene never reset: 70 entries a vsync kept since the start, its doublings 6 .. 12 MB copies and 1,500 .. 2,950 page faults | game | level 13 at 4,011, 4,116, 4,349, 5,224 (25 .. 37 ms frames) | `RAC2_MOBY_SCENE_FRAME` |
| a moby asset file (1 .. 3 MB) read and parsed at a part's first use | game | level 13 at 4,977 (1,743 faults, 9 ms of system time) | `RAC2_MRP_MOBYS_KEEP` |
| a GS pipeline made at its first use, 15 .. 55 ms for a third of a level's 30 .. 40 | drawing | level 9 at 4,353 (28 .. 80 ms frames); every level from its load | `RAC2_PIPE_WARM` |
| a slow vsync of one GS stage holding the game's next | game (waiting) | everywhere, mostly with the machine loaded | `RAC2_GS_DEPTH=2` (measured, not the default) |
| the game's own load after a disc read: 40 .. 60 ms of CPU in one vsync after a few idle ones | game | level 13 at 4,933, level 9 at 4,616 | not fixed |
| the game's code, 12 .. 19 ms of CPU a vsync on the loaded machine | game | levels 6, 7, 9, 13, 21 | not fixed |

Not causes: glibc returning memory to the system (`GLIBC_TUNABLES` with a 1 GB trim threshold: the same faults), the VIF1 REF pages
(`RAC2_VIF1_REF_PTR=0`: the same faults), first-use texture images (round 9's blocks), the sound.

### The moby scene (`RAC2_MOBY_SCENE_FRAME`, 1 by default)

`moby_scene_begin_frame` (src/game/ovl/moby_scene.cpp) began a frame only when the draw observer was the scene's own. `moby_native_init`
puts its own observer in front (calling the scene's), so with the MRP's native mobys -- always, with the MRP -- no frame ever began:
`g_building` kept every moby drawn since the boot, about 70 a vsync on level 13 (65,536 entries of 184 bytes, each with two vectors, by
vsync 5,224: tens of MB an hour of play, never freed), and each doubling moved the whole vector on the game's thread. Now a frame
begins whenever the scene's observers are installed. The skip of the mobys' skinning, the scene's one reader, decides the same: level
13 to 5,400, 77,151 records skipped either way. 0: as before.

### The moby assets kept (`RAC2_MRP_MOBYS_KEEP`, 1 by default)

The native mobys' index (`build_index`, its own thread at the start) reads every asset file (`mobys.mrpm` of each level, armor,
gadgets: 68 MB) to hash their parts, then dropped them; a part first met in play then read and parsed its whole file again on the game's
thread. The index's thread now keeps what it read (`g_loaded`, before `g_ready`). 32 MB more resident. 0: as before.

### The GS pipelines made before the first frame (`RAC2_PIPE_WARM`, 1 by default)

`VkGsDevice::pipeline` made a pipeline when a draw first wanted its key, on the drawing thread; RADV took 15 .. 55 ms for about a third
of them each run (`RAC2_PIPE_STATS=1` lists them with their vsync). Now each key made is appended to `gs-pipelines.keys` and the
pipeline cache's data (`vkGetPipelineCacheData`) saved to `gs-pipelines.cache` when the device goes, in the data folder's
`gpu-cache/` (`platform::data_dir()`: `~/.local/share/rac2-native/gpu-cache` on Linux). At the next start the cache is created from that
data (the driver checks its header) and the noted keys' pipelines made before the first frame (`GsDevice::warm_pipelines`, from
`GsCore::init`). The 55 keys the boot and levels 1 .. 26 made (the tours, and 5120 x 1440 with the original graphics) are built in
(`kWarmKeys`), so the first start makes them too: 191 ms with an empty folder, 11 ms from the saved cache, and no pipeline made in play
on level 13 (`RAC2_PIPE_STATS=1`). A key not among them (another setting's) is made on use once, then noted.
`RAC2_PIPE_WARM=<folder>` keeps them there (the tests'); 0: as before.

### The GS threads two vsyncs behind (`RAC2_GS_DEPTH=2`: measured, not the default)

The game's vsync waits for the GS threads (the VU1 stage, the MRP reader, the drawing) to have finished the vsync before: one vsync in
flight, so a slow vsync of any stage holds the game's next (in level 13's slow frames, half the time over 16.7 ms was that wait).
`RAC2_GS_DEPTH=2` lets the game wait for the vsync before that one instead. It is safe because what the stages are handed is theirs
(copies, records, host objects, and the VIF1 REF pieces by address under their pages' guard: a write waits until the pieces read from
the page are done, whatever the depth), and whatever reads the GS or the VIF1 from the game's thread drains them first, as before. The
window's picture count (`GameThread::shown_`, which `wait_picture` paces on) was counted at the start of the game's next vsync, as if
the vsync before had been drawn; with a depth of 2 the last GS thread tells it as it finishes each vsync (`rc::gpu_vsync_drawn_async`).

Measured headless with one binary, `RAC2_GS_DEPTH=1` and 2 in turn, three pairs on each of levels 4, 13 and 19 (load about 9): the 1 %
lows the same (level 4 47.7 / 45.0, level 13 54.7 / 54.9, level 19 60.9 / 65.8, the means of three), the averages 0 .. 10 % higher.
With 2 the window would show each picture a vsync (16.7 ms) later. So the default stays 1; 2 is the switch to try in the window,
paced, on a quiet machine, where a stage's slack could absorb its spikes.

### Checks

Against polish dca5cba's binary, with every new switch at its default:
- EE memory at vsyncs 3,000, 3,600 and 3,900 on levels 1, 7 and 22: the same byte for byte (9 of 9); their pictures every 300 vsyncs
  from 3,000 (2560 x 720, the original graphics) the same (12 of 12); their behaviour traces to 3,910 the same.
- `tools/test/run_tours.py`, polish's binary then this one with polish's as the golden: 26 of 26 tours' traces the same (boot to 6,600,
  levels 1 .. 26 but 18 to 5,000, 17 to 4,500), their 104 pictures the same byte for byte. (Run before the built-in keys were added:
  those only make pipelines earlier.)

### Before and after

`rac2-boot` at 5120 x 1440, the original graphics, frames 4,201 .. 5,400 (level 17: 3,301 .. 4,500, its load inside), one level at a
time, polish's binary and this one in turn; 1 % low (fps), frames over 16.7 ms and the worst frame (ms), polish / this branch.

On a quiet machine (load 3.5 .. 4, one `ovl_oracle`), the final binary, two passes in opposite orders:

| level | pass 3 (new first): 1 % low | over 16.7 | worst | pass 4 (polish first): 1 % low | over 16.7 | worst |
|---|---|---|---|---|---|---|
| 1 | 68.0 / 65.6 | 0 / 1 | 16 / 73 | 67.9 / 67.8 | 0 / 0 | 16 / 15 |
| 3 | 60.9 / 61.4 | 2 / 1 | 19 / 17 | 60.2 / 61.7 | 3 / 2 | 20 / 17 |
| 4 | 54.6 / 54.3 | 7 / 10 | 32 / 30 | 54.5 / 53.4 | 7 / 11 | 32 / 30 |
| 6 | 50.2 / 52.3 | 144 / 92 | 20 / 20 | 56.6 / 49.9 | 10 / 92 | 19 / 20 |
| 7 | 65.1 / 70.1 | 2 / 2 | 23 / 20 | 68.7 / 62.9 | 2 / 2 | 18 / 28 |
| 9 | 55.1 / 55.3 | 8 / 12 | 21 / 24 | 55.6 / 56.4 | 8 / 7 | 25 / 23 |
| 12 | 49.4 / 58.3 | 4 / 3 | 43 / 41 | 49.5 / 49.1 | 2 / 6 | 46 / 41 |
| 13 | 68.4 / 69.4 | 1 / 1 | 19 / 20 | 65.9 / 68.0 | 1 / 1 | 21 / 19 |
| 14 | 72.0 / 74.2 | 0 / 0 | 17 / 15 | 75.0 / 88.2 | 0 / 0 | 15 / 12 |
| 17 | 32.9 / 27.4 | 8 / 40 | 110 / 121 | 30.1 / 30.8 | 21 / 48 | 114 / 116 |
| 19 | 60.4 / 59.9 | 2 / 4 | 18 / 18 | 60.6 / 61.3 | 2 / 2 | 17 / 17 |
| 21 | 42.9 / 41.7 | 164 / 158 | 24 / 26 | 43.5 / 43.3 | 165 / 166 | 24 / 24 |
| 22 | 53.1 / 53.2 | 209 / 176 | 19 / 20 | 53.3 / 61.5 | 151 / 6 | 20 / 17 |

On the loaded machine (load 9 .. 21, five `ovl_oracle`), the branch with `RAC2_GS_DEPTH=2` then on, two passes:

| level | pass 1 (polish first): 1 % low | over 16.7 | worst | pass 2 (new first): 1 % low | over 16.7 | worst |
|---|---|---|---|---|---|---|
| 1 | 38.1 / 39.2 | 94 / 31 | 34 / 43 | 60.9 / 40.7 | 4 / 53 | 18 / 30 |
| 3 | 38.2 / 38.2 | 392 / 321 | 37 / 33 | 54.1 / 51.2 | 9 / 118 | 34 / 21 |
| 4 | 29.9 / 37.1 | 179 / 219 | 40 / 32 | 39.4 / 32.0 | 41 / 191 | 47 / 55 |
| 6 | 19.0 / 21.3 | 500 / 379 | 91 / 69 | 41.2 / 40.8 | 55 / 97 | 32 / 28 |
| 7 | 30.2 / 33.2 | 156 / 118 | 49 / 42 | 29.1 / 36.0 | 121 / 102 | 53 / 55 |
| 9 | 30.5 / 32.4 | 220 / 152 | 52 / 47 | 23.2 / 24.3 | 199 / 142 | 55 / 71 |
| 12 | 32.6 / 36.1 | 58 / 18 | 54 / 77 | 33.1 / 40.9 | 19 / 3 | 78 / 74 |
| 13 | 34.3 / 43.2 | 85 / 25 | 50 / 29 | 43.3 / 62.3 | 21 / 2 | 38 / 34 |
| 14 | 42.7 / 48.1 | 44 / 21 | 30 / 26 | 70.4 / 70.8 | 3 / 2 | 20 / 22 |
| 17 | 12.7 / 17.9 | 96 / 90 | 170 / 128 | 15.5 / 19.1 | 41 / 24 | 181 / 186 |
| 19 | 38.4 / 51.5 | 95 / 20 | 32 / 21 | 56.3 / 58.0 | 6 / 6 | 23 / 22 |
| 21 | 26.7 / 29.7 | 299 / 218 | 43 / 41 | 31.9 / 40.1 | 157 / 157 | 50 / 27 |
| 22 | 63.3 / 49.0 | 5 / 84 | 18 / 23 | 50.3 / 52.0 | 79 / 60 | 22 / 21 |

Loaded, the branch was ahead on most levels (level 13 34 -> 43 and 43 -> 62, level 19 38 -> 52), within a noise that turned level 22's
pair around between the passes. Quiet, the two are the same within the noise: the spikes these fixes remove fall past frame 5,400
(level 13's 5,224 stays inside but costs 21 ms when the machine is idle), grow with the time played (the moby scene) or come once per
start (the pipelines: the windows above follow the level's load, where most were made). Two level 4 runs with `RAC2_PIPE_WARM=0` showed
them again (worst frames 50 .. 60 ms, against 32 with it).

### What is still missing for a solid 60

(Uncapped. Paced to 60, as the player plays, levels 4, 6, 21 and 22 lose no slot: "What the player gets", below, supersedes this list
for the GPU.)

On the quiet machine the 1 % lows at or above 60 on levels 1, 3, 7, 13, 14, 19; under it on 4 (54), 6 (50 .. 57), 9 (55), 12 (49 .. 58),
21 (42 .. 44), 22 (53 .. 62), 17 (its window holds its load). What holds them, from the same runs' CSVs:

- **The GPU** (levels 6, 21, 22, 4): with the original graphics the game's code is 3 .. 4 ms a vsync on a quiet machine; the slow frames
  are the GS command buffer's 12 .. 18 ms of GPU time, every other stage waiting for it ("Wait: GPU (command buffer slot)", "Wait: GS
  threads"). Two observations for the next round: one binary's GPU-bound runs come out in two modes 30 .. 40 % apart (level 22 93 or
  140 fps, level 14 155 or 220, level 1 129 or 200, back to back), and `pp_dpm_sclk` read about 600 MHz through a level 22 run. Both readings were the wrong device: the GS
  runs on the NVIDIA RTX 4070 Ti (the renderer prefers the discrete GPU), the amdgpu counters are the APU's Radeon 890M, which the game
  does not use. The two modes are the NVIDIA's performance states (below, "The game's GPU is the NVIDIA"). The per-pass cost: `RAC2_GPU_PASSES` (rounds 7 and 8: the sky, the world's ties, the EE's
  3D).
- **The game's own loads** (levels 9, 12, 13): after a few idle vsyncs waiting for the disc, one vsync does the work -- `wad_unpack`,
  the level's code, its VU0 code, the sound's stream commands: 39 .. 60 ms of CPU (level 12 at vsyncs 4,450 and 4,959, level 13 at
  4,933, level 9 at 4,616; 22 ms quiet). The PS2 drops frames there too; spreading or speeding that work is the next game-thread item.
- **The machine's load**: with the user's other processes running (load 9 .. 18) the game's thread itself takes 12 .. 19 ms of CPU a
  vsync on levels 6, 7, 9, 13, 21 (3 .. 4 quiet), and whole-machine stalls of 0.1 .. 2 s happen.
- `RAC2_GS_DEPTH=2` in the window, paced, is untested.

### What the player gets: paced to 59.94 Hz (2026-11-23)

Every number above came from uncapped runs, which measure how fast the pipeline can go, not what a player at 60 sees. `rac2-boot`
now paces like the window's game thread (`RAC2_BOOT_PACE=<vsync>`: from that vsync each vsync waits for its 1/59.94 s slot, a vsync
more than half a slot late starts the slots again; the late vsyncs counted at the end) and logs, ten times a second, the amdgpu's clock, the APU's power and its
VRAM and GTT -- not the game's GPU, see "The game's GPU is the NVIDIA" below; since 2026-11-24 also the NVIDIA's -- (`RAC2_HWMON_LOG=<file>`: the amdgpu hwmon's `freq1_input`, `power1_average`). One level 22
run unpaced and one paced: their behaviour traces the same over 5,410 frames (pacing changes the wall clock only), 141.9 fps unpaced against 59.9 paced.

Every level paced from vsync 3,600, frames 4,201 .. 5,400 (Aranos: no warp, 6,001 .. 6,600 paced from 5,400; level 17: 4,101 .. 4,500,
the stop rule; level 18 left out, as in the tours), 5120 x 1440, the original graphics, polish 008ced7 (this branch), a quiet machine
(no `ovl_oracle`, the load in the last column). Over 17.5 ms: a vsync later than its slot (a picture shown a refresh late); over 34
ms: two refreshes; slots missed: the window's slots the run took past its vsyncs; GPU over 16 ms: vsyncs whose GS command buffer took
longer than a slot (the window's own picture and UI not counted, so a margin); the clock and the power columns: the amdgpu's (the
APU's Radeon 890M and its package), not the game's GPU -- kept as measured, read them as the CPU side's power only.

| level | frames | over 17.5 ms | over 34 ms | slots missed | GPU over 16 ms | GPU median, ms | GPU clock, MHz | power, W | load |
|---|---|---|---|---|---|---|---|---|---|
| Aranos (boot) | 600 | 0 | 0 | 0 | 0 | 2.7 | 3100 (3100) | 36.7 | 4.31 |
| 1 | 1200 | 6 | 0 | 0 | 0 | 4.5 | 3083 (3016) | 46.9 | 4.39 |
| 2 | 1200 | 4 | 0 | 0 | 0 | 2.9 | 3011 (2825) | 50.5 | 4.68 |
| 3 | 1200 | 9 | 0 | 1 | 0 | 4.9 | 3079 (3002) | 48.2 | 6.35 |
| 4 | 1200 | 1 | 0 | 0 | 0 | 6.4 | 3053 (2934) | 48.8 | 7.44 |
| 5 | 1200 | 1 | 0 | 0 | 0 | 4.4 | 2926 (2819) | 54.1 | 7.90 |
| 6 | 1200 | 3 | 0 | 0 | 0 | 6.4 | 2952 (2785) | 52.6 | 7.40 |
| 7 | 1200 | 3 | 1 | 3 | 0 | 4.7 | 3090 (3043) | 45.6 | 7.91 |
| 8 | 1200 | 4 | 0 | 1 | 0 | 5.0 | 3069 (2994) | 46.1 | 6.56 |
| 9 | 1200 | 8 | 2 | 5 | 0 | 5.2 | 3083 (3041) | 44.6 | 5.99 |
| 10 | 1200 | 0 | 0 | 0 | 0 | 6.2 | 2981 (2909) | 48.7 | 5.75 |
| 11 | 1200 | 0 | 0 | 0 | 0 | 5.1 | 3095 (2940) | 44.1 | 6.92 |
| 12 | 1200 | 3 | 2 | 9 | 0 | 4.5 | 3022 (2926) | 44.4 | 6.47 |
| 13 | 1200 | 2 | 0 | 1 | 0 | 4.1 | 3076 (2849) | 42.7 | 5.93 |
| 14 | 1200 | 2 | 1 | 32 | 0 | 5.0 | 3100 (3100) | 37.8 | 5.59 |
| 15 | 1200 | 0 | 0 | 0 | 0 | 3.8 | 3100 (3100) | 40.3 | 4.30 |
| 16 | 1200 | 1 | 0 | 0 | 0 | 3.8 | 3100 (3100) | 37.3 | 3.40 |
| 17 | 399 | 10 | 2 | 6 | 5 | 3.2 | 3100 (3100) | 30.8 | 2.69 |
| 19 | 1200 | 0 | 0 | 0 | 0 | 5.0 | 3078 (2995) | 43.9 | 2.56 |
| 20 | 1200 | 7 | 0 | 1 | 0 | 4.5 | 3070 (2924) | 44.0 | 4.47 |
| 21 | 1200 | 0 | 0 | 0 | 0 | 4.6 | 3100 (3100) | 32.8 | 5.40 |
| 22 | 1200 | 0 | 0 | 0 | 0 | 6.0 | 3046 (2844) | 38.9 | 3.53 |
| 23 | 1200 | 0 | 0 | 0 | 0 | 5.5 | 3093 (2985) | 40.0 | 3.46 |
| 24 | 1200 | 0 | 0 | 0 | 0 | 5.8 | 3071 (2931) | 37.3 | 4.42 |
| 25 | 1200 | 0 | 0 | 0 | 0 | 4.5 | 3060 (2900) | 41.5 | 4.13 |
| 26 | 1200 | 0 | 0 | 0 | 1 | 5.1 | 3100 (3088) | 31.7 | 4.70 |

At 60, 21 of the 25 levels lose at most one slot in 1,200 frames, and no level is GPU-bound: the GPU's median is 2.7 .. 6.4 ms a
vsync and no vsync of levels 1 .. 26 but 17 and 26 (five and one) takes it over 16 ms; (the NVIDIA at 60: below, mostly P2 at 1.8 .. 2.85 GHz on
the heaviest levels). The 1 % lows of 42 .. 56 the uncapped runs gave levels 4, 6, 21, 22 were the
uncapped rate's own (the GPU kept busy, every frame queued behind the last); paced, those four lose no slot. What does miss a slot:

- **the game's own loads** (out of scope: the PS2 drops frames there too): level 12 at vsyncs 4,450 (138 ms) and 4,959 (45 ms), level 9
  at 4,616 (71) and 5,263 (50), level 7 at 5,294 (61) and 4,604 (24), level 17 at 4,483 (57), level 3 at 4,558 (29) -- each after a few
  vsyncs whose game code is near zero, waiting for the disc;
- **level 17 after that load**: vsyncs 4,488 .. 4,491 take 27 .. 32 ms of GPU, then 15 .. 17 for a few. `RAC2_GPU_PASSES=1` there: the
  same draws, vertices and fragments as at 4,494 (6.5 ms), every pass 4 .. 6 times slower, a full-screen copy 1.43 ms against 0.29;
  found on 2026-11-24 (below): the NVIDIA's clock, down to 570 MHz
  (P8) through the load's idle vsyncs, raised again by its driver only some 200 ms later;
- **level 14 at 5,187**: one 551 ms frame with no stage busy (a stall of the whole process); two more runs: no slot missed.

Frames over 17.5 ms that miss no slot are vsyncs 1 .. 3 ms late that the next caught up; with V-Sync in the window such a picture still
shows a refresh late, so they are the count to watch (0 .. 10 a level). By their stages (the CSV's game code, its wait for the GS
threads, the GPU), outside the loads above: levels 1, 2, 4, 5, 9, 14, 20 -- all of theirs (1 .. 6 each) -- and most of level 3's show
the game's code 3 .. 8 ms, no wait, the GPU 2 .. 8 ms, yet the vsync 17.6 .. 19.3 ms: time spent outside every zone, between the
vsync's end and its slot. That was put on the pacing's sleep waking late; measured since (2026-11-24, below), it is not the pacing.
The rest: the game's code over a slot once or twice (level 3 at 4,398, 18 ms; level 6 at 4,760 .. 4,761, 20 .. 21
ms; level 16 at 4,585, 18 ms), a GS wait (level 6 at 4,764, level 8 at 4,396 .. 4,397).

Conditions: the desktop held about 172 MB of VRAM today (gnome-shell and Chrome held 1.4 .. 1.5 GB in every earlier round), and the
slow mode of the earlier uncapped runs (the NVIDIA's performance state, below) -- level 22 at 93 fps with a 10 ms GPU median, against 142 fps and 6 today -- did not occur. In
that mode level 22's 17 .. 18 ms GPU frames would miss slots at 60 too; levels 22, 6 and 21 paced again with the desktop in its usual
use is the check left. Not measured here: the window itself (its present, the compositor), which these headless runs leave out.

**The pacing measured (2026-11-24).** `rac2-boot` now counts, at the end, how late the pacing's sleep woke past its target and how
late the yielding left the slot; `RAC2_PACE_SPIN_US` (the window's game thread and `rac2-boot` alike; 500 by default, as before) sets
how long before the slot the sleep ends. Levels 1 and 20, paced as above, 11 runs (load 2 .. 8, no `ovl_oracle`):

| | runs | frames over 17.5 ms (4,201 .. 5,400) | the sleep woke over 1 ms late | the yield left the slot over 0.5 ms late |
|---|---|---|---|---|
| 500 us (default), interleaved | 4 | 0, 12, 5, 1 | once (over 4 ms; that run) | -- (not yet counted) |
| 2,000 us, interleaved | 4 | 1, 2, 0, 0 | never | -- |
| 500 us, again | 3 | 1, 0, 0 | never | never |

The sleep wakes 0.5 .. 1 ms past its target up to ~80 times in 1,800 vsyncs and never reaches the slot (the 0.5 ms spin covers it);
the yield never left a slot late. The 12 of the second run sit in vsyncs 4,903 .. 4,993, where the MRP reader (15 .. 20 ms) and the
drawing (8 .. 16 ms) slowed -- the machine, not the pacing. So the default stays; the late
frames counted on 2026-11-23 were mostly the machine's load (other sessions' builds, load 4 .. 8). On a quieter machine levels 1 and 20
paced lose 0 .. 1 frames to 17.5 ms in 1,200.

**Whole-process stalls.** Level 20 at 4,896 (266 ms) is the same as level 14's 551 ms at 5,187: no stage busy, and the hwmon thread's
100 ms samples also stopped for 380 .. 590 ms -- every thread of the process held at once. Both came with other work on the machine
starting or ending (a container started by another session's work about a second later; a 5 s, 346 MB process' scope ending 0.3 s
before), two in about 35 paced runs. Nothing in the game's code; not something the game can fix.

### The game's GPU is the NVIDIA (2026-11-24)

This machine has two GPUs: an NVIDIA GeForce RTX 4070 Ti and the APU's Radeon 890M. The renderer prefers the discrete one
(`vk_renderer.cpp`), and `nvidia-smi` lists `rac2-boot` with 837 MB on it. The amdgpu hwmon logged before (clock 2,785 .. 3,100 MHz,
VRAM and GTT fixed at 172 / 13 MB, `pp_dpm_sclk`'s 600 MHz) was the integrated GPU, which the game does not use, so those numbers say
nothing about its GPU. `power1_average` is the APU package's power, i.e. the CPU side. `RAC2_HWMON_LOG` now also logs the NVIDIA through
NVML (`libnvidia-ml.so.1` opened at run time: `nv_mhz, nv_w, nv_mem_mb, nv_util, nv_pstate`).

The NVIDIA's driver picks its clock from how busy the GPU is. At 60 it is a third busy, so it stays in its saving states:

| run (polish 3c7bc95 + NVML log, quiet: load < 1) | frames over 17.5 ms | GPU max / p99, ms | NVIDIA MHz mean (min .. max) | W | busy | performance states (10 Hz samples) |
|---|---|---|---|---|---|---|
| level 22, paced, 4,201 .. 5,400 | 0 | 11.1 / 10.9 | 2,511 (1,845 .. 2,835) | 54.5 | 36 % | P2 152, P3 32, P5 14 |
| level 6, paced | 0 | 11.4 / 11.1 | 2,078 (1,140 .. 2,850) | 46.1 | 39 % | P2 99, P5 99 |
| level 4, paced | 0 | 10.4 / 9.7 | 2,530 (1,935 .. 2,850) | 50.2 | 33 % | P2 153, P3 30, P5 14 |
| level 17, paced, 4,101 .. 4,500 | 8 | 28.3 / 28.1 | 1,637 (570 .. 2,850) | 38.3 | 22 % | P2 25, P5 34, P8 8 |
| level 22, uncapped, 4,201 .. 5,400 | (187 fps) | | 2,835 | 133.3 | 96 % | P2 68 |

The heaviest levels at 60 keep at least 5 ms of margin even in their slowest vsync. Level 17's load is the exception. Through it
(vsyncs 4,470 .. 4,487) the GS draws next to nothing (1 ms a vsync), the driver steps down to 1,080, 945, 765, 630 and finally 570 MHz
(P8). The first real frames, 4,488 .. 4,493, then take 27 .. 28 ms of GPU each: the same work as 4,496's 6.5 ms, at a fifth of the
clock. The driver raises it about 200 ms later (17.7 ms at 4,494, 12.9 at 4,495, 6.5 from 4,496). That is the "every pass 4 .. 6 times
slower" seen with `RAC2_GPU_PASSES`. Other loads are shorter, or keep the GPU busier, so the clock never gets that low. Uncapped, the GPU
is 96 % busy at P2: that explains the "two modes" of the earlier uncapped runs (which state the driver had picked, plus
gnome-remote-desktop, which also uses the NVIDIA: 197 MB). Today, uncapped, level 22 runs at 187 fps.

Not fixed: the game has no portable way to ask for a clock. The levers would be `VK_NV_low_latency2`'s `lowLatencyBoost` (the driver
supports it; it needs the window's swapchain, so it is untested headless, and it trades power for the clock all the time) or the
player's own NVIDIA setting ("Prefer maximum performance"). Six frames right after a load, while the level appears, is the whole cost
seen at 60.

## What the game holds as it goes on (2026-12-24)

A look at every cache and per-level table of the port and of its MRP, for what is never let go. In play the memory grows by the
templates' own words, about 1 MB a 1,000 frames on level 3 (measured with the geometry shared, 2026-12-14); the rest grows with the
levels visited. Sizes marked (e) are worked out from the code, not measured.

| What | Held | Bound |
|---|---|---|
| the exported textures (`texture_assets.cpp`, `world_assets.cpp`) | the whole `.mrpt` file of each kind and level a texture was asked of: a few MB a level (e), a level's mobys taking those of others | now only the textures drawn, each once, read by themselves (`formats::TextureFile`); never freed: gs_core keeps their addresses |
| the skies (`sky_native.cpp`) | each level's shells and its textures twice, indices and RGBA: 1 to 3 MB (e) | now the last two; a frame holds its own |
| the shrubs' colour lists (`world_direct.cpp` `lists`) | one a template, 2 bytes a vertex and 60 of the map (e), so one more each time the ring of texture slots makes a template | now one a geometry |
| the world's assets (`world_assets.cpp` `g_loaded`) | a level's classes | 4 levels |
| the mobys' assets (`moby_native.cpp` `g_loaded`) | every file's, 32 MB | constant, on purpose (`RAC2_MRP_MOBYS_KEEP`) |
| the records, class packets, decoded parts by address (`g_records`, `g_classes`, `g_by_addr`, `g_ram_decoded`, `g_class_data`) | | 8,192, 65,536, 65,536, 4,096 entries, 32 MB: emptied when full |
| the moby chunks' templates by VU1's memory (`vu1_moby.cpp` `chunk_template`) | one for each place a chunk's textures were loaded at, 24 KB each: 239 MB on Endako five minutes into a run, the camera turning (measured, 2026-12-25) | now without the packets nothing reads again, some 3 KB each (e); at 16,384 the half used the longest ago goes, where all of them did |
| the templates (`tie_mrp.cpp` `g_templates`), their keys (`g_known` and the game thread's copy, `world_direct.cpp`, `moby_direct.cpp`) | the ring's: about 1 MB a 1,000 frames | now those drawn in the last 3,600 frames ("The templates let go", below) |
| the templates' geometry (`g_geos`; gs_core's `tie_refs_`) | some 1,200 a level, 10 to 20 MB (e) | **none**: grows with the levels visited |
| the blocks of the textures' GPU memory (`vk_gs_device.cpp` `sub_blocks_`) | 32 MB each, used again by size class | the most a level needed |

**The drawing's items (2026-12-25).** On Endako, the camera turning for 30 minutes, the process went from 700 to 980 MB, less and less
fast (48 MB a step at first, 7 at the end), and the templates held under 8 MB of it. The code has one store of that shape: the items the GS
stage hands to the drawing (`rc_gpu.cpp`, `DrawStage`), up to some 64 batches of 256. A slot kept the vertices' storage of the largest run it
ever carried (768 vertices of 40 bytes: 30 KB) and an upload's bytes (up to 256 KB), so each slot grew until it had met the largest. They now
keep 48 MB in all (`RAC2_DRAW_KEEP_MB`, 0: as before): past it a few batches let theirs go at each vsync (`runtime/recomp/draw_batches.h`).
It is not the growth measured (below). To see who holds what:

- `RAC2_MEM_STATS=3600` prints every minute the resident memory (the process's own, files, shared), the C library's (in use, free in its
  heaps, large blocks) and the size of each cache that could grow: the drawing's items, the records' pools, the decoded textures still held,
  the mobys' tables, the walk's. What is in use and in none of them is somewhere else; free memory that grows is fragmentation.
- `RAC2_MEM_TRIM=1` with it gives the free memory back to the system before each print: a resident size that falls was fragmentation.

**Measured (2026-12-25, dev 49d04bf, Endako, the camera turning for 15 minutes).** The limit above is not the cure: 645 MB at two minutes,
1,005 at sixteen, the items' storage at 18 MB. All of the growth is memory in use of the C library's (325 to 665 MB): its free memory
(116 to 153 MB), the files mapped and the driver's shared memory stay as they were, so it is neither fragmentation nor a mapping of the
driver's. Named: 160 MB of decoded textures, 22 of the rest. Not named: some 160 MB, for which the code has these stores:

| Store | Held | Now |
|---|---|---|
| what the drawing's slots drew last (their textures, a tfrag's record: 5.5 KB) | up to 6,912 slots, 38 MB of records; a batch is handed on at each transfer and vsync, so its last slots are seldom filled and kept things minutes old | let go as the batch is handed on (`DrawBatches::handed`), and by the batch free the longest at each vsync |
| the replica's list of TEX0s | some 150 bytes each, without a limit; the ring of slots makes ever new ones | 65,536 with the next engine (rac-engine docs/gs.md 16) |
| the replica's decodes, gs_core's tables by a decode's id | the same texture once for each slot it was loaded into: 128 MB and more; the tables some 20 MB | with a later engine one for each texture, wherever it is loaded |

How much each of them held there was worked out from the code, not measured.

**Measured again with the first and the third (2026-12-25, engine fa03400, the same route).** 909 MB at sixteen minutes instead of 1,005,
less and less fast. The decoded textures fell from 164 to 91 MB, the tfrags' records are 0.3 MB. What has no name is the same as before,
464 MB (246 at two minutes), so the slots were not what grew there, nor the tables by a decode's id: their numbers halved and it did not
move. Two tools for the next run:

- `RAC2_MEM_STATS` says of the decoded textures how many have the texels of another, how many its colours with another alpha, how many are
  mip levels made up, and how many were not drawn since the line before.
- `tools/profile/heap_sites.cpp`, preloaded, samples every malloc of the process, the driver's too, and writes what is held by call stack;
  `heap_sites_report.py` sorts the call stacks by how much they grew between two snapshots. Its first lines say how to use it. Not in a run
  that measures frame times.

### The templates let go (2026-12-24)

The game's ring of texture slots brings a class back with other texture addresses, a template each time. One not drawn for 3,600 frames
(a minute; a frame without a record, a pause's, does not count) is now freed. The first template of each geometry stays: the others and
gs_core's tables (`tie_refs_`, `tie_bases_`) go by its address, so the engine needs no change. The code is
`runtime/mrp/template_life.h`.

Raw pointers to a template are in four threads' hands. No count is kept per record: the template goes down the same queues as the records,
behind the last of them, and each thread forgets it as it passes. Who holds what, and until when:

| Thread | Holds | Until |
|---|---|---|
| any | the table (`g_templates`), the one owner | `tie_retire`, on the game's thread at the end of a VIF1 chain (64 looked at a frame) |
| the game's | the walk's keys (`KnownTemplates`, `ClassSlot`), a block's plan | `world_direct_forget`, right after; not while a plan waits for its turn |
| the VU1 stage's | the classes' tables, what VU1's memory holds (`TemplateCache`) | `Stage::kTplDrop` reaches it: what the walk made with the template came before |
| the VU1 stage's | the mobys' templates and their variants (`TiePin`) | they are dropped there; a pinned template goes back to the table |
| the GS stage's | the records (`TieDraw::t`) | `Stage::kTplDrop` reaches it: what the VU1 stage made came before |
| the drawing's | the primitives | the drawing has done the items made by then (`TemplateGrave`, as `tie_keep` for the records), then it is freed |

The age only chooses. A template chosen while still in use is made and learnt anew, as a class seen for the first time: never read once
freed.

- `RAC2_MRP_TPL_KEEP=<frames>`: how long one is kept; 0 for good, as before; a small number tests the way out.
- `RAC2_MRP_TPL_STATS=<frames>` (testing): every so many frames how many are held, made and freed, and their KB. With
  `RAC2_MRP_TPL_KEEP=0` it measures the build as before.
- `rac2-mrp-template-life-tests`: the four threads with the real tables and queues of its own, for `-fsanitize=thread` and `address`.

Not measured in the game yet.
