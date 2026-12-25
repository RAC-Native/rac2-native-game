# The profiler

Where the time goes, thread by thread: the engine's profiler (rac-engine's `rac/profiler`, `rac::prof`; RAC2's zones in `src/rac_game/profiler_zones.def`, since the switch of docs/native.md stage A) measures, the debug tools' **Profiler** tab
(F2; since engine 0.1.14 the engine's view, `rac::prof::view` in `engine/src/rac/profiler/view`, with RAC2's options in
`src/_devtools/dev_menu.cpp`) shows it. It is rac1-native's profiler made for rac2-native's threads: rac1-native
runs the game and draws on one thread, rac2-native on six.

| thread | its stages |
|---|---|
| window (main) | the events, the UI (the overlay, the debug tools, the game's graphics menu), the wait for the game's next picture or the frame-rate cap (docs/pacing.md), the wait for the frame's slot and the swapchain's image, the picture put on the window, the submit and present |
| game | the game's code (the EE's vsync: the recompiled code, the kernel, the IOP's replies), its sound (the IOP, 989snd), the waits for the GS threads (the vsync before; a drain), the pacing to 59.94 Hz |
| VU1 stage | the VIF1 and the VU1 programs (the generated ports, the hand ports, the MRP's records) |
| GS replica | the replica (GIF data into primitives, the textures), an image transfer's wait for the drawing |
| drawing | `GsCore`: the primitives, the image transfers, the vsync's present and submit, the wait for a command buffer slot (the GPU behind), the wait for the queue it shares with the window (a present that waits for the display holds it) |
| sound | the mixing onto the device |

A stage's time is its own (its *self* time: a zone inside another counts in its own stage only), so a thread's stages add
up to its busy time and its waits. The waits are shown faded. Each stage's time is summed per **host frame** (the window
thread's loop); the game's vsyncs that ended in it are counted beside it. The **bottleneck** is the busiest thread of the
game's pipeline (game, VU1 stage, GS replica, drawing) or the GPU, as a share of the wall time; when the game runs below
59.94 vsyncs a second, that is what holds it back.

**The GPU.** A timestamp at the start and at the end of each command buffer, the GS's (`GsCore`, one per vsync and per
flush) and the window's (the picture and the UI), read back when the command buffer's fence has signalled (Vulkan) or in
its completed handler (Metal: the command buffer's GPU start and end times); the profiler never waits for the GPU. The GS's upload command buffer is not timed. Where the kernel accounts
the GPU (Linux DRM: amdgpu, i915, xe), its figure is shown beside it as the check.

**The resources.** Every thread's CPU time (the system's account, twice a second: also the threads that are not ours),
the process's memory, the GPU's name and driver, its memory by `VK_EXT_memory_budget` (Vulkan: the device-local heaps, this
process's use and budget) or by the Metal device (what it has allocated, its recommended working set) and, on Linux,
the kernel's (VRAM, GTT).

Off (the tab closed, no overlay, no `RAC2_PROFILER_*`), each zone costs one relaxed atomic load and no timestamp is
written.

## Without the menu

| variable | |
|---|---|
| `RAC2_PROFILER_DUMP=<n>` | every n host frames (600 by default), a summary on stderr: the stages, each thread's busy time and waits, the GPU, the threads' CPU, the memory |
| `RAC2_PROFILER_CSV=<file>` | a row a host frame: each stage's ms, the GPU's, the vsyncs |
| `RAC2_PROFILER_TRACE=<file>[,<from>[,<frames>]]` | a Chrome trace (chrome://tracing, ui.perfetto.dev) of `frames` host frames (300) from host frame `from` (600): a track per thread, the GPU's command buffers, the host frames, the vsyncs |
| `RAC2_PROFILER_OVERLAY=1` | the overlay on from the start |
| `RAC2_GPU_PASSES=<n>` | every n vsyncs, on stderr, the GS's GPU time by rendering instance and, inside one, by what its draws are (the world's ties and shrubs, the tfrags, the mobys, the sky, the effects, the other VU1 programs', the EE's sprites and the rest of the EE's): the draws, the vertices, the barriers, and by the pipeline's statistics the primitives and the fragments shaded (`vk_gpu_timer.h` `GpuPassTimer`; the time outside an instance is the copies, the uploads and the layout transitions, the ambient occlusion's passes each a segment of their own; the game's full-screen sprites -- the frame's height -- a kind each: untextured, blended, DATE, textured; a batch is timed as the kind of its own primitives) |
| `--debug-tools[=<tab>]`, `RAC2_DEBUG_TOOLS=<tab>` | the debug tools open at the start on that tab (`Profiler`, the default, `Game`, `Player`, `Mobys`, `Levels`, `Unlocks`, `Rendering`, `Display`, `Audio`, `Input`, `Engine`, `Environment`: src/_devtools/README.md) |

In `rac2-boot` (headless), a host frame is a vsync: `RAC2_PROFILER_DUMP=600 build/rac2-boot <iso> --frames 3000`.

The GPU's track in a trace is placed on the CPU's time line by the command buffers that found the GPU idle (a command
buffer cannot start before it was submitted): exact for those, a lower bound for the others.

## Older switches

The profiler does not replace the per-subsystem reports, which measure what it does not: `RAC2_PASS_STATS` (the time
per VU1 program on each thread), `RAC2_THREAD_STATS` (the stages' load a second, the transfers that waited),
`RAC2_GPU_STATS` (`GsCore`'s draws, uploads and batch breaks; it turns the GS stages' threads off: `RAC2_CORE_STATS`
the same lines with them on), `RAC2_MEM_STATS=<vsyncs>` (what the process holds and which of the port's caches holds it:
docs/mrp-performance.md, "What the game holds as it goes on"), `RAC2_PACE_STATS`, `RAC2_AUDIO_STATS`, and the window's
`[display]` line (the presents and the pictures shown twice or never: docs/pacing.md).

## Sampling a thread

`perf` needs `perf_event_paranoid` at 2 or less, and gdb cannot attach to a process it did not start (`ptrace_scope` 1).
The engine's sampler (`rac/profiler/sample_prof.cpp`, from RAC2's own; rac1-native's sample_prof) samples one thread's call stack from inside the process:

| Variable | What |
|---|---|
| `RAC2_SAMPLE_PROF=<file>` | sample, every 0.5 ms of wall time (waits included), and write the stacks and `/proc/self/maps` to the file at exit |
| `RAC2_SAMPLE_THREAD=<name>` | the thread, by its `prof::thread_name` ("drawing" by default; "game", "GS replica", "VU1 stage"; in rac2-boot "game (rac2-boot)") |
| `RAC2_SAMPLE_FROM=<vsync>` | only from that vsync on (in a level, not the boot) |
| `RAC2_SAMPLE_CLOCK=cpu` | every 0.5 ms of the thread's own CPU time, not wall time (the samples then do not grow with other processes' load) |

`tools/profile/sample_report.py <file> [--under FUNC] [--children FUNC] [--stacks N]` adds the samples up by function (self,
total; `--children`: the samples under a function by the function it called, the dispatch's frames skipped);
`tools/profile/sample_callers.py <file> <FUNC>` gives the source lines a function is called from.

In `rac2-boot` the game's thread is named `game (rac2-boot)` (`RAC2_SAMPLE_THREAD="game (rac2-boot)"`), and only with
`RAC2_GPU_GS=1` do the GS threads run apart from it: without it the replica draws on the game's thread and its "Game code"
holds the drawing too.

### Aranos's game thread (2026-10-27)

Level 0 (Aranos), the scripted pad without a warp, `RAC2_GPU_GS=1 RAC2_RENDERER=mrp`, unpaced; samples of the game's thread
from vsync 6,000 to 9,000 (32,134, 95 % in the overlay's main loop; the profiler's game code 4.6 .. 5.2 ms a vsync, at most
9 .. 21 ms; the 17 ms of the window's runs were not seen here). Functions named by their level01 copy (found by their code,
the addresses masked), the rac1 names where the code is rac1's:

| share of the game thread | level00 / level01 | what |
|---|---|---|
| 53 % | 0x2e6348 / 0x2dba90 | the frame gate: render_frame |
| 20 % (in render_frame) | 0x2dd048 / 0x2d2818 | the moby skinning (VU0's skinning program on the micro interpreter: 11 %) |
| 6 % (in render_frame) | | the MRP's skinning records (`moby_skin_record`, the native mobys' reference) |
| 5 % (in render_frame) | 0x3119d8 / 0x3077e8 | moby_shadows |
| 37 % | 0x36f488 / 0x3656a8 | the update driver; under it 0x2a6dd0 (15.6 %) and 0x2d9b70 -> 0x2d8250 / 0x2cf340 -> 0x2cda20 (12.7 %: the camera's update, guess from its code: the active one of 48 cameras of 0xa0 bytes at 0x1b98d0, flags at 0x1bc030, its mode's function from the table at 0x2a5e00 + 0x14 a mode, then its position copied, +0x30 to +0x64) |
| 12 % | 0x2de4b0 / 0x2d3c80 | rac1's `segment_collide_v` (0x1efc70): the collision segment test, from the hero's and the mobys' updates |
| 6 % | 0x2df510 / 0x2d4ce0 | rac1's `sphere_collide_v` (0x1f0d60), mostly from Aranos's own module (0x4240d8) |
| 4 % | dma_send | the frame's chain handed to the VU1 stage |
| about 3 % | the world passes' culls | |

After (2026-10-27, the same run, sampled from vsync 6,000 to 7,500, ms a vsync): the collision tests ported (collision.cpp)
0.654 + 0.346 -> 0.173 + 0.093; the skinning skip by default, the MRP's reference 0.39 -> 0.23 (the game's own skinning, the
shadow meshes' records, unchanged: 1.1 .. 1.3); the camera's update 0.67 .. 0.76.

## At 5120 x 1440 with the MRP (2026-10-28)

After the world, the sky, the effects and the 2D became the MRP's (docs/mrp-world.md, docs/mrp-sky-fx-hud.md), the numbers
above and in docs/mrp-frame.md are older than the frame. `rac2-boot`, the scripted run (`tools/test/pad_scripted_run.txt`,
`RAC2_VCLOCK=1`, a fresh copy of the saves), `RAC2_GPU_GS=1 RAC2_RENDERER=mrp RAC2_MRP_OUTPUT=5120x1440 RAC2_ASPECT=3.5556`
(32:9, the user's window), unpaced, `RAC2_PROFILER_DUMP`; levels 1, 4 and 22 host frames 4,201 .. 4,800, Aranos (level 0, no
warp) 6,001 .. 6,500. The machine was not idle: other projects' builds (load 6 .. 10 on its 24 threads). Ms a vsync:

| | level 1 | level 4 | level 22 | Aranos |
|---|---|---|---|---|
| vsyncs a second | 41.1 | 38.6 | 39.5 | 64.8 |
| the busiest | drawing 92 % | drawing 98 % | drawing 96 % | the GPU 98 % |
| game: busy (its code) | 17.7 (17.4), 72 % | 16.1 (15.9), 62 % | 9.7 (9.6), 38 % | 14.0 (13.7), 90 % |
| VU1 stage | 14.6, 60 % | 14.1, 54 % | 10.4, 41 % | 9.8, 63 % |
| GS replica | 14.4, 59 % | 13.2, 50 % | 12.8, 50 % | 8.3, 53 % |
| drawing | 22.4, 92 % | 25.4, 98 % | 24.3, 96 % | 11.6, 75 % |
| GPU (the GS's command buffers) | 19.8 | 23.1 | 23.0 | 15.3 |

Level 22's upload stall (docs/mrp-frame.md) is still gone: `RAC2_THREAD_STATS`, 0.0 transfers waiting for the drawing a vsync.

**The CPU and the GPU share one power budget** (the Radeon 890M's APU): level 1 at 2560 x 720 (a quarter of the pixels), every
thread was faster too, though none of their work depends on the pixels -- 74.9 vsyncs a second, the game's code 10.4 ms, the VU1
stage 9.7, the replica 9.0, the drawing 13.1, the GPU 9.5. What the GPU saves the CPU's threads gain, and the other way round.

**The drawing thread** (`RAC2_SAMPLE_PROF`, from vsync 4,200 / 6,000): the moby chunks made on the CPU (`draw_tie_cpu`: a native
moby's chunk whose texture lies inside a target, skinned and cut into triangles here, then each drawn as the replica's) take 37 ..
46 % of its time on every level (level 1 38 %, level 4 41 %, level 22 46 %, Aranos 37 %), with the triangles they become
(`draw_split`, 26 .. 34 %, inside it) and their textures' atlases (`mip_atlas`, `new_texture`, 8 % each on level 4).
`RAC2_MRP_STATS`: on level 1, 290 .. 380 such chunk groups a vsync (the counter's mobys' "a texture from a target").

**The GPU** (`RAC2_GPU_PASSES`, vsyncs 4,201 .. 4,800 / 6,001 .. 6,600, ms a vsync; fragments in millions):

| | level 1 | level 4 | level 22 | Aranos |
|---|---|---|---|---|
| the world's ties and shrubs | 4.6 (20.7) | 7.6 (36.0) | 7.6 (33.3) | 0.1 (0.6) |
| the sky | 2.4 (16.2) | 4.0 (31.2) | 7.0 (69.7) | 4.0 (33.4) |
| the EE's 3D (water, the Z clears, ...) | 2.8 (23.3) | 2.7 (22.6) | 1.6 (16.3) | 2.7 (22.8) |
| outside an instance (copies, uploads, layouts) | 2.5 | 2.6 | 2.8 | 2.5 |
| the tfrags | 1.5 (5.8) | 1.5 (5.7) | 1.7 (11.7) | 1.7 (11.4) |
| the mobys | 0.9 (8.8) | 1.4 (12.9) | 0.3 (1.4) | 2.1 (19.2) |
| the other VU1 programs | 1.5 (8.4) | 0.9 (4.9) | 0.5 (2.6) | 0.8 (4.9) |
| the display's copy (the 3D onto the shown buffer) | 0.8 (7.4) | 0.8 (7.4) | 0.9 (7.3) | 0.8 (7.4) |
| all | 17.5 | 21.6 | 24.7 | 15.1 |

The picture is 7.4 million pixels: the 3D target shades 12 fragments a pixel on level 1, the sky alone up to 9 (level 22, its
shells over the whole screen, drawn before the world, which then covers most of them). Level 1's 3D (4,800 vsyncs), split:
with every fragment scissored away the vertices and the draws take 4.0 of its 14.6 ms; untextured, 9.7 ms (the texture
fetches, 4 to 8 a fragment in `gs_main.glsl`'s own bilinear and mip blend, 5 ms); the alpha test's discard (the late depth test)
2 ms; the T8 and frame-texture paths of the shader nothing; `RAC2_MRP_RT_SCALE=1` 1 ms; `RAC2_MRP_MIP=faithful` 1 ms.
The MRP's 3D target is 5120 x 3545: the buffer's 1,024 GS rows at the window's scale, of which 416 are drawn (no cost found).
