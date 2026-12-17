# The MRP

The MRP (after rac1-native's "Modern Rendering Pipeline", without its new lighting) draws the game's 3D models from
what their VU1 programs are given, not from the GS packets those programs kick. The pictures are the same, bit for
bit: every vertex is worked out with the VU's arithmetic, in the order the program works it out. The point is speed.
A VU1 program run per instance, a packet built in VU memory, then parsed again by the GS replica, becomes one record
per instance and one template per model, expanded where it is cheapest.

It covers the three kinds of models the VU1 programs draw most:

| VU1 program | micro image | draws | starts | MRP |
|---|---|---|---|---|
| `e69a22593ba80e82` | `884397c4944830c3` | ties (the level's static models) | 0x10 init, 6 / 8 a class's packet, 0 an instance | hand port + templates, vertices on the GPU |
| `617e427100e072d3` | `0a0a7b2a73fe6325` | shrubs (small static models) | 0x11 / 0x15 a class, 0x63 its instances | hand port + templates (the ties' records) |
| `7cd6461a1108d0ef` | `06ed22432b54ec4b` / `9292219a28496d1b` | mobys (moving models) | 0 init, 0xa with clipping, 0xe without | hand port of 0xe, templates per chunk structure |
| `f42c16b8b9f7e9f8` | `c7b7978a…` | tfrags (the terrain) | 2 .. 0x14 | none (light) |

`RAC2_PASS_STATS=<from vsync>` prints at exit the time each program costs per vsync on each thread: its VU1 run
(the VU1 stage's thread), its packets on the GS replica, its drawing (`GsCore`); `RAC2_VU1_DROP=<name text>` drops the
kicks of the programs whose name holds the text (what a program is worth, at most).

### What a skipped program must leave: the clip flag

Two VU1 starts read the clip flag before they have made their own: the near ground's clipping program (`2a1b011291666a63`, 0x002) and the
EE strips' (`3dc739c28ad6ece5`, 0xe). Every start of the tfrag program, which runs before the first, leaves it 0 (190,000 starts on levels 1,
2 and 4, 2026-12-16); where its records stand for it the flag is now set to 0 (`vu1_tfrag.cpp`, and `kTfragSync` in `rc_gpu.cpp`). Before, the
clipping program's packets were wrong in 730 of 4,810 starts on level 4, 287 of 6,859 on level 1, 32 of 3,066 on level 2. It is not the tearing
of issue #26: in the first 60 wrong starts looked at on level 4 only the ADC bit of the first strip's first two vertices differs, and those two
never complete a triangle, so nothing drawn changes (42 pictures of levels 1 and 4 are the same with and without it). No VU1 program reads the
MAC flags.

`RAC2_VU1_CLIP_TEST=1 RAC2_MRP_WORLD_DIRECT=0` runs each start on copies of its state, the flag 0, all ones, as found and as the programs before
it would have left it, and counts what differs (`KICKS WRONG` must be 0). `RAC2_MRP_TFRAG_RUN=2` says when a tfrag start leaves another flag than 0.

### Every VU1 program `RAC2_PASS_STATS` names (checked 2026-11-09)

The pass table names a program by the hash of its code range (`vu1 <hash> 0x0..<last>`), not by what it draws. What each
one is, found by dropping its kicks (`RAC2_VU1_DROP`, level 1's pictures at vsyncs 3,300 .. 4,200), by the game code that
uploads its code (the `.vutext` offset its micro image's `fill` lines give, `tools/codegen/vu/vu1.txt`, + 0x100080: the
address of the VIF packet a `ref` tag sends) and by its disassembly:

| VU1 program | micro image(s) | starts | uploaded by | draws |
|---|---|---|---|---|
| `e69a22593ba80e82` | `884397c4944830c3` | 0x10, 6 / 8, 0 | the ties' pass | ties |
| `736ffd33c9602310` | `524e0bb3b7cae3e4` | 0, 4, 6, 0xa, 0xc, 0xe, 0x10 (the ties' layout) | the ties' pass | ties, a clipping program (100 CLIPW / FCAND / FCOR in its image against the ties' 27): those near the camera (level 1's big tree trunk, rocks) |
| `617e427100e072d3` | `0a0a7b2a73fe6325` | 0x11 / 0x15, 0x63 | the shrubs' pass | shrubs |
| `202c265b05300479` | `367c030231d09959` / `b188434bad7ab3b9` | 0x11 / 0x15, 0x63 (the shrubs' layout) | the shrubs' pass | shrubs, the clipping program (35 clip ops; the shrubs' own, none): those near the camera (level 1's stepping stones in the water) |
| `f42c16b8b9f7e9f8` | `c7b7978a49046dbd` | 2 .. 0x14 | `world_tfrag_cull` (level 1's 0x35f620: `.vutext` + 0x35f8, packet 0x103670) | tfrags (the terrain) |
| `2a1b011291666a63` | `5be2f08edb5dd722` | 0, 2 | `world_tfrag_cull` (`.vutext` + 0x70a8, packet 0x107120) | tfrags, the second program (66 clip ops): the ground near the camera (level 1's water-textured ground) |
| `7cd6461a1108d0ef` | `06ed22432b54ec4b` / `9292219a28496d1b` | 0, 0xa, 0xe | the mobys' pass | mobys |
| `48fd86081bc380de` | (the moby images) | 0 | the mobys' pass | (2 words: a few primitives) |
| `fe3067f86e1fab03` | `9c64d89c6204c25c` | 0, 0x15 | `particles_draw` (level 1's 0x325b58: `.vutext` + 0x10d8, packet 0x101150) | the particles: billboards, quads in the world, lines, streaks (docs/mrp-sky-fx-hud.md, "The particles from their records") |
| `3dc739c28ad6ece5` | `7f15ab8117d72bbf` (and three more with other code beside it) | 0xc (no clipping) / 0xe (clipping) | a helper (level 1's 0x2dfa70) five level objects' draws call (0x3861c0, 0x396964, 0x3ae7cc, 0x3bb0bc, 0x3c45ac) | the EE's 3D strips (STQ, RGBA, XYZ triplets transformed in place, fogged): level 1's faint layer over the water; next to nothing elsewhere |

Their cost (VU1 / GS replica / drawing, ms per vsync, polish b054b6c at 2560 x 720, the standard pad script, `RAC2_PASS_STATS=3000`):

| | level 1 | level 4 | level 7 | level 21 |
|---|---|---|---|---|
| `202c265b` shrubs, clipping | 0.12 / 0.23 / 0.04 | 0.06 / 0.08 / 0.01 | 0.14 / 0.16 / 0.02 | — |
| `736ffd33` ties, clipping | 0.15 / 0.09 / 0.01 | 0.17 / 0.10 / 0.03 | 0.47 / 0.18 / 0.03 | — |
| `2a1b0112` tfrags, second | 0.03 / 0.03 / 0.01 | 0.05 / 0.05 / 0.03 | 0.08 / 0.07 / 0.02 | 0.06 / 0.08 / 0.02 |
| `3dc739c2` EE 3D strips | 0.02 / 0.01 / 0.00 | ~0 | — | — |
| `fe3067f8` particles | 0.02 / 0.11 / 0.06 | 0.00 / 0.01 / 0.00 | 0.01 / 0.04 / 0.02 | 0.00 / 0.02 / 0.01 |

## Hand ports of VU1 programs

A VU1 program's generated port can be replaced, for one start, by a hand port (`src/game/vu1_*.cpp`):

```cpp
vu1::register_hand_port(hash, start, addr2, n2, hash2, vi_scratch, fn, name, vf_keep);
```

`hash` is the registered program's (the one whose code holds the start), `(addr2, n2, hash2)` a second code range the
start runs through (checked once per micro memory change), `fn` the port. It returns false to leave that call to the
generated port (the state untouched). What it must leave as the program does: the data memory, the kicks, the vi
registers not in `vi_scratch`, the vf registers in `vf_keep` (the others are the program's scratch: no start reads them
before writing them).

* `RAC2_VU1_HAND_VERIFY=1`: both run, the generated port on the state and the hand port on a copy; kicks, memory and
  registers compared on every call, a tally per port printed at exit (`[vu1-hand] … differing: kicks 0 memory 0 vi 0
  vf 0`). `RAC2_VU1_HAND_DUMP=<dir>` writes the first differing states (`hand_<n>.bin`, the capture format the
  harnesses read).
* `RAC2_VU1_HAND=0`: no hand port runs.
* `vu1::run_original(state, kick)`: from inside a hand port, the generated port it stands in for, run on a state of
  the port's own (the moby port learns its templates this way).

## Ties

`src/game/render/vu1_tie.cpp` (the instance draw, start 0), `runtime/mrp/tie_mrp.*` (templates, records, expansion),
`src/game/vu1_mrp.*` (a template from VU memory), `src/render/vk/shaders/tie_main.glsl` and `src/render/metal/shaders/tie.metal` (the vertex shader, Vulkan's and Metal's).

1. **Template.** When an instance is drawn, its class has been unpacked into VU memory (start 6 / 8): the vertices in
   four lists (single, dual, morphing), and the GIF packet with empty vertex slots. The template is those vertices and
   the packet with its slots zeroed (`mrp::TieTemplate`), interned by content and kept; its plan (`TiePlan`) is the
   packet read as the GS would read it: groups of A+D writes then strips of one drawing state.
2. **Record.** An instance is its matrix rows, its morph factor, its fog and one colour per vertex
   (`mrp::TieInstance`). The hand port hands it to `mrp::g_tie_sink` instead of filling the slots and kicking.
3. **Primitive.** On the GS replica, `Gs::tie_draw` makes the plan's A+D writes and one primitive of type 9 per group
   of strips (`Primitive::tie`, `tie_group`). Consecutive types 9 of one state join a run as the triangles do.
4. **Vertices on the GPU.** `GsCore` uploads each template's vertices once (`tie.vert`'s storage buffer), each
   instance's record per frame, and one 8-byte reference per output vertex (instance, vertex | its colour's vertex
   << 16). The vertex shader works the vertex out as the VU does: IEEE single rounding, no fused multiply-add,
   operands without denormals or infinities, results clamped, 1/w correctly rounded (on Vulkan
   `SignedZeroInfNanPreserve`; on Metal compiled without fast math, the products and sums in functions the compiler
   cannot fuse).

Instances whose alpha is not 0x80 are left to the generated port (the program rewrites their colours first).

A type 9 primitive goes back to triangles made on the CPU (`draw_tie_cpu`, those off the screen dropped there) only
where its vertices decide something: a texture inside the target it draws into (each triangle sees what the ones before
it drew, even while those rows are still clean: the first triangles dirty them); a texture the
drawing would download from a target (the download waits for the GPU). A texture inside another target the GPU drew
is read as a run's is, the copy taking all of it (T8H inside a 24-bit frame, a T8 found in the frame's copy, the same
format). Where the pixels are checked against the batch's (cover: AFAIL's two halves, a fragment reading its target),
the triangles are made on the CPU for the coverage only, as a run's are checked, and tie.vert draws them: the
triangles between two batch breaks handed on together. On level 22 that took the drawing thread from 61 % to 39 %
busy (`RAC2_CORE_STATS=1`: the type 9 primitives by path).

| env | |
|---|---|
| `RAC2_MRP_TIE=0` / `1` / `2` | off / on (the default) / every instance's packet expanded from its template and compared with the program's |
| `RAC2_MRP_TIE_PRIMS=0` | the records expanded into packets on the GS thread and read as kicks |
| `RAC2_MRP_TIE_GPU=0` | the triangles made on the CPU (`draw_tie_cpu`) |
| `RAC2_MRP_TIE_VERIFY=1` | the shader writes each vertex it makes to a check buffer (12-byte references), compared with the CPU's: 0 differences on 322M vertices (level 22) |

On level 22 the ties went from 1.29 ms per vsync on the GS replica and 1.45 ms of drawing to 0.23 and 0.75.

## Shrubs

`src/game/render/vu1_shrub.cpp`: start 0x063, the instances of a class the same program has unpacked (start 0x11 / 0x15,
still the generated port) into the class buffer at vi11. The class becomes a `TieTemplate` (`vu1mrp::template_from`),
cached per class and output buffer, and each instance a `TieInstance` (rows, fog, colours) handed to the ties' sink: the
shrubs are drawn by the ties' path from there on. `RAC2_MRP_SHRUB=0` / `1` / `2` as `RAC2_MRP_TIE`; `0` still runs the
hand port, kicking the packets.

## Mobys

`src/game/render/vu1_moby.cpp`: start 0x00e, a moby chunk drawn without culling or clipping (88% of the moby calls on
level 22). Start 0x00a, the same with back-face culling and the clipper, is data dependent and stays the generated
port.

A chunk holds up to 97 vertices (positions, colours and s t q as arrays, ITOF'd by the program), the constants and
the matrix, then the indices: strips, with A+D changes between them. The vertices change at every call (the models
move and bend), but what the program writes, and where, depends only on the indices, the A+D list and the constants:
the chunk's structure. So the port keeps a template per structure (a key over XTOP, vf27, the tags, the constants, the
indices and the A+D list) and works the vertices out per call:

* **Making a template.** The generated port runs (`vu1::run_original`) on two copies of the state. In both, each
  vertex's colour quadword is a marker naming the vertex, every quadword outside the chunk is a marker naming its
  address and lane, and vf12.w is a marker. The second copy also has other positions, s t q, matrix and fog. Each
  word written is then a vertex's ST / RGBAQ / XYZF2 (recomputed and checked against both runs), the fog (with ADC's
  3072 or without), a word kept or copied from the entry state, or a constant (the same in both runs). A structure
  whose words fit none of these is left to the generated port.
* **Drawing.** The vertices the template names are worked out (the matrix products in the program's order, x y z for
  the first two and z y x after; s t q times Q twice for the second vertex on two paths), the packets written and
  kicked in order, the rest of the memory and the registers set as the template says.

`RAC2_VU1_MOBY=0` turns it off. On the 27 levels (12M calls, `RAC2_VU1_HAND_VERIFY=1`) it differs nowhere from the
generated port and leaves nothing to it. On level 22 the moby program's VU1 time went from 1.24 to 0.96 ms per vsync.

The chunks whose template has a plan (`mrp::moby_intern`, `make_moby_plan`: the packets' A+D writes and strips read as
the GS reads them, a triangle whose third vertex has ADC left out) are drawn from records, as the ties: the record
carries the template, the constants, each occurrence's integers and colour (`moby_put`, about 2.7 KB a chunk), and the
GS replica hands each group of strips on as a primitive of type 9, whose vertices tie.vert's moby branch works out
(`mrp::moby_vertex`'s arithmetic). A mipmapped group's levels are those its vertices' Q pick, as the packets' triangles
do: the game uploads only the levels it draws with, and a far moby's base level holds another texture. The level falls
as |Q| grows and a pixel's Q lies between its triangle's vertices', so the GS replica works out only each occurrence's
Q (`mrp::moby_group_q`, once a chunk) and the levels of the group's least and greatest |Q| (checked on frames.py's 14
runs: 3.4M groups, the same levels as per vertex).

| env | |
|---|---|
| `RAC2_MRP_MOBY_DRAW=0` / `1` / `2` / `3` | the packets kicked / drawn from records (the default) / the packets kicked, each checked against the one its record makes / drawn from records, the skinning checked (each chunk's primitives against its packets', `Gs::moby_check`, went with rac2's own replica at the engine's GS, rac-engine docs/gs-g6.md) |
| `RAC2_MRP_MOBY_LIGHT=1` | (with `RAC2_MRP_MOBY=4` / `5`) the skinned vertices' colours lit by tie.vert (below); off by default |
| `RAC2_MOBY_LIGHT_CPU=1` | (testing, Metal) the device without the lighting: GsCore uploads the colours the CPU works out |

`RAC2_MRP_TIE_PRIMS`, `RAC2_MRP_TIE_GPU` and `RAC2_MRP_TIE_VERIFY` apply to them as to the ties. On 10 levels and
scales 1 to 3 (over 4.4M chunks), `=3` finds no chunk whose triangles, drawing state, textures or mip levels differ from
its packets'; `RAC2_MRP_TIE_VERIFY=1` on level 22, 130M vertices, none different.

**The skinning's lighting on the GPU** (`RAC2_MRP_MOBY_LIGHT=1`, with the skinning's vertices on the VU1 stage,
`RAC2_MRP_MOBY=4`): the VU1 stage works out a vertex's position and its normal through the matrix only, and leaves the
normal in VU1 memory where the colour goes (x y z, w the job's tag: a colour's w is a byte); the record carries the
record's light rows and an entry per vertex (`mrp::MobyLight`: the normal, or a colour as it is), its colour words then
alpha << 24 | the entry (the alpha does not depend on the normal: rows 3..5's w are zero in every record seen, `light_alpha`;
GsCore's alpha bounds keep reading it). tie.vert's moby branch lights the vertex as the game's thread does: every operation
rounded toward zero on its own and denormals flushed, the GPU's nearest results stepped toward zero by their exact errors
(fma for products, TwoSum for sums; the square root and the reciprocal the candidates' residuals). Wherever the CPU needs
the colours (the packets made from records, the CPU's vertices, a device without the lighting) `mrp::tie_col` works them
out once; where the program reads VU1 memory (a template refused, no plan) the moby draw makes them the colours first. On
6.7M dumped vertices of three levels the shader's colours were the CPU's bit for bit (without the stepping, 83 % differ);
`RAC2_MRP_TIE_VERIFY=1` checks every vertex tie.vert draws, its colour included. Off by default: on level 22 (GS-bound)
the lighting is about 3 % of the VU1 stage's work, and the records' extra bytes (128 a chunk, 16 a vertex) cost the GS
stage more (224 vsync/s against 230 with the colours worked out on the VU1 stage, 235 with the skinning on the game's
thread). The step for the MRP's own frame, where no chain is written.

## The GS replica's side

Two changes made the GS replica cheaper for every VU1 program, not only the MRP's:

* `Gs::packed_tris`: a VU-kicked PACKED tag of ST / RGBAQ / XYZF2 strips or triangle lists read in one pass
  (`RAC2_PACKED_TRIS=0` off, `=2` checked against the quadword loop in-process).
* Runs (`Gs::set_batch_runs`): consecutive triangles of one drawing state handed on as one primitive (`RAC2_GS_RUNS=0`
  off).

## Proving

The MRP's paths are exact, so the checks are in-process comparisons, not image comparisons (headless runs are not
deterministic past ~1400 vsync):

* VU1 hand ports: `RAC2_VU1_HAND_VERIFY=1` on every level (`[vu1-hand]` at exit).
* Templates against packets: `RAC2_MRP_TIE=2`, `RAC2_MRP_SHRUB=2`, `RAC2_MRP_MOBY_DRAW=2`.
* The type 9 primitives against the packets': `RAC2_MRP_MOBY_DRAW=3` (until the engine's GS, 2026-12-11: gone with rac2's own replica).
* The vertex shader against the CPU: `RAC2_MRP_TIE_VERIFY=1`.
* The pictures: `RAC2_DUAL` (the GPU against the software raster on the same frames) stayed within the usual ≤0.8% (gone with rac2's own replica at the engine's GS, 2026-12-11: `RAC2_GPU_GS=0` draws with the engine's raster).
