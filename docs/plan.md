# Plan

The goal: Ratchet & Clank: Going Commando (`SCUS-97268` v1.01) running natively on macOS (Apple Silicon,
Metal) from the player's own ISO, then on Linux and Windows from the same code (Vulkan). The Mac drew through Vulkan
on MoltenVK until the native Metal backend (docs/decisions.md, ADR 2).

## The approach (docs/decisions.md, ADR 1)

The setup recompiles the whole game from the player's disc into C++ (`tools/recomp`): the resident code, the
front end and the 27 level overlays, plus the VU0/VU1 micro programs (`tools/codegen/gen_vu.py`). The hardware sits
behind the generated code at a high level: kernel, IOP servers (989snd, cdvd, mc, pad), DMA/VIF, VU, and a GS replica
that draws through Vulkan. No MIPS code is interpreted while the game runs, except VU programs that were not
recompiled.

Hand ports (`src/game/`, one original function each, `// orig: 0xADDR`, proved by the oracle) replace generated
functions one at a time, for readability, speed and modding. The game no longer needs them to run.

## The rules

1. No game data and no code generated from the game's code in the repository: the setup makes it from the disc.
2. A hand port carries `// orig: 0xADDR` (`L<n>:0xADDR` for level n's overlay, `front:0xADDR` for the front end),
   keeps the same control flow and state at the same EE addresses, and is done when the oracle shows the same
   memory writes and return value as the original on recorded states.
3. Corrections to the game's own bugs live in `tools/recomp/fixes.py`, applied by pattern before translation.
4. Openly invented tools live in `src/_devtools/`.

## Where it stands (2026-10-24)

The game is playable from the boot to every level on macOS arm64.

* All 27 levels load and play, through a new game or `RAC2_WARP=<n>` (a new game starting on level n).
* The menus, the pause menu, the map, the gadgets, the galactic map, the in-engine cutscenes and the memory card
  saves all work.
* The GS on Vulkan matches the software reference raster (`RAC2_DUAL`) on every level, up to vsync 9000: at most
  0.5% of the pixels differ. That includes mipmaps, bilinear filtering, DATE, the AFAIL rules, the
  feedback/refraction effects (level 18) and the FMAC stalls the VU1 clipper relies on.
* Audio: 989snd and the SPU2, played through SDL.
* FMV movies: the game's player (`front 0x34ef58`) is replaced at a high level (`runtime/recomp/rc_game.cpp`): the
  PSS read from the disc, its MPEG-2 decoded by libavcodec and its ADPCM sound by `runtime/ipu/movie_hw`, the pictures
  shown by the host and timed by the sound's clock; START skips. There is no IPU model. `rac2-boot` skips the movies
  (its tests' pad scripts keep their timing) unless `RAC2_MOVIES=1`.
* The setup needs only the disc: the VU micro programs are rebuilt from the boot ELF's `.vutext` by the recipes in
  `tools/codegen/vu` (entries, coverage and offsets from capture runs, none of the game's bytes), so a fresh setup
  gets the same recompiled VU programs (`tools/codegen/vu_capture.py` extends the recipes).
* Speed: the game, VU1/VIF1, the GS replica and the drawing each run on their own thread. An image transfer waits for
  the drawing only when the drawing may still read or write the memory it rewrites (`runtime/recomp/rc_gpu.cpp`): a
  target's rows reloaded early are reloaded again by the transfer's own item, so only the bytes something queued
  samples or shows count, and a download only the rows it rewrites. On level 22 that took the transfers that waited from
  about 3 a vsync (the GS stage idle 35–45% of its time) to none, and the GS stage from ~99% to ~58% busy
  (`RAC2_THREAD_STATS=1` counts them). A transfer that must wait waits only for the last queued item touching its bytes,
  not for the whole drawing, and a texture that does not start inside a drawn target is checked block by block (as
  `VkGs::draw_split` lays it out) against the rows actually drawn. On level 18 the time transfers spend waiting fell from
  ~46% to ~15% and level 26's waits from 3 to 1 a vsync (a T8 texture really overlapping a 16-bit target); the fps did not
  move with two runs at once (both levels are now held by the drawing stage, ~90–95% busy) but rose 12–19% under heavier
  load. With MoltenVK encoding the submits on its own thread (`MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0`, the game's and now
  rac2-boot's setting too; synchronous, the drawing stage spent a quarter of its time encoding) the GS replica, the drawing
  and VU1/VIF1 are 43–74% busy on levels 4, 7, 10, 18, 22 and 26, and the game thread 98–99% (81% on level 7): the GS is no
  longer what limits the speed. The game thread's heaviest part is the VU0 program `p50fbba9235ce61b3` (14–31% of it).
  Consecutive triangles of one state go from the GS replica to the
  drawing as one primitive (`RAC2_GS_RUNS=0`: one at a time); on level 22 that halves the drawing's time. The MRP
  (docs/mrp.md) draws the ties and shrubs from per-class templates and per-instance records, their vertices worked out
  exactly by a vertex shader, and the mobys from per-structure templates on the VU1 stage. The VU0 programs' fast
  ports keep the MAC and status flags of a run of FMAC ops pending and work them out once (exact), run on through
  not-taken branches as superblocks, and a VU0 program spinning in a wait loop for the EE takes its turns without
  running them (`RAC2_VU0_SPIN_CHECK=1`: run and compared). The skinning on level 22 (EE `f_002e32a0` releasing VU0
  ~25,000 times a vsync) stays the game thread's heaviest part: these gave a few percent of VU0's time, no measurable
  frame rate. `RAC2_VU0_RECORD=<file>:<skip>` records 4,000 VU0 releases, `rac2-boot` with `RAC2_VU0_REPLAY=<file>`
  replays, checks and times them. Most
  levels hold 60 fps. The heaviest, level 22 at 1x, unthrottled, averages 114 fps; 1 second out of 51 dips below 60
  (at worst 56).
* Frame pacing: with V-Sync on a 60, 120 or 240 Hz display, the window starts each of the game's vsyncs every 1, 2 or
  4 refreshes (3 at 180 Hz), just after taking the picture to show (`DisplayPace` in `src/host/display_pace.h`, `GameThread::display_tick`):
  the game runs at 60.00 Hz and each picture stays the same number of refreshes. On the game's own 59.94 Hz clock the two
  drift: at 120 Hz a quarter of the pictures stayed one refresh and a quarter three (judder); on the refresh, 99% stay
  exactly two (level 18), and the sound no longer runs dry about once every 10 s (the device takes 800 frames 60 times a
  second). Any other refresh (144 Hz), a frame missed by more than 3 vsyncs (a load, a drag) or `RAC2_DISPLAY_PACE=0`:
  the game's clock, which on macOS now runs at the interactive QoS (at the default one the timers were coalesced and the
  vsyncs started up to 8 ms late). The ticks follow a grid of k refreshes pulled slowly toward the frames, so a missed or
  late frame costs no time (59.9–60.0 vsyncs a second on a busy host). With V-Sync on, Options > Graphics > Frame Rate
  Cap applies only at 30 (a timer's slots drift from the refresh); the default is Unlimited. `RAC2_PACE_STATS=1` counts
  the vsyncs started on the refresh. Otherwise (V-Sync off, the cap of 30, a display the game is not locked to) the
  window shows each of the game's pictures as it comes, on the game's clock, evened out when the host cannot keep up;
  the multiple is the display mode's refresh, and a vsync never starts within 97 % of a vsync of the one before
  (docs/pacing.md).
* Resolution 1x–4x, anti-aliasing (FXAA, supersampling) and the vibration are set from a "Graphics" page added to the
  game's own Options screen. The screen's shape is the window's (the display's, full screen), from 4:3 to 32:9, or
  4:3 with bars at the sides; the window opens with the display's shape. Wide screens are Hor+, with a field of view
  from 75 % to 150 %: a widened copy of the game's projection exists only while the frame is drawn, so the game's
  logic sees its own view and its state is the same as at 4:3 (docs/widescreen.md). The 2D (HUD, menus, text, the HUD's models) keeps its shape: the GS replica narrows what the
  EE draws in 2D toward the screen's centre, leaving out the screen's effects (fog, frame copies, fades).
  The HUD option (4:3, 16:9, 21:9, Fit Screen) spreads the top bar's corners (the weapon's, the bolts') to the edges
  of a box of that shape: hooks in the HUD's widget draws (`fixes.py` _hud_sides) note which packets each corner
  wrote, and the GS replica moves those primitives sideways. Health, the quick select and the menus stay centred.
* The gamepad (SDL3) rumbles with the DualShock's two motors, as the game sets them (`scePad2SetAct`).
* Linux arm64 and x86-64 (Debian trixie, clang) build unchanged and run headless (`rac2-boot`, in Docker). The
  software raster's frames are the Mac's, bit for bit, on both; the Vulkan GS on Mesa's lavapipe differs from it by
  at most 0.4% of the pixels in gameplay. On x86-64 the coroutine and the fibers switch by hand
  (`src/platform/coroutine_x86_64.S`), as on AArch64.
* The setup is one command (docs/setup.md): `./setup.sh` on macOS and Linux, `setup.cmd` on Windows (its own MSYS2
  in `.toolchain\`). It checks the system and the disc, translates the code and builds; run again, it redoes only
  what changed. CI (`.github/workflows/build.yml`) builds everything that needs no disc, and runs its tests, on macOS
  arm64, Linux x86-64 (clang, GCC), Linux arm64 and Windows (MSYS2 CLANG64), on a release's tag or when started by hand.

Not done yet:

* Linux: the window (`rac2-native`) has not been tried on a real GPU driver yet (the Steam Deck is next). The GS
  needs `VK_KHR_dynamic_rendering_local_read` (Mesa has it), or its `RAC2_NO_LOCAL_READ` fallback.
* Windows: the runtime, the host and the tests build in CI (clang, MSYS2), with Win32 fibers; the game with its
  generated code has not been built or run on a Windows machine yet.
* Hand ports have just started: `rand` (`src/game/lib/libc.cpp`) and the engine's `vec3_set_length`
  (`src/game/math/vecmath.cpp`, its copies in every level and the front end), proved by the oracle (`RAC2_ORACLE`,
  docs/oracle.md); and three VU1 draws (ties, shrubs, mobys without clipping: `src/game/vu1_*.cpp`), proved against
  the generated ports by `RAC2_VU1_HAND_VERIFY` (docs/mrp.md).
* Headless runs are not deterministic past ~1400 vsync, because of the host clock. Long regressions therefore
  compare the GPU and software rendering of the same frame, not a run against a recording.

## Milestones

| # | Milestone | State |
|---|---|---|
| M0 | Repository, build on macOS arm64, rac1-native's hardware layer adapted (AArch64 coroutine, FPCR rounding, NEON) | done |
| M1 | Disc: identify, read the level WADs and the overlays | done |
| M2 | Static recompiler: the boot ELF, the front end, all 27 overlays, the VU0/VU1 micro programs | done |
| M3 | Boot: kernel, IOP servers, disc reads, memory cards; the boot sequence and the front end's menus | done |
| M4 | Host: SDL3 window, Vulkan GS (MoltenVK; on macOS now Metal, ADR 2), audio, input, settings | done |
| M5 | Every level playable, matching the reference raster | done |
| M6 | Speed: 60 fps everywhere at 1x | done |
| M7 | FMV movies | done (high level, no IPU model) |
| M8 | Self-contained setup: the VU programs rebuilt from the disc | done |
| M9 | Linux (arm64, x86-64) and Windows builds that run | Linux arm64 and x86-64 run headless; Windows builds in CI; the game played on Windows by the playtesters (0.1.0) |
| M10 | Hand ports, proved by the oracle | started: the oracle runs in the game; `rand`, `vec3_set_length` |
