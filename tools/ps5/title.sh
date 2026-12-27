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
# goes in build-ps5/title, the app in build-ps5/app. JOBS=<n>: the compile jobs (each may take 1 GB of memory).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
gen=${1:-$root/build/gen}
engine=${RAC_ENGINE_DIR:-$root/engine}
tools=$root/.toolchain/ps5/title
vulkan=$tools/PS5_Vulkan
vulkan_revision=3f3ee69607013b345d2baa6d6a37c86745649a08
sdk_revision=95c08f27386fc698f6bbe21dde3030140a41d10b  # (the one that PS5_Vulkan pins)
mesa_revision=0b2d6d1a61d9bbf89cf8beb88a696144f67c61f8  # (too)
case ${TITLE:-game} in game) target=rac2-app ;; tests) target=rac2-title ;; *) echo "TITLE is game or tests" >&2; exit 2 ;; esac
export LLVM_CONFIG=${LLVM_CONFIG:-$(command -v llvm-config-18 || command -v llvm-config)}

[ -d "$gen" ] || { echo "no generated code in $gen: run ./setup.sh first" >&2; exit 1; }

fetch() {  # <folder> <revision>
    [ -d "$tools/$1/.git" ] || { git init -q "$tools/$1"; git -C "$tools/$1" remote add origin "https://github.com/mihawk-99/$1.git"; }
    [ "$(git -C "$tools/$1" rev-parse -q --verify HEAD || true)" = "$2" ] && return
    git -C "$tools/$1" fetch -q --depth 1 origin "$2"
    git -C "$tools/$1" -c advice.detachedHead=false checkout -q "$2"
}
mkdir -p "$tools"
fetch PS5_Vulkan $vulkan_revision
fetch PS5_PayloadSDK $sdk_revision
if [ ! -f "$vulkan/runtime/libc.prx" ]; then
    # (zlib from its GitHub release, for a network without zlib.net: the script checks the archive's digest)
    zlib=$vulkan/.deps/native/zlib/zlib-1.3.2.tar.gz
    mkdir -p "$(dirname "$zlib")"
    [ -f "$zlib" ] || curl -fsSL -o "$zlib" https://github.com/madler/zlib/releases/download/v1.3.2/zlib-1.3.2.tar.gz
    bash "$vulkan/tools/setup-native-dependencies.sh" >/dev/null
    bash "$vulkan/tools/rebuild-libc.sh" >/dev/null
fi
sdk=$vulkan/.deps/native/ps5-payload-sdk
export PS5_PAYLOAD_SDK=$sdk

radv=$vulkan/.deps/native/radv-release
if [ ! -f "$radv/lib/libvulkan_radeon.ps5.a" ]; then
    fetch PS5_Mesa $mesa_revision
    # (zlib's archives from GitHub's releases of the same, for a network without zlib.net and wrapdb: meson checks the digests)
    cache=$vulkan/.deps/work/radv-src/subprojects/packagecache
    mkdir -p "$cache"
    wrapdb=https://github.com/mesonbuild/wrapdb/releases/download/zlib_1.3.1-1
    [ -f "$cache/zlib-1.3.1.tar.gz" ] || curl -fsSL -o "$cache/zlib-1.3.1.tar.gz" https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz
    [ -f "$cache/zlib_1.3.1-1_patch.zip" ] || curl -fsSL -o "$cache/zlib_1.3.1-1_patch.zip" $wrapdb/zlib_1.3.1-1_patch.zip
    bash "$vulkan/tools/build-radv.sh" release
fi
[ -f "$radv/nothing.a" ] || "$sdk/bin/prospero-ar" rcs "$radv/nothing.a"
drivers=$(cat "$root"/tools/ps5/title/sdl/* | cksum)
[ "$(cat "$tools/sdl3/drivers" 2>/dev/null)" = "$drivers" ] || "$root/tools/ps5/title/sdl/build.sh" "$sdk" "$vulkan" "$tools/sdl3"
echo "$drivers" >"$tools/sdl3/drivers"
[ -f "$tools/ffmpeg/lib/libavcodec.a" ] || "$root/tools/ps5/title/ffmpeg.sh" "$vulkan" "$tools/ffmpeg"
export RAC2_PS5_SDL=$tools/sdl3

cmake -S "$root" -B "$root/build-ps5/title" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$root/tools/ps5/title/toolchain.cmake" -DRAC2_PS5_TITLE="$vulkan" -DRAC2_MOVIES=ON \
    -DAVCODEC_INCLUDE_DIR="$tools/ffmpeg/include" -DAVCODEC_LIBRARY="$tools/ffmpeg/lib/libavcodec.a" -DAVUTIL_LIBRARY="$tools/ffmpeg/lib/libavutil.a" \
    -DRAC2_DEVTOOLS=OFF -DRAC2_GEN_DIR="$gen" -DRAC_ENGINE_DIR="$engine" -DSDL3_DIR="$tools/sdl3/lib/cmake/SDL3"
cmake --build "$root/build-ps5/title" ${JOBS:+-j "$JOBS"} --target "$target"
python3 "$root/tools/ps5/title/package.py" "$vulkan" "$root/build-ps5/title/$target" "${APP:-$root/build-ps5/app}" "$root/assets/generated/mrp" ${APP:+--launcher}
