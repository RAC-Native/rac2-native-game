# The profiler

Where the time goes, thread by thread: `src/profiler/host_profiler.{h,cpp}` measures, the debug tools' **Profiler** tab
(`src/_devtools/dev_profiler.cpp`, F2) shows it. It is rac1-native's profiler made for rac2-native's threads: rac1-native
runs the game and draws on one thread, rac2-native on six.

| thread | its stages |
|---|---|
| window (main) | the events, the UI (the overlay, the debug tools, the game's graphics menu), the wait for the game's next picture or the frame-rate cap (docs/pacing.md), the wait for the frame's slot and the swapchain's image, the picture put on the window, the submit and present |
| game | the game's code (the EE's vsync: the recompiled code, the kernel, the IOP's replies), its sound (the IOP, 989snd), the waits for the GS threads (the vsync before; a drain), the pacing to 59.94 Hz |
| VU1 stage | the VIF1 and the VU1 programs (the generated ports, the hand ports, the MRP's records) |
| GS replica | the replica (GIF data into primitives, the textures), an image transfer's wait for the drawing |
| drawing | `VkGs`: the primitives, the image transfers, the vsync's present and submit, the wait for a command buffer slot (the GPU behind), the wait for the queue it shares with the window (a present that waits for the display holds it) |
| sound | the mixing onto the device |

A stage's time is its own (its *self* time: a zone inside another counts in its own stage only), so a thread's stages add
up to its busy time and its waits. The waits are shown faded. Each stage's time is summed per **host frame** (the window
thread's loop); the game's vsyncs that ended in it are counted beside it. The **bottleneck** is the busiest thread of the
game's pipeline (game, VU1 stage, GS replica, drawing) or the GPU, as a share of the wall time; when the game runs below
59.94 vsyncs a second, that is what holds it back.

**The GPU.** A timestamp at the start and at the end of each command buffer, the GS's (`VkGs`, one per vsync and per
flush) and the window's (the picture and the UI), read back when the command buffer's fence has signalled (the results
are there: the profiler never waits for the GPU). The GS's upload command buffer is not timed. Where the kernel accounts
the GPU (Linux DRM: amdgpu, i915, xe), its figure is shown beside it as the check.

**The resources.** Every thread's CPU time (the system's account, twice a second: also the threads that are not ours),
the process's memory, the GPU's name and driver, its memory by `VK_EXT_memory_budget` (the device-local heaps, this
process's use and budget) and, on Linux, the kernel's (VRAM, GTT).

Off (the tab closed, no overlay, no `RAC2_PROFILER_*`), each zone costs one relaxed atomic load and no timestamp is
written.

## Without the menu

| variable | |
|---|---|
| `RAC2_PROFILER_DUMP=<n>` | every n host frames (600 by default), a summary on stderr: the stages, each thread's busy time and waits, the GPU, the threads' CPU, the memory |
| `RAC2_PROFILER_CSV=<file>` | a row a host frame: each stage's ms, the GPU's, the vsyncs |
| `RAC2_PROFILER_TRACE=<file>[,<from>[,<frames>]]` | a Chrome trace (chrome://tracing, ui.perfetto.dev) of `frames` host frames (300) from host frame `from` (600): a track per thread, the GPU's command buffers, the host frames, the vsyncs |
| `RAC2_PROFILER_OVERLAY=1` | the overlay on from the start |
| `--debug-tools[=<tab>]`, `RAC2_DEBUG_TOOLS=<tab>` | the debug tools open at the start on that tab (`Profiler`, the default, `Game`, `Player`, `Mobys`, `Levels`, `Unlocks`, `Rendering`, `Display`, `Audio`, `Input`, `Engine`, `Environment`: src/_devtools/README.md) |

In `rac2-boot` (headless), a host frame is a vsync: `RAC2_PROFILER_DUMP=600 build/rac2-boot <iso> --frames 3000`.

The GPU's track in a trace is placed on the CPU's time line by the command buffers that found the GPU idle (a command
buffer cannot start before it was submitted): exact for those, a lower bound for the others.

## Older switches

The profiler does not replace the per-subsystem reports, which measure what it does not: `RAC2_PASS_STATS` (the time
per VU1 program on each thread), `RAC2_THREAD_STATS` (the stages' load a second, the transfers that waited),
`RAC2_GPU_STATS` (`VkGs`'s draws, uploads and batch breaks), `RAC2_PACE_STATS`, `RAC2_AUDIO_STATS`, and the window's
`[display]` line (the presents and the pictures shown twice or never: docs/pacing.md).

## Sampling a thread

`perf` needs `perf_event_paranoid` at 2 or less, and gdb cannot attach to a process it did not start (`ptrace_scope` 1).
`src/profiler/sample_prof.cpp` (rac1-native's sample_prof) samples one thread's call stack from inside the process:

| Variable | What |
|---|---|
| `RAC2_SAMPLE_PROF=<file>` | sample, every 0.5 ms of wall time (waits included), and write the stacks and `/proc/self/maps` to the file at exit |
| `RAC2_SAMPLE_THREAD=<name>` | the thread, by its `prof::thread_name` ("drawing" by default; "game", "GS replica", "VU1 stage") |
| `RAC2_SAMPLE_FROM=<vsync>` | only from that vsync on (in a level, not the boot) |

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
