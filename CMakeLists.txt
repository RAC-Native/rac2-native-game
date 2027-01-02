cmake_minimum_required(VERSION 3.24)
project(rac2-native VERSION 0.3.0 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# (a Debug build runs many times slower than the game needs)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    message(FATAL_ERROR "rac2-native builds with clang or GCC; this is ${CMAKE_CXX_COMPILER_ID}.")
endif()

option(RAC2_DEVTOOLS "Build the debug tools (src/_devtools)" ON)

add_compile_options(-Wall -Wextra -Wpedantic)
# The game's code runs with the host FPU rounding toward zero (runtime/ee/ps2_fpu.h): no folding of
# float operations that assumes round-to-nearest, and no a * b + c fused into one rounding (AArch64
# fuses by default).
add_compile_options(-frounding-math -ffp-contract=off)
# EE memory is read through several types: no type-based alias analysis.
add_compile_options(-fno-strict-aliasing)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-Wno-unknown-warning-option -Wno-gnu-zero-variadic-macro-arguments -Wno-nested-anon-types -Wno-gnu-anonymous-struct)
endif()

# Windows (MinGW-w64, with clang or GCC: MSYS2's CLANG64 environment, setup.cmd)
if(WIN32)
    enable_language(RC)  # (the program's manifest: src/platform/win32/)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
    # (GCC's assembler needs the large object format for the biggest generated sources; clang picks it itself)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options(-Wa,-mbig-obj)
    endif()
endif()

include(cmake/dependencies.cmake)

# FFmpeg's libavcodec: the movies' MPEG-2 pictures (the engine's ps2 group movie: RAC_KNOB_MOVIE_DECODER 1 links the target
# ffmpeg_avcodec, made here before the engine). Without it (RAC2_MOVIES=OFF) the movies are skipped.
option(RAC2_MOVIES "Play the FMV movies (needs FFmpeg's libavcodec)" ON)
if(RAC2_MOVIES)
    find_path(AVCODEC_INCLUDE_DIR libavcodec/avcodec.h)
    find_library(AVCODEC_LIBRARY avcodec)
    find_library(AVUTIL_LIBRARY avutil)
    if(NOT AVCODEC_INCLUDE_DIR OR NOT AVCODEC_LIBRARY OR NOT AVUTIL_LIBRARY)
        message(FATAL_ERROR "rac2: FFmpeg's libavcodec not found (the movies): install it (brew install ffmpeg; "
                            "apt install libavcodec-dev), or configure with -DRAC2_MOVIES=OFF to skip the movies")
    endif()
    add_library(ffmpeg_avcodec INTERFACE)
    target_include_directories(ffmpeg_avcodec SYSTEM INTERFACE ${AVCODEC_INCLUDE_DIR})
    target_link_libraries(ffmpeg_avcodec INTERFACE ${AVCODEC_LIBRARY} ${AVUTIL_LIBRARY})
    set(RAC_KNOB_MOVIE_DECODER 1)
else()
    set(RAC_KNOB_MOVIE_DECODER 0)
endif()

# ---- engine/: the shared engine rac-engine (docs/native.md), after the compile options so its targets get them ----
set(RAC_GAME_ID 2)
set(RAC_GAME_NAME rac2)
set(RAC_GAME_APP_NAME rac2-native)
set(RAC_GAME_ENV_PREFIX RAC2_)  # (every variable the engine reads keeps its RAC2_ name)
set(RAC_GAME_NAMESPACE rac2)
set(RAC_GAME_ENGINE_API 0)
# the engine release engine/ is pinned to (the tag v0.1.14, engine/CHANGELOG.md): the configure stops when they differ
set(RAC_GAME_ENGINE_VERSION 0.1.39)
set(RAC_GAME_REQUIRED_OPTIONS -frounding-math -ffp-contract=off -fno-strict-aliasing)  # (checked by the engine)
# (the modules taken so far: docs/native.md, stage A; the later ones have a line each,
# by name, so that two branches that add one seldom conflict)
set(RAC_GAME_MODULES texture_packs platform io profiler gs gs_gpu control ps2 math anim formats sound)
list(APPEND RAC_GAME_MODULES collision)  # (engine docs/shared-collision.md)
list(APPEND RAC_GAME_MODULES content)    # (the player's mods, with mods)
list(APPEND RAC_GAME_MODULES crash)      # (a crash's report and message, engine docs/crash-reports.md)
list(APPEND RAC_GAME_MODULES games)      # (where the other games' saves are, runtime/recomp/rc_mc.cpp)
list(APPEND RAC_GAME_MODULES kept)       # (the settings kept with each saved game, engine docs/kept-settings.md)
list(APPEND RAC_GAME_MODULES logic)      # (the crate update and settle)
list(APPEND RAC_GAME_MODULES look)       # (the occlusion's shader bodies, docs/mrp-ao.md)
list(APPEND RAC_GAME_MODULES moby)       # (engine docs/shared-moby.md)
list(APPEND RAC_GAME_MODULES mods)       # (the player's mods, runtime/kernel/mods.cpp, docs/mods.md)
list(APPEND RAC_GAME_MODULES pad)        # (rac::pad::Chooser, which gamepad plays: engine docs/pad-choose.md)
list(APPEND RAC_GAME_MODULES progress)   # (the launcher's progress.json, src/host/progress.cpp)
list(APPEND RAC_GAME_MODULES ps2_card)   # (the saves to and from PS2 memory cards, src/host/main.cpp)
list(APPEND RAC_GAME_MODULES ui)         # (the mouse in the menus, docs/menu-mouse.md)
if(RAC2_DEVTOOLS)
    list(APPEND RAC_GAME_MODULES profiler_view)  # (the debug tools' Profiler tab: rac::prof::view, docs/profiler.md)
