# The MRP to rac1-native's: the work, split

Goal (the user's, 2026-10-26): an MRP equivalent to rac1-native's (its docs/rendering.md, docs/vulkan.md) in
performance and options, the dynamic lighting excepted (a separate piece of work). Everything lands on the branch
`mrp/frame`, never on main; each piece is done on a branch of its own cut from `mrp/frame` and merged back into it.

Where it starts (tested in the window on a 5120 x 1440, 32:9 screen, an AMD Radeon 890M):
- the MRP's frame is VkGs's primitives routed into targets of their own (docs/mrp-frame.md): every 3D primitive still
  goes through the GS replica's state machine and its fragment shader, at the window's resolution, and the game's
  full-screen copies of its frame are drawn there too: heavy on the GPU;
- the game ran at 25.8 vsyncs a second instead of 60, and its pacing swings between slow and too fast;
- the textures take the GS's mip choice (the PS2's: blurry at a high resolution);
- 32:9 is not possible (the view stops at 21:9), and some 3D elements are stretched, scaled or placed wrongly in a
  wide view (the replica's widescreen, as it was);
- the graphics options are the replica's, on a page drawn over the game (square), not the game's own menu;
- the debug tools are a fraction of rac1-native's.

## The pieces

Each has an owner (a session) and its files; two pieces do not edit the same files at the same time. Where a piece
must touch a file another one owns, it keeps the change small and says so in its commit.

| Piece | What done looks like | Files |
|---|---|---|
| **Pacing** | the game at a steady 60 vsyncs a second in the window (V-Sync on and off, 60 / 120 / 144 Hz), never faster; the host frame pipelined as rac1-native's (a frame drawn while the next one runs); the profiler's numbers explained | `src/host/game.*`, `src/host/main.cpp` (its pacing: DisplayPace, FrameCap, the frame loop), `runtime/gs/` threading |
| **Widescreen** | 4:3 .. 32:9 (rac1-native's Aspect Ratio and Fit to Screen); no 3D element stretched, scaled or misplaced in a wide view; the culling widened (rac1-native's render_view: a wider projection written for the game's set-up, undone before the game reads it) | `runtime/recomp/rc_game.*` (the view), `tools/recomp/fixes.py`, the HUD's squeeze in `runtime/gs/` |
| **Debug tools** | rac1-native's debug menu where it applies to rac2 (its tabs: rendering switches for the MRP, display, performance, the world and the mobys, the game's state), opened with R3 / F2; branch `claude/debug-menu-644314` (PR #14) merged first | `src/_devtools/*`, small hooks in `src/host/` |
| **Graphics page** | Options > Display and Options > Graphics as pages of the game's own menu (rac1-native's enhance/graphics.cpp; docs/graphics.md); Display's rows the MRP's options as they come, Graphics's the switch Original / Enhanced, a preset and the additions (Render Resolution, Aspect Ratio, Fit, Level of Detail, Field of View, Texture Detail, Renderer...) | `src/host/graphics_menu.*`, `src/host/settings.*`, the recomp's menu hooks |
| **MRP core** (this session) | the 3D drawn by the MRP itself, not through the replica's primitives: the records and the assets (`world.mrpw`, `mobys.mrpm`, `sky.mrps`, the `.mrpt` textures in arrays with every mip, the mip from the screen), batched draws, the render resolution as a buffer of its own, the 2D and the effects on top; tfrag on a compute shader; the mobys skinned on the GPU; the effects back in world space; the level of detail and field of view | `src/render/vk/*` (vk_gs.cpp's MRP parts, a VkMrp of its own), `runtime/mrp/*`, shaders |

The order inside the MRP core: (1) the texture arrays from the `.mrpt` files and the mip from the screen (the blur
the user sees); (2) the 3D drawn by the MRP from the records with those textures, batched, at the render resolution;
(3) the game's frame copies and full-screen passes made cheap (or done by the MRP); (4) tfrag on the GPU; (5) the
mobys' GPU skinning; (6) effects in world space; (7) level of detail, field of view.

## Rules for every piece

- Commits in the user's name (Daino Selvatico), no Co-Authored-By trailer. Never push or merge to main.
- GPU / game test runs one at a time on this machine (a GPU reset once took the desktop down): every run of
  `rac2-boot` or `rac2-native` goes through the machine-wide lock, `flock /tmp/rac2-gpu.lock <command>`, so the
  sessions' runs queue instead of overlapping. Keep runs short (a few thousand vsyncs) so the others are not held long.
