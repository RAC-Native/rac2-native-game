#!/bin/bash
# tests/render/run_sun_look.sh <rac-engine checkout> [<folder the pictures stay in>]: the MRP's sun shadows and rays on rac2's Vulkan device
# (sun_look_tests.cpp, docs/mrp-sun.md) and the engine's level in them, with no window and no game. Needs the Vulkan headers (VULKAN_HEADERS=<include folder>: another
# copy's) and loader, and glslc. With VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation an error of the layer fails the run.
set -euo pipefail
E=$(realpath "$1")/src; here=$(dirname "$(realpath "$0")"); R=$(realpath "$here/../..")
W=$(mktemp -d "${TMPDIR:-/tmp}/sun_look.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
P=${2:-$W/pictures}; mkdir -p "$P" "$W/cfg" "$W/spv"
cat > "$W/cfg/rac_game_config.h" <<'P'
#define RAC_GAME_ENV_PREFIX "RAC2_"
#define RAC_GAME_NAME "rac2"
#define RAC_GAME_APP_NAME "rac2-native"
#define RAC_KNOB_COROUTINE 0
#define RAC_KNOB_FIBERS 0
#define RAC_KNOB_PROFILER_GL 0
#define RAC_KNOB_PROFILER_TOOLS 0
P
mkdir "$W/cfg/rac_game"; echo "#include \"$R/src/rac_game/profiler_zones.def\"" > "$W/cfg/rac_game/profiler_zones.def"
python3 - "$R" "$W" "$E" <<'P'
import concurrent.futures, pathlib, re, subprocess, sys
root, work, engine = map(pathlib.Path, sys.argv[1:])
(work / 'look/rac_look').mkdir(parents=True)  # (the engine's bodies as files: its LookGlsl.cmake's)
for header in engine.glob('rac/look/*glsl.h'):
    for name, body in re.findall(r'inline constexpr const char\* (k\w+) = R"glsl\((.*?)\)glsl";', header.read_text(), re.S):
        (work / 'look/rac_look' / (name + '.glsl')).write_text(body)
text = (root / 'CMakeLists.txt').read_text()
at = text.index('rac2_add_spirv(rac2_render_shaders')
sources, nopal = text[at:text.index('\n    )', at)].split('NOPAL_SOURCES')
def compile_one(job):
    source, no_pal = job
    out = work / 'spv' / (pathlib.Path(source).name + ('.nopal' if no_pal else '') + '.spv.inc')
    subprocess.run(['glslc', '--target-env=vulkan1.2', '-O', '-mfmt=num', '-I', str(work / 'look')] + ['-DNO_PAL'] * no_pal + [str(root / source), '-o', str(out)], check=True)
jobs = [(s, 0) for s in re.findall(r'src/\S+', sources)] + [(s, 1) for s in re.findall(r'src/\S+', nopal)]
scene = engine / 'rac/scene/shaders'  # (rac_engine_scene_shaders' list, cmake/RacEngine.cmake)
listed = (engine.parent / 'cmake/RacEngine.cmake').read_text().split('function(rac_engine_scene_shaders', 1)[1].split('endfunction', 1)[0]
(work / 'spv/scene_spv').mkdir()
def compile_scene(entry):
    file, *defines = entry.split()
    out = work / 'spv/scene_spv' / ('_'.join([file.split('.')[0]] + [d.lower() for d in defines]) + '_' + file.split('.')[1] + '.inc')
    subprocess.run(['glslc', '--target-env=vulkan1.2', '-O', '-mfmt=num'] + ['-D' + d for d in defines] + [str(scene / file), '-o', str(out)], check=True)
with concurrent.futures.ThreadPoolExecutor() as pool:
    list(pool.map(compile_one, jobs))
    list(pool.map(compile_scene, re.findall(r'^\s+"(\w+\.(?:vert|frag)[ A-Z_]*)"$', listed, re.M)))
P
C="${CXX:-g++} -std=c++20 -O1 -ffp-contract=off -Wall -Wextra -Wno-missing-field-initializers -DRAC_GS_GPU_MRP=1 -DRAC_PS2_NS=rac2 -DRAC2_HAVE_VULKAN=1 -DRAC2_HAS_NATIVE_DRAW=1 -DRAC_VK_LOADER_PROTOTYPES=1 -DRAC_GPU_VK_STANDALONE"
[ "$(uname -m)" != x86_64 ] || C="$C -msse4.1"
C="$C ${VULKAN_HEADERS:+-I$VULKAN_HEADERS} -I$R/src/rac_game -I$R/src -I$R/runtime -I$R -I$E -I$W/cfg -I$W/spv"
pids=()
for f in "$here/sun_look_tests.cpp" "$R"/src/render/vk/{vk_look,vk_gs_device,vk_tfrag,vk_headless}.cpp "$R"/src/native/{world_cast,world_draw,moby_cast}.cpp "$E"/rac/gs_gpu/{gs_core,gs_hooks}.cpp \
    "$E"/rac/gs/{gs_replica,gs_raster}.cpp "$E"/rac/profiler/{host_profiler,stall_dump,sample_prof}.cpp "$E/rac/platform/platform_posix.cpp" \
    "$E/rac/vk/gpu_vk_device.cpp" "$E"/rac/scene/*.cpp "$E"/rac/level/{casters,colour_table,gc_level,gc_mobys,level_drawer,mesh_builder}.cpp "$E"/rac/formats/{moby_class,tie_class,shrub_class,terrain,level_core,world_asset,wad_lz}.cpp; do
    $C -c "$f" -o "$W/$(basename "$f" .cpp).o" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p"; done
${CXX:-g++} "$W"/*.o -o "$W/t" -lvulkan -ldl -lpthread
rc=0
XDG_DATA_HOME=$W/data "$W/t" "$P" > "$W/out" 2>&1 || rc=$?
cat "$W/out"
! grep -q 'Validation Error' "$W/out" || rc=1
exit $rc
