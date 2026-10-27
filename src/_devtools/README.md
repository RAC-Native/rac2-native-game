# `src/_devtools/`: openly invented development tools

As rac1-native's `src/_devtools/`, this directory holds code that is **openly invented** to support development: it is
not a port, and has no `// orig:` requirement.

- **Compiled only when** the `RAC2_DEVTOOLS` CMake option is ON (the default). A build with `RAC2_DEVTOOLS=OFF` leaves
  this whole tree out (and the profiler's view with it; the profiler itself, `src/profiler/`, stays: its
  `RAC2_PROFILER_*` dumps work in every build).
- **No header from here may be `#include`d by** `src/game/` or `runtime/`. Only `src/host/` may include them.
- **Uses ImGui freely.**

## The debug tools window (F2, R3)

F2 opens and closes it; the gamepad's R3 too when asked for (`RAC2_DEBUG_R3=1`, or the Game tab's box: off by default, so
that a player's R3 stays the game's); `rac2-native --debug-tools[=<tab>]` (or `RAC2_DEBUG_TOOLS=<tab>`) opens it at
the start, on the Profiler tab or the one named. While it is open the pad drives it (ImGui's gamepad navigation: the d-pad
or the left stick, A / cross activates, B / circle back, L1 / R1 the tab before / after) and the game gets no buttons;
the buttons held when it opens or closes (R3, the cross that closed it) reach the game only once all are let go. The Game tab's "Pad drives the window" box turns
that off (the pad to the game, the mouse and the keyboard to the window). Its tabs:

- **Profiler** (`dev_profiler.cpp`): what `src/profiler/host_profiler.h` measures (docs/profiler.md): the host frame's
  time and the game's vsyncs a second over the last frames, each thread's stages (a stacked bar per thread, a sortable
  table), the GPU's time per command buffer, the bottleneck, every thread's CPU time, the process's and the GPU's memory;
  the CSV export and the Chrome trace. Its **Overlay** keeps a small view on screen with the window closed.
- **Game** (`dev_menu.cpp`): the level and the overlay's code; the game's thread held between two vsyncs (Pause), one
  vsync at a time (Step), run as fast as it goes (No pacing) or at a speed (0.1x to 4x, on the game's clock); the game
  held while the window is open; the stats overlay (fps, vsyncs a second, the level, the sounds). Host-side only:
  nothing of the game's state is written.
- **Rendering**: the MRP's paths in this run (docs/mrp.md: the ties, the shrubs, the mobys, the GS's runs), as their
  `RAC2_*` variables set them at the start; the GS (Vulkan or software) and the primitives drawn.
- **Display**: the window, its pixels, the picture's shape, the frame rate and the graphics settings (changed in the
  game's Options > Graphics or the F1 overlay).
- **Audio**: the game's sound gain and the movies' volume (live), the 989snd command trace, the sounds playing and the
  SPU2 voices, the IOP mirror's queue, the game's 52 sound slots (0x1886d0), the streams.
- **Input**: the gamepads, the buttons the host has and what the game reads (port 1, after the game menus' filter), the
  vibration.
- **Engine**: the kernel's vsyncs, the overlay, the current level (0x1a79f0), the primitives; the threads are the
  Profiler's.
- **Environment**: the `RAC2_*` variables this run was started with.

rac1-native's tools that write the game's state (the player's health and bolts, items, unlocks, the mobys, the free
camera and moving the hero, teleports, the levels' warp, the state snapshot, killing the hero) need Going Commando's
addresses, found as the ports go; they come one at a time. Its Lights and Sun tabs are rac1-native's own modern
lighting, which rac2-native does not have.
