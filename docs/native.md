# RAC2 Native

RAC2 Native is rac2's part of the work rac1-native-game's `native/1.0` and rac3-native-game's `native/1.0` are doing: one shared
engine for the four games ([rac-engine](https://github.com/RAC-Native/rac-engine), its `docs/DESIGN.md` stages A to D), and the
game's own code moving off the code generated from the disc, with the file layout and the names rac1's port uses, so that the code
can later be shared. This page is the plan: where rac2 stands against rac1 and rac3, what of the engine it can take now, what the
engine must give it first, and the order of the work.

The branch is `native/1.0`, made from `polish` `9883cd7` (2026-12-03, the commit the engine's `docs/compat.md` read rac2 at).
`main` is not touched until the final merge of the first common engine (the rule for every game).

## Where rac2 stands (2026-12-10)

| | rac1 (`native/1.0`) | rac3 (`native/1.0`) | rac2 (`polish` `9883cd7`) |
|---|---|---|---|
| game code | a hand port, function by function (`src/game/`, 1,037 overlay files, `// orig:` on each), proved by the oracle | the disc's code generated per level (41 units), hand ports for the hot paths installed by `LV()` | the disc's code recompiled (`tools/recomp/recomp.py`, 367 generated files), hand ports for the hot paths (`src/game/`, flat: the draw passes, the mobys' update, the joints, collision) |
| renderer | MRP on OpenGL and Vulkan (GLFW) | MRP on OpenGL and Vulkan (GLFW) | MRP and the GS replica on Vulkan and Metal (SDL3) |
| behaviour trace | R1BT (`RAC1_BEHAV_TRACE`) | R1BT, the engine's writer since A3 | R2BT (`RAC2_BEHAV_TRACE`, a 156-byte header), its own `verify_trace.py` |
| tours, goldens | the oracle, 9 tours | `gate.sh`: oracle, 14 tours, guard | `tools/test/run_tours.py`, goldens in `assets/verify/polish-e42754a/` (boot and levels 1 .. 26, 17 and 18 apart) |
| engine | attached on its local `wip-engine` (stage A whole, pinned at `4d203c4`) | attached (A0 .. A3, pinned at `9512332`) | not attached |

rac2 is closer to rac3 than to rac1: generated code with hand ports beside it. Its stages follow rac3's table (rac3's
`docs/native.md`), which follows rac1's.

## Stage A: the engine's leaf modules

What each module of `engine-1.0` (`433a309`) is for rac2:

| module | rac2 has | can it take it | what is missing |
|---|---|---|---|
| `core` | nothing (`RAC2_` names written out) | yes | nothing: header-only, the description sets `RAC_GAME_ID 2`, `RAC2_`, `rac2-native`, `rac2` |
| `io` (`MappedFile`, `ByteReader`) | `src/io/` (rac3's copies, renames only) | yes | nothing. No rac2 source includes them today, so the move changes no object; the engine's `ByteReader` has rac1's wrap-safe check (a difference only for a read past the end) |
| `platform` | `src/platform/`: a general fiber API (`fiber_host`, `fiber_create`, `fiber_switch`, `fiber_destroy`; `fiber_posix.cpp` on the hand-written switch rac1's coroutine came from), used by the recompiled game's threads (`runtime/recomp/rc_kernel.cpp`) | not yet | the fiber API in the engine (an addition beside the coroutine, or a third `RAC_KNOB_COROUTINE` value); then a knob for each other difference found file by file (709 lines differ in `platform_posix.cpp` after renames) |
| `pad` (DualSense output, rumble) | SDL3's gamepad and its rumble | no, by the rule | taking it would add behaviour rac2 does not have: only as an option off for rac2, and only if wanted |
| `audio` (the limiter), `vk_safety` | neither | no, by the rule | the same: new behaviour; an option off for rac2 at most |
| `profiler` | `src/profiler/` of its own: a third design (stages by thread lanes with self time, GPU time handed in per command buffer, the sampling profiler and the stall dump beside it; 114 call sites) | no, for now | the engine's (since `engine-1.0` `c147186` without OpenGL: `RAC_KNOB_PROFILER_GL 0`) is rac1's and rac3's model (workers, jobs, counters, its own GPU timestamps): taking it changes rac2's tab, CSV and trace, so it is a change of its own, not a stage-A move; rac2 keeps its profiler until the engine's has lanes or the user chooses the engine's |
| `jobs` | none | nothing to take | |
| `vk` | its own context and renderer (`src/render/vk/`, SDL3's surface) | not yet | the engine's context needs `volk`, `glfw` and `imgui`'s Vulkan backend from the game; rac2 has SDL3. A context that takes its surface from the game; then rac2's renderer on it, with its own proof |
| `verify` | R2BT, its own writer and tools | no | the formats merged first (DESIGN.md section 11): switching would make every golden useless |

So rac2's first attachment is `core`, the plumbing with nothing compiled differently; `io` comes with `platform` (the engine's `io`
needs `rac::platform`, whose knobs rac2 cannot set honestly before the fibers are there). The profiler and the Vulkan context wait
for the engine to stop needing GLFW.

**Step 0, done (2026-12-10, local branch `native/engine`):** `engine/` at `engine-1.0` `433a309` (since step 1 at `engine-1.0` `c147186`, which holds `platform-fibers`), rac2's description in
`CMakeLists.txt` (`RAC_GAME_MODULES core`, `RAC_ENGINE_DIR` for local engine work), the setup's `engine_update` / `engine_check` as
rac1's. All 525 compile commands are the same as `native/1.0`'s and no object is added, so nothing compiles differently.

**Step 1, done (2026-12-10): `platform` and `io` from the engine** (pinned at `platform-fibers` `cbe56a9`, engine-1.0 with
rac2's fibers, `utc_time` and `RAC_KNOB_THREAD_NAMES`). `src/platform/platform.h`, `src/io/mapped_file.h` and `byte_reader.h`
forward (`rac2::platform` an alias of `rac::platform`, `rac2::MappedFile` / `ByteReader` using-declarations), reaching the engine's
headers by their place in the submodule; `rac2_platform` is an INTERFACE target linking `$<LINK_ONLY:rac::platform>`. Knobs:
`RAC_KNOB_COROUTINE 1`, `RAC_KNOB_COROUTINE_WIN32 0`, `RAC_KNOB_WIN32_THREAD_LIST 0`, `RAC_KNOB_FIBERS 1`, `RAC_KNOB_THREAD_NAMES 1`.
Proof: the 525 compile commands unchanged (the four platform sources now the engine's); the 165 other objects the same machine code
and data, names normalised, but `rc_mc.cpp` (`utc_time` now inline: the same `gmtime_r`) and `host_profiler.cpp` (a section's
mangled name); the engine's platform functions the same machine code as rac2's own but the coroutine's four, which gain rac1's
`RAC2_COROUTINE=ucontext` choice (unset: the hand-written switch, as before; one flag tested); tours boot, 1, 2, 7, 11, 22 the
same traces as `polish-e42754a`'s. Linux only: Windows and macOS not built here.

**How it is proved** (the same as rac1's and rac3's steps):

- the configure: every rac2 target's compile command the same as before (`compile_commands.json`, paths aside), so no generated
  unit compiles again;
- the moved code: the objects that include a moved header, `objdump -d` with names normalised, the same machine code;
- the tours against the unchanged goldens (`run_tours.py --golden assets/verify/polish-e42754a`), one run at a time through
  `run_guarded.sh`; levels 17 and 18 only on the software driver (`--software 17,18`), never on the GPU.

**The engine is private, rac2 is public.** A public branch that names a private submodule cannot be built by anyone else. As rac1
does with its `wip-engine`, the commits that add `engine/` stay on a local branch (`native/engine`) until the engine is public or
the user decides otherwise; `native/1.0` holds the work that needs no engine.

## Stage C: the game code, in rac1's layout

rac1's `src/game/` is grouped by where the code lives and what it does: `camera/`, `collision/`, `hero/`, `level/`, `lib/`, `math/`,
`render/`, `save/`, `sound/`, `input/`, `boot/`, `ovl/`. rac2's is flat. Its hand ports map onto rac1's groups like this:

| rac2 today | rac1's place | the rac1 functions it already names |
|---|---|---|
| `collision.cpp`, `collision_native.cpp` | `collision/` (`collide_sphere.cpp`, `collide_mobys.cpp`, `collision_scene.cpp` ...) | mobys_in_sphere 0x1f2868 and the sphere tests |
| `update_mobys.cpp`, `moby_native.cpp`, `moby_lod.cpp`, `moby_scene.cpp` | `ovl/` (the mobys' update loop and queue) | the visible mobys' update loop 0x264848, the queue 0x250768, the transform 0x250df8 |
| `update_pose.cpp`, `update_joints.cpp`, `moby_joints.cpp`, `moby_skin.cpp` | `ovl/` (poses) | moby_pose_matrices_masked 0x254108, moby_pose_eval 0x254b58 |
| `moby_pass.cpp`, `moby_draw.cpp`, `render_frame.cpp`, `render_view.cpp`, `world_*.cpp`, `vu1_*.cpp`, `draw_vu0.cpp`, `dma_send.cpp` | `render/` and `ovl/` (the draw passes) | render_view, the world's LOD |
| `vec_math.cpp`, `vu0_helpers.cpp`, `update_vu0.cpp` | `math/vecmath.cpp`, `lib/libvu0.cpp` | |
| `libc.cpp` | `lib/libc.cpp` | |
| `image_table.cpp`, `ports.cpp` | rac2's own (the images' table, the ports' installation) | |

**The order:**

1. **The layout. Done (2026-12-10).** `src/game/` in rac1's groups, renames and include paths only: `collision/` (collision,
   collision_native), `lib/` (libc), `math/` (vecmath, from vec_math; vu0_helpers, vu0_math.h), `ovl/` (the game frame's ports: the
   mobys' update, poses and joints, the draw passes, the world's passes, dma_send, draw_vu0), `render/` (the VU1 programs' ports);
   the ports' installation (`ports.*`), the images' table and the shared VU helpers stay at the top. Proof: all 140 objects outside
   the generated code the same machine code and data before and after (`objdump -d`, `.rodata`, `.data`); the other files changed
   in comments and include paths only. `tools/recomp/` keeps its comments' old paths (an edit there would make every setup run the
   recompiler again). From then on each port records `from rac1 <commit> <file>:<function>` in the port table (below), as rac3's
   does.
2. **The camera**, the first shared piece (the engine's `docs/camera.md`): rac2's camera update (level 7's 0x2cfbd0, in the update
   driver) matched with rac1's `camera/` functions, ported in rac1's API (`camera/cameras.h`, `cameras_state.*`), proved by the
   tours' camera fields (R2BT's camera position and rows) and a port check mode as rac3's `RAC3_PORT_CHECK`.
3. **The hero, the level data (`lvd::`), collision's facade** in the engine's stage-B contracts, as rac1 and rac3 do.

The game code stays in this repository through stage C; it reaches the engine only in stage D, with rac1's and rac3's.

## The match with rac1 (`tools/xmatch/xmatch.py`)

rac3's cross-game matcher with RAC2's side: the core, level 1's overlay and the front end read from the player's disc (the
recompiler's function starts), matched with rac1's core, Veldin's overlay and the levels its ports name. Its output is
`assets/generated/xmatch/` (not committed). First run (2026-12-10, rac1 `native/1.0` as checked out beside):

- rac1's ported functions with a RAC2 counterpart: **1,331 / 1,958 (68 %)**, 1,145 of them with high confidence; all pairs
  2,124 (high 1,868, medium 69, low 187); the checks: 8,623 aligned calls agree with the map, 354 contradict it;
- the camera: **118 / 126 (94 %)**: `camera.cpp` 26 / 26, `camera_follow.cpp` 53 / 57, `camera_look.cpp` 7 / 7, `camera_mods.cpp`
  10 / 14, `camera_types.cpp` 22 / 22 (rac3 has 102 / 126). `camera_update` (rac1 0x1ed0a8) is RAC2's level 1 0x2cf340 (low
  confidence: two aligned calls disagree), its front end copy 0x272368;
- the spot checks from docs/native-update.md: 5 / 6 (the moby transform's "second half" is inside a function).

## The port table

| rac2 file:function | rac2 address (level 1 / level 7) | from rac1 commit, file:function |
|---|---|---|
| (filled as each port lands) | | |

## Asked of the engine

- (done: the fibers, `utc_time`, the thread names, `tests/build/rac2.cmake`, on the engine's `platform-fibers`)
- later: the profiler and the Vulkan context without GLFW (SDL3's window and surface from the game).
