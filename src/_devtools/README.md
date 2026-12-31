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

- **Profiler** (the engine's `rac::prof::view`, `engine/src/rac/profiler/view`; RAC2's options in `dev_menu.cpp`): what
  the engine's profiler measures (docs/profiler.md): the host frame's
  time and the game's vsyncs a second over the last frames, each thread's stages (a stacked bar per thread, a sortable
  table), the GPU's time per command buffer, the bottleneck, every thread's CPU time, the process's and the GPU's memory;
  the CSV export and the Chrome trace. Its **Overlay** keeps a small view on screen with the window closed.
- **Game** (`dev_menu.cpp`): the level and the overlay's code; the game's thread held between two vsyncs (Pause), one
  vsync at a time (Step), run as fast as it goes (No pacing) or at a speed (0.1x to 4x, on the game's clock); the game
  held while the window is open; the stats overlay (fps, vsyncs a second, the level, the sounds).
- **Player** (`dev_game.cpp`): the bolts (set, +1000 / +100000, held; the **bolt multiplier**: what the bolts picked up
  add, multiplied), the raritanium, the item in hand, the nanotech (set, refill; **God mode** holds it at its maximum; its
  experience), the hero's position (edited: a teleport; nudges; the facing), **Move Ratchet** (F6 / L3, below), 8 saved positions (`devtools_positions.txt` in the working directory, with their level).
- **Mobys**: the level's mobys by class (alive / all, the update function) and the ones near the hero (class, state,
  distance; Go to: the hero teleported there).
- **Levels**: every level of the disc; Go to takes the game's own way there (the ship's travel's and the levels' exits'),
  in a level.
- **Unlocks**: **Unlock everything** (every weapon, gadget and item of the final game, 100 shots for each weapon with
  less, the ten boosts, every level on the map); the ten Nanotech Boosts; each level's byte on the ship's map; the skill
  points; the weapons by name (owned, ammo, experience, the **variant**: the weapon, its upgraded one, Mega, Ultra, or any
  number; all upgraded / Mega / Ultra / back to V1 at once; the ammo of all set; **Infinite ammo**); the gadgets and the
  items by name; the other numbers (no item of the final game: cut, or not items).
