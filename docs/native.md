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
| `profiler` | the engine's (`engine-1.0` `858467e`, its dump text `e291690`: the lanes, the pushed GPU lanes, the vsyncs, the renderer's GPU info, the lane / stage renames, the sampler and the stall dump; `src/rac_game/profiler_zones.def`, `RAC_KNOB_PROFILER_GL 0`, `RAC_KNOB_PROFILER_TOOLS 1`) | yes | `src/profiler/` removed; `rac2::prof` an alias of `rac::prof` (`src/rac_game/prof.h`). Proof: the engine's replay of rac2's profiler (15,588 checks, 0 differ), RAC2_PROFILER_DUMP on the same run before and after (the same times; the engine's text, its `Profiler` row), RAC2_STALL_TEST's dump (exit 86), a sampled run, the six tours |
| `gs`, `gs_gpu` (the GS replica, its GPU core) | the engine's (rac2's own `runtime/gs/gs_raster.cpp`, `src/render/gs/gs_core.cpp` and the replica's half of `runtime/gs/gs_emu.cpp` removed) | used (2026-12-11, rac-engine `d07f531`, branch `g6/gs-hooks` on `engine-1.0` `edabd0f`: the replica's hooks for rac2) | rac-engine docs/gs-g6.md step 3: `rac2::gs::Gs` derives from `rac::gs::Gs` and keeps rac2's game parts (the 2D's rules, the substitutes, the effects and skip ranges, the records' type 9 / 10 primitives, the sky, the particles' quads) through `rac::gs::Hooks`; a primitive's moby / wide / sub / fx / fx_id are `Primitive::marks` (`gs::marks`); the core takes rac2's answers from `src/render/gs_factory.cpp` (`rac::gs_gpu::Hooks`), the Vulkan and Metal devices behind the module's `GsDevice`. Gone with rac2's replica (testing only): `RAC2_DUAL`, `RAC2_MRP_CHAIN_CHECK`, `RAC2_MRP_MOBY_DRAW=3`'s primitive check. Gates against B (8502200, rac2's own replica and core): the tours boot, 1, 2, 7, 11, 22 with the same traces and their 25 pictures byte for byte; a per-vsync hash of every primitive the sink takes (state, vertices, textures' texels, mips, marks, records; temporary, not committed) the same on boot (2,000 vsyncs) and levels 2, 7, 11 (5,000) with `RAC2_GS_THREAD=0`, and on the software path (`RAC2_GPU_GS=0`) (level 2, 2,000 vsyncs); Vulkan validation on level 1 (3,000 vsyncs) clean; the CPU time of levels 2, 7, 11 (3,000 vsyncs, twice each) 387.4 s B against 387.6 s. Metal not verified (no Mac). **Layer 2** (rac-engine `e61f334`, `integ/a5-engine-net`: the module `vk_gpu_device` on the loader's prototypes, `RAC_KNOB_VK_GPU_DEVICE_LOADER 1`, rac2 has no volk): `RAC2_GS_DEVICE=facade` draws the same core through the engine's facade (`rac::gs_gpu::facade`) over `rac::gpu::Device` on rac2's own Vulkan device (`src/render/vk/vk_gs_facade.cpp`, a library of its own: the facade's shader files, made from `src/render/vk/shaders` by `rac_gs_gpu_facade_shaders`, have the names of rac2's); rac2's `VkGsDevice` stays the default. Its gates: the six tours with the same traces; Vulkan validation on level 1 (3,000 vsyncs) clean; the pictures not byte for byte (4 of 25 the same; the others 0.4 to 13 % of the pixels, 0.004 to 0.14 % by more than 16 levels, along edges and fine texture detail, the same picture to the eye). Vulkan only (Metal: layer 2's step 5) |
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

**The engine is public** (since 2026-12-12), as rac2: `native/1.0` names it as the submodule `engine/`, and anyone can build the
branch.

## Stage C: the game code, in rac1's layout

rac1's `src/game/` is grouped by where the code lives and what it does: `camera/`, `collision/`, `hero/`, `level/`, `lib/`, `math/`,
`render/`, `save/`, `sound/`, `input/`, `boot/`, `ovl/`. rac2's is flat. Its hand ports map onto rac1's groups like this:

