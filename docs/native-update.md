# The game update, native

The per-frame game update (the level's update driver, level 7's 0x365500, level 1's 0x3656a8: everything the game does in a
frame but draw it) still ran as recompiled code. This is the first cut at it: the part of it that is the engine's own (the
mobys' update loop and what it spends its time in), ported by hand for every level's copy, and the two reasons recompiled VU0
macro code fell back to the VU interpreter. What is left is mostly the levels' own code (each moby class's update function).

## Where the time went

`rac2-boot`, the scripted run (`tools/test/pad_scripted_run.txt`, `RAC2_VCLOCK=1`, a fresh copy of the saves), the test settings
(`RAC2_GPU_GS=1 RAC2_RENDERER=mrp RAC2_MRP_OUTPUT=5120x1440 RAC2_ASPECT=3.5556 RAC2_LOD=100 RAC2_AO=2`), the game thread sampled
from vsync 4,300 to 6,600 (`RAC2_SAMPLE_PROF`, `RAC2_SAMPLE_THREAD="game (rac2-boot)"`, `RAC2_SAMPLE_FROM=4300`; a sample every
0.5 ms; `tools/profile/sample_report.py --children / --under`). Level 7, the update driver 16.9 % of the thread's samples:

| under the update | level 7 (0x...) | what (level 1's copy; rac1-native's name) |
|---|---|---|
| 8.7 % | 0x3237a8 | the visible mobys' update loop (L1 0x322828; rac1 0x264848): per moby its animation step, its class's update function, its transform. The class functions (the level's own code) are 4.7 % of it |
| 3.8 % | 0x2a6e48 | the hero's update (its states; level code) |
| 2.0 % | 0x2cfbd0 | the camera's update (level 7's 0x422c38 under it) |

and the self time under it, by function:

| self | level 7 | what |
|---|---|---|
| 9.3 % | 0x30c870 | the joint chains' pose (L1 0x30c2c0; rac1's moby_pose_matrices_masked 0x254108): hand-written VU0 code, the joints a moby's chain needs (a hand, a weapon's muzzle) posed on the scratchpad |
| 7.3 % | VU0 micro 0x190..0x1ed | VU0's angle program: cos, sin, and the rotation of Euler angles; run by the micro program's cycle-by-cycle port |
| 2.6 % | 0x308840 | the visible mobys' queue (L1 0x308290; rac1 0x250768) |
| 2.6 % | `execute_cop2_instruction` | the VU interpreter, for COP2 macro ops the recompiler did not write inline (below) |
| 2.5 % | 0x2d7148 | the mobys a sphere reaches (L1 0x2d68b8; rac1's mobys_in_sphere 0x1f2868) |
| 2.3 % | 0x30d2d0 | a moby's whole local pose (L1 0x30cd20; rac1's moby_pose_eval 0x254b58) |
| 1.7 / 1.4 / 1.2 % | 0x2e49c8 / 0x2e4f08 / 0x2e4bb0 | libvu0-like atan2, matrix product, rotation (called from everywhere) |
| 1.5 % | 0x308f40 | the moby transform's second half (L1 0x308938's; rac1 0x250df8) |

Level 1 (15.6 % in its update driver) and level 22 (14.6 %) look alike: level 1 has the angle program at 5.8 %, the poses at 3.6 %
and 3.3 %, the interpreter at 2.8 %, mobys_in_sphere 2.6 %, the queue 2.4 %, and two more collision tests next to the ones
already ported (collision.cpp): 0x2d71e0 1.8 % and 0x2d59d0 1.5 %.

**Why `execute_cop2_instruction`.** `tools/recomp/recomp.py`'s `cop2_inline` wrote the VU0 macro ops inline except the
special2 group from 0x20 up, which it sent to `rc::cop2` (the interpreter) whole: that group holds the lower ops (VMOVE ...
VWAITQ, 0x30 up), the EFU's VDIV / VSQRT / VRSQRT (0x38 .. 0x3a) among them, and also the upper ops' ACC forms with Q, I or
no broadcast (VADDA, VSUBA, VMULA, VMADDA ..., 0x20 .. 0x2e), which the four-lane form (`cop2_fast`) already does. The EFU's
quaternion normalisations (VRSQRT + VWAITQ) in the pose code, the distance tests' VSQRT, the divisions: 2 to 3 % of the thread.

## What is native now

### The recompiler: the EFU and the ACC forms inline

`cop2_inline` writes VDIV / VSQRT / VRSQRT as `runtime/vu/vu_native.h`'s `vdiv` / `vsqrt` / `vrsqrt` on VU0's registers (Q at
once, as the interpreter does them in macro mode; the micro programs' ports use the same functions), VWAITQ as the wait for a
running micro program `rc::cop2` did before it (`rc::vu0_sync`), and lets the ACC forms (0x20 .. 0x2e) through to the four-lane
form. The proof is `tools/recomp/cop2_check.py` (every distinct such word of the generated code, 3,000 random VU0 states each,
special floats among them, the inline code against the interpreter): it now compares Q too and includes the four-lane header;
88 forms (74 EFU, 14 ACC), 0 differ; with one VSQRT deliberately replaced by a VRSQRT it finds that one. Level 7's fn_003.cpp:
52 `rc::cop2` calls before, 1 after; in all the images what remains is CFC2 / CTC2 and VSQI (1,599 sites, rare at run time).

### VU0's angle program as C++ (`src/game/ovl/update_vu0.cpp`)

The micro program at 0x190 .. 0x1ed (its code's hash 115121753a51f441, the same in every micro image the game uploads) has three
entries: 0x190 cos(vf1.x), 0x192 sin(vf1.x) (the angle folded into [-pi/2, pi/2] by MINI / MAX against +-pi minus itself, then
x + c3 x^3 + c5 x^5 + c7 x^7 + c9 x^9), and 0x1a3 the rotation rows vf20 .. vf22 (vf23 = vf0) of the Euler angles vf1.xyz: the
identity, then x's rotation written in (the sin / cos subroutine at 0x1c4), y's and z's multiplied in (the subroutine at 0x1e5),
an angle whose MAC Z flag is set (a zero) skipped. The generated port runs it instruction by instruction with VU0's pipeline
(stalls, the MAC flags' 4-cycle delay, the branches' delay slots) because the EE runs beside it; but every EE caller waits for
its end (QMFC2.I, or a macro op, which waits) before reading what it wrote, and touches none of its registers meanwhile, so
running it at once at the VCALLMS gives the same result. `vu0_sin_cos` / `vu0_euler_rows` do its operations in its order with
the same operand and result rules, the branch delay slots' ops included, the flags kept in locals (each op's MAC flag, the OR of
all of them for the status flag's sticky bits) and written once at the end, and leave every register it writes (vf, vi10 ..
vi15, ACC, I) and the MAC and status flags as it does (a first form that updated VU0's flags in memory op by op was slower than
the generated program): `RAC2_UPDATE_VU0_CHECK=1` runs the
generated program too from the same state on every call and compares the whole register file and the flags.

Its callers, ported over every image's copy (they have no globals: `same` lines): `vu0_cos` (L1 0x2e3a48, the images' table's
`vu0_tan`, which projection_setup calls), `vu0_sin` (0x2e3a60), `euler_rows` / `euler_matrix` (0x2e3cb8 / 0x2e3cd8), and the moby
transform (below).

### The mobys' update (`src/game/ovl/update_mobys.cpp`)

Rewritten from RC2's generated code with rac1-native's ports as the map (its ovl/moby_update.cpp and ovl/ovl_24_25.cpp: the same
functions with other offsets in the moby, +0x40.. instead of +0x50..):

- `moby_updates` (L1 0x322828): the queue, its head kept (`moby_first`), then per moby with state >= 0 the animation step unless
  flag 0x40, the class's update function (+0x64) through the dispatch, the transform unless flag 4. Its stack frame, `s0` and the
  return addresses as the original's (a class function sees them).
- `moby_visible_queue` (0x308290): the scratchpad's class chains and group marks, the draw-distance test (VU0's ops as it rounds
  them), the groups' lists, the flagged mobys' addresses, the chains linked in class order.