endif()
set(RAC_GAME_PROFILER_ZONES ${CMAKE_CURRENT_SOURCE_DIR}/src/rac_game/profiler_zones.def)
set(RAC_KNOB_PROFILER_GL 0)
set(RAC_KNOB_PROFILER_TOOLS 1)
set(RAC_KNOB_COROUTINE 1)          # (the coroutine: the hand-written switch on x86-64 / AArch64 POSIX, ucontext elsewhere)
set(RAC_KNOB_COROUTINE_WIN32 0)    # (Windows: the coroutine resumed from the thread that started it)
set(RAC_KNOB_WIN32_THREAD_LIST 0)  # (Windows: the threads listed by a system snapshot at each sample)
set(RAC_KNOB_FIBERS 1)             # (the fibers: the recompiled game's EE threads, runtime/recomp/rc_kernel.cpp)
# (the EE's memory, coroutine, timer and interpreter, the VUs' interpreter, XGKICK, UNPACK, the SIF and the GS's registers are the
# engine's: engine docs/a5.md, shared-code.md)
set(RAC_GAME_PS2_GROUPS ee_memory ee_interp vu_interp xgkick vif_unpack sif gs_state=rac3 iop=rac3 movie=rac3 vu0 vu1=rac2 memcard)  # (iop, movie: 989snd and the movies, the engine's since 2026-12-18)
set(RAC_KNOB_MEMCARD_DOTS 1)       # (the memory card's listings with "." and ".." first, as a PS2 card's and RAC2's own card had them)
set(RAC_KNOB_EE_INTERP 1)
set(RAC_KNOB_VU_INTERP 1)
set(RAC_KNOB_VU_FMAC_STALLS 1)     # (the VUs count cycles: rac/ps2/vu_stall.h)
set(RAC_KNOB_VU_SSE2NEON 1)        # (ARM: the ports use more of SSE2 than the engine's twins have)
set(RAC_KNOB_VU0_RAC2 1)           # (VU0: VIF0's whole packets, the spin loops' turns, the testing paths: the engine's vu0 group)
set(RAC_KNOB_VU0_INTERLOCK 0)      # (no vif0_send nor run_to_mbit: RAC_KNOB_VU0_RAC2's)
set(RAC_KNOB_SIF_FULL 2)           # (an IOP server the host has none of answers zeros)
set(RAC_KNOB_EE_SESSION 1)         # (the 64 MB block: the PS2's 32 and the host's areas above them)
set(RAC_KNOB_FPU_ARM_FZ 1)         # (AArch64: denormals are zero, as x86's FTZ and DAZ)
set(RAC_KNOB_THREAD_NAMES 1)       # (thread names cut to 15 on Linux, descriptions on Windows, macOS's threads through Mach)
# the GS module (rac::gs, the replica; rac::gs_gpu, the GPU core) with rac2's MRP: its types from <rac_gs_gpu_mrp.h>
# (src/rac_game/), the functions that read them rac2's gs_gpu::Hooks (rac-engine docs/gs-g6.md, step 2)
set(RAC_KNOB_GS_GPU_MRP 1)
set(RAC_GAME_GS_GPU_MRP_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/src/rac_game ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    list(APPEND RAC_GAME_GS_GPU_MRP_DIRS ${sse2neon_SOURCE_DIR})  # (the MRP's types include the fast VU programs' header)
endif()
set(RAC_KNOB_GS_GPU_PROFILER 1)    # (the core's kDrawFenceWait zone through rac::profiler: profiler_zones.def names it)
# the GS core's second device, the engine's facade (rac::gpu::Device on rac2's own Vulkan device; RAC2_GS_DEVICE=facade,
# rac-engine docs/gs-g6.md layer 2): the module vk_gpu_device on the loader's prototypes (rac2 has no volk)
if(NOT APPLE)
    find_package(Vulkan REQUIRED)
    list(APPEND RAC_GAME_MODULES vk_gpu_device)
    set(RAC_KNOB_VK_GPU_DEVICE_LOADER 1)
endif()
# (local engine work: -DRAC_ENGINE_DIR=<a rac-engine checkout> instead of the submodule)
set(RAC_ENGINE_DIR "" CACHE PATH "a rac-engine checkout to build instead of the submodule engine/ (local engine work only)")
# (the engine's native world renderer, docs/native.md: taken when the engine has it)
set(_rac2_engine ${CMAKE_CURRENT_SOURCE_DIR}/engine)
if(RAC_ENGINE_DIR)
    set(_rac2_engine ${RAC_ENGINE_DIR})
endif()
if(NOT APPLE AND EXISTS ${_rac2_engine}/src/rac/scene/CMakeLists.txt)
    list(APPEND RAC_GAME_MODULES scene)
    if(EXISTS ${_rac2_engine}/src/rac/level/CMakeLists.txt)  # (the levels read from the game's memory, for it)
        list(APPEND RAC_GAME_MODULES level)
        if(EXISTS ${_rac2_engine}/src/rac/look/scene.h)
            if(RAC2_DEVTOOLS AND EXISTS "${_rac2_engine}/src/rac/look/tabs.h")
                set(RAC_LOOK_PREVIEW ON)
            endif()
            set(RAC2_MATERIALS ON)
            add_compile_definitions(RAC2_MATERIALS=1)
        endif()
    endif()
endif()
# Windows: the Direct3D 12 renderer beside Vulkan (Options > Display > Renderer or RAC2_RENDERER=d3d12: docs/d3d12.md), on the engine's
# rac::gpu::Device (its module d3d12_gpu_device). RAC2_D3D12: AUTO, left out when the engine or the compiler's headers cannot, and
# without dxc built without its shaders and never starting; REQUIRED, an error instead; OFF, left out
set(RAC2_HAVE_D3D12 OFF)
if(WIN32)
    set(RAC2_D3D12 AUTO CACHE STRING "the Direct3D 12 renderer: AUTO (no shaders without dxc), REQUIRED (no dxc: an error) or OFF")
    set_property(CACHE RAC2_D3D12 PROPERTY STRINGS AUTO REQUIRED OFF)
    if(NOT RAC2_D3D12 STREQUAL "OFF")
        # (what the device, the window and ImGui's DX12 backend use that an old MinGW-w64's headers have not: Ubuntu 24.04's, 11)
        include(CheckCXXSourceCompiles)
        check_cxx_source_compiles("
            #include <windows.h>
            #include <d3d12.h>
            #include <dxgi1_6.h>
            int main() {
                PFN_D3D12_SERIALIZE_ROOT_SIGNATURE serialize = nullptr;
                IDXGIFactory6* factory = nullptr;
                IDXGISwapChain3* swapchain = nullptr;
                D3D12_FEATURE_DATA_SHADER_MODEL model = {D3D_SHADER_MODEL_6_6};
                (void)serialize; (void)factory; (void)swapchain; (void)model;
                return 0;
            }" RAC2_D3D12_HEADERS)
        set(_rac2_no_d3d12 "")
        if(NOT EXISTS ${_rac2_engine}/src/rac/d3d12/GpuShaders.cmake)  # (v0.1.29 or later)
            set(_rac2_no_d3d12 "this engine has no rac::gpu::Device on Direct3D 12 yet")
        elseif(NOT RAC2_D3D12_HEADERS)
            set(_rac2_no_d3d12 "this compiler's Direct3D 12 headers are too old (MinGW-w64 12 or later)")
        endif()
        if(NOT _rac2_no_d3d12)
            set(RAC2_HAVE_D3D12 ON)
            list(APPEND RAC_GAME_MODULES d3d12_gpu_device)
            add_compile_definitions(RAC2_HAVE_D3D12=1)
        elseif(RAC2_D3D12 STREQUAL "REQUIRED")
            message(FATAL_ERROR "RAC2_D3D12=REQUIRED: ${_rac2_no_d3d12}.")
        else()
            message(STATUS "Direct3D 12: ${_rac2_no_d3d12} - left out")
        endif()
    endif()
endif()
set(RAC2_D3D12_SHADER_ARGS DXC_HINTS ${CMAKE_CURRENT_SOURCE_DIR}/.toolchain/dxc/bin/x64)  # (rac_d3d12_gpu_shaders')
if("${RAC2_D3D12}" STREQUAL "REQUIRED")
    list(APPEND RAC2_D3D12_SHADER_ARGS REQUIRED)
endif()
if(RAC_ENGINE_DIR)
    add_subdirectory(${RAC_ENGINE_DIR} engine)
else()
    if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/engine/CMakeLists.txt)
        message(FATAL_ERROR "engine/ is empty: run git submodule update --init (tools/setup.py does it)")
    endif()
    add_subdirectory(engine)
endif()
target_link_libraries(rac_gs_gpu PUBLIC rac::ps2)  # (the MRP's types include the runtime/ headers, which are the engine's)

# ---- src/platform/: the operating system's calls behind one interface, the engine's rac::platform (src/platform/platform.h
# forwards) ----
add_library(rac2_platform INTERFACE)
target_include_directories(rac2_platform INTERFACE src)
target_link_libraries(rac2_platform INTERFACE $<LINK_ONLY:rac::platform>)

# ---- the profiler: the engine's rac::profiler (docs/profiler.md; RAC2's zones src/rac_game/profiler_zones.def); its view is the debug tools' (src/_devtools) ----
add_library(rac2_profiler INTERFACE)
target_link_libraries(rac2_profiler INTERFACE rac::profiler rac2_platform)

# ---- src/formats/: the game's file formats (our own decoders) ----
add_library(rac2_formats STATIC
    src/formats/level_core.cpp
    src/formats/mrp_textures.cpp
    src/formats/tie_class.cpp
    src/formats/mrp_world.cpp
    src/formats/shrub_class.cpp
    src/formats/tfrag.cpp
    src/formats/moby_class.cpp
    src/formats/mrp_mobys.cpp
    src/formats/sky.cpp
    src/formats/ratchet_exe.cpp
)
target_include_directories(rac2_formats PUBLIC src)
target_link_libraries(rac2_formats PUBLIC rac2_platform rac::formats)

# ---- runtime/: the PS2 hardware layer only, no game logic ----
# (what the engine's memory asks of the game: a library of its own, after the engine's in the link)
add_library(rac2_ee_hooks STATIC runtime/kernel/ee_hooks.cpp)
target_link_libraries(rac_ps2 INTERFACE rac2_ee_hooks)
add_library(rac2_runtime STATIC
    runtime/mem_stats.cpp
    runtime/kernel/disc.cpp
    runtime/kernel/mods.cpp
    runtime/kernel/languages.cpp
    runtime/kernel/corrected_texts.cpp
    runtime/kernel/aiff_line.cpp
    runtime/kernel/bootstrap.cpp
    runtime/kernel/vu0.cpp
    runtime/gs/gs_emu.cpp
    runtime/mrp/tie_mrp.cpp
    runtime/mrp/asset_check.cpp
    runtime/mrp/tfrag_assets.cpp
    runtime/mrp/tfrag_mrp.cpp
    runtime/mrp/moby_mrp.cpp
    runtime/mrp/moby_direct.cpp
    runtime/mrp/moby_native.cpp
    runtime/mrp/texture_assets.cpp
    runtime/mrp/world_assets.cpp
    runtime/mrp/world_chain.cpp
    runtime/mrp/world_direct.cpp
    runtime/mrp/world_tfrag_direct.cpp
    runtime/mrp/world_state.cpp
    runtime/mrp/sky_native.cpp
    runtime/mrp/sun_look.cpp
    runtime/mrp/fx_native.cpp
    runtime/mrp/chain_2d.cpp
    runtime/mrp/d2_native.cpp
    runtime/iop/stash_iop.cpp
)
target_include_directories(rac2_runtime PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac2_runtime PUBLIC rac2_platform rac::ps2 rac2_profiler rac2_formats glm_headers sse2neon_headers rac::sound)
target_link_libraries(rac2_runtime PRIVATE rac::mods)  # (runtime/kernel/mods.cpp)

# ---- the tools of the setup: identify and extract the disc ----
add_executable(rac2-extract src/setup/extract_main.cpp)
target_link_libraries(rac2-extract PRIVATE rac2_formats)
if(WIN32)  # (the UTF-8 manifest: a disc image or a folder with any characters in its path opens)
    target_sources(rac2-extract PRIVATE src/platform/win32/rac2-native.rc)
endif()

# ---- tests (no game data) ----
add_executable(rac2-mrp-textures-tests tests/runtime/mrp_textures_tests.cpp)
target_link_libraries(rac2-mrp-textures-tests PRIVATE rac2_formats)

add_executable(rac2-mrp-template-life-tests tests/runtime/mrp_template_life_tests.cpp runtime/mrp/tie_mrp.cpp)
target_include_directories(rac2-mrp-template-life-tests PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac2-mrp-template-life-tests PRIVATE rac2_platform rac::ps2 glm_headers sse2neon_headers)

add_executable(rac2-draw-batches-tests tests/runtime/draw_batches_tests.cpp)
target_include_directories(rac2-draw-batches-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(rac2-template-cache-tests tests/runtime/template_cache_tests.cpp)
target_include_directories(rac2-template-cache-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

add_executable(rac2-runtime-tests tests/runtime/runtime_tests.cpp)
target_link_libraries(rac2-runtime-tests PRIVATE rac2_runtime)
add_executable(rac2-corrected-texts-tests tests/runtime/corrected_texts_tests.cpp)
target_link_libraries(rac2-corrected-texts-tests PRIVATE rac2_runtime)
add_executable(rac2-aiff-line-tests tests/runtime/aiff_line_tests.cpp)
target_link_libraries(rac2-aiff-line-tests PRIVATE rac2_runtime)
# (the player's discs: what Corrected Texts takes from them)
add_executable(rac2-corrected-texts-check EXCLUDE_FROM_ALL tools/test/corrected_texts_check.cpp)
target_link_libraries(rac2-corrected-texts-check PRIVATE rac2_runtime rac2_formats)

add_executable(rac2-mods-test EXCLUDE_FROM_ALL tests/runtime/mods_test.cpp)  # (docs/mods.md)
target_link_libraries(rac2-mods-test PRIVATE rac2_runtime rac::mods)

# ---- the mods' cooker (docs/mods.md) ----
add_executable(rac2-modcook src/setup/mod_cook.cpp)
target_include_directories(rac2-modcook PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(rac2-modcook PRIVATE rac::mods)
if(WIN32)  # (the UTF-8 manifest: a mods folder with any characters in its path opens)
    target_sources(rac2-modcook PRIVATE src/platform/win32/rac2-native.rc)
endif()

# ==== M4: the host shell (src/render/, src/host/) ====

# Vulkan: the renderer on Linux and Windows (RAC2_HAVE_VULKAN); on macOS Metal draws, natively (ADR 2), and no Vulkan is built.
if(APPLE)
    set(RAC2_VULKAN OFF)
else()
    find_package(Vulkan REQUIRED)
    set(RAC2_VULKAN ON)
    add_compile_definitions(RAC2_HAVE_VULKAN=1)
endif()
find_package(SDL3 CONFIG REQUIRED)
if(RAC2_VULKAN)
    include(cmake/spirv.cmake)
endif()

# ---- Dear ImGui (fetched in cmake/dependencies.cmake): core + the SDL3 backend, and the renderers' (Vulkan, Metal) ----
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3)
if(RAC2_VULKAN)
    target_sources(imgui PRIVATE ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
    target_link_libraries(imgui PUBLIC Vulkan::Vulkan)
endif()
if(RAC2_HAVE_D3D12)
    target_sources(imgui PRIVATE ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp)
    target_link_libraries(imgui PUBLIC d3d12 dxgi d3dcompiler)  # (its DX12 backend compiles its two shaders with d3dcompiler_47, part of Windows)
endif()
target_compile_options(imgui PRIVATE -w)
if(APPLE)  # (the native Metal backend's: Objective-C++ with ARC)
    enable_language(OBJCXX)
    target_sources(imgui PRIVATE ${imgui_SOURCE_DIR}/backends/imgui_impl_metal.mm)
    set_source_files_properties(${imgui_SOURCE_DIR}/backends/imgui_impl_metal.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(imgui PUBLIC "-framework Metal" "-framework QuartzCore" "-framework Foundation")
endif()

# ---- src/render/: the renderer interface and its backends ----
add_library(rac2_render STATIC src/render/backend.cpp)
target_include_directories(rac2_render PUBLIC src)
target_link_libraries(rac2_render PUBLIC SDL3::SDL3 rac2_profiler PRIVATE imgui)
# (GpuPicture: the engine's GS core's, rac::gs_gpu)
target_include_directories(rac2_render PRIVATE $<TARGET_PROPERTY:rac::gs_gpu,INTERFACE_INCLUDE_DIRECTORIES>)
target_compile_definitions(rac2_render PRIVATE $<TARGET_PROPERTY:rac::gs_gpu,INTERFACE_COMPILE_DEFINITIONS>)
if(RAC2_VULKAN)
    # (the MRP's occlusion: the engine's bodies, rac/look/glsl.h, as files on glslc's include path -- docs/mrp-ao.md)
    rac_engine_look_glsl(RAC2_LOOK_GLSL)
    if(RAC2_MATERIALS)
        list(APPEND RAC2_LOOK_GLSL ${_rac2_engine}/src/rac/scene/shaders)
        set(_material_shader src/render/vk/shaders/mrp_material.frag)
    endif()
    rac2_add_spirv(rac2_render_shaders INCLUDES ${RAC2_LOOK_GLSL} SOURCES
        ${_material_shader}
        src/render/vk/shaders/triangle.vert
        src/render/vk/shaders/triangle.frag
        src/render/vk/shaders/picture.vert
        src/render/vk/shaders/picture.frag
        src/render/vk/shaders/gs.vert
        src/render/vk/shaders/gs.frag
        src/render/vk/shaders/gs_early.frag
        src/render/vk/shaders/gs_simple.frag
        src/render/vk/shaders/gs_simple_early.frag
        src/render/vk/shaders/gs_fetch.frag
        src/render/vk/shaders/gs_dst.frag
        src/render/vk/shaders/tie.vert
        src/render/vk/shaders/tie_check.vert
        src/render/vk/shaders/mrp_tie.vert
        src/render/vk/shaders/mrp_tie_check.vert
        src/render/vk/shaders/mrp_tie_inst.vert
        src/render/vk/shaders/mrp_gs.vert
        src/render/vk/shaders/mrp_gsz.vert
        src/render/vk/shaders/mrp_tfrag.comp
        src/render/vk/shaders/mrp_ao.vert
        src/render/vk/shaders/mrp_ao_modes.frag
        src/render/vk/shaders/mrp_mxao_pyr.frag
        src/render/vk/shaders/mrp_mxao.frag
        src/render/vk/shaders/mrp_ao_blur.frag
        src/render/vk/shaders/mrp_cast_gs.vert
        src/render/vk/shaders/mrp_cast_gsz.vert
        src/render/vk/shaders/mrp_cast_tie.vert
        src/render/vk/shaders/mrp_cast_tie_inst.vert
        src/render/vk/shaders/mrp_sun_shade.frag
        src/render/vk/shaders/mrp_rays_mask.frag
        src/render/vk/shaders/mrp_rays_blur.frag
        src/render/vk/shaders/mrp_rays_split.frag
        src/render/vk/shaders/mrp_rays_add.frag
        NOPAL_SOURCES
        src/render/vk/shaders/gs.frag
        src/render/vk/shaders/gs_early.frag
        src/render/vk/shaders/gs_simple.frag
        src/render/vk/shaders/gs_simple_early.frag
        src/render/vk/shaders/gs_fetch.frag
        src/render/vk/shaders/gs_dst.frag
    )
    target_sources(rac2_render PRIVATE src/render/vk/vk_renderer.cpp)
    target_link_libraries(rac2_render PRIVATE Vulkan::Vulkan rac2_render_shaders)
endif()
if(RAC2_HAVE_D3D12)  # (the window on Direct3D 12, its shaders from the Vulkan window's SPIR-V)
    target_sources(rac2_render PRIVATE src/render/d3d12/d3d12_renderer.cpp)
    get_property(_rac2_spirv TARGET rac2_render_shaders PROPERTY RAC2_SPIRV_DIR)
    rac_d3d12_gpu_shaders(rac2_render NAMESPACE rac2_d3d12 ${RAC2_D3D12_SHADER_ARGS} SPIRV
        ${_rac2_spirv}/triangle.vert.spv.inc ${_rac2_spirv}/triangle.frag.spv.inc ${_rac2_spirv}/picture.vert.spv.inc ${_rac2_spirv}/picture.frag.spv.inc)
    target_link_libraries(rac2_render PRIVATE d3d12 dxgi dxguid)
endif()
# the Metal backend (macOS, src/render/metal/), its shaders in Metal's language (cmake/metal_shaders.cmake)
if(APPLE)
    include(cmake/metal_shaders.cmake)
    rac2_add_metal_shaders(rac2_render_msl SOURCES src/render/metal/shaders/window.metal)
    target_sources(rac2_render PRIVATE src/render/metal/metal_renderer.mm)
    set_source_files_properties(src/render/metal/metal_renderer.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(rac2_render PRIVATE rac2_render_msl "-framework Metal" "-framework QuartzCore" "-framework CoreGraphics" "-framework Foundation")
endif()

# ---- rac2-native: the game's executable (for now the host shell alone) ----
add_executable(rac2-native src/host/main.cpp src/host/debug_overlay.cpp src/host/settings.cpp src/host/kept_settings.cpp src/host/controls.cpp)
target_link_libraries(rac2-native PRIVATE rac2_render rac2_runtime rac2_platform rac2_profiler imgui SDL3::SDL3 rac::pad rac::ui rac::control rac::kept rac::ps2_card rac::crash)  # (rac2_runtime: the languages, settings.cpp)
target_compile_definitions(rac2-native PRIVATE RAC2_VERSION="${PROJECT_VERSION}")
# the sound's checks (no game data, no devices: tests/host/audio_test.cpp)
add_executable(rac2-audio-test EXCLUDE_FROM_ALL tests/host/audio_test.cpp)
target_link_libraries(rac2-audio-test PRIVATE rac2_runtime SDL3::SDL3)
# the controls' checks (no game data, no devices: tests/host/controls_tests.cpp)
add_executable(rac2-controls-tests tests/host/controls_tests.cpp src/host/controls.cpp)
target_include_directories(rac2-controls-tests PRIVATE src)
target_link_libraries(rac2-controls-tests PRIVATE rac2_platform SDL3::SDL3 rac::control)
# the window's frames in the display's queue (tests/host/frame_queue_tests.cpp)
add_executable(rac2-frame-queue-tests tests/host/frame_queue_tests.cpp)
target_include_directories(rac2-frame-queue-tests PRIVATE src)
# the game's vsyncs on the display's refresh (tests/host/display_pace_tests.cpp)
add_executable(rac2-display-pace-tests tests/host/display_pace_tests.cpp)
target_include_directories(rac2-display-pace-tests PRIVATE src)
# the settings' file, in a folder of its own (tests/host/settings_tests.cpp)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(rac2-settings-tests tests/host/settings_tests.cpp src/host/settings.cpp)
    target_include_directories(rac2-settings-tests PRIVATE src)
    target_link_libraries(rac2-settings-tests PRIVATE rac2_runtime rac2_platform SDL3::SDL3)
endif()
# the settings kept with each saved game (no game data: tests/runtime/kept_settings_tests.cpp)
add_executable(rac2-kept-settings-tests tests/runtime/kept_settings_tests.cpp src/host/kept_settings.cpp)
target_include_directories(rac2-kept-settings-tests PRIVATE src)
target_link_libraries(rac2-kept-settings-tests PRIVATE rac2_recomp rac::control rac::kept)
# the debug tools (src/_devtools/README.md: openly invented, ImGui; RAC2_DEVTOOLS=OFF leaves them out)
if(RAC2_DEVTOOLS)
    target_sources(rac2-native PRIVATE src/_devtools/dev_menu.cpp)
    target_link_libraries(rac2-native PRIVATE rac::profiler_view)
    target_compile_definitions(rac2-native PRIVATE RAC2_DEVTOOLS=1)
    add_executable(rac2-fly-move-tests tests/host/fly_move_tests.cpp)  # (Ratchet moved by hand: src/_devtools/fly_move.h)
    target_include_directories(rac2-fly-move-tests PRIVATE src)
endif()
if(WIN32)
    target_sources(rac2-native PRIVATE src/platform/win32/rac2-native.rc)
    # the DLLs it uses that are not Windows' own (SDL3, FFmpeg, the C++ runtime: MSYS2's) copied beside the program,
    # so that it starts on its own (a double click, without MSYS2's PATH)
    get_filename_component(RAC2_COMPILER_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
    add_custom_command(TARGET rac2-native POST_BUILD
        COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:rac2-native>" "-DSEARCH_DIR=${RAC2_COMPILER_BIN}"
                "-DOBJDUMP=${CMAKE_OBJDUMP}" -P "${CMAKE_SOURCE_DIR}/cmake/copy_runtime_dlls.cmake"
        VERBATIM)
    # the same copy and check on its own, every time it is asked for (tools/setup.py, after the build): a POST_BUILD step
    # that failed after the link (a DLL held by an antivirus) leaves a program the next build takes as up to date, and
    # that closes at its start without its DLLs (rac1-native-game #251)
    add_custom_target(rac2-runtime-dlls
        COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:rac2-native>" "-DSEARCH_DIR=${RAC2_COMPILER_BIN}"
                "-DOBJDUMP=${CMAKE_OBJDUMP}" -P "${CMAKE_SOURCE_DIR}/cmake/copy_runtime_dlls.cmake"
        VERBATIM)
    add_dependencies(rac2-runtime-dlls rac2-native)
endif()

# ==== The static recompiler's run time (ADR 1) and the generated code ====
# Ship the actual font in both executables. No runtime files or Python required.
set(OOZLA_TTF "${CMAKE_CURRENT_SOURCE_DIR}/fonts/Oozla-Regular.ttf")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${OOZLA_TTF}")
file(READ "${OOZLA_TTF}" OOZLA_BYTES HEX)
string(REGEX REPLACE "(..)" "0x\\1," OOZLA_BYTES "${OOZLA_BYTES}")
configure_file(fonts/oozla_data.h.in oozla_data.h @ONLY)
unset(OOZLA_BYTES)
set(BUTTON_STRIP "${CMAKE_CURRENT_SOURCE_DIR}/icons/playstation.abgr")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BUTTON_STRIP}")
file(READ "${BUTTON_STRIP}" BUTTON_BYTES HEX)
string(REGEX REPLACE "(........)" "0x\\1," BUTTON_BYTES "${BUTTON_BYTES}")
configure_file(icons/playstation_data.h.in playstation_data.h @ONLY)
unset(BUTTON_BYTES)
add_library(rac2_font STATIC runtime/recomp/rc_font.cpp runtime/recomp/rc_icons.cpp)
target_include_directories(rac2_font PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(rac2_font SYSTEM PRIVATE ${imgui_SOURCE_DIR})
target_link_libraries(rac2_font PRIVATE rac::gs)
add_library(rac2_recomp STATIC
    runtime/recomp/rc_runtime.cpp
    runtime/recomp/rc_kernel.cpp
    runtime/recomp/rc_libkernel.cpp
    runtime/recomp/rc_iop.cpp
    runtime/recomp/rc_hw.cpp
    runtime/recomp/rc_mc.cpp
    runtime/recomp/rc_game.cpp
    runtime/recomp/rc_menu.cpp
    runtime/recomp/rc_menu_list.cpp
    runtime/recomp/rc_menu_screen.cpp
    runtime/recomp/rc_menu_content.cpp
    runtime/recomp/rc_menu_pointer.cpp
    runtime/recomp/rc_vendor.cpp
    runtime/recomp/rc_rings.cpp
    runtime/recomp/rc_recovered.cpp
    runtime/recomp/rc_weapon_menu.cpp
    runtime/recomp/rc_bug_fixes.cpp
    runtime/recomp/rc_2d.cpp
    runtime/recomp/rc_mrp.cpp
    runtime/recomp/rc_gpu.cpp
    runtime/recomp/rc_pad.cpp
    runtime/recomp/rc_oracle.cpp
    runtime/recomp/rc_port_check.cpp
)
# (engine headers a release of it does not have yet: goes away with the first pin that has them)
if(NOT EXISTS ${_rac2_engine}/src/rac/ui/sections.h)
    target_include_directories(rac2_recomp PRIVATE src/engine_ahead)
endif()
target_link_libraries(rac2_recomp PUBLIC rac2_runtime rac2_platform rac2_formats rac::kept PRIVATE rac::ui rac::games rac2_font rac::crash)  # (games: Ratchet & Clank 1's saves, rc_mc.cpp)
add_executable(rac2-menu-tests tests/runtime/menu_tests.cpp tests/runtime/weapon_menu_tests.cpp)
target_link_libraries(rac2-menu-tests PRIVATE rac2_recomp rac::ui rac2_runtime rac::gs rac::ps2 rac2_runtime)  # (the runtime again: the movies in rac::ps2 read its disc)
add_executable(rac2-bug-fix-tests tests/runtime/bug_fix_tests.cpp)
target_link_libraries(rac2-bug-fix-tests PRIVATE rac2_recomp)

add_executable(rac2-rc1-saves-tests tests/runtime/rc1_saves_tests.cpp)  # (Ratchet & Clank 1's saves on the card)
target_link_libraries(rac2-rc1-saves-tests PRIVATE rac2_recomp)
add_executable(rac2-mods-menu-test EXCLUDE_FROM_ALL tests/runtime/mods_menu_test.cpp src/host/mods_menu.cpp)  # (docs/mods.md)
target_link_libraries(rac2-mods-menu-test PRIVATE rac2_recomp rac2_runtime rac::mods)

add_executable(rac2-mmi-tests tests/runtime/mmi_tests.cpp)
target_link_libraries(rac2-mmi-tests PRIVATE rac2_recomp)
target_compile_options(rac2-mmi-tests PRIVATE -O1)  # (the generated code's)

# The C++ that tools/recomp/recomp.py writes from the player's disc (never in the repository):
#   python3 tools/recomp/recomp.py <iso> ${CMAKE_BINARY_DIR}/gen [images...]   then re-run cmake
set(RAC2_GEN_DIR "${CMAKE_BINARY_DIR}/gen" CACHE PATH "the recompiler's output")
if(EXISTS "${RAC2_GEN_DIR}/images.cpp")
    # (made from these tools? recomp.py's sources_hash. Code from older ones builds too, but without the hooks added since)
    option(RAC2_GEN_ANY "accept generated code made from other tools/recomp sources" OFF)
    # (sources.txt: "<sha1> <path>" a line, each file the translation was made from; recomp.py's sources_list)
    set(RAC2_GEN_STALE "")
    if(EXISTS "${RAC2_GEN_DIR}/sources.txt")
        file(STRINGS "${RAC2_GEN_DIR}/sources.txt" RAC2_GEN_LINES)
    else()
        set(RAC2_GEN_LINES "")
        set(RAC2_GEN_STALE "no sources.txt")
    endif()
    foreach(line IN LISTS RAC2_GEN_LINES)
        if(NOT line MATCHES "^([0-9a-f]+) (.+)$")
            set(RAC2_GEN_STALE "sources.txt of an older recomp.py")
            break()
        endif()
        set(sum "${CMAKE_MATCH_1}")
        set(path "${CMAKE_MATCH_2}")
        if(NOT EXISTS "${CMAKE_SOURCE_DIR}/${path}")
            set(RAC2_GEN_STALE "${path} is gone")
            break()
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${path}")
        file(SHA1 "${CMAKE_SOURCE_DIR}/${path}" now)
        if(NOT now STREQUAL sum)
            set(RAC2_GEN_STALE "${path} changed")
            break()
        endif()
    endforeach()
    if(RAC2_GEN_STALE AND NOT RAC2_GEN_ANY)
        message(FATAL_ERROR "The generated code in ${RAC2_GEN_DIR} was made from other recompiler sources (${RAC2_GEN_STALE}): "
                            "some options would do nothing. Make it again (python3 tools/setup.py, or tools/recomp/recomp.py), "
                            "or pass -DRAC2_GEN_ANY=ON.")
    endif()
    file(GLOB_RECURSE RAC2_GEN_SOURCES CONFIGURE_DEPENDS "${RAC2_GEN_DIR}/*.cpp")
    add_library(rac2_gen STATIC ${RAC2_GEN_SOURCES})
    target_link_libraries(rac2_gen PUBLIC rac2_recomp)
    # (generated code: no warnings; -O2, as rac1-native's: about a fifth more compile time than -O1 (13 against 11 s for a 3 MB
    # file, the same memory); no debug info, which made its compile ~40% slower and its link and binaries several times
    # larger: a backtrace still names f_<address>)
    target_compile_options(rac2_gen PRIVATE -w -O2 -g0)
    # (the VU micro programs, tools/codegen/gen_vu.py: the game's hottest code, optimised)
    file(GLOB RAC2_GEN_VU1_SOURCES CONFIGURE_DEPENDS "${RAC2_GEN_DIR}/vu0/*.cpp" "${RAC2_GEN_DIR}/vu1/*.cpp")
    set_source_files_properties(${RAC2_GEN_VU1_SOURCES} PROPERTIES COMPILE_OPTIONS "-O2")
    # (the hand ports, src/game: in place of generated functions, proved by the oracle)
    add_library(rac2_game STATIC src/host/game.cpp src/host/behav_trace.cpp src/host/progress.cpp src/host/graphics_menu.cpp src/game/ports.cpp src/game/lib/libc.cpp src/game/math/vecmath_port.cpp src/game/render/vu1_tie.cpp src/game/render/vu1_shrub.cpp src/game/render/vu1_particles.cpp src/game/render/vu1_mrp.cpp src/game/render/vu1_moby.cpp src/game/render/vu1_tfrag.cpp src/game/ovl/moby_skin.cpp src/game/ovl/dma_send.cpp src/game/image_table.cpp src/game/ovl/render_frame.cpp src/game/ovl/sun_look.cpp src/game/ovl/render_view.cpp src/game/ovl/moby_pass.cpp src/game/ovl/moby_draw.cpp src/game/ovl/moby_lod.cpp src/game/ovl/world_lod.cpp src/game/ovl/moby_scene.cpp src/game/ovl/moby_joints.cpp src/game/ovl/moby_native.cpp src/game/ovl/world_shrub.cpp src/game/ovl/world_tfrag.cpp src/game/ovl/world_tie.cpp src/game/collision/collision.cpp src/game/ovl/crate.cpp src/game/ovl/update_vu0.cpp src/game/ovl/update_mobys.cpp src/game/ovl/update_pose.cpp src/game/ovl/update_joints.cpp src/game/math/vu0_helpers.cpp src/game/ovl/world_tie_light.cpp src/game/ovl/draw_vu0.cpp src/game/ovl/camera.cpp src/game/ovl/camera_types.cpp src/game/hero/weapon_step.cpp src/game/hero/fireboots.cpp src/game/hero/laser_mines.cpp src/game/mouse_look.cpp src/game/control_style.cpp src/host/mods_menu.cpp)
    target_include_directories(rac2_game PUBLIC src)
    target_link_libraries(rac2_game PUBLIC rac2_gen rac2_formats rac::control PRIVATE rac::math rac::collision rac::moby rac::anim rac::logic rac::progress rac::crash rac::mods)
    if(EXISTS "${RAC2_GEN_DIR}/fold/select.cpp")  # (the levels' functions folded: engine/tools/codegen/fold_images.py)
        target_compile_definitions(rac2_game PRIVATE RAC2_FOLDED=1)
    endif()
    if(TARGET rac::scene)  # (the world handed to the engine's native renderer: src/native/world_adapter.h)
        target_sources(rac2_game PRIVATE src/native/world_adapter.cpp)
        target_compile_definitions(rac2_game PRIVATE RAC2_HAS_NATIVE_WORLD=1)
        target_link_libraries(rac2_game PRIVATE rac::scene)
        # (drawn by it too, inside the GS's picture: with the engine's module of the games' levels)
        if(RAC2_VULKAN AND TARGET rac::level)
            find_program(RAC2_GLSLC glslc REQUIRED)
            rac_engine_scene_shaders(${RAC2_GLSLC})
            add_library(rac2_native_world STATIC src/native/world_draw.cpp src/native/world_cast.cpp src/native/moby_cast.cpp)
            target_include_directories(rac2_native_world PUBLIC src)
            target_compile_definitions(rac2_native_world PUBLIC RAC2_HAS_NATIVE_DRAW=1)
            target_link_libraries(rac2_native_world PUBLIC rac::level rac::gs_gpu PRIVATE rac::scene_shaders)
            target_sources(rac2_game PRIVATE src/native/level_adapter.cpp src/native/moby_adapter.cpp)
            target_link_libraries(rac2_game PRIVATE rac2_native_world)
            if(RAC2_MATERIALS)
                if(RAC_LOOK_PREVIEW)
                    target_sources(rac2_game PRIVATE src/native/look_tools.cpp
                        ${_rac2_engine}/src/rac/look/edit.cpp
                        ${_rac2_engine}/src/rac/look/pick.cpp
                        ${_rac2_engine}/src/rac/look/tabs.cpp)
                    target_link_libraries(rac2_game PRIVATE imgui)
                    target_compile_definitions(rac2_game PRIVATE RAC2_LOOK_TOOLS=1)
                    target_compile_definitions(rac2-native PRIVATE RAC2_LOOK_TOOLS=1)
                endif()
                target_sources(rac2_game PRIVATE src/native/materials.cpp)
                target_link_libraries(rac2_game PRIVATE rac::look)
            endif()
        endif()
    endif()
    add_executable(rac2-boot src/host/boot_main.cpp)
    target_link_libraries(rac2-boot PRIVATE rac2_game rac::crash)
    # (Options > PC Controls, RAC2_GRAPHICS_PAGE: the page with no devices)
    target_sources(rac2-boot PRIVATE src/host/controls.cpp src/host/controls_menu.cpp src/host/kept_settings.cpp)
    target_link_libraries(rac2-boot PRIVATE SDL3::SDL3 rac::kept)
    # the windowed game
    # the GS on the GPU (src/render/gs_renderer.h)
    add_library(rac2_render_gs STATIC src/render/gs_factory.cpp)
    target_include_directories(rac2_render_gs PUBLIC src)
    target_link_libraries(rac2_render_gs PUBLIC rac2_runtime rac2_profiler rac::gs_gpu)  # (the GS core: the engine's)
    if(TARGET rac2_native_world)  # (its scenes: src/native/world_draw.h)
        target_link_libraries(rac2_render_gs PRIVATE rac2_native_world)
    endif()
    if(RAC2_VULKAN)  # (the GS's Vulkan device)
        target_sources(rac2_render_gs PRIVATE src/render/vk/vk_gs_device.cpp src/render/vk/vk_look.cpp src/render/vk/vk_tfrag.cpp src/render/vk/vk_headless.cpp)
        target_link_libraries(rac2_render_gs PRIVATE Vulkan::Vulkan rac2_render_shaders)
        # (the facade device, RAC2_GS_DEVICE=facade: its shaders built from rac2's GS shaders, rac-engine's FacadeShaders.cmake)
        # (vk_gs_facade.cpp a library of its own: the facade's shader files have the names of rac2's)
        rac_gs_gpu_facade_shaders(rac2_gs_facade_shaders SHADERS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/render/vk/shaders)
        add_library(rac2_gs_facade STATIC src/render/vk/vk_gs_facade.cpp)
        target_include_directories(rac2_gs_facade PRIVATE src)
        if(TARGET rac2_native_world)
            target_link_libraries(rac2_gs_facade PRIVATE rac2_native_world)
        endif()
        target_link_libraries(rac2_gs_facade PRIVATE rac::gs_gpu rac::vk_gpu_device rac2_gs_facade_shaders Vulkan::Vulkan)
        if(RAC2_HAVE_D3D12)  # (the GS on Direct3D 12: the same facade and shaders, and the native world's)
            target_sources(rac2_gs_facade PRIVATE src/render/d3d12/d3d12_gs.cpp)
            set(_rac2_spirv_of rac2_gs_facade_shaders)
            if(TARGET rac2_native_world)
                list(APPEND _rac2_spirv_of rac_scene_shaders)
            endif()
            rac_d3d12_gpu_shaders(rac2_gs_facade NAMESPACE rac2_d3d12_gs ${RAC2_D3D12_SHADER_ARGS} SPIRV_OF ${_rac2_spirv_of})
            target_link_libraries(rac2_render_gs PRIVATE rac2_render)  # (d3d12_context, create_d3d12_device)
        endif()
        target_link_libraries(rac2_render_gs PRIVATE rac2_gs_facade)
    endif()
    target_link_libraries(rac2-native PRIVATE rac2_game rac2_render_gs)
    target_sources(rac2-native PRIVATE src/host/controls_menu.cpp)  # (Options > PC Controls)
    if(APPLE)  # (the GS's Metal device)
        rac2_add_metal_shaders(rac2_gs_msl SOURCES src/render/metal/shaders/gs.metal src/render/metal/shaders/tie.metal)
        target_sources(rac2_render_gs PRIVATE src/render/metal/metal_gs_device.mm)
        set_source_files_properties(src/render/metal/metal_gs_device.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-Wno-overlength-strings")
        target_link_libraries(rac2_render_gs PRIVATE rac2_gs_msl rac2_render "-framework Metal" "-framework QuartzCore" "-framework Foundation")
    endif()
    # (rac2-boot RAC2_GPU_GS=1: the GPU's GS headless)
    target_link_libraries(rac2-boot PRIVATE rac2_render_gs rac2_render)
    target_compile_definitions(rac2-boot PRIVATE RAC2_HAVE_GPU_GS=1)
    target_compile_definitions(rac2-native PRIVATE RAC2_HAVE_GAME=1)
    if(TARGET rac2_native_world)  # (World Renderer: native/world_adapter.h)
        target_compile_definitions(rac2-native PRIVATE RAC2_HAS_NATIVE_DRAW=1)
        target_compile_definitions(rac2-boot PRIVATE RAC2_HAS_NATIVE_DRAW=1)
    endif()
    if(RAC2_DEVTOOLS)
        target_sources(rac2-native PRIVATE src/_devtools/dev_game.cpp)  # (the debug tools' tabs on the game's state)
        # (rac2-boot: their RAC2_DEVTOOLS_SCRIPT, for the tests)
        target_sources(rac2-boot PRIVATE src/_devtools/dev_game.cpp)
        target_link_libraries(rac2-boot PRIVATE imgui)
        target_compile_definitions(rac2-boot PRIVATE RAC2_DEVTOOLS=1)
    endif()
    if(WIN32)
        # a main thread's stack of 64 MB reserved (Linux gives 8 MB or more, Windows 1 MB), as rac1-native's
        target_link_options(rac2-native PRIVATE -Wl,--stack,67108864)
        target_link_options(rac2-boot PRIVATE -Wl,--stack,67108864)
    endif()
else()
    message(STATUS "rac2: no generated code in ${RAC2_GEN_DIR} (tools/recomp/recomp.py): rac2-boot not built")
endif()
