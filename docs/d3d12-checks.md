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
