# `src/_devtools/`: openly invented development tools

As rac1-native's `src/_devtools/`, this directory holds code that is **openly invented** to support development: it is
not a port, and has no `// orig:` requirement.

- **Compiled only when** the `RAC2_DEVTOOLS` CMake option is ON (the default). A build with `RAC2_DEVTOOLS=OFF` leaves
  this whole tree out (and the profiler's view with it; the profiler itself, `src/profiler/`, stays: its
  `RAC2_PROFILER_*` dumps work in every build).
- **No header from here may be `#include`d by** `src/game/` or `runtime/`. Only `src/host/` may include them.
- **Uses ImGui freely.**

## The debug tools window (F2)

F2 opens and closes it; `rac2-native --debug-tools[=<tab>]` (or `RAC2_DEBUG_TOOLS=<tab>`) opens it at the start, on the
Profiler tab or the one named. Its tabs:

- **Profiler** (`dev_profiler.cpp`): what `src/profiler/host_profiler.h` measures (docs/profiler.md): the host frame's
  time and the game's vsyncs a second over the last frames, each thread's stages (a stacked bar per thread, a sortable
  table), the GPU's time per command buffer, the bottleneck, every thread's CPU time, the process's and the GPU's memory;
  the CSV export and the Chrome trace. Its **Overlay** keeps a small view on screen with the window closed.
- **Game** (`dev_menu.cpp`): the game's thread held between two vsyncs (Pause), one vsync at a time (Step), or run as
  fast as it goes (No pacing). Host-side only: nothing of the game's state is written.
- **Rendering**: the MRP's paths in this run (docs/mrp.md: the ties, the shrubs, the mobys, the GS's runs), as their
  `RAC2_*` variables set them at the start.
- **Environment**: the `RAC2_*` variables this run was started with.

The tools that write the game's state (rac1-native's teleport, items, unlocks, mobys, camera) need Going Commando's
addresses, found as the ports go; they come one at a time.
