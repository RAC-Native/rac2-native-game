# Verifying a change: the behaviour trace and the tours

Until now a change was proved by EE memory dumps and pictures: the same bytes, the same pixels. EE memory stops being a measure as
soon as code no longer keeps the PS2's layout (a struct on the host's heap, a DMA list not written), and the dumps covered a few
levels. The behaviour trace records what the game *does* -- where the hero and every moby are, what they play, what the camera
sees, what sounds start -- in a format of its own; the tours run it on every level. rac1-native's stage 1 (RAC-Native/rac1-native-game
issue 146: `RAC1_BEHAV_TRACE`, R1BT) is the model.

## The trace (`RAC2_BEHAV_TRACE=<file>`)

`src/host/behav_trace.{h,cpp}`: at the end of each vsync the game ran (`game_vsync`, both `rac2-boot` and `rac2-native`), one frame
of an R2BT file. It reads EE memory and writes nothing there (EE memory with and without the trace: the same, byte for byte).

What a frame holds (little-endian; the addresses are SCUS-97268 v1.01's, from `src/_devtools/README.md` and the images' table):

| | field | where |
|---|---|---|
| header (156 bytes) | the vsync, the game's frame counter | `rc::kernel_vsyncs`; the images' table's `frame_counter` |
| | the level, the overlay | 0x1a79f0 (core); `rc::overlay_name` (0 .. 26, -1 the front end) |
| | the game's mode | the images' table's `game_mode` |
| | the random number generator's state | newlib's `_reent` (0x133e74) + 0x58 (`rand`, src/game/lib/libc.cpp) |
| | the bolts | 0x1a79f8 |
| | the hero: position, angles, velocity | the player block 0x189e20 + 0x80, + 0x90, + 0xf0 |
| | his nanotech, the item in hand, its ammo | + 0x24cc; + 0x24b4; 0x139688 + the item * 4 |
| | his moby's state, animation (frames, animations, position in it) | the moby at + 0x2290: + 0x20; + 0x40 .. + 0x43; + 0x44 |
| | the camera: position, its three rows | the images' table's `camera` + 0x140; + 0x00 .. + 0x2c |
| | the view's tangents (its field of view) | the level's projection view (`rc2_addresses.inc`) + 0xb0, + 0xb4 |
| | the counts of the mobys and the sound commands that follow | |
| a moby (48 bytes), every live one | class, uid, slot, flags, state, group | the moby (0x100 bytes, between the level's first and last words) + 0xaa, + 0xb2, its index, + 0x34, + 0x20, + 0x21 |
| | animation (frames, animations), its position in it | + 0x40 .. + 0x43, + 0x44 |
| | position, angles, scale | + 0x10, + 0xf0, + 0x2c |
| a sound command (32 bytes) | the command, its reply, its first six words | each command of the game's IOP that starts, stops or pauses a sound or a stream (989snd 0x11, 0x13 .. 0x18, 0x2c .. 0x2f; `snd989_set_trace_hook`) |

The mobys are sorted by uid (those with one first), then slot, then class: the same mobys in the same order whatever slots they sit
in. The hero's movement state (rac1's `hero_state`) is not identified in Going Commando's player block yet: his moby's state and
animation stand for it.

## Comparing traces (`tools/test/verify_trace.py`)

```bash
python3 tools/test/verify_trace.py golden.r2bt.zst candidate.r2bt.zst
```

`OK: <n> frames the same`, or `DIFFERENT` with the first differing frames, each with its entity and field (a moby by class, uid and
slot; floats bit for bit unless `--float-eps`). One file alone: a summary (frames, overlays, mobys, sound commands). It reads `.r2bt`,
`.r2bt.zst` (through the `zstd` command) and `.r2bt.gz`.

## The tours (`tools/test/run_tours.py`)

```bash
python3 tools/test/run_tours.py --out /tmp/tours-candidate --golden <golden dir> --keep-going
```

- `boot`: no warp -- the front end, a new game, Aranos (level 0) to vsync 6,600; levels 1 .. 26 by `RAC2_WARP` to vsync 5,000 (level
  17 to 4,500: it hangs the GPU from 4,650 on, and a run past 4,600 took the desktop down once). Level 18 is left out: it hangs the
  GPU. `--software 17,18` runs those two levels' whole tours on Mesa's software Vulkan driver (`VK_DRIVER_FILES`, lavapipe) at
  1280 x 360, as tours `17-sw` and `18-sw` (slow: eight times the time allowed); on the GPU again once their hangs are fixed.
- Each run: an empty memory card of its own, the scripted pad (`tools/test/pad_scripted_run.txt`), `RAC2_VCLOCK=1`, the MRP's frame
  at 2560 x 720 (32:9), the original graphics; one at a time through `tools/test/run_guarded.sh`.
- Out: `<tour>.r2bt.zst` (or `.gz` without zstd), `<tour>/picture_*.png` (every 400 vsyncs from 3,600; boot every 1,200), `<tour>.log`.
- Safety: before each run no game of the tours may still run, and the GPU's memory in use (`mem_info_gtt_used`, `mem_info_vram_used`)
  must be within 512 MB of the first run's (a minute allowed for the driver to free a run's); else the tours stop. A run past its
  time (25 minutes) is killed with its process group.
- `--assets` the assets directory (the disc's path in `iso-path.txt`, `generated/` for the MRP's textures); `--tours boot,1,7` some.

## The golden traces

Outside git, beside the disc: `assets/verify/<build>/` (`assets/` is ignored), one `<tour>.r2bt.zst` and the pictures per tour.
`assets/verify/polish-e42754a/` holds polish e42754a's (docs/mrp-performance.md, "The verification harness (ninth round)"). A new golden set is made the
same way from the build every later one is compared with, after two passes of it gave the same traces.

## Known nondeterminism

See docs/mrp-performance.md, "The verification harness (ninth round)": what differs between two runs of one build, and where.