| rac2 today | rac1's place | the rac1 functions it already names |
|---|---|---|
| `collision.cpp` (the engine's `collision` module, for RAC2's layout) | `collision/` (`collide_sphere.cpp`, `collide_mobys.cpp`, `collision_scene.cpp` ...) | mobys_in_sphere 0x1f2868 and the sphere tests |
| `update_mobys.cpp`, `moby_native.cpp`, `moby_lod.cpp`, `moby_scene.cpp` | `ovl/` (the mobys' update loop and queue) | the visible mobys' update loop 0x264848, the queue 0x250768, the transform 0x250df8 |
| `update_pose.cpp`, `update_joints.cpp`, `moby_joints.cpp`, `moby_skin.cpp` | `ovl/` (poses) | moby_pose_matrices_masked 0x254108, moby_pose_eval 0x254b58 |
| `moby_pass.cpp`, `moby_draw.cpp`, `render_frame.cpp`, `render_view.cpp`, `world_*.cpp`, `vu1_*.cpp`, `draw_vu0.cpp`, `dma_send.cpp` | `render/` and `ovl/` (the draw passes) | render_view, the world's LOD |
| `vec_math.cpp`, `vu0_helpers.cpp`, `update_vu0.cpp` | `math/vecmath.cpp`, `lib/libvu0.cpp` | |
| `libc.cpp` | `lib/libc.cpp` | |
| `image_table.cpp`, `ports.cpp` | rac2's own (the images' table, the ports' installation) | |

**The order:**

1. **The layout. Done (2026-12-10).** `src/game/` in rac1's groups, renames and include paths only: `collision/` (collision,
   collision), `lib/` (libc), `math/` (vecmath, from vec_math; vu0_helpers, vu0_math.h), `ovl/` (the game frame's ports: the
   mobys' update, poses and joints, the draw passes, the world's passes, dma_send, draw_vu0), `render/` (the VU1 programs' ports);
   the ports' installation (`ports.*`), the images' table and the shared VU helpers stay at the top. Proof: all 140 objects outside
   the generated code the same machine code and data before and after (`objdump -d`, `.rodata`, `.data`); the other files changed
   in comments and include paths only. `tools/recomp/` keeps its comments' old paths (an edit there would make every setup run the
   recompiler again). From then on each port records `from rac1 <commit> <file>:<function>` in the port table (below), as rac3's
   does.
