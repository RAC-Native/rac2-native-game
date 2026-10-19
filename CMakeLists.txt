cmake_minimum_required(VERSION 3.24)
project(rac2-native VERSION 0.0.1 LANGUAGES C CXX ASM)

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

option(RAC2_ORACLE "Build the oracle (each port checked against the original code)" OFF)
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

include(cmake/dependencies.cmake)

# ---- third_party/ (THIRD_PARTY_NOTICES.md) ----
add_subdirectory(third_party/989snd)

# ---- src/platform/: the operating system's calls behind one interface ----
if(WIN32)
    add_library(rac2_platform STATIC src/platform/platform_win32.cpp)
    target_link_libraries(rac2_platform PUBLIC winmm)
else()
    add_library(rac2_platform STATIC src/platform/platform_posix.cpp src/platform/coroutine_aarch64.S)
endif()
target_include_directories(rac2_platform PUBLIC src)

# ---- src/formats/: the game's file formats (our own decoders) ----
add_library(rac2_formats STATIC
    src/formats/iso9660.cpp
    src/formats/ratchet_exe.cpp
    src/formats/wad_lz.cpp
)
target_include_directories(rac2_formats PUBLIC src)
target_link_libraries(rac2_formats PUBLIC rac2_platform)

# ---- runtime/: the PS2 hardware layer only, no game logic ----
add_library(rac2_runtime STATIC
    runtime/kernel/ee_memory.cpp
    runtime/kernel/bootstrap.cpp
    runtime/kernel/vu0.cpp
    runtime/ee/ee_interpreter.cpp
    runtime/ee/ee_thread.cpp
    runtime/ee/ee_timer.cpp
    runtime/vu/vu_interpreter.cpp
    runtime/vu/vif_unpack.cpp
    runtime/vu/vu_xgkick.cpp
    runtime/vu/vu0.cpp
    runtime/vu/vu1.cpp
    runtime/gs/gs_state.cpp
    runtime/gs/gs_emu.cpp
    runtime/sif/sif_rpc.cpp
    runtime/iop/snd989_iop.cpp
    runtime/iop/snd989_stream.cpp
    runtime/iop/iop_ram.cpp
    runtime/iop/stash_iop.cpp
)
target_include_directories(rac2_runtime PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac2_runtime PUBLIC rac2_platform rac2_formats glm_headers sse2neon_headers opengoal_989snd)

# ---- the tools of the setup: identify and extract the disc ----
add_executable(rac2-extract src/setup/extract_main.cpp)
target_link_libraries(rac2-extract PRIVATE rac2_formats)

# ---- tests (no game data) ----
add_executable(rac2-runtime-tests tests/runtime/runtime_tests.cpp)
target_link_libraries(rac2-runtime-tests PRIVATE rac2_runtime)

# ==== M4: the host shell (src/render/, src/host/) ====

find_package(Vulkan REQUIRED)
find_package(SDL3 CONFIG REQUIRED)
include(cmake/spirv.cmake)

# ---- Dear ImGui (fetched in cmake/dependencies.cmake): core + the SDL3 and Vulkan backends ----
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3 Vulkan::Vulkan)
target_compile_options(imgui PRIVATE -w)

# ---- src/render/: the renderer interface and its Vulkan backend ----
rac2_add_spirv(rac2_render_shaders SOURCES
    src/render/vk/shaders/triangle.vert
    src/render/vk/shaders/triangle.frag
)
add_library(rac2_render STATIC src/render/vk/vk_renderer.cpp)
target_include_directories(rac2_render PUBLIC src)
target_link_libraries(rac2_render PUBLIC SDL3::SDL3 PRIVATE Vulkan::Vulkan imgui rac2_render_shaders)

# ---- rac2-native: the game's executable (for now the host shell alone) ----
add_executable(rac2-native src/host/main.cpp src/host/debug_overlay.cpp)
target_link_libraries(rac2-native PRIVATE rac2_render imgui SDL3::SDL3)