- **Rendering**: the renderer (the GS replica or the MRP's frame, the software GS) and the MRP's paths (docs/mrp.md),
  each with this run's value and the next start's (they are read once, when the game starts: kept in
  `devtools_env.ini` beside `settings.ini` and set at the next start unless the environment has them); the **layers**,
  live (each VU1 program the level runs, the ties, shrubs, mobys and tfrags by name, hidden: its starts are not run, in
  the replica and the MRP alike), the **texture detail**, live (the GS's mip levels and filters, the base level only, or
  nearest: the Vulkan GS's `RAC2_NO_MIP` / `RAC2_NEAREST`); the Vulkan GS's counts over 60 vsyncs (`RAC2_GPU_STATS`'s)
  and the MRP frame's over 300 (`RAC2_MRP_STATS`'s), live without the variables.
- **Lights** and **Textures** (with the engine's look editor): mark the level's lamps and materials, preview them and
  save the edited files. See [How to mark a level](../../docs/materials.md#how-to-mark-a-level).
- **Display**: the window, its pixels, the picture's shape, the graphics settings (changed in the game's Options >
  Graphics or the F1 overlay); the frame time and the game's vsyncs a second over the last 240 frames (graphs).
- **Audio**: the game's sound gain and the movies' volume (live), the 989snd command trace, the sounds playing and the
  SPU2 voices, the IOP mirror's queue, the game's 52 sound slots (0x1886d0), the streams.
- **Input**: the gamepads, the buttons the host has and what the game reads (port 1, after the game menus' filter), the
  vibration.
- **Engine**: the kernel's vsyncs, the overlay, the current level (0x1a79f0), the primitives; the threads are the
  Profiler's.
- **Environment**: the `RAC2_*` variables this run was started with.

## Moving Ratchet by hand (F6, L3)

rac1-native's debug move (there F2 / L3; F2 is this window here), with the same controls (`fly_move.h`; `dev_game.cpp`'s
`fly_frame`). F6 or the controller's L3 turns it on and off, the Player tab's box too:

| Pad | Keyboard | |
|---|---|---|
| left stick | W A S D | over the ground, forward away from the camera; he faces where he goes |
| R1 / L1 | E / Q | up / down |
| R2 | left Shift | four times as fast |

- 10 metres a second (the Player tab's Move speed, 1 to 60), through walls and floors; he hangs where he is let go. Off, he falls.
- The game gets no pad meanwhile, the right stick included, as in rac1-native: the camera follows him by itself. In a scene or a
  menu the pad is the game's again, and he is moved on from where it leaves him.
- F6 and L3 do nothing until the debug tools are in use: `--debug-tools`, or this window opened once in the run. A player's L3
  stays the game's.
- It ends by itself at another level, or when he dies.
- Each time it goes on or off the log says where he is: `[devtools] move Ratchet on: level <n>, position <x> <y> <z>, facing <radians>`.

He is put in his place once a frame, at the game's pad poll, his velocities cleared, before his own update: gravity and the
walls act on one frame at most. An older note here said that this froze level 0 within a few frames: it does not (30 s and 60 s
held still in the air there, 2026-12-26). Known limit: over a void (level 0's) the game may start its own fall, state 116, and put him back at the
start 138 vsyncs later; the next frame has him in the air again, so he jumps about every 2.3 s until he is over ground. The camera is the active camera record's position (`src/game/camera/cameras.h`).

## Going Commando's memory (dev_game.cpp)

The game's state is the recompiled game's own, at the PS2's addresses. Found in the recompiled code (`build/gen`, the
generated C++ keeps each instruction as a comment) and checked in RAM dumps of a scripted run (`RAC2_RAM_DUMP`):

| What | Where | How it was found |
|---|---|---|
| the current level | 0x1a79f0 (core) | the LEVEL header reader's argument (rc_iop.cpp's warp) |
| the bolts | 0x1a79f8 | what the bolt pickups add to (1, 5, 20, 50, 100, 500, 1000; level 0's 0x3818cc) |
| the nanotech's maximum | 0x1a7a00 | the game's own sum: 4, the experience's levels, one per Nanotech Boost (level 0's 0x2d5eb8) |
| the Nanotech Boosts | 0x1a7a28, 10 bytes | the bytes that sum counts |
| the items owned | 0x1a7af8, a byte by the item's number | the quick select's and the vendor's checks; a new game owns 0x06, 0x1e, 0x2a, 0x2f |
| a second byte per item | 0x1a7b30 | 1 for the same four at a new game |
| the levels on the ship's map | 0x1a7be8 + the level | the level load writes 2 there |
| the raritanium, the nanotech's experience, the skill points (30 bytes) | 0x1a79fc, 0x1a7a0c, 0x1a7a60 | the PAL disc's (below) |
| the ammo, the experience (words), the variant (a byte), by the item's number | 0x139688, 0x139868, 0x139568 | the PAL disc's; the Lancer's 200 shots went down as it fired, the variants are 0, 1, 2, ... at a new game |
| the item in hand, the last weapon | the hero + 0x24b4 (0x18c2d4), 0x18b068 | 0 then the Lancer's 0x1e as it fired; the Lancer's at a new game |
| the hero (rac1's player block, another layout) | 0x189e20 | every level's code reaches it as 0x190000 - 0x61e0 |
| the hero's position, angles | +0x80, +0x90 (+0x98 the facing) | the hero's moby's position, the same |
| two points above him, the velocities | +0xd0, +0xe0; +0xf0 .. +0x140 | moving between two dumps |
| the last 32 positions | +0x1d90 | rac1's stuck check's ring (0x13f350 + 0x1b00 there) |
| the hero's moby | +0x2290 | a pointer to the level's first moby, class 0 |
| the nanotech | +0x24cc | what a hit takes from (level 0's 0x2a4fb4), at 0 the death (0x360d30) |

The PAL disc's addresses (github.com/Programie/RCMemory, `RC2.md`) are the North American disc's 0x88 higher in the
save game's block and 0x80 higher in the weapons' tables; the items' numbers are those of the PS3 version's trainer
(github.com/MichaelRelaxen/racman, `RC2Unlocks.cs`) and the names the game's own text (in RAM from 0x187ffd0: the
Platinum weapons are named there too, cut, their numbers not known).

Each level's code links the engine again: its own globals are at other addresses in each level.
`tools/devtools/addresses.py build/gen > src/_devtools/rc2_addresses.inc` finds them by the code that uses them, for all
27 levels: the projection's view (fixes.py's wide view), the next level (the level load copies it to the current one),
the level exit's flag (where the game leaves for another level, the ship's travel and the levels' exits, it writes the
next level and sets a word of the level's small data: gp - 0x611c, level 1's gp - 0x60dc; the main loop leaves the
level when it finds it set), the mobys (the loops over them read the last moby's address: the first one's is the word
before; rac1's moby layout, 0x100 bytes, the class at +0xaa, docs/mrp-roadmap.md). What the tabs write is written on the
game's thread (`rc::pad_set_game_hook`: at the game's pad poll, once a frame, with the game's context, its gp for the
exit's flag), or at once while the game is held.

`RAC2_DEVTOOLS_SCRIPT="<vsync>:<command>,..."` (testing; rac2-native, and rac2-boot when it is set) runs the tabs' actions at those vsyncs, each said on stderr:
`warp <level>`, `bolts <n>`, `god <0|1>`, `health <n>`, `up <metres>`, `boosts`, `unlock` (Unlock everything), `variant <item> <n>`,
`ammo <item> <n>`, `infammo <0|1>`, `mult <k>` (the bolt multiplier), `weapons` (what is owned, its ammo,
experience and variant), `hide <0..4>` (the layers: none, the
ties, the shrubs, the mobys, the tfrags), `tab <n>` (the window on its n-th tab, from 0), `say`, `mobys <metres>` (the live mobys
within that distance: class, position, distance, nearest first), `fly <0|1>` (Move Ratchet), `flygo <right> <forward> <up>` (what its
stick and buttons ask for, -1 to 1, until the next one), `goto <x> <y> <z>` (a teleport), `near <class> <metres>` (a teleport
that far short of the nearest live moby of that class, facing it: `near 11 2.5` puts the hero at a Gadgetron vendor, class 11 --
docs/mrp-sky-fx-hud.md, "The screens in scripted runs"), `pokeh <address> <value>` / `pokew <address> <value>` (a halfword / a
word of EE memory written; `0x..` for hex).

`RAC2_DEVTOOLS_WATCH="<b|h|w><hex address>,..."` (testing; same builds) says a byte, halfword or word of EE memory (signed) on
stderr at each vsync it changed: `[watch] vsync <n> <address>=<value>`. The hero's hit (issue #29), for example:
`RAC2_DEVTOOLS_WATCH=h189ffc,w18c0b4,w18c0bc,w18c2ec`, which watches these words of the hero block (0x189e20):
- +0x1dc: the hit's invulnerability, 77 vsyncs from a hit, counted down one a vsync. A hit is taken only at 0
  (level 0's 0x2b2cc8).
- +0x2294 and +0x229c: the hero's states (7 is hurt).
- +0x24cc: the nanotech.

## What rac1-native's tools have that rac2-native's do not (yet)

- **The free camera**: not ported (the game camera's position is known: `src/game/camera/cameras.h`).
- **Not found in Going Commando's memory yet**: the language; the platinum bolts, the weapon mods, the ship's upgrades,
  the Challenge Mode's switch; the Platinum weapons' numbers. They come as the ports find them.
- **Freezing and retiring mobys**: rac1-native's are hooks in its ported moby update loop; rac2-native runs the
  recompiled loop (a hook there is a fix in tools/recomp/fixes.py).
- **The state snapshot** and **killing the hero**: not ported.
- **Wireframe, the shading views, level of detail, field of view, the MRP's fog and projection choices**: the MRP draws
  Going Commando's world through the GS replica's primitives for now (docs/mrp-parity.md: the MRP core's steps); they
  come with its own pipelines. The layers here are the VU1 programs' (the ties, shrubs, mobys and tfrags by name, the
  others by their code's hash); the 2D is the EE's own packets.
- **Lights, Sun**: rac1-native's own modern lighting, which rac2-native does not have.