- `moby_anim_advance` (0x307f98): the frame position, the frames stepped forward or backward through the animation, the sound
  events (tail calls to `sound_event_start` / `moby_sound_update` with the original's arguments). The EE FPU's ops as the
  generated code rounds them (`rc::ps2d` / `ps2in`, `fpu::div`).
- `moby_transform` (0x308938) and `moby_transform_kept` (0x308ad8, the rows kept), and `moby_grid_move` (0x308658, with its blocks'
  0x308578 / 0x3085d8): since 2026-12-17 the engine's module `moby` (engine/docs/shared-moby.md), one copy for the four games. VU0's
  registers stay as they were, where the originals left the matrix in vf20 .. vf22 (below, "The shared mobys").

They call each other straight, not through the dispatch (`RAC2_GENERATED` naming one sends its calls back through it).

### The joint chains' pose (`src/game/ovl/update_joints.cpp`)

`moby_pose_masked` (L1 0x30c2c0; rac1's moby_pose_matrices_masked 0x254108, the map), hand-written VU0 code of about 660
instructions, rewritten as C++ on four lanes: the toSPR chain of the bind pose and the two key frames (the same tags and DMA
registers written, the same sentinel waits), every joint's scale and bind translation on the scratchpad, frame A's and B's rotation
and translation records linked into two lists and blended by +0x44, the key quaternions blended two at a time (linearly when the
animation does not change, else along the shorter arc and normalised by VRSQRT), the layers (+0x50: each one's records brought by
their own toSPR transfer, blended by its weight) and the overrides (+0x54: composed, or blended), then each flagged joint's
quaternion made a matrix (scaled when its +0x1c is set) under its parent's. The VU's arithmetic kept lane by lane (operands and
results clamped, a multiply-add's product rounded first, the EFU as `vun::vrsqrt`), so the scratchpad is the original's bit for
bit; VU0's registers and flags are its scratch and not kept (its callers, the chain ports, reload what they read). Kept
instruction for instruction it was barely faster than the generated function (one function already, its time in the VU0 macro
ops' flags and clamps, not in the dispatch).

### The poses and the collision tests kept as they are (`src/game/ovl/update_pose.cpp`)

(The second round, below, made `moby_pose_local`, `mobys_in_sphere`, `sphere_mesh_collide` and collision.cpp's segment and
sphere tests native, the fourth `capsule_collide_v`; `moby_chain_pose` and `moby_chain_points_pose` are still these; `moby_grid_move`
is the engine's.)

Hand-written VU0 code (registers parked in 128-bit halves, the scratchpad's DMA started by its registers and waited for on a
sentinel word, the EFU's normalisations), kept instruction for instruction by `tools/recomp/port_body.py` as the collision tests
and the world passes are: one body each instead of the recompiler's split functions and their tail calls through the dispatch,
and now with the EFU and the ACC forms inline. Their calls to `moby_pose_masked` go straight to the native port. Measured,
they are no faster than the generated code (below): proved, they wait for the native rewrite `moby_pose_masked` got.

| port | L1 | rac1-native |
|---|---|---|
| `moby_pose_local` | 0x30cd20 | moby_pose_eval 0x254b58 |
| `moby_chain_pose` / `moby_chain_points_pose` | 0x30c158 / 0x30c000 | moby_chain_matrices 0x253fa0 |
| `mobys_in_sphere` | 0x2d68b8 | mobys_in_sphere_v 0x1f2868 |
| `capsule_collide_v` | 0x2d59d0 | capsule_collide_v 0x1f19a0 |
| `sphere_mesh_collide` | 0x2d71e0 | 0x1f3170 |

`collision.cpp`'s three tests (ported the same way before) had their EFU and ACC ops still through `rc::cop2` in their source:
written inline now as well (56 ops; the same forms `cop2_check.py` proves). It was the last of the interpreter under the update.

### The images' table

`tools/recomp/image_table.py` finds them in every level (the front end's moby code is laid out otherwise: they are 0 in its row,
`NOT_IN`, and not ported there): at their offset from `moby_pose`, `moby_anim_lerp_slots` or `moby_skin` (`AT_OFFSET`, checked by
their code compared as the other callees'), and `moby_updates` by its call of the queue (`CALL_AT`: the one function in each image
whose instruction at +0xc calls `moby_visible_queue` and whose code matches level 1's). `TAIL_CALLS` names the functions whose
jumps out of their extent are tail calls (`moby_anim_advance`'s two), their targets named as callees. 24 functions (the ports',
their callees') and 11 globals more (`moby_first`, `moby_groups_n`, `moby_group_lists`, `moby_queued_ids`, `anim_sound_frame`, `anim_slot_roots`, `grid_bits`,
`joint_mask`, `joint_tags`, `grid_query_out`, `coll_mesh`): 136 functions, 178 globals, all found, one address each.

## How they were proved

The scripted run, `RAC2_VCLOCK=1`, the test settings, a fresh copy of the saves each run, the port checker
(docs/oracle.md, `RAC2_PORT_CHECK`; one call in 3, up to 3,000 cases a port, vsyncs 3,900 .. 5,200; memory, registers, the
scratchpad's DMA and VU0's memory compared). A port called inside a checked call runs unchecked, and the ports call one another
straight (not through the checker's trampoline), so they were checked in groups, with `RAC2_GENERATED` keeping the callers that
would otherwise hide them (the update loop for the queue; the chain ports and the transform for the joints' pose and the grid):

| port | level 1 | level 7 | level 22 |
|---|---|---|---|
| moby_updates | 410 / 410 | 1979 / 1979 (every call) | 230 / 230 |
| moby_visible_queue | 410 / 410 | 405 / 405 | 230 / 230 |
| moby_anim_advance, moby_transform | 3000 / 3000 each | 3000 / 3000 each | 3000 / 3000 each |
| moby_transform_kept | 3000 / 3000 | 3000 / 3000 | 685 / 685 |
| moby_pose_masked (native; toSPR compared) | 2667 / 2667 | 3000 / 3000 | 907 / 907 |
| moby_chain_pose | 2667 / 2667 | 3000 / 3000 | 907 / 907 |
| moby_pose_local | 1229 / 1229 | 1212 / 1212 | 237 / 237 |
| moby_grid_move | 370 / 370 | 468 / 468 | 268 / 268 |
| mobys_in_sphere | 1196 / 1196 | 794 / 794 | 370 / 370 |
| capsule_collide_v | 438 / 438 | 287 / 287 | not called |
| sphere_mesh_collide | 438 / 438 | 287 / 287 | 230 / 230 |
| vu0_cos, vu0_sin, euler_rows, euler_matrix | 3000 / 3000 each | 3000 / 3000 each | 3000 / 3000 each |
| coll_tree_walk, segment_collide_v, sphere_collide_v (their EFU inline) | 3000 / 3000 each | 3000 / 3000 each | 3000, 2448, 1442 / as many |
| moby_chain_points_pose | not called | not called | not called |

The angle program: `RAC2_UPDATE_VU0_CHECK=1`, level 7 to vsync 5,000: more than 524,288 calls (the front end's and the level's),
every register and flag the same as the generated program's.

**Whole runs** against the build before this work (the same source but for it: the generated copies everywhere, and the
recompiler's `rc::cop2` for the EFU and ACC forms), `RAC2_RAM_DUMP` at vsyncs 4,400, 5,000 and 5,600 and the published picture
every 100 vsyncs from 4,000 (`RAC2_DUMP_PICTURE`): levels 1, 7 and 22, the RAM the same byte for byte at every dump and 17 of 17
pictures the same on each. This covers what the port checker cannot switch off: the recompiler's inline EFU and ACC forms.

## Their time

The game thread's CPU time (`RAC2_SAMPLE_CLOCK=cpu`, new: a sample every 0.5 ms of the thread's own CPU time; with wall time the
machine's other work, four sessions' builds and runs, made two runs of the same binary differ by a quarter), vsyncs 4,300 ..
6,000, the samples whose stack holds the level's update driver (L1 0x3656a8, L7 0x365500, L22 0x372c08), the generated copies
(`RAC2_GENERATED` naming every port of this work) against the ports, in the same binary. Ms of CPU a vsync:

| | level 1 | level 7 | level 22 |
|---|---|---|---|
| the update, generated | 1.132 | 1.309 | 0.799 |
| the update, ported | 1.083 (-4 %) | 1.004 (-23 %) | 0.660 (-17 %) |
| its mobys' update loop | 0.426 -> 0.379 | 0.687 -> 0.467 | 0.478 -> 0.387 |
| moby_pose_masked | 0.046 -> 0.021 | 0.155 -> 0.044 | 0.026 -> 0.010 |
| the angle program (its callers' share) | 0.071 -> 0.070 | 0.117 -> 0.077 | 0.081 -> 0.055 |
| moby_visible_queue | 0.036 -> 0.018 | 0.040 -> 0.015 | 0.017 -> 0.003 |
| moby_pose_local, mobys_in_sphere, the two collision tests (kept as they are) | about the same | about the same | about the same |

Both columns already have the recompiler's EFU and ACC forms inline. Before them (the old build, sampled by wall time) the
interpreter was 4.0 % of level 7's update (503 of 12,481 samples) and 2.8 % of level 1's: the update's whole cut is that much more.
(Sample counts per function need `addr2line -i`: an inlined callee is otherwise attributed to its own name only, and a port's
helpers then look like no port's time.)

The profiler's "Game code (EE vsync)" (wall time, 600-vsync windows) moved within the machine's spread: level 7 9.96 / 11.99 ->
8.02 / 9.47 ms, level 22 7.60 / 14.24 -> 7.30 / 12.16, level 1 11.54 / 12.17 -> 13.76 / 12.42; the update is a sixth of the game
thread at most, the rest (the frame's drawing, the DMA waits) did not change.

## Second round: the collision tests and the local pose, native (on polish a712f87)

### Where the game thread's time is now

Polish a712f87 (the four native branches merged: the world, the mobys, the 2D, this one), the scripted run and the test settings
as above, the game thread sampled by its own CPU time (`RAC2_SAMPLE_CLOCK=cpu`) from vsync 4,300 to 6,000. Share of the samples,
and the thread's CPU a vsync:

| | level 1 | level 7 | level 12 | level 22 |
|---|---|---|---|---|
| the thread's CPU, ms a vsync | 7.21 | 6.01 | 6.09 | 7.27 |
| the frame's drawing (render_frame) | 49.0 % | 50.4 % | 45.7 % | 54.6 % |
| dma_send | 29.6 % | 23.6 % | 30.9 % | 21.5 % |
| the update driver | 18.5 % | 22.7 % | 19.7 % | 11.7 % |
| of which the collision tests and moby_pose_local | 4.7 % | 5.5 % | 5.2 % | 4.4 % |

(The profiler's "Game code" is 13 .. 15 ms of wall time a vsync on all four: the rest of it is the thread waiting, for the VU1
stage and the GS threads. At 5,120 x 1,440 the GPU is the busiest, 92 .. 99 % of the time: 54, 64, 61, 48 vsyncs a second.)

**What is under the update and not drawing.** Below the update driver the generated code is a long tail: the hero's update (L7
0x2a6e48, 5.3 %), the camera's (0x2cfbd0, 3.2 %, most of it level code at 0x422c38), the moby classes' update functions (the
levels' own code: L7 0x3e61e0 3.7 %, 0x391a68 2.4 %), a particle update (0x3265d0, 1 %), the sound emitters (0x354258, 1.2 %).
Inside every one of them the time goes to the same few engine routines, the collision queries and the local pose: in the camera's
3.2 % on level 7, mobys_in_sphere 0.80, sphere_collide_v 0.51, segment_collide_v 0.21; in the hero's 5.3 %, moby_pose_local 0.65,
segment_collide_v 0.56, sphere_mesh_collide 0.14, capsule_collide_v 0.11; each function of their own code is below 0.15 %. Those
routines (hand-written VU0 macro code, kept instruction for instruction so far) are what this round makes native: 4.4 .. 5.5 % of
the thread on every level, where the per-level code is spread over hundreds of functions.

**The generated parts of render_frame** that are not the world's or the mobys' passes are drawing too, the other sessions':
moby_shadows (L7 0x307d98, 4.0 %: its packets), sky_render (0x2f2c00, 2.3 %), the HUD's callbacks (0x3033a0, 2.4 %: level code),
particles_draw (0x326660). On level 22 the moby skinning (0x2e32a0) is still generated: 10.3 % of the thread.

**dma_send.** Its CPU (21 .. 31 % of the thread) is the frame's VIF1 chain going through the hardware layer, under the DMA end
interrupt's handler (L7 0x371e98, generated, whose own code is nothing): `GsThreads::put` handing the data to the GS threads
(6.9 % of level 7's thread, 7.4 % of level 1's), the MRP's direct world chain (`world_direct_chain`, 1.8 / 3.9 %), the VIF1 sink, the
hardware register writes, the MRP's marks for the effects, the HUD and the sky. All of it is the drawing's transport
(runtime/recomp/rc_hw.cpp, runtime/mrp): nothing the game sends through it is anything but the frame's drawing, and no generated
code under it is worth a port.

### What is native now (the collision queries: the engine's `collision` module since 2026-12-16, then `src/game/collision/collision_native.cpp`; `src/game/ovl/update_joints.cpp`)

| port | L1 | rac1-native's map | |
|---|---|---|---|
| `segment_collide_v` | 0x2d3c80 | segment_collide_v 0x1efc70 | the level's 4-unit cells along the segment (their chunks double-buffered by toSPR), then the mobys' grid cells: bounding sphere, triangles posed by the scaled rows, primitives (spheres, joint spheres, capsules along the moby's z or between two joints); the hit record |
| `sphere_collide_v` | 0x2d4ce0 | sphere_collide_v 0x1f0d60 | the 4-unit cells of the sphere's box, the triangles' nearest points (the radius shrunk x 0.999 by each hit), the mobys' as mobys_in_sphere's; flags & 0x40 (every triangle listed in coll_sphere_buf) goes to the instruction-for-instruction port, kept as `sphere_collide_v_kept` |
| `mobys_in_sphere` | 0x2d68b8 | mobys_in_sphere_v 0x1f2868 | the moby part of the sphere test, each moby touched listed (grid_query_out), their hit records |
| `sphere_mesh_collide` | 0x2d71e0 | 0x1f3170 | coll_mesh in 1/64 units, the sphere test's triangles |
| `moby_pose_local` | 0x30cd20 | moby_pose_eval 0x254b58 | the whole local pose: bind pose, key frames A and B by three toSPR transfers, the blend, the layers, the overrides (moby_pose_masked's, without the matrices) |

RC2's code differs from rac1's in places the maps do not show: the moby fields (+0x98 the collision data, +0x9c the primitives'
mask, its sign skipping the triangles, +0xa0 the query stamp, +0xac the pose key), primitive type 3 a capsule along the moby's z
(rac1: a vertical cylinder), the sphere test's primitives as sphere-against-sphere, its box of cells, the hit records' bits ORed.
The four-lane arithmetic is `src/game/vu_lanes.h` (operands and results clamped as `vu_native_fast.h`'s, the EFU through
`vun::vdiv` / `vsqrt` / `vrsqrt`, no flags: the code reads the signs it branches on from the lanes).

What they keep of VU0's registers: the original's contact registers vf24 .. vf31 (the next test may store from them), and vf3's w
lane. The latter showed in the whole runs: the camera builds its rows with `vec3_cross` (L7 0x2e4440), which computes vf3.xyz and
stores vf3 whole, so a row's fourth word is whatever vf3.w the last collision test left: the last moby's bounding radius squared, a
vertex's outcode word, a primitive's radius, or, from the segment test's cell crossings, the upper word of `$a1`'s upper half
clamped by `$a2`'s (it takes `$a1` whole with QMTC2). The camera's copy at 0x1bb410 (L7) kept it: 8 bytes of RAM apart until the
ports kept vf3.w as well. `moby_pose_local` leaves vf1 .. vf3 its constants, (1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0). Where the
original stores a lane it took from a GPR's upper half (the sphere test's flags & 0x40 list: vf3.w from `$v0`'s), the port is
the instruction-for-instruction one.

### How they were proved

The port checker, one call in 2, up to 4,000 (3,000) a port, vsyncs 3,900 .. 5,200, every call's memory, scratchpad, toSPR
transfers and registers compared:

| port | level 1 | level 7 | level 12 | level 22 |
|---|---|---|---|---|
| segment_collide_v | 4000 / 4000, 3000 / 3000 | 4000 / 4000 (twice), 3000 / 3000 | 4000 / 4000 (twice) | 3948 / 3948 (twice) |
| sphere_collide_v | 4000 / 4000, 3000 / 3000 | 4000 / 4000, 3000 / 3000 | 4000 / 4000 | 2165 / 2165 (twice) |
| mobys_in_sphere | 1794 / 1794 (twice) | 1191 / 1191 | 1182 / 1182 | 555 / 555 |
| sphere_mesh_collide | 657 / 657 | 430 / 430 | | |
| moby_pose_local | 1844 / 1844 | 1818 / 1818 | | |

(toSPR transfers compared in those runs: 2,582 .. 7,576 a run.)

**Whole runs** against polish a712f87, `RAC2_RAM_DUMP` at 4,400, 5,000 and 5,600: levels 1, 7, 12 and 22, the RAM the same byte
for byte at every dump. (Before vf3.w was kept: 8 bytes apart on levels 1, 7, 22 and 28 on level 12, every one a vec3_cross
result's fourth word, below; the published pictures, every 100 vsyncs from 4,000, 17 of 17 the same on all four even then.)

### Their time

The game thread's CPU time (`RAC2_SAMPLE_CLOCK=cpu`), vsyncs 4,300 .. 5,600, polish's binary against this one in the whole runs
above, ms a vsync (the samples whose stack holds the function, its callees included):

| | level 1 | level 7 | level 22 |
|---|---|---|---|
| segment_collide_v | 0.126 -> 0.069 | 0.105 -> 0.068 | 0.058 -> 0.029 |
| sphere_collide_v | 0.052 -> 0.026 | 0.057 -> 0.025 | 0.068 -> 0.032 |
| mobys_in_sphere | 0.030 -> 0.023 | 0.035 -> 0.026 | 0.038 -> 0.025 |
| sphere_mesh_collide | 0.024 -> 0.012 | 0.009 -> 0.003 | not called |
| moby_pose_local | 0.050 -> 0.018 | 0.039 -> 0.014 | not called |
| the five together | 0.282 -> 0.148 | 0.245 -> 0.136 | 0.164 -> 0.086 |

A run with the build before vf3.w was kept (the same code otherwise) gave 0.282 -> 0.117 and 0.245 -> 0.108 for the five on
levels 1 and 7; the update driver 1.176 -> 0.983 and 1.102 -> 0.927 there. Between separate runs the thread's other parts move
as much (render_frame, untouched, 2.43 -> 2.83 on level 7 between the two): the thread's totals are in the back-to-back runs
below.

Back to back (polish's binary, then this one, one after the other, vsyncs 4,300 .. 6,000, no dumps), ms of CPU a vsync:

| | level 1 | level 7 | level 12 | level 22 |
|---|---|---|---|---|
| segment_collide_v | 0.131 -> 0.061 | 0.142 -> 0.049 | 0.126 -> 0.053 | 0.076 -> 0.026 |
| sphere_collide_v | 0.056 -> 0.020 | 0.072 -> 0.024 | 0.064 -> 0.019 | 0.170 -> 0.059 |
| mobys_in_sphere | 0.039 -> 0.022 | 0.043 -> 0.020 | 0.044 -> 0.016 | 0.047 -> 0.022 |
| sphere_mesh_collide | 0.026 -> 0.011 | 0.009 -> 0.002 | 0.010 -> 0.005 | |
| moby_pose_local | 0.048 -> 0.021 | 0.032 -> 0.013 | 0.043 -> 0.019 | |
| **the five** | **0.300 -> 0.135** | **0.298 -> 0.108** | **0.287 -> 0.112** | **0.293 -> 0.107** |
| the update driver | 1.277 -> 1.106 (-13 %) | 1.201 -> 1.061 (-12 %) | 1.151 -> 0.984 (-14 %) | 0.780 -> 0.538 |
| the game thread | 6.98 -> 6.81 | 5.70 -> 5.13 | 6.06 -> 5.92 | 6.95 -> 5.50 |
| render_frame (untouched) | 3.29 -> 3.26 | 2.84 -> 2.54 | 2.80 -> 2.75 | 4.46 -> 3.45 |
| vsyncs a second (4,801 .. 5,400) | 56.4 -> 58.7 | 39.6 -> 70.3 | 60.9 -> 59.7 | 48.9 -> 27.3 |

The five routines cost 0.17 .. 0.19 ms of the game thread's CPU less a vsync on every level, about a third of what they did; the
update driver 12 .. 14 % less where the run's other parts held still (levels 1 and 12: render_frame, untouched, within 2 %). On
levels 7 and 22 the machine's load moved everything (render_frame 11 and 23 %, the vsyncs a second from 40 to 70 and from 49 to
27): their totals are the load's, not this work's. The vsyncs a second are the GPU's (busiest 92 .. 99 % of the time at
5,120 x 1,440), and the game thread spends half of its "Game code" waiting for the VU1 stage and the GS threads: a few tenths of a
millisecond of its CPU do not show in them.

## Fourth round: the capsule, the angle program on four lanes, the engine's VU0 helpers (on polish 52625d5)

### Where the game thread's time is now

Polish 52625d5 (the third round merged), the scripted run and the test settings as above, the game thread sampled by its own CPU
time from vsync 4,300 to 5,410 (the levels are in play from about 3,600), on the levels where it is the busiest thread
(docs/mrp-performance.md, "The third round merged"): 2, 5, 9 and 21. Share of the samples:

| | level 2 | level 5 | level 9 | level 21 |
|---|---|---|---|---|
| the thread's CPU, ms a vsync | 4.9 | 4.9 | 4.8 | 5.4 |
| the frame's drawing (render_frame) | 59.8 % | 46.9 % | 52.7 % | 52.5 % |
| dma_send (the DMA end handler's drawing transport) | 13.3 % | 38.3 % | 22.4 % | 29.9 % |
| the update driver (L2 0x376b98, L5 0x384678, L9 0x36c808, L21 0x36fb20) | 23.9 % | 10.5 % | 19.3 % | 14.5 % |

Most of the thread is the drawing's: the MRP's skinning records (`moby_skin_all`, 12 .. 20 %), the DMA end handler's transport
(on level 5 35 %: tfrag_direct_tag, world_direct_chain, vectors resized and zero-filled in runtime/mrp), world_tie_lighting (L2
8 %, with VU0's micro program interpreted under it), the culling passes. Under the update, by the innermost generated or ported
function (the helpers' time counted to it):

| | level 2 | level 5 | level 9 | level 21 |
|---|---|---|---|---|
| vu0_euler_rows (the angle program's rows, update_vu0.cpp) | 2.3 % | 3.1 % | 1.7 % | 0.7 % |
| the engine's VU0 helpers (vec3_length, add, sub, scale, dot, dist, mat4_apply, mat3_mul, mat4_mul, atan2, the rotation) | 5.9 % | 5.1 % | 5.0 % | 2.4 % |
| capsule_collide_v (instruction for instruction) | 0.4 % | 0.0 % | 0.4 % | 0.3 % |
| sphere_collide_v with flags 0x40 (the list of the triangles touched: still instruction for instruction) | 0.7 % | | | |
| the other ports (the collision tests, the poses, the mobys' update) | 3 .. 4 % | 1 % | 3 .. 4 % | 2 % |

(The helpers are called from the drawing as well as from the update; the table's column sums all of their calls.) The rest of the
update is the levels' own code, hundreds of functions each below 0.5 %. The generated functions above 1 % that are not in the
table (L2 0x364e0c and 0x360830, L5 0x36fbdc, L21 0x35e08c and 0x35a2c0: the same two functions in every level) are under
render_frame's moby pass (effects drawn at the mobys' joints) and particles: the drawing's.

### What is native now

**capsule_collide_v** (the engine's `collision` module since 2026-12-16, every image's copy): the upright capsule (its bottom a0, radius f12,
height f13) against the level's collision and the mobys, as the sphere test's native form: the cells its bottom's sphere touches
(as the original: only those), the chunks fetched double-buffered, each triangle's nearest point to the axis (where the axis
crosses the plane when the face is more level than not and the ends lie on both sides of the triangle's heights, else the nearer
end; then the plane's foot, or the nearest edge), the mobys' bounding spheres against the capsule's height and circle, their
triangles, their primitives (the axis point of the sphere's height). The registers that reach memory later are kept: vf3.w (a
hit leaves $at's top word there: QMTC2 of the scale's LUI keeps $at's upper half, the last PEXTLH of the triangle loop's or the
mobys' QMFC2), vf2.w (stored with the pushed-out point), vf5 (its y read by the mobys' test when its z is +0), $a3 (the joints
ring), vf24 .. vf31.

**The angle program on four lanes** (`src/game/ovl/update_vu0.cpp`): the three angles' sin / cos run at once, one angle a lane (the
y and z angles as the program reads them, 0 + vf31), then the rows; each op's lane sets (zero, sign, underflow, overflow) OR'd
as vectors for the status flag's sticky bits, the MAC flag computed for the three ops whose flag counts (the angles' read by
FMOR, the program's last op), the registers the last sin / cos run leaves written from its lane. `RAC2_UPDATE_VU0_CHECK=1`
compares every call with the generated micro program (the whole register file, ACC, I, vi, the MAC and status flags):
524,288 calls on level 5, 0 differ. `RAC2_GENERATED=vu0_angles` runs the generated micro program instead.

**The engine's VU0 helpers** (`src/game/math/vu0_helpers.cpp`): 21 small functions linked again into every level's overlay (vec3_add,
_sub, _lerp, _scale, vec4_scale, vec4_mul, vec3_div, _dot, _cross, _length, vec2_length, vec3_length_sq, vec3_dist, vec2_dist,
mat4_apply, mat4_apply4, mat3_mul, mat4_mul, vu0_atan2), each a port of every copy (`same level01` lines in overrides.txt; atan2,
whose copies read their own level's tables, one line per image and its table addresses read from the loaded copy's LUI / ADDIU).
They keep their VU0 registers in locals and flag a run of FMAC ops at once (vun::FinAcc), and write back what the generated code
leaves: the loaded registers (their unwritten lanes as loaded), ACC, Q, the MAC and status flags, the 128-bit QMFC2 / QMTC2
transfers (a0 = vf1 whole, vf2 = $at whole), the FPU's registers and condition. The generated function of one of them is about
2 KB of code for its ten instructions (each VU0 op's operands from and result to VU0's state in memory, its flags written); the
ports are reached through the dispatch now instead of a direct call (the dispatch's lookup did not grow: 0.037 / 0.036 ms a vsync
on level 2) and cost 8 .. 28 % less (below): what is left is their own arithmetic, the operands' clamps and the flags. `RAC2_VU0_MATH_CHECK=1` runs the
generated function before every call and compares everything (every GPR and FPR, the FPU condition, VU0's registers and flags,
the memory the helper stores): level 5, every helper the run calls (vec3_length 1,048,576 calls) 0 differ; levels 2 and 21 below.
`RAC2_GENERATED=<name>` keeps one's generated copies, `RAC2_GENERATED=vu0_helpers` all of them.

### How they were proved

- capsule_collide_v: the port checker (`RAC2_PORT_CHECK=capsule_collide_v`, every call from vsync 3,700 to 5,200: memory,
  scratchpad, the toSPR transfers, the saved registers): level 7 859 / 859 calls match (1,262 transfers compared), level 1
  1,314 / 1,314 (2,480), level 21 1,260 / 1,260 (1,772).
- The angle program: `RAC2_UPDATE_VU0_CHECK=1`, every call against the generated micro program, the whole register file and the
  flags: level 5 524,288 calls, level 2 1,048,576, level 21 262,144: none differ.
- The helpers: `RAC2_VU0_MATH_CHECK=1` (every call against the generated copy: GPRs, FPRs, the FPU condition, VU0's registers, ACC,
  Q, the flags, the memory stored), levels 2, 5 and 21 to vsync 5,000: none differs. Calls checked, level 2 / 21:
  vec3_length 524,288 / 32,768, vec3_add 524,288 / 262,144, vec3_sub 524,288 / 131,072, vec3_scale 524,288 / 524,288, mat4_apply
  524,288 / 32,768, mat4_apply4 262,144 / 262,144, vec3_cross 262,144 / 131,072, vu0_atan2 262,144 / 131,072 (each level's own
  tables), mat3_mul 131,072 / 65,536, mat4_mul 131,072 / 65,536, vec4_scale 131,072 / 8,192, vec3_dot 65,536 / 16,384, vec3_lerp
  65,536 / 16,384, vec2_length 32,768 / 16,384, vec2_dist 32,768 / 2,048, vec3_dist 16,384 / 4,096 (level 5: vec3_length
  1,048,576). vec3_add / vec3_scale into a1, vec4_mul, vec3_div and vec3_length_sq were called fewer than 256 times (none
  differed).
- Whole runs against polish's binary (the scripted run, `RAC2_VCLOCK=1`, a fresh copy of the saves each): EE memory at vsyncs
  3,000, 3,600 and 3,900 the same byte for byte on levels 1, 7 and 21, and the pictures every 100 vsyncs from 3,000 (10 a level)
  the same byte for byte; with the levels in play, EE memory at 4,600 and 5,000 the same on levels 2 and 5.

### Their time

Back to back (polish 52625d5's binary, then this one, one after the other, vsyncs 4,300 .. 5,410, the game thread's CPU sampled,
no dumps; the machine loaded by the other sessions' builds and runs), ms of CPU a vsync (the samples whose stack holds the
function; the helpers: their generated copies before, the ports after, their callers' dispatch not counted -- its lookup was
0.037 ms a vsync on level 2 before and after):

| | level 2 | level 5 | level 9 | level 21 |
|---|---|---|---|---|
| vu0_euler_rows | 0.140 -> 0.109 | 0.168 -> 0.109 | 0.095 -> 0.056 | 0.035 -> 0.027 |
| the VU0 helpers | 0.200 -> 0.159 | 0.218 -> 0.157 | 0.146 -> 0.106 | 0.071 -> 0.066 |
| capsule_collide_v | 0.024 -> 0.009 | (not called) | 0.023 -> 0.010 | 0.014 -> 0.009 |
| **the three** | **0.364 -> 0.277** | **0.386 -> 0.266** | **0.264 -> 0.172** | **0.120 -> 0.102** |
| the update driver | 1.322 -> 1.222 (-8 %) | 0.527 -> 0.430 (-19 %) | 1.045 -> 0.915 (-12 %) | 0.792 -> 0.852 (+8 %) |
| the game thread | 5.39 -> 5.49 | 5.26 -> 5.15 | 5.33 -> 4.74 | 5.50 -> 5.80 |
| render_frame (not changed but for the helpers it calls) | 3.15 -> 3.34 | 2.55 -> 2.30 | 2.79 -> 2.41 | 2.91 -> 2.99 |
| dma_send (not changed) | 0.75 -> 0.76 | 1.97 -> 2.23 | 1.20 -> 1.16 | 1.61 -> 1.77 |
| vsyncs a second, 4,201 .. 4,800 | 75.9 -> 74.7 | 65.1 -> 77.2 | 66.5 -> 75.7 | 54.7 -> 56.2 |
| vsyncs a second, 4,801 .. 5,400 | 74.2 -> 85.4 | 65.8 -> 73.2 | 56.2 -> 78.3 | 47.3 -> 49.3 |

The three cost 0.09 .. 0.12 ms of the game thread's CPU less a vsync on levels 2, 5 and 9 (a quarter to a third of theirs),
0.02 on level 21, where the update is small. The angle program is 22 .. 41 % cheaper, the capsule 38 .. 64 %, the helpers 8 .. 28 %
(small functions: their own arithmetic, the operands' clamps and the flags, is most of what is left). The thread's totals, the
untouched dma_send and render_frame (+-10 % between the two runs of a pair) and the vsyncs a second are the machine's load more
than this work: 0.1 ms of a 5 ms thread is 2 %, below what the pairs resolve.

## Fifth round: the sky's and the shadow volumes' VU0 routines, the stages' batches, the overlay's fingerprint (on polish b3b3aac)

### Where the game thread's time is now

Polish b3b3aac (the fourth round merged), the scripted run and the test settings as above, the game thread sampled by its own CPU
time from vsync 4,300 to 5,410 (level 17 from 3,700 to 4,600: its scripted run hangs at 4,650), on the levels where the game
thread binds (docs/mrp-performance.md, "The fourth round merged") but 2 and 9 (round 4's): 3, 7, 12, 17, 26. ms of CPU a vsync
(the samples whose stack holds it):

| | level 3 | level 7 | level 12 | level 17 | level 26 |
|---|---|---|---|---|---|
| the game thread | 7.21 | 4.60 | 6.46 | 4.04 | 6.85 |
| the frame's drawing (render_frame) | 4.17 | 2.45 | 3.36 | 2.15 | 4.46 |
| dma_send (the DMA end handler's transport) | 1.59 | 1.10 | 1.85 | 0.84 | 1.15 |
| the update driver (L3 0x370988, L7 0x365500, L12 0x374c60, L17 0x372a10, L26 0x36eca0) | 1.20 | 0.89 | 0.99 | 0.60 | 1.06 |

The drawing's big parts are the other sessions' (the mobys' skinning records `moby_skin_all` 12 .. 26 %, the world's passes, the
DMA end handler's MRP transport `world_direct_chain`, `world_tie_lighting` 2 .. 13 % with VU0's micro program interpreted under
it). What is left on the game thread is flat:

- **The update** is the levels' own code: the hero's update (L3 0x2ad540, L7 0x2a6e48, L12 0x2ac950: 4.6 .. 5.6 % with all it
  calls), the camera's (1.7 .. 2.4 %), the mobys' class functions; no generated function under it is above 0.8 % of the thread by
  its own time, and hundreds are between 0.05 and 0.3 %. Whole-function ports of them, one at a time, would each buy a few
  hundredths of a ms.
- **The generated code's own time** is 18 .. 22 % of the thread on every level, spread the same way; already -O2 (rac2_gen).
- **Generated functions the same on every level** (the engine's, each level's copy compared with level 1's, its addresses masked),
  by their own time: the sky's vertex projection (L1 0x353a5c, 0.85 .. 1.5 %), the shadow volumes' projection (0x34fc90, 0.7 ..
  1.1 %) and edge clipping (0x3507b0, 0.4 .. 0.6 %), their strips' builder (0x350160, 0.55 .. 0.75 %: branchy, VU0 micro calls,
  MAC flag tests), the sky's cluster cull (0x353f90, 0.17 .. 0.39 %), an effect quad's VU0 / MMI code (`mode2_2e02d8`, 0.35 .. 2.5 %:
  its callers' registers kept in the upper halves of $s0 .. $s3 and $ra), the particles (`particles_draw` 0x325b58, 0.45 .. 0.9 %),
  `coll_moby_test` (0.7 .. 1.3 %, its toSPR DMA).
- **The runtime under the generated code**: the VU1 stage's batches (`Stage::put`, runtime/recomp/rc_gpu.cpp: 0.22 .. 0.40 ms, a
  memcpy of the frame's VIF1 data and, before it, vector's zero fill of the bytes about to be copied over), the overlay's
  fingerprint after each FlushCache (`identify_overlay`: 64 chunks of 64 bytes FNV-hashed byte by byte, 0.03 .. 0.06 ms), the
  scratchpad's DMA a quadword at a time (`dma_spr`, 0.02 .. 0.07 ms), the IOP's sound (below).

### What is native or cheaper now

**The four VU0 routines** (`src/game/ovl/draw_vu0.cpp`, every image's copy: `draw_vu0_sites.inc`, the per-image lines in overrides.txt):
`sky_project` (L1 0x353a5c), `sky_cull` (0x353f90), `shadow_project` (0x34fc90), `shadow_clip` (0x3507b0) -- hand-written VU0 macro
code, now straight C++ on four lanes: each VU0 register a local, each op the generated code's (vu_lanes.h: the operands and the
result clamped, a multiply-add's product rounded first), its lanes written as the op's mask writes them, Q and the clip flag as
the generated code's ops leave them (vun::vdiv, vun::clip). Their data's addresses (the camera block, the screen's projection,
the shell's rotation, the shadows' counters) are read from each copy's own LUI / ADDIU. What reaches memory or a later
instruction is kept: every VU0 register the routine writes (its unwritten lanes as they were: sky_project's vf5 and shadow_project's
vf19 / vf30 carry $at's upper half from their QMTC2 of a LUI'd constant, sky_project's vf11.w $v0's), ACC, Q, the clip flag, and
the GPRs they leave (the upper halves too: shadow_project's last QMFC2 / PEXTUW into $at, $v0, $t8, $t9; sky_project's CFC2 clears
$at's). The MAC and status flags are their scratch, as the collision tests' (no EE code reads them but right after its own op).
A count of 0 (the original loops 2^32 times) goes to the generated copy. `RAC2_DRAW_VU0_CHECK=1` runs the generated copy before
every call, then the port from the same state, and compares every GPR and FPR, VU0's registers, ACC, Q, the clip flag, the
scratchpad and the RAM the routine writes. `RAC2_GENERATED=<name>` keeps one's generated copies, `RAC2_GENERATED=draw_vu0` all four.

**The VU1 stage's batches** (`runtime/recomp/rc_gpu.cpp`, `Stage`): its byte vectors grow without zero-filling the bytes `put`
copies over at once (`StageBytes`: a buffer of its own, grown with `new uint8_t[]` and a memcpy of what it held; the copy of the
data itself stays).

**The overlay's fingerprint** (`runtime/recomp/rc_runtime.cpp`, `identify_overlay`): the 64 sampled chunks of the overlay's code
kept as bytes and compared with memcmp after a FlushCache, instead of hashed with FNV-1a byte by byte at each one (the game
flushes the cache several times a frame).

**The scratchpad's DMA** (`runtime/recomp/rc_hw.cpp`, `dma_spr`): each run up to the next wrap of either address copied at once
instead of a quadword at a time (a scratchpad-to-scratchpad copy, which overlapping runs would change, still a quadword at a time).

### How they were proved

- `RAC2_DRAW_VU0_CHECK=1` to vsync 5,000 on levels 7, 12, 26 and 3 (the front end's sky too): every call the same (GPRs, FPRs,
  VU0's registers, ACC, Q, the clip flag, the scratchpad, the RAM written). Calls checked (the last power of two the check
  reported), levels 7 / 12 / 26 / 3: sky_project 65,536 / 65,536 / 32,768 / 65,536, sky_cull 8,192 / 8,192 / 4,096 / 8,192,
  shadow_project 16,384 / 8,192 / 16,384 / 16,384, shadow_clip 16,384 / 8,192 / 16,384 / 16,384; none differs.
- Whole runs against polish's binary (the scripted run, `RAC2_VCLOCK=1`, a fresh copy of the saves each): EE memory at vsyncs
  3,000, 3,600, 3,900, 4,500 and 5,000 the same byte for byte on levels 1, 7, 21, 3, 12 and 26, and at 3,000 .. 4,500 on level 17
  (34 dumps); the pictures every 300 vsyncs from 3,000 (48) the same byte for byte.

### Their time

Back to back (polish b3b3aac's binary, then this one, one after the other, the game thread's CPU sampled from vsync 4,300 to
5,410, level 17 from 3,700 to 4,600; no dumps; the machine loaded by the other sessions' builds and runs: load 3 .. 6), ms of CPU a
vsync (the samples whose stack holds the function; the four: their generated copies before, the ports after):

| | level 3 | level 7 | level 12 | level 17 | level 26 |
|---|---|---|---|---|---|
| sky_project | 0.072 -> 0.047 | 0.083 -> 0.038 | 0.055 -> 0.037 | 0.051 -> 0.048 | 0.063 -> 0.034 |
| sky_cull | 0.015 -> 0.013 | 0.022 -> 0.009 | 0.017 -> 0.011 | 0.011 -> 0.009 | 0.015 -> 0.006 |
| shadow_project | 0.059 -> 0.028 | 0.058 -> 0.022 | 0.050 -> 0.022 | 0.013 -> 0.004 | 0.065 -> 0.032 |
| shadow_clip | 0.027 -> 0.017 | 0.032 -> 0.017 | 0.018 -> 0.013 | 0.005 -> 0.003 | 0.030 -> 0.023 |
| **the four** | **0.173 -> 0.105** | **0.195 -> 0.086** | **0.139 -> 0.083** | **0.079 -> 0.064** | **0.173 -> 0.094** |
| the overlay's fingerprint (identify_overlay) | 0.050 -> 0.003 | 0.046 -> 0.003 | 0.034 -> 0.004 | 0.054 -> 0.027 | 0.033 -> 0.003 |
| the scratchpad's DMA (dma_spr) | 0.060 -> 0.041 | 0.060 -> 0.025 | 0.050 -> 0.031 | 0.026 -> 0.017 | 0.032 -> 0.022 |
| the VU1 stage's batches (Stage::put; second pairs, below) | 0.357 -> 0.294 | | 0.259 -> 0.184 | | |
| the game thread | 8.17 -> 7.93 | 5.76 -> 4.33 | 4.90 -> 4.75 | 3.50 -> 3.28 | 5.76 -> 5.73 |
| render_frame | 4.61 -> 4.53 | 2.99 -> 2.29 | 2.60 -> 2.49 | 1.91 -> 1.75 | 3.87 -> 3.81 |
| dma_send | 1.90 -> 1.77 | 1.46 -> 1.06 | 1.41 -> 1.36 | 0.66 -> 0.62 | 0.87 -> 0.91 |
| the update driver | 1.36 -> 1.33 | 1.09 -> 0.83 | 0.71 -> 0.70 | 0.50 -> 0.46 | 0.89 -> 0.87 |
| the IOP's sound (not changed) | 0.199 -> 0.217 | 0.082 -> 0.061 | 0.077 -> 0.081 | 0.049 -> 0.048 | 0.078 -> 0.083 |
| vsyncs a second, 4,201 .. 4,800 (level 17: 3,601 .. 4,200) | 56.6 -> 60.4 | 46.9 -> 83.1 | 82.6 -> 82.5 | 121.7 -> 116.3 | 82.5 -> 82.1 |
| vsyncs a second, 4,801 .. 5,400 | 56.4 -> 57.7 | 45.4 -> 91.8 | 85.4 -> 84.4 | | 86.2 -> 83.9 |

The stage's batches were measured with a second pair of runs on levels 3 and 12 (the first build had them grow through an
allocator that left the bytes unset, which removed the memset but kept a per-byte construct loop; the buffer now grows without
either): Stage::put's memset (0.066 ms a vsync on both levels) and vector's growth (0.023) are gone, its memcpy of the VIF1 data
(0.25 / 0.14 ms) stays. The same pairs measured the four at 0.156 -> 0.085 and 0.145 -> 0.080, the overlay's fingerprint 0.031 ->
0.005 and 0.035 -> 0.006, the scratchpad's DMA 0.056 -> 0.031 and 0.062 -> 0.034; the thread 6.65 -> 6.33 and 5.36 -> 5.32 ms,
vsyncs a second (4,801 .. 5,400) 71.1 -> 75.2 and 79.9 -> 76.8.

The four routines cost 35 .. 60 % less (level 17, where the sky is most of their time and few shadows are drawn, 20 %): 0.06 ..
0.11 ms of the game thread a vsync. The overlay's fingerprint is gone but on level 17 (whose sampled chunks of the overlay change
between FlushCaches now and then: the whole overlay is hashed again then, as before). With the scratchpad's DMA and the stage's
batches, 0.15 .. 0.25 ms a vsync of a 4 .. 8 ms thread, 3 .. 4 %. Level 7's polish run was slowed by the machine (its untouched
parts 25 % slower too, 45 vsyncs a second against 92): its totals are the load's, not this work's; on the others the thread's
total moves by 1 .. 6 % and the vsyncs a second by less than the pairs resolve.

### The IOP's sound on the game thread

`game_vsync` renders the IOP's 1/60 s of sound on the game thread (`snd989_iop_render`, the 989snd synth: ADR 0013, the sounds'
state the game reads advances with it), headless too: 0.05 .. 0.19 ms a vsync (1.3 .. 2.6 % of the thread) on these levels. It
could run beside the next frame's game code on a thread of its own, joined before the first sound RPC of that frame reads its
state (`cmd_server`) or at the next vsync, whichever comes first; not done here (the IOP's determinism is the sound session's).

## Sixth round: the effect quad, the shadow strips, the IOP's sound beside the game thread (on polish 8c79917)

### Where the game thread's time is now

Polish 8c79917 (the fifth round merged), the scripted run and the test settings as above, the game thread sampled by its own CPU
time from vsync 4,300 to 5,410 on the levels where it binds (docs/mrp-performance.md, "The fifth round merged"): 2, 3, 6, 9. By
inclusive time the thread is the frame's drawing (`render_frame`, 52 .. 66 %) and the DMA's end handler (`dma_send`, 13 .. 26 %);
the update driver 8 .. 18 %. Under them, by share of the thread:

- **The mobys' and the world's code** (theirs to route): `moby_skin_all` 20 .. 26 % (runtime/mrp's `moby_skin_record` 16 .. 24 %,
  `skin_light` / `light_colour` 7 .. 12 %), the DMA end handler's `world_direct_chain` 3 .. 12 % (level 6: 11.8 %, its `tie_parse` /
  `class_slot` 4.5 % and `shrub_block` 4.1 %), `world_shrub_cull` 12 % on level 6 (its lanes' code, the `long long __vector`
  frames, 4.8 %), `world_tie_cull` 5 .. 6 %, `moby_pose` 1.6 %.
- **The runtime under `dma_send`**: the VU1 stage's copy of the VIF1 data (`Stage::put`'s memcpy, 2.6 .. 2.8 %), `hw_write32`'s
  own 1.4 .. 1.6 %, `vif1_sink`'s 0.6 %.
- **The IOP's sound** (`snd::Player::Tick` under `game_vsync`): 0.85 .. 3.7 % (level 9 3.7, level 3 3.1).
- **Generated functions the same on every level**: the effect quad (`mode2_2e02d8`, L1 0x2e02d8: 0.5 .. 2.4 %, level 3 2.4), the
  shadow strips (0x350160 with 0x3502ac: 0.75 .. 1.4 %), `coll_moby_test` (0x30b358: 0.8 .. 1.2 %), `particles_draw` (0.5 .. 1.1 %).
  The rest is flat: the draw lists' walkers (L1 0x2dc488 and its three twins, 1 .. 2 % each with what they call), the sky's
  (0x3535a0 / 0x3537e0), the levels' own update code, none of it above 1 % by its own time.

### What is native or cheaper now

**The effect quad** (`effect_quad` in `src/game/ovl/draw_vu0.cpp`, L1 0x2e02d8, every image's copy): an effect's quad (its four corners
turned by an optional matrix, less the camera's position, into the view) culled by its corners' clip codes, else a GS packet at
gp's pointer (the tag 0x2e091c writes, inline): each corner divided by w to 1/16 of a pixel, its UV times 1 / w, its fog byte, the
depth's sort key into $s3. Its VU0 registers are locals; its integer and MMI ops are the generated code's own (`rc::I_*` on the
same Ctx), which keeps every GPR, upper halves too (it parks its caller's $s0 .. $s3 and $ra in their upper halves). A quad the
screen's sides clip goes, its VU0 registers written back first, to the image's copies of the clipper 0x2e095c and the tag 0x2e089c
as the original calls them. Its gp offsets (they differ by image) are read from its own instructions.

**The shadow strips** (`shadow_strip`, L1 0x350160 with its pieces 0x350288, 0x3502ac, 0x350694, 0x3507a0): a capsule shadow's
outline (its two ends' half circles about the light, each step a rotation by the angle's sine and cosine) into the scratchpad. The
two MAC flag tests (an end inside the other; the ends the same size) read the flags of the ops before them, which keep them
(vun::fin_flags). VU0's micro routines (0x190 / 0x192: sine, cosine) and acos (0x2e3a78, an FPU routine with a VSQRT) run as the
original runs them, the locals written back to VU0's registers before each and read again after.

**The IOP's sound beside the game thread** (`runtime/iop/snd989_iop.cpp`, `snd989_iop_render_begin`; `src/host/game.cpp`): the game's
IOP's 1/60 s (989snd's Player::Tick) renders on a thread of its own while the game thread goes on with the next vsync; the game
thread waits for it (`settle`) before the next sound command (`cmd_server`), bank load (`loader_server`) or stop, so the player
renders, then takes that vsync's commands, in the original order. The game reads the player's state only through the servers'
replies (the streams' read completion, `finish_game_read`, touches no player state). 989snd's Rand (a generator of each thread, so
that the game's IOP and the host's mirror do not share one: third_party/989snd util.cpp) is the game thread's on the render's
thread (`RandShare`), so the sounds' random variations draw the same sequence in the same order. `RAC2_SOUND_SYNC=1` renders on
the game thread as before; `RAC2_PCM_DUMP` / `RAC2_PCM_STATS` wait for the render before they read its samples.

### How they were proved

- `RAC2_DRAW_VU0_CHECK=1` to vsync 5,000 on levels 3, 2 (effect_quad) and 6, 3, 2 (shadow_strip): every call the same (GPRs with
  their upper halves, FPRs, VU0's registers, ACC, Q, the clip flag, the scratchpad, the packet at gp's pointer and the pointer, the
  outline's count). effect_quad 262,144 calls on level 3 (701 through the clipper), 131,072 on level 2; shadow_strip 16,384 on each
  level; none differs.
- Each image's copy against level 1's, instruction by instruction (targets inside the copy taken relative to its start): only the
  data's LUI / ADDIU, gp's offsets and the calls outside differ, all read from the copy.
- The sound beside: levels 9 and 3 to vsync 5,010 with `RAC2_PCM_DUMP`, the render on the game thread (`RAC2_SOUND_SYNC=1`) and
  beside it: the 16,032,000 bytes of sound the same, EE memory at 3,600, 4,500, 5,000 the same. A first build without the shared
  Rand changed level 1's sound slots (0x1886d0 ..) at vsync 5,000 (1,220 bytes): a sound's random pitch drawn from the render
  thread's own sequence; with it, the same.
- Whole runs against polish 8c79917's binary (the scripted run, `RAC2_VCLOCK=1`, a fresh copy of the saves each): EE memory at
  vsyncs 3,000, 3,600, 3,900, 4,500 and 5,000 the same byte for byte on levels 1, 7, 21, 2, 3, 6 and 9 (35 dumps); the pictures
  every 300 vsyncs from 3,000 (49) the same byte for byte.

### Their time

Back to back (polish 8c79917's binary, then this one, the game thread's CPU sampled from vsync 4,300 to 5,410; no dumps; the
machine loaded by the other sessions: load 8 .. 13), ms of CPU a vsync (the samples whose stack holds the function: the generated
copies before, the ports after; the sound: Player::Tick on the game thread):

| | level 2 | level 3 | level 6 | level 9 |
|---|---|---|---|---|
| effect_quad | 0.060 -> 0.045 | 0.126 -> 0.071 | 0.027 -> 0.018 | 0.053 -> 0.037 |
| shadow_strip | 0.066 -> 0.044 | 0.058 -> 0.045 | 0.080 -> 0.052 | 0.050 -> 0.038 |
| the IOP's sound on the game thread | 0.071 -> 0 | 0.158 -> 0 | 0.047 -> 0 | 0.136 -> 0 |
| **the three** | **0.197 -> 0.089** | **0.342 -> 0.116** | **0.154 -> 0.070** | **0.239 -> 0.075** |
| the game thread | 3.60 -> 3.75 | 5.90 -> 5.81 | 5.30 -> 5.50 | 4.71 -> 5.54 |
| render_frame | 2.05 -> 2.17 | 3.38 -> 3.45 | 3.43 -> 3.43 | 2.40 -> 2.95 |
| dma_send | 0.50 -> 0.52 | 1.22 -> 1.21 | 1.41 -> 1.61 | 1.04 -> 1.27 |

The effect quad costs 25 .. 44 % less, the shadow strips 22 .. 35 %, the sound leaves the thread: 0.08 .. 0.23 ms a vsync, 2 .. 4 %
of the thread. The totals move with the machine's load (render_frame and dma_send wait on the stage threads; level 9's new run
came at a busier time, its untouched parts 22 % slower): one binary, the three off (`RAC2_GENERATED=effect_quad,shadow_strip
RAC2_SOUND_SYNC=1`) and on, alternated twice (load 8 .. 10), vsyncs a second of host frames 4,201 .. 5,400 (two blocks a run, the
mean of four): level 9 67.0 -> 69.6, level 2 85.2 -> 97.1; each run's blocks spread by 10 .. 20 %.

## Seventh round: the widened view's undo, the dispatch's cache, the WAD unpacker, the sampler's faults (on polish 82a3265)

### Where the game thread's time is now

Polish 82a3265 (the sixth round merged), the scripted run and the test settings as above, the game thread sampled by its own CPU
time from vsync 3,600 to 5,410 on the levels where it binds (docs/mrp-performance.md, "The sixth round merged"): 2, 3, 5, 6, 7, 9,
26. Share of the thread (inclusive):

| | L26 | L7 | L5 | L2 | L3 | L6 | L9 |
|---|---|---|---|---|---|---|---|
| moby_skin_all (runtime/mrp's records 14 .. 23 %, skin_light 5 .. 11 %) | 29.6 | 17.0 | 16.0 | 25.6 | 25.3 | 23.7 | 24.4 |
| world_direct_chain (the DMA end handler's) | 5.6 | 13.0 | 21.3 | 6.1 | 8.9 | 12.4 | 8.8 |
| world_tie_pass / world_shrub_pass | 4.6 / 0.2 | 6.5 / 6.2 | 11.7 / 3.5 | 5.9 / 0.4 | 5.4 / 3.9 | 7.3 / 9.7 | 6.3 / 1.4 |
| the VIF1 stage's copy (`Stage::put`) | 6.4 | 5.6 | 5.0 | 5.1 | 6.6 | 5.4 | 7.3 |
| moby_updates (the classes' update code) | 6.8 | 9.3 | 7.3 | 10.8 | 8.1 | 4.3 | 6.2 |
| moby_draw_loop | 2.6 | 4.0 | 4.4 | 4.7 | 4.3 | 4.8 | 4.5 |
| projection_setup (of it `view_shadow` 1.0 .. 1.4) | 2.1 | 2.2 | 1.5 | 2.4 | 1.8 | 1.5 | 2.2 |
| operator new (runtime/mrp's skin vectors most) | 2.0 | 1.9 | 1.7 | 2.9 | 2.2 | 2.0 | 2.4 |

Levels 7 and 26 have nothing of their own: level 7 is the world's (its shrubs and ties 13 %, the DMA handler's walk 13 %), level 26
the mobys' (moby_skin_all 30 %, the most of any level; moby_pose 7 %). No generated function is above 1.5 % by its own time on any
of the seven (`coll_moby_test` 0.65 .. 1.46 %, the WAD unpacker 0.33 .. 0.87 %, `particles_draw` 0.2 .. 1 %). By the innermost
frame, over the seven: memcpy 9.5 % (the VIF1 copy 5 .. 7 of it), `rc::lookup` 0.8 %, `hw_write32` (the DMA chain's walk inlined)
2 %.

### What is cheaper now

**The widened view's undo** (`view_shadow`, runtime/recomp/rc_game.cpp): the widened copy of the projection notes each byte it
changed, with the game's own value, to put back when the frame's drawing ends. The notes were a `std::map` of bytes (a node each,
allocated and freed every window): with the copies of the pages compared, 2.5 % of level 2's thread. They are now pages of 4 KB,
a bit a byte with the two values beside it, kept once made and cleared at the window's close; the compare skips 64 equal bytes at a
time. The same notes, the same bytes put back. `RAC2_VIEW_UNDO_MAP=1`: the map as before.

**The VIF1 stage's copy** (`Stage::put`, runtime/recomp/rc_gpu.cpp), tried and left as it was: the VIF1 data the stage is handed
are about 1.2 MB a vsync in a level (`RAC2_VIF1_STATS=<vsyncs>` prints them by the chain tag's id: REF's model data 0.93 MB, CNT
0.12, NEXT 0.07 .. 0.12). Copied with non-temporal stores instead of memcpy (the batch is cold in the game core's caches), the copy
cost the same (level 2 0.114 -> 0.111 ms a vsync, level 26 0.170 -> 0.169: glibc's memcpy takes `rep movsb` for these sizes, which
already skips the reads of the lines it fills), so it was dropped. Not copying the REF data at all would need to know the game does
not write them before the stage reads them: nothing tracks the EE's writes.

**The dispatch's cache** (`rc::lookup`, runtime/recomp/rc_runtime.cpp): a call through a register looks its function up in a table
of 8 MB, read at random (a cache miss a call). The last 1,024 found are kept by address (of each thread), valid while the table is
the same (a counter `install` moves). `RAC2_LOOKUP_CACHE=0`: none.

**The WAD unpacker** (`wad_unpack` in src/game/ovl/draw_vu0.cpp, L1 0x303f80, every image's copy): the game's LZ unpacker, its packed
data brought into the scratchpad's two 8 KB halves by toSPR DMA (the same register writes as 0x304250 / 0x304270), unpacked into
RAM. Its registers are locals, each op's result as setw / setd leave it. It runs at loads (16 calls up to vsync 4,300 on level 9):
the profile's 0.3 .. 0.9 % was the level's start, not the frames. `RAC2_GENERATED=wad_unpack` keeps the generated copies.

### How they were proved

- The sampler (src/profiler/sample_prof.cpp) crashed on level 26 in every run with the non-temporal copy (exit 139, vsync 3,850 ..
  4,250): its walk of the stack (`backtrace`) faulted where the unwind table is wrong, `Stage::put`'s epilogue (GCC scheduled its
  `add rsp, 0x38` before the compare of its tail call to `flush`, the CFA left at rsp + 112 for those instructions); under gdb it did
  not happen. The same kind of place explains polish's own sampler crashes on levels 5 and 9. A walk that faults is now dropped (a
  SIGSEGV handler on its own stack jumps back into the sampler's; the count is printed at exit); `RAC2_SAMPLE_FAULT_STOP=1` stops
  there instead and prints the frames the walk reached.
- `RAC2_DRAW_VU0_CHECK=1` on level 9 to vsync 4,300: every wad_unpack call (16) the same, the whole RAM, the scratchpad, the GPRs
  with their upper halves compared; the other draw_vu0 routines on levels 2 and 26 to 4,500 as before (effect_quad 262,144 calls on
  level 26), none different.
- Whole runs against polish 82a3265's binary (the scripted run, `RAC2_VCLOCK=1`, a fresh copy of the saves each), the build with
  the non-temporal copy: EE memory at vsyncs 3,000, 3,600, 3,900, 4,500 and 5,000 the same byte for byte on levels 1, 7, 2, 26 and 5
  (25 dumps); the pictures every 300 vsyncs from 3,000, 34 of 35 the same byte for byte. The final build (the copy memcpy again):
  EE memory on levels 2 and 26 at the same vsyncs and their 14 pictures the same byte for byte. Level 26's at 4,500 differed once (481,758 pixels by 1 .. 3 a channel,
  spread over the frame; its EE memory the same): three more runs of this build in the same conditions (one with `RAC2_STAGE_NT=0`)
  and three with only that picture dumped (the defaults, all four switches off, the copy's off) gave polish's picture; polish's
  binary twice, its own. A difference of the drawing's timing, which this run did not repeat.

### Their time

The game thread's CPU, ms a vsync (sampled from vsync 3,600 to 5,410; one binary, the old paths (`RAC2_VIEW_UNDO_MAP=1
RAC2_LOOKUP_CACHE=0 RAC2_GENERATED=wad_unpack`) and the new: level 2 back to back, level 26 an hour apart; load 3 .. 5):

| | level 2 | level 26 |
|---|---|---|
| view_shadow | 0.055 -> 0.029 | 0.065 -> 0.035 |
| rc::lookup (its own) | 0.028 -> 0.023 | 0.027 -> 0.018 |
| the VIF1 copy (with the non-temporal stores, dropped) | 0.114 -> 0.111 | 0.170 -> 0.169 |
| the game thread | 2.88 -> 2.95 | 3.58 -> 3.54 |

About 0.03 .. 0.04 ms a vsync, 1 % of the thread: below the runs' noise (the thread's total moved +2 % on level 2). Against polish's
profiles of the morning (load 8 .. 10) the same parts were 2 .. 3 times dearer (view_shadow 0.104, the copy 0.21 .. 0.32 ms): the
machine's load weighs more on them than these changes. Vsyncs a second, one binary, old and new paths alternated twice, host
frames 4,201 .. 5,400 (the mean of four blocks; a run's blocks spread 10 .. 20 %): level 2 133.9 -> 139.3, level 26 106.7 -> 111.7,
level 7 116.2 -> 116.7, level 5 105.3 -> 105.2.


## Eighth round: the mobys' skinning on the game thread (runtime/mrp, on polish 926c4f2)

### Where the game thread's time is now

Polish 926c4f2 (the seventh round merged), sampled by the thread's own CPU from vsync 3,600 to 5,410 on levels 1, 2, 3, 4, 6, 7, 9
(this round's split: the 2D session took 12, 13, 14, 16, 19, 21, 26). Share of the thread (inclusive):

| | L1 | L2 | L3 | L4 | L6 | L7 | L9 |
|---|---|---|---|---|---|---|---|
| moby_skin_all | 15.5 | 24.5 | 24.3 | 20.2 | 22.5 | 18.9 | 22.6 |
| of it runtime/mrp's moby_skin_record | 12.2 | 21.1 | 22.1 | 15.8 | 18.8 | 15.5 | 18.6 |
| of that light_colour | 4.1 | 6.5 | 7.6 | 4.8 | 6.1 | 5.6 | 5.1 |
| world_direct_chain (the DMA end handler's walk) | 19.6 | 6.2 | 8.2 | 14.7 | 12.1 | 11.2 | 8.9 |
| the VIF1 copy (Stage::put) | 5.0 | 5.9 | 6.7 | 7.6 | 5.6 | 4.4 | 7.9 |
| world_shrub_pass / world_tie_pass | 9.3 / 4.9 | 0.5 / 6.0 | 3.8 / 6.0 | 3.7 / 8.0 | 10.1 / 7.8 | 7.5 / 7.3 | 1.3 / 6.5 |
| moby_updates (the classes' code) | 6.8 | 10.8 | 8.6 | 6.4 | 4.3 | 9.2 | 6.3 |
| particles_draw (L1 0x325b58) | 2.7 | 0.7 | 0.8 | 0.5 | 0.4 | 1.1 | 0.9 |

The generated functions left are small: particles_draw (2.7 % on level 1 only) and coll_moby_test (0.7 .. 1.05 %), both hand-written
VU0 with the scratchpad's DMA. The skinning was the largest piece; the parent session gave runtime/mrp's skinning to this one for the
round (the mobys session elsewhere, told).

### What is cheaper now

All in runtime/mrp/moby_mrp.cpp, behind `RAC2_MRP_SKIN_FAST` (1 by default; 0 as before):

- **The parts' packets decoded once.** `skin_record` decoded every part of every record each frame (`skin_decode`, its reads, and the
  vectors of a new `SkinPacket` each time: `p = SkinPacket{}` dropped their capacity). The packets are kept by the data's address with
  a copy of the data, compared whole (`memcmp`) before one is used again: a moby's model data are the same every frame, and a part
  whose bytes changed is decoded anew. `skin_decode` itself clears the vectors instead of making new ones.
- **`skin_packet` on four lanes** (`skin_packet4`): the blends of the matrices, the position and the normal, each matrix row an SSE
  register, every lane the scalar loop's op in its order (plain mul / add, no FMA: the build has no -march); the truncation cvttps,
  as the compiler makes the scalar `static_cast<int32_t>(float)`.
- **The lighting after the positions**: `light_colour` on four lanes (its two loops were per lane already; `std::max(d, d k)` is
  `_mm_max_ps(d k, d)`, NaN and equal operands alike; `a == 0` a mask), its 1 / |n| four vertices at a time (`_mm_sqrt_ps`,
  `_mm_div_ps`: the same IEEE ops as sqrtss / divss; a length not above zero the largest float, as before), the colours and the
  vertex cache's colours written in the loop's order before the duplicates read the cache. The rounding is the thread's (EeRounding:
  toward zero, FTZ / DAZ), the same for the scalar and the packed ops.

Tried and left out: a class's data compared once a walk in `world_direct_chain` (its `class_slot` memcmp, 1.6 % of level 6): each class
comes once a walk (81,744 compares, 200 repeats in 600 vsyncs), nothing to save.

### How they were proved

- `RAC2_MRP_SKIN_CHECK=2`: every `light_colour` call the scalar one's too: 33,554,432 calls on level 2 and 8,388,608 on level 1 to vsync
  4,500, none different. `RAC2_MRP_SKIN_CHECK=1`: every `skin_packet` the scalar loops' too, from a copy of the same state, the
  positions, colours, VU0's matrices, the written flags and both vertex caches compared: 262,144 calls on level 2, 131,072 on level 1,
  none different.
- Whole runs against polish 926c4f2's binary (the scripted run, `RAC2_VCLOCK=1`, a fresh copy of the saves each): EE memory at vsyncs
  3,000, 3,600, 3,900, 4,500 and 5,000 the same byte for byte on levels 1, 2, 3, 4, 6, 7 and 9 (35 dumps); the pictures every 300
  vsyncs from 3,000 (49) the same byte for byte.

### Their time

The game thread's CPU on level 2, ms a vsync, one binary, `RAC2_MRP_SKIN_FAST=0` then 1 back to back (sampled from 3,600 to 5,410):
moby_skin_all 1.114 -> 0.794, moby_skin_record 0.976 -> 0.643 (-34 %), skin_decode 0.164 -> 0, the allocations 0.104 -> 0.059; the
thread 4.23 -> 4.20 (its total moves with the load). About 0.3 ms a vsync, 7 % of the thread.

Vsyncs a second, one binary, `RAC2_MRP_SKIN_FAST=0` and 1 alternated twice per level, host frames 4,201 .. 5,400 (the mean of four
blocks; load 4 .. 9, a run's blocks spread 10 .. 20 %): level 2 111.5 -> 126.7, level 1 87.2 -> 96.4, level 3 84.3 -> 86.8, level 9
100.2 -> 109.5; the new path ahead in 13 of the 16 pairs of blocks.

## Ninth round: the frame-time spikes -- the textures' memory in shared blocks (on polish e42754a)

Release 0.1.0's bar is 60 frames a second at full resolution with the original graphics; the averages were above it, the 1 % lows
(what a player sees as stutter) often 40 .. 55, at times 4 .. 20.

### Where the slow frames come from

Every level headless (the scripted run, 5120 x 1440, `RAC2_PROFILER_CSV`: each host frame's period and its threads' stages; the
machine busy, load 7 .. 15), polish e42754a. Frames 2,401 .. 3,000 were fast on every level but 1 (1 % low 64 .. 157). The slow frames
are in the levels themselves, from the load at about vsync 3,900 on, of five kinds (frames over 16.7 ms, 3,601 .. 5,400, all levels):

- the GPU's time (2,748, the most on level 22: 1,187) and the drawing waiting for it: the GPU's throughput, not a spike;
- the game's code (1,927): the level's load itself, one frame of 240 .. 620 ms, and its next frames;
- the drawing thread's work (1,031, and the 109 single frames over 100 ms): on level 4, frames of 170 .. 350 ms in play, the drawing's
  "primitives" 4 .. 5 s of every 100 frames;
- the MRP reader (820) and the VU1 stage (588): their throughput.

The drawing thread, sampled on level 4 from vsync 4,300 (`RAC2_SAMPLE_THREAD=drawing`): `VkGsDevice::make_image` 25 % of it, called
by `GsCore::new_texture` (the decoded textures, and `mip_atlas`), most of it in the driver's ioctls. `RAC2_IMAGE_STATS=1` (testing:
the images made, by kind, their time, each step's) showed why: in play the level makes 1,400 .. 2,000 small texture images every 4 s
(14 KB on average) and `vkAllocateMemory` -- a kernel buffer object each -- took 98 % of their time, dearer as they piled up (0.03 ms
an image at the load, 0.45 ms on average in play): 0.8 s of the drawing thread every 4 s. GsCore keeps freed textures for reuse (512,
by size), but a level's textures come and go in thousands of sizes. The pipelines are not a cause: 35 made in a whole run, 6.5 ms in
all (Mesa's own cache on disk; `RAC2_PIPE_STATS=1` lists them).

### What changed

`VkGsDevice` (src/render/vk/vk_gs_device.cpp) gives the textures (`GsImageKind::Texture`, up to 4 MB) their memory from shared 32 MB
blocks: power-of-two size classes from 4 KB, each place aligned to its size (so to any image's alignment), a freed one kept for the next
texture of its class; the blocks freed with the device. The other images (targets, depth, the frame's) keep an allocation each.
`RAC2_TEX_SUBALLOC=0`: an allocation each, as before. A texture is always uploaded whole (`GsCore::new_texture`), so a place's old
contents never show. On level 4 the textures' memory went from 808 ms to 2.5 ms of every 4 s, their images from 826 to 25 ms.

### How it was checked

Whole runs against polish e42754a's binary (the scripted run, `RAC2_VCLOCK=1`, a fresh copy of the saves each): EE memory at vsyncs
3,000, 3,600, 3,900, 4,500 and 5,000 the same byte for byte on levels 1, 7, 4, 13, 22 and 9 (30 dumps); the pictures every 300 vsyncs
from 3,000 (42) the same byte for byte. Each run's GPU memory (`mem_info_vram_used`, `mem_info_gtt_used`) read before it started; the
device frees its blocks with itself.

### Its effect

One binary, `RAC2_TEX_SUBALLOC=0` then 1, per level (headless, load 6 .. 14: other sessions' builds and runs), frames 4,201 .. 5,400
(the level in play, past its load):

| level | fps | 1 % low | the worst frame, ms |
|---|---|---|---|
| 1 | 72 -> 67 | 27.4 -> 35.1 | 46 -> 32 |
| 2 | 114 -> 117 | 41.8 -> 46.8 | 36 -> 28 |
| 3 | 73 -> 88 | 29.8 -> 40.9 | 63 -> 39 |
| 4 | 70 -> 75 | 21.1 -> 41.5 | 74 -> 31 |
| 7 | 94 -> 96 | 40.6 -> 39.1 | 45 -> 50 |
| 9 | 81 -> 92 | 12.1 -> 31.8 | 140 -> 81 |
| 13 | 90 -> 96 | 27.3 -> 47.2 | 70 -> 44 |

The lows up on six of the seven levels, the worst frames down on six. What is left under 60 in these lows: the GPU's throughput (level
22's, level 1's), the MRP reader's and the VU1 stage's, and each level's load (one long frame, the game's own: a loading pause).

## The shared mobys, and the PS2's hardware from the engine

The mobys' place, kept place and grid move are rac-engine's (`rac/moby`, docs/shared-moby.md there): `update_mobys.cpp` gives
them RC2's layout from the image table. The EE's and the VUs' interpreters, the VIF's unpacking, the SIF, the GS's state, the
level core's reader, the WAD unpacker and the VU and EE code generators are the engine's too (docs/shared-code.md there); RAC2's
copies are gone. Checked against f526359:

- the translated code generated again with the engine's generators: no file differs; the assets exported for the MRP, 274 files: none;
- levels 1, 4, 7 and 22, the scripted run: the EE's memory at vsyncs 4,400, 5,000 and 5,600 and 9 pictures a level are the same,
  also with the VU0 registers the originals leave overwritten after each call (nothing reads them);
- the GS replica's pictures on levels 1 and 4: the same;
- with the full textures (the game started where `assets/generated/mrp` is), levels 1 and 4 at 1280x960: 87 pictures each, the same.
  (The engine keeps a texture's palette in the disc's order, its renderer takes it in the indices': `read_textures_by_index`.)
- `RAC2_PORT_CHECK`: every call compared matches the original on those levels (3,000 of `moby_transform` a level, 1,176 to 3,000 of
  `moby_transform_kept`, 465 to 1,398 of `moby_grid_move`).

## Not done

- `sphere_collide_v` with flags 0x40 (every triangle touched listed in coll_sphere_buf) is still instruction for instruction
  (collision.cpp's `sphere_collide_v_kept`): its list entries carry vf1.w, vf2.w (the outcodes), vf3.w ($v0's upper half: the
  cells' or the moby vertices' last PEXTLH) and vf26.w to memory, lanes a native form must track. 0.7 % of level 2's thread,
  little elsewhere.
- The native collision tests clamp every operand as the generated code does; most of their operands are earlier results, already
  clamped (rac1-native's `RAC1_PERF_VU_CLAMP`: clamped once, as they are read). vl::op / vl::res are 0.3 .. 1.2 % of the thread.
- The rest of the drawing's engine code the fifth round found (each level's copy the same as level 1's; the shadow strips and the
  effect quad are native since the sixth round): `particles_draw` (0x325b58, 0.45 .. 1.1 %: 70 VU0 ops in 722 instructions, its
  time the integer code's: only a native rewrite of its logic would buy anything), the sky's packets (L1 0x353cd0, mostly integer
  code), the effect quad's clipper (0x2e095c, rare: 701 of 262,144 quads on level 3).
- The VU1 stage's copy of the frame's VIF1 data (`Stage::put`'s memcpy, 5 .. 7 % of the thread in round 7's profiles, about 1.2 MB a
  vsync, three quarters of it REF tags' model data): the data are EE memory the game may write again, so the stage needs its copy
  unless the game thread waits for it or the EE's writes are tracked (non-temporal stores did not make it cheaper: round 7); and runtime/mrp's skin decode
  resizing (and zero-filling) its vertex vectors per record (0.6 .. 0.8 %): the MRP sessions'.
- The other engine helpers: mat4_rotate_xyz (L1 0x2e3cf8, 0.1 .. 0.3 %; an FPU polynomial and branches around three VU0
  rotations), angle_add (0x2e4460), the ones below 0.1 %.
- `coll_moby_test` (L1 0x30b358, round 7: 0.65 .. 1.46 % by its own time, the largest generated function left on levels 2, 3, 5, 6,
  7, 9, 26; RC2's moby_pose_matrices: a moby's joints posed into a scratchpad buffer, with toSPR DMA): 0.8 ..
  1.1 % of the thread on levels 2, 9, 21, called from the moby pass's effects (the drawing) more than from the collision tests.
- The class update functions (the levels' own code), the hero's update and the camera's: game logic per level, each its own
  port; no function of theirs is above 0.5 % of the thread.
- The front end's copies of the update's ports (its moby code is laid out otherwise: the table does not find them).