2. **The camera**, the first shared piece (the engine's `docs/camera.md`, step C1). **Started (2026-12-10).** rac1's structure
   (`camera/cameras.h`, `camera/cameras_state.h`, `ovl/camera.cpp`, `ovl/ovl.h` for the declarations), rac1's names and
   signatures, a port table row per function (below). How RAC2 differs from rac1:
   - **Every image's copy.** RC2 links the camera code again into the front end and the 27 level overlays. Each function is found
     in every image by its code (`tools/recomp/image_table.py`'s `BY_CODE`: level 1's copy with its addresses masked, exactly one
     place per image) and its globals read back from it, so a body reaches the overlay loaded now's addresses through the images'
     table (`image_table.h`), as rac1's reach Veldin's through `OV()`. `camera_type_row` has no copy in the front end.
   - **The view** (`cameras.h`): rac1's `camera_view()` / `camera_at()` field objects, EE memory only (`cameras_state.h`: rac1's
     native storage comes with the engine's step D1). RAC2's layouts are its own under rac1's names, a field listed when a port
     uses it, its offset read from RAC2's code: the type table's row at the record's +0x8c as rac1's; the camera block (L1
     0x1b9380, rac1 0x166c80) has 0x20 more bytes before the transition (+0x290, rac1 +0x270).
   - **The hooks** (top of `camera.cpp`), where RAC2 is not rac1: `camera_type_call` and `camera_callback_call` call into the
     generated code through the dispatch (the registers and stack depth RAC2's callers leave), `types_base` is the table's
     overlay copy (rac1's session copy and its level cache, `cached_tables.h`, are rac1's own).
   - **The ports**: an adapter per function (its argument registers in, `$v0` / `$f0` out) over every image's copy.

   Proof, the oracle on every call (`RAC2_ORACLE_EVERY=1`, the scripted pad), levels 22, 1 and 7: see the port table. One
   `camera_type_init`'s cases differ on every level, always in the same two words (the w lanes of the camera record's rows
   +0x10 / +0x20, written by the type's init function it calls): the generated `camera_type_init` put under the oracle in the
   port's place differs the same way (level 22), and so does the port with the VU0 helpers' ports off (a separate run): it is
   the type function run on the interpreter against its generated code, not the port. The tours boot, 1, 2, 7, 11 and 22 with the ports in: trace the same
   as `polish-e42754a`'s, 0 failed. The front end into Aranos (no warp; the run stopped at vsync 5,100 by its time limit):
   spring, callbacks, exit 1,000 / 1,000 each, init 0 / 3 as above, all on level 0 (the front end's menus call none of them).

   The second lot adds the hero's block (`hero/hero.h`: rac1's `hero_view()` with RAC2's offsets, the player block in
   every image; RAC2's has 0x10 more bytes than rac1's before +0x140, rac1's 0x13f490 at RAC2's 0x189f70 in xmatch's data
   map) and three calls into the game's code through the dispatch (the marker moby's spawn and retire, libvu0's
   `vec3_add` on its arguments' EE addresses: the same port or generated code the original reaches). `camera_type_call`
   now passes rac1's `other` as $a1 (0 for init / exit, where RAC2 leaves cam): init and exit unchanged under the oracle.
   `camera_marker_update`'s one differing case per level is the marker's spawn (the moby's rotation rows: the original's
   on the interpreter set, the port's identity); the generated `camera_marker_update` under the oracle in the port's place
   differs the same way (level 1). Tours boot, 1, 2, 7, 11, 22: trace the same, 0 failed.

   The third lot is `camera_switch` with the first of rac1's level-data facade (`level/level_data.h`, `lvd::camera`,
   `lvd::camera_data_of`: the level cameras' table, L1 0x1b1f04, EE reads), more of rac1's `Camera` and `CameraGlobals`
   fields (RAC2's camera block reaches +0x404: `frames`, rac1's +0x398), the work block and its copy (L1 0x1bb8b0 /
   0x1bbb30), and three calls through the dispatch (`copy_qwords` as rac1's `mem_copy128`, `float_to_int`, rac1's
   `sub_001eb128`). RAC2's switch is rac1's but for three things, each a hook in camera.cpp: no PAL slow-down of the default
   blend, no transition started after a copied switch that blends, the view always moved to the new camera. Under the
   oracle it is called on level 5 only of 22, 1, 7, 2, 3, 4, 5 (the pad's run): 0 / 1, the switched camera's rotation rows
   (x / y of rows 0 and 1, and the work block's copy of them); the generated `camera_switch` in the port's place differs
   the same way (level 5), as `camera_type_init` and the marker's spawn do.

   The fourth lot is `camera_accept` and `camera_select`, rac1's bodies unchanged but for the level data (`lvd::camera`,
   and the first rail accessors `lvd::rail` / `rail_s32`, the rails' table gp+0x2da0, L1 0x1b1d90), the hero's fields
   rac1 names `pos`, `word_560`, `word_570`, `word_2284` (RAC2's +0x80, +0x630, +0x640, +0x24a0: read from accept's code),
   the camera records and their live words (L1 0x1b98d0, 0x1bc030), and `point_in_box` (L1 0x3163c8) through the dispatch
   (rac1 skips the call for box -1, RAC2's code does not: the port calls it every time). Under the oracle `camera_accept` is
   only reached from `camera_select` (no direct case); `camera_select` matches 585 / 1000 on level 5 and 0 / 1000 on level 1,
   the active camera's rotation rows after its type's update; the generated `camera_select` in the port's place differs
   the same way on level 1, word for word (the type updates, generated code, under the interpreter).
   The fifth lot's first half (5a) is the math layer and the transition's start. `math/vecmath.{h,cpp}` are rac1's vecmath
   helpers as host functions with rac1's names (`vec3_sub`, `vec3_dot`, `vec3_length`, `vec3_set_length`, `asin_f`,
   `vec_rotate_axis`, `mat_to_quat`, `quat_axis_angle`, `sin_vu` / `cos_vu`, ...), on `math/ps2_arith.h`'s explicit PS2
   arithmetic (the EE FPU's rounding toward zero and its round-to-nearest DIV / SQRT, VU0's clamps). They depend on nothing
   of RAC2's but `Vec4` (the runtime's `vu0.h`): **a lift candidate for rac-engine's shared game code (stage D)** as they are.
   `asin_f` follows RAC2's own sequence (L1 0x2e3a78: its four coefficients gp-0x2930, the same in all 28 images); the old
   `vec3_set_length` port (`math/vecmath_port.cpp`) is now a `Ctx` adapter over the host body. The camera's
   `camera_angles`, `camera_trans_hero_angles` and `camera_trans_begin` are rac1's bodies with one hook, `trans_frames(n)`:
   rac1 scales the orbit's frames by the frame rate (`frame_scale_i`), RAC2 takes the count as is (`1 / int_to_float(n)`);
   the transition's words are named in `CameraGlobals` (+0x2a0 .. +0x340, rac1's 0x166f00 .. 0x166fa0 in the same order)
   and the hero's moby is `hero_view().moby` (+0x2290). No scripted run starts a transition (RAC2's switch never does on
   levels 1, 2, 3, 5, 7, 11, 22), so they were checked on level 1 with a temporary switch forcing modes 1 / 2 with kinds 0 .. 2
   every 97 frames: `camera_trans_begin` matches 2 / 6 and 4 / 6, `camera_angles` 0 / 6, each case one word, the pitch
   (`out[1]`, the transition's +0x304); the generated `camera_angles` in the port's place differs the same way, word for word
   (the interpreter's), and the port's `vec3_dot`, `vec3_length`, `asin_f`, `sin_vu`, `cos_vu`, `vec_rotate_axis` and
   `vec3_set_length` match the generated ones on those cases' inputs. `vec3_set_length` alone: L5 / L1 1000/1000.
   The fifth lot's second half (5b) is the transition's frame: `camera_blend` (kind 0), `camera_orbit` (kinds 1 / 2) and
   `camera_trans_step`, rac1's bodies over the transition's words at an EE address (RAC2 hands them the same windows, +0x2a0
   and +0x300), with vecmath's `cos_ease`, `quat_nlerp`, `quat_to_mat3` / `quat_to_mat4`, `angle_add` / `angle_sub`,
   `vec3_cross_ba` and `timer_tick_i32` added (RAC2's L1 0x310908, 0x2e40d8, 0x2e4220 / 0x2e4298, 0x2e4460 / 0x2e44a8,
   0x2e3588, 0x2e30e0). Three hooks: `trans_rate` (rac1 multiplies the blend's speeds by the frame's time, RAC2 adds them as
   they are), `trans_moves_view` (rac1 leaves the view alone while 0x16c06c is set; RAC2 has no such switch) and the orbit's
   half-turn constants (`kOrbitFarBits` / `kOrbitTurnBits`: RAC2's 0x3fc90fdc / 0x40c90fdc, one ulp above rac1's). The view's
   rows are named (`camera_view().rows`, +0x370) and the hero's up vector (`hero_view().up`, +0x2c0). With the forced
   transitions `camera_trans_step` matches 990 / 1000 on level 1 in both modes (blend and orbit only reached through it); the
   generated `camera_trans_step` in the port's place gives the same ten cases with the same words (the interpreter's: the
   camera_angles pitch and what follows from it). `vec3_cross_ba`'s w: the original stores whatever VU0's vf3 held, the port 0
   (as rac1's); no case shows it.
   The sixth lot is the hero's tracking and the level's first camera. `camera_track` is rac1's body over the block's tracking
   words (`hero_smoothed`, `axis`, `facing`, the move's parts, the last five yaws: rac1's 0x166e10 .. 0x166ed0, 0x10 above
   rac1's offsets as the whole block from +0x180 on; the hero's `rot` +0x90 and `state` +0x2294, rac1's +0x2084), its springs
   on their velocities' EE addresses; RAC2's ends with the yaws, rac1's then follows the platform the hero stands on (the hook
   `track_hero_platform`, empty). `camera_select_first` is rac1's with three hooks: the new camera's switch state cleared,
   the frames since the switch cleared before its type's init, and RAC2's projection reset at the end (`camera_fov_reset`, L1
   0x2ccdc0, through the dispatch; its callee `vu0_sin`, VU0 microprogram 0x192); rac1's `moby_table_find_by_uid` (the
   camera record of a type, L1 0x2cd258) is a helper in camera.cpp. The front end's `camera_select_first` is its own code:
   the port serves the 27 levels. Under the oracle `camera_track` matches 649 / 649 on level 1 (3000 frames); the one call of
   `camera_select_first` on level 1 differs in four words, the camera's rows' w lanes (its type's init, as above, and the
   saved copy of them) and the word at 0x1ac9ec; the generated `camera_select_first` in the port's place differs in the same
   four and two more (0x1bb6fc, and the projection's 0x1bda70: the interpreter's VU0).
   The seventh lot is `camera_init`, rac1's body with RAC2's hooks: rac1's 0x15ef40 (0.75) is RAC2's gp-0x66f0, 0.85; after
   the records' flags RAC2 calls L1 0x2cc838 (`sub_002cc838`, its own) and the projection reset; it clears the block's +0x3c0;
   where rac1 sets its platform words RAC2 clears +0x284 / +0x288; rac1's trace of the level's cameras (`cam_trace_list`) has
   nothing in RAC2. New names: the records' `f_80` / `f_82` / `f_89` / `f_8a`, the block's `f_166ed0`, `f_166edc`,
   `follow_hook` (+0x3b0), `underwater` (+0x400, rac1's +0x394 just before the frames as here) and the rows' `r3`;
   `lvd::camera_count` (L1 0x1b1f08) and `camera_u16`; vecmath's `vec_clear`. The front end's `camera_init` is its own code.
   Under the oracle its one call on level 1 differs in eight words: `camera_select_first`'s six (the generated code's) and two
   more of the projection's (0x1bda74 / 0x1bda78, the same VU0 sequence).
   The eighth lot is `camera_masks` and `camera_ground_check`. The masks are rac1's with RAC2's hero fields (the sub-state
   +0x229c, the water's height +0x330, the surface flags +0x1494 ..), its state 0x70 for rac1's 0x73, and a box of level 6
   that sets 0x34 (`masks_level_box`). The ground check is rac1's, its segment on the EE stack (`EeFrame`: the collision
   reads it by address), the collision, the hit's surface kind and the water's height through the dispatch. image_table.py
   follows the camera block's lui kept in s2 into the check's loop (`KEEP_SAVED`: refs() follows forward branches only).
   Oracle L1, 3000 frames: 649/649 each.
   The ninth lot is `camera_shake`: rac1's with RAC2's third shake (`shake_roll`: a roll about the view's x row, a
   quaternion from the shake's sine and its matrix applied to the rows); vecmath gains RAC2's `angle_wrap` (its floor
   form, not rac1's loop), `mat3_mul` and `quat_from_axis_sin`. Its oracle, with shakes forced on all three records for
   the test (a patch not kept), matched 1000/1000 once the oracle ran the originals on the game's VU0 micro memory: before,
   the interpreter's own copy (filled once from the MPG packets) returned the trig programs' input. That was also the
   projection words camera_init and camera_select_first differed in; camera_init now differs only in the record rows' w
   lanes, as the generated camera_select_first does.
   The tenth lot is RAC2's two fades and the fog. `camera_fade_black` (L1 0x2cf1a0) and `camera_fade_white` (0x2cf258)
   are RAC2's own (rac1's camera_timer_tick counts one timer there): each moves its fade (`fade_black` / `fade_white`)
   towards a target by a step (`approach`, L1 0x313998), holds it for some frames, then goes back to 0; the block's
   +0x268 .. +0x280 are their steps, targets and holds. With fades forced on (a test patch not kept) both matched 649/649.
   `camera_fog` is rac1's, the region lookup's weight and index on the EE stack (`EeFrame`). Its oracle matched 649/649 on
   levels 1 and 7, where the scripted play reaches no fog region. The blend was checked on level 5 (22 regions, all blending;
   levels 0 and 8 have some too): a test patch not kept put each of the level's regions round the view in turn, its colours
   and distances the level's own, weights from 0.1 to 0.73 seen: 1000/1000 (with `RAC2_GENERATED=camera_update`: camera_update's port
   calls camera_fog natively, past the oracle).
   The eleventh lot is `camera_update`, the frame's camera driver. Rac1's order with RAC2's hooks: no mode-5 skip and no
   kept view (`update_mode5_skip`, `update_view_kept`), the two fades for the timer, the override view (`update_override`:
   when L1 0x2cbbe8 says so, the view from 0x18b2f0, its up from the hero's +0x20), the angles from the rows through L1
   0x314e80 (`mat_to_euler_r`), the third shake, and at the end L1 0x2ccf78 and +0x3c0 cleared. Oracle L1: 649 cases
   differ only in the w lanes of the view's and the record's rows r1 / r2 (0x1b970c / 0x1b971c, 0x1b9acc / 0x1b9adc):
   RAC2's cross product (L1 0x2e3588) writes xyz only and stores whatever w VU0's vf3 held, which a native body cannot
   know; the native one stores 0 (this is also the record rows' w difference of the earlier lots). The oracle prints more
   of the differing cases with RAC2_ORACLE_SHOW.
   The twelfth lot is the camera types 5 (the scripted camera) and 6 (the orbit) and the helpers under them: rac1's
   `camera_types.cpp`, with `camera_angle_spring` and `cubic_interp` from its `camera_follow.cpp`; their work blocks
   (`camera_scripted_work_at`, `camera_orbit_work_at`) have rac1's offsets. What the ports share with `camera.cpp` (the
   context, the calls through the dispatch, the EE stack frame) is in `camera_port.h`. RAC2's own: the orbit camera can ride a
   moby (`step_ride`: its work block's +0xf4, with L1's word 0x1a9030 set: the moby's position and rows, shifted and tilted by
   three constants), and the swing's 20 degrees is two ulps up (0x3eb2b8c4). The scripted play calls only
   `camera_angle_spring` (1000/1000 on level 1, 910/910 on 22), so a test patch not kept ran the types on made-up cameras every
   frame of level 1 (the four modes, the collision pushing the view in half the frames, the ride on and off):
   `cam5_update` and `cam6_step` 1000/1000, `cam5_init` 27/27, `cam6_init` 21/21. The types' smallest functions
   (`cam6_update`, the accepts and empty exits) stay generated: their code has no address of its own to be found by.
   The thirteenth lot is the camera type 7, the camera of a swing or a ride (L1 0x42b990 .. 0x42c3f0; `camera_ride_work_at`
   has rac1's offsets). RAC2's own: the hero's states are one lower (0x2b the swing, 0x24 the ride, 0x23 .. 0x25), the eased
   distances' steps and the timers are constants (no frame step), no special case for a level in the aim's height, and
   `track_place`: rac1 casts a segment and a sphere and pulls the view in, RAC2 counts the timer down and puts the view at its
   place either way. The scripted play never swings, so a test patch not kept ran the type on a made-up camera every frame of
   level 1 (the swing with and without the search for a moby ahead, the ride, its neighbours, another state): `cam7_init`
   388/388, `cam7_track` and `cam7_exit` 1000/1000; `cam7_aim` and `cam7_update` differ only in the w lanes of the view's rows
   r1 / r2 in all 1,000 cases each (the cross product's, above). `cam7_step` stays generated: its code alone is another's too.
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

| rac2 file:function | rac2 address (level 1) | from rac1 commit, file:function | proof |
|---|---|---|---|
| `ovl/camera.cpp:camera_spring` | 0x2cd2a0 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_spring` (its velocity an EE address; rac1's cell form not needed) | oracle L22 / L1 / L7 1000/1000 each |
| `ovl/camera.cpp:camera_callbacks_run` | 0x2cd1e8 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_callbacks_run` (the count a view field, `callback_count`) | oracle L22 703/703, L1 / L7 1000/1000 |
| `ovl/camera.cpp:camera_type_init` | 0x2cd528 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_type_init` | oracle L22 0/1, L1 0/1, L7 0/3 (the generated code the same: see above) |
| `ovl/camera.cpp:camera_type_exit` | 0x2cd9d8 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_type_exit` | oracle L22 703/703, L1 / L7 / L0 1000/1000; $a1 0 (lot 2): L22 303/303, L1 249/249 |
| `ovl/camera.cpp:camera_trans_start_from_end` | 0x2cde80 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_trans_start_from_end` | unproved: no call on L22 / L1 / L7 (its one caller, camera_trans_begin L1 0x2ce044, when a transition is interrupted) |
| `ovl/camera.cpp:camera_accept` | 0x2cd810 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_accept` | through camera_select only (see above) |
| `ovl/camera.cpp:camera_select` | 0x2cda20 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_select` | oracle L5 585/1000, L1 0/1000 (the generated code the same, see above) |
| `ovl/camera.cpp:camera_switch` | 0x2cd570 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_switch` | oracle L5 0/1 (the generated code the same, see above); not called on L22 / L1 / L7 / L2 / L3 / L4 |
| `ovl/camera.cpp:camera_marker_update` | 0x2cd4c8 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_marker_update` | oracle L22 302/303, L1 248/249 (the spawn: the generated code the same, see above) |
| `ovl/camera.cpp:camera_trans_end_from_start` | 0x2cde08 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_trans_end_from_start` | unproved: no call on L22 / L1 |
| `ovl/camera.cpp:camera_angles` | 0x2cdb30 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_angles` | forced transitions (see above): L1 0/6, the pitch word (the generated code the same) |
| `ovl/camera.cpp:camera_trans_hero_angles` | 0x2cdd28 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_trans_hero_angles` (the hero's moby +0x2290) | through camera_trans_begin only (kind 2) |
| `ovl/camera.cpp:camera_trans_begin` | 0x2cdeb8 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_trans_begin` (hook `trans_frames`: RAC2 has no frame_scale_i) | forced transitions: L1 mode 1 2/6, mode 2 4/6, the pitch word only (camera_angles') |
| `math/vecmath.cpp` (rac1's names) | callees: vec3_sub 0x2e34a0, vec3_dot 0x2e3560, vec3_length 0x2e35a0, vec3_set_length 0x2e3738, asin_f 0x2e3a78, vec_rotate_axis 0x316820, mat_to_quat_at 0x314cb0 | rac1 dad0add0 `src/game/math/vecmath.cpp` (asin_f: RAC2's sequence) | against the generated ones on the forced cases' inputs, bit for bit; vec3_set_length oracle L5 / L1 1000/1000 |
| `ovl/camera.cpp:camera_blend` | 0x2ce108 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_blend` (hooks `trans_rate`, `trans_moves_view`) | through camera_trans_step (forced transitions, see above) |
| `ovl/camera.cpp:camera_orbit` | 0x2ce2b0 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_orbit` (RAC2's half-turn constants; hero `up` +0x2c0) | through camera_trans_step |
| `ovl/camera.cpp:camera_trans_step` | 0x2ce890 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_trans_step` | forced transitions: L1 mode 1 990/1000, mode 2 990/1000 (the generated code the same) |
| `ovl/camera.cpp:camera_track` | 0x2ceb68 (28 images) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_track` (hook `track_hero_platform`) | oracle L1 649/649 |
| `ovl/camera.cpp:camera_select_first` | 0x2cf568 (27 images, not the front end) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_select_first` (hooks `select_first_camera_set`, `select_first_before_init`, `select_first_end`); helper rac1 `src/game/ovl/ovl_1e_1f.cpp:moby_table_find_by_uid` | oracle L1 0/1 (the generated code differs in the same words and two more) |
| `ovl/camera.cpp:camera_update` | 0x2cf340 (27 images, not the front end) | rac1 dad0add0 `camera_update` (hooks `update_*`) | oracle L1: only the rows' w lanes (VU0's vf3.w) differ |
| `ovl/camera.cpp:camera_fade_black` / `camera_fade_white` | 0x2cf1a0 / 0x2cf258 (27 images, not the front end) | RAC2's own | oracle L1 649/649 each (fades forced) |
| `ovl/camera.cpp:camera_fog` | 0x2d1028 (27 images, not the front end) | rac1 dad0add0 `camera_fog` | oracle L1 / L7 649/649 (no region reached), L5 1000/1000 (regions put round the view) |
| `ovl/camera_types.cpp:cam5_init` / `cam5_step` / `cam5_update` | 0x42aa30 / 0x42aaf0 / 0x42aee8 (27 images, not the front end) | rac1 dad0add0 `camera_types.cpp` (constant `kSwingCrossBits`) | oracle L1, made-up cameras: 27/27, 1000/1000 |
| `ovl/camera_types.cpp:cam6_place` / `cam6_reset` / `cam6_step` / `cam6_init` | 0x42af48 / 0x42b080 / 0x42b158 / 0x42b8b8 (27 images) | rac1 dad0add0 `camera_types.cpp` (hooks `reset_ride`, `step_ride`) | oracle L1, made-up cameras: 21/21, 1000/1000 (step) |
| `ovl/camera_types.cpp:cam7_init` / `cam7_track` / `cam7_aim` / `cam7_update` / `cam7_exit` | 0x42b990 / 0x42bbf0 / 0x42c0e8 / 0x42c308 / 0x42c3f0 (27 images) | rac1 dad0add0 `camera_types.cpp` (hook `track_place`, the states, constants) | oracle L1, made-up cameras: 388/388, 1000/1000 (track, exit); aim, update: 1,000 cases, only r1 / r2's w |
| `ovl/camera_types.cpp:camera_angle_spring` | 0x2cd388 (28 images) | rac1 dad0add0 `camera_follow.cpp:camera_angle_spring` | oracle L1 1000/1000, L22 910/910 |
| `ovl/camera_types.cpp` helpers: `cam_angles_copy_turned`, `camera_polar_point`, `camera_collide_sweep`, `angle_cos_ease`, `vec3_cos_ease`, `angles_cos_ease` (27 images), `cubic_interp` (28) | 0x2cd128, 0x2cf888, 0x2cf9b0, 0x3109a0, 0x310a20, 0x310b00, 0x3107b0 | rac1 dad0add0 `camera_types.cpp`, `camera_follow.cpp:cubic_interp` | through the types' oracle |
| `ovl/camera.cpp:camera_shake` | 0x2ce930 (27 images, not the front end) | rac1 dad0add0 `camera_shake` (hook `shake_roll`) | oracle L1 1000/1000 (shakes forced) |
| `ovl/camera.cpp:camera_masks` | 0x2cefb0 (27 images, not the front end) | rac1 dad0add0 `camera_masks` (hook `masks_level_box`, `kMasksState`) | oracle L1 649/649 |
| `ovl/camera.cpp:camera_ground_check` | 0x2cee60 (27 images, not the front end) | rac1 dad0add0 `camera_ground_check` | oracle L1 649/649 |
| `ovl/camera.cpp:camera_init` | 0x2cf650 (27 images, not the front end) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_init` (hooks `init_word_15ef40`, `init_after_records`, `init_clear_3c0`, `init_platform_words`, `cam_trace_list`) | oracle L1 0/1 (the words camera_select_first's generated code differs in, and the projection's) |
| `ovl/camera.cpp:camera_type_row` | 0x2cf518 (27 images, not the front end) | rac1 dad0add0 `src/game/ovl/camera.cpp:camera_type_row` (without rac1's level cache) | oracle L22 8/8, L1 9/9, L7 16/16 |

## Asked of the engine

- (done: the fibers, `utc_time`, the thread names, `tests/build/rac2.cmake`, on the engine's `platform-fibers`)
- later: the profiler and the Vulkan context without GLFW (SDL3's window and surface from the game).
