# DirectX 12: the checks on a Windows machine

What to run before DirectX 12 ([d3d12.md](d3d12.md)) is trusted, in this order, on real hardware. Stop at the first block that fails
and keep its log. The engine checkout is one that has `src/rac/d3d12/`.

## 1. The engine alone (minutes, no game). MSYS2 CLANG64 shell, DXC=<path of dxc.exe>
V = volk-src, H = vulkan_headers-src/include (from RAC3's build/_deps), S = rac2's src/render/vk/shaders.
    D3D12_DEBUG=1 bash tests/gpu_d3d12/run.sh .             -> every adapter "passed", no error of the debug layer
    D3D12_DEBUG=1 bash tests/scene/run_gpu.sh . V H         -> "[world] passed"
    D3D12_DEBUG=1 bash tests/gs/run_scene_marker.sh . V H S -> "[scene_marker] passed"
    bash tests/gs/run_device_streams.sh . V H S             -> 120 of 120 the same
The last one may differ by driver rounding: then send the lists, do not fix anything.

## 2. Build the game
Local only, never commit: in CMakeLists.txt RAC_GAME_ENGINE_VERSION to the version of that engine tree.
Configure with -DRAC_ENGINE_DIR=<engine checkout> -DRAC2_D3D12=REQUIRED. Needs spirv-cross and DXC (setup.cmd gets both now: check that it does).

## 3. The game
1. RAC2_RENDERER=vulkan, then RAC2_RENDERER=d3d12, same save, same levels (Oozla, Maktar, Endako): same picture? Look at shadows, sky, particles, menus, HUD, ambient occlusion on MXAO.
2. The log's "GPU ... (Direct3D 12)" line; frame times against Vulkan, at the laptop's resolution and at the highest one. The stutter at the first sight of effects.
3. Resize, full screen on and off, Alt+Tab, V-Sync on and off, change of level, quit.
4. Options > Display > Renderer: choose DirectX 12, restart, it is used; back to Vulkan, restart.
5. RAC2_D3D12_FAIL=device with DirectX 12 chosen: the game opens on Vulkan, the row reads "DirectX 12 (Vulkan)", settings.ini keeps d3d12.
6. RAC2_D3D12_DEBUG=1 for one level (Windows' Graphics Tools installed): no errors in the log.
7. rac2-boot with RAC2_GPU_GS=vulkan and =d3d12 on the same level: compare the pictures.

## 4. Without the new engine
The game with the pinned engine 0.1.25: builds, the configure log says "Direct3D 12: ... left out", no Renderer row, the game as before.

## 5. The engine draws the world (rac2 #117, rac-engine #140)
First run on 27/12 (rac2 11ed7e2, engine c7a610f): the world's pipelines failed with E_INVALIDARG and rac2 never asked the engine for the world. Both
changed since, not run again yet. The engine's change is in the world's shaders (`world.vert`, `world.frag`, `object.vert`), which DXC has to take again.
1. rac2 on the branch `claude/native-world`; in `engine/`: git fetch origin && git checkout fix/clipped-chunks-detail. The version is still the
   pinned one: nothing to edit. Do not commit `engine`. Once an engine release has #140: that release, and no checkout by hand.
2. Block 1 again with this engine: `run_gpu.sh` has cases for what adds and what mirrors, `run_scene_marker.sh` for the scene's Z. Both "passed".
3. Build as in block 2 (-DRAC2_D3D12=REQUIRED), but with cmake directly: tools/setup.py updates the submodules and puts `engine` back to the pinned commit.
   spirv_table.py must not print "Direct3D cannot link it with". A shader that DXC refuses stops here: send its text.
4. rac2-boot without a window, four runs a level, for the levels 9, 10, 22 (ties that add), 26 (a second picture in the first's place), 14 (the floor
   under the camera) and 3 (nothing special): RAC2_GPU_GS=vulkan or d3d12, and each with and without RAC2_NATIVE_WORLD=draw. With all four:
   `RAC2_WARP=<level> RAC2_VCLOCK=1 RAC2_RENDERER=mrp RAC2_MRP_OUTPUT=1280x720 RAC2_ASPECT=1.7778 RAC2_DUMP_PICTURE=<existing folder> RAC2_DUMP_FROM=2400
   RAC2_DUMP_EVERY=300 RAC2_PAD_SCRIPT="$(cat tools/test/pad_scripted_run.txt)"`, the disc's path and `--frames 5000`; the saves and settings in empty
   folders (RAC2_SAVE_DIR, XDG_DATA_HOME, XDG_CONFIG_HOME).
5. Compare draw on d3d12 with draw on vulkan: only thin edges may differ (under 1 % of the pixels by more than 8). Draw against no draw does differ in
   10 (the beams stay dark through the green glow: right, as on the PS2), 14 (floor a little darker) and 22.
6. The log has `[native-world] vsync ...: the engine draws N ties ...` in the draw runs. Without that line the game drew the world: the run says nothing.
7. The window with RAC2_RENDERER=d3d12: Options > Display > World Renderer, Classic to Native and back inside a level. Never level 18.
