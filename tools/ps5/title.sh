#!/usr/bin/env bash
# The game as a PS5 app, a folder for /data/homebrew (docs/ps5.md):
#   tools/ps5/title.sh [the generated code's folder, build/gen unless given]
# APP=<rac-native-launcher's app, its dist/ps5/PPSA99402>: the game put in it instead (games/rac2), started by the launcher.
# TITLE=tests: the test app instead (src/host/ps5_title.cpp). Linux (or a Linux machine on a Mac), with clang, lld and
# llvm-config of LLVM 18, cmake, ninja, glslc, git, curl, wget, unzip, make; the Vulkan driver's build, once, needs what Mesa's
# does too (meson, bison, flex, glslang, rsync, Python's mako, yaml and packaging, the development files of LLVM 18, clang, libclc
# and the SPIR-V translator).
# The tools that make a console's program are PS5_Vulkan's and its payload SDK's (GPL-3.0-or-later), the Vulkan driver is its
# Mesa's (RADV, MIT), fetched at the pinned
# revisions into .toolchain/ps5/title and built there by their own scripts; what they download is checked by digest. The build
# goes in build-ps5/title, the app in build-ps5/app (BUILD=<a folder>: there instead). PS5_VULKAN=<a PS5_Vulkan set up already> and
# PS5_PARTS=<a folder for SDL and FFmpeg>: as `tools/setup.py --ps5` gives them. JOBS=<n>: the compile jobs (each may take 1 GB of memory).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
gen=${1:-$root/build/gen}
engine=${RAC_ENGINE_DIR:-$root/engine}
tools=${PS5_PARTS:-$root/.toolchain/ps5/title}
build=${BUILD:-$root/build-ps5}
case ${TITLE:-game} in game) target=rac2-app ;; tests) target=rac2-title ;; *) echo "TITLE is game or tests" >&2; exit 2 ;; esac
export LLVM_CONFIG=${LLVM_CONFIG:-$(command -v llvm-config-18 || command -v llvm-config)}

[ -d "$gen" ] || { echo "no generated code in $gen: run ./setup.sh first" >&2; exit 1; }

mkdir -p "$tools"
if [ -z "${PS5_VULKAN:-}" ]; then
    "$engine/tools/ps5/title/tools.sh" "$tools" >/dev/null
    PS5_VULKAN=$tools/PS5_Vulkan
fi
vulkan=$(cd "$PS5_VULKAN" && pwd)
sdk=$vulkan/.deps/native/ps5-payload-sdk
export PS5_PAYLOAD_SDK=$sdk
drivers=$(cat "$root"/tools/ps5/title/sdl/* | cksum)
[ "$(cat "$tools/sdl3/drivers" 2>/dev/null)" = "$drivers" ] || "$root/tools/ps5/title/sdl/build.sh" "$sdk" "$vulkan" "$tools/sdl3"
echo "$drivers" >"$tools/sdl3/drivers"
[ -f "$tools/ffmpeg/lib/libavcodec.a" ] || "$root/tools/ps5/title/ffmpeg.sh" "$vulkan" "$tools/ffmpeg"
export RAC2_PS5_SDL=$tools/sdl3

cmake -S "$root" -B "$build/title" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$root/tools/ps5/title/toolchain.cmake" -DRAC2_PS5_TITLE="$vulkan" -DRAC2_MOVIES=ON \
    -DAVCODEC_INCLUDE_DIR="$tools/ffmpeg/include" -DAVCODEC_LIBRARY="$tools/ffmpeg/lib/libavcodec.a" -DAVUTIL_LIBRARY="$tools/ffmpeg/lib/libavutil.a" \
    -DRAC2_DEVTOOLS=OFF -DRAC2_GEN_DIR="$gen" -DRAC_ENGINE_DIR="$engine" -DSDL3_DIR="$tools/sdl3/lib/cmake/SDL3"
cmake --build "$build/title" ${JOBS:+-j "$JOBS"} --target "$target"
python3 "$root/tools/ps5/title/package.py" "$vulkan" "$build/title/$target" "${APP:-$build/app}" "$root/assets/generated/mrp" ${APP:+--launcher}