- Memory: the machine has 59 GB shared with other work, and runs and builds of the sessions took it all twice (a run at
  44 GB: the moby skip's skinning part with the replica drawing the mobys). Every game run goes through
  `tools/test/run_guarded.sh <log> <command...>` (the GPU lock and a 4 GB limit, `RAC2_RUN_MAX_GB`); builds at most 8
  jobs; one session at a time, the main session hands the work on.
- A scripted run gets a fresh copy of the saves (`RAC2_SAVE_DIR`), never the repo's `saves/`.
- The GS replica stays the reference: what the MRP draws is checked against it where they should agree.
- Docs next to the code (docs/), in the project's style.

## Done so far (the MRP core, on `mrp/frame`)

- Full textures: every exported mip in place of the GS's decode, the mip chosen from the screen (Texture Detail: Full /
  Original, live).
- Renderer (GS replica / MRP) as a setting, taken at the next start; MRP by default.
- The drawing thread's waits on the GPU (downloads of a frame buffer the MRP draws) and its CPU-made AFAIL ties gone in
  MRP mode; the moby skinning by the reference instead of the emulated EE and VU0: headless at 3360 x 1440, level 1 from
  45 to 60 vsyncs a second, level 4 64 (docs/mrp-frame.md, Performance).
- A crash fixed (the GS's texture caches raced between the GS stage and the drawing thread).
- A sampling profiler for any thread (`RAC2_SAMPLE_PROF`, docs/profiler.md), as perf is not usable here.
- (4) tfrag on a compute shader (`src/render/vk/vk_tfrag.cpp`, docs/mrp-frame.md "The tfrags on the GPU"): the records' vertices
  on the GPU, bit for bit the reference's; the GS replica and the drawing no longer handle their packets and triangles (level 1
  headless at 3360 x 1440: 68 -> 86 vsyncs a second unpaced, the GPU now the busiest).

## The order from 2026-10-27: what is seen first

The hand ports so far (render_frame, the moby pass, the world passes, the collision tests, the skinning by the reference) were
proved by pictures the same as the GS replica's: right for a port, but the picture cannot change that way. In the window
the user still sees the replica's faults (a faint grid over the screen, flicker, depth and culling faults), since only the
mobys are drawn natively. The user's decision: the visual work first, the performance after. In order, one session at a
time:

1. The grid over the screen, and the game's full-screen passes and frame copies done by the MRP at the window's
   resolution (not at the GS's, stretched). Judged by sharp, correct crops at 32:9, not by sameness with the replica.
2. The world (tfrag, tie, shrub) drawn by the MRP from its own data, as rac1-native: `world.mrpw`'s templates and the
   ported passes' visible lists, with the MRP's depth and culling (the widened view), not the replica's triangles.
3. The sky, then the effects back in world space (rac1's `mrp_fx`), then the 2D and the HUD at the window's resolution.
   Done (docs/mrp-sky-fx-hud.md): the sky drawn from `sky.mrps` in clip space (`RAC2_MRP_SKY`); the particles' billboards their
   height the widened view's, the effects' producers marked (`RAC2_MRP_FX`); the 2D at the window's resolution whatever the Render
   Resolution (`RAC2_MRP_2D`); the 2D read by the MRP's own reader of the GIF data, not the replica (`RAC2_MRP_CHAIN`, checked
   primitive by primitive). Not done: the effects taken back to world space (rac1's `mrp_fx`), an MRP 2D drawer of its own.
4. Then the performance: level 22's upload stall (a CT16 target read as T8 on the GPU, docs/mrp-frame.md), Level of Detail, Field of View.
   Done (`docs/mrp-performance.md`; the measures: `docs/profiler.md`, "At 5120 x 1440 with the MRP"): the moby chunks on the GPU,
   the GPU's bilinear filter, the 3D read from its own image, Level of Detail and Field of View (`Options > Graphics`, the F1 overlay,
   and `_devtools`, including tfrag and shrub far-variant distances), the mip atlases shared by content, single-pass sky shells,
   true Early-Z (`gs_early.frag`) on non-discarding draws, and precomputed SSE2 tie vertex references (`TiePlanRef`). At `5120 x 1440`
   (`100 %` Render Resolution) every tested level runs well past 60 vsyncs a second: level 1 at 79.4, level 4 at 70.8, level 22 at
   76.0, and Aranos at 96.8 (`GPU` 9.3 .. 12.6 ms, `drawing` 3.7 .. 10.5 ms), with byte-for-byte identical images (`0 px differ`).
