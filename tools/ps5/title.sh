#!/usr/bin/env bash
# The PS5 test app, a folder for /data/homebrew (docs/ps5.md):
#   tools/ps5/title.sh [the generated code's folder, build/gen unless given]
# Linux (or a Linux machine on a Mac), with clang, lld and llvm-config of LLVM 18, cmake, ninja, git, curl, wget, unzip, make.
# The tools that make a console's program are PS5_Vulkan's and its payload SDK's (GPL-3.0-or-later), fetched at the pinned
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
sdl_version=3.4.8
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

if [ ! -d "$tools/sdl3" ]; then
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    git clone -q --depth 1 -b "release-$sdl_version" https://github.com/libsdl-org/SDL "$work/src"
    "$sdk/bin/prospero-cmake" -S "$work/src" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$tools/sdl3" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_UNIX_CONSOLE_BUILD=ON \
        -DSDL_VULKAN=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_CAMERA=OFF -DSDL_HIDAPI=OFF -DSDL_DBUS=OFF -DSDL_X11=OFF \
        -DSDL_WAYLAND=OFF >/dev/null
    cmake --build "$work/build" --target install >/dev/null
fi

cmake -S "$root" -B "$root/build-ps5/title" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$root/tools/ps5/title/toolchain.cmake" -DRAC2_PS5_TITLE="$vulkan" -DRAC2_MOVIES=OFF \
    -DRAC2_DEVTOOLS=OFF -DRAC2_GEN_DIR="$gen" -DRAC_ENGINE_DIR="$engine" -DSDL3_DIR="$tools/sdl3/lib/cmake/SDL3"
cmake --build "$root/build-ps5/title" ${JOBS:+-j "$JOBS"} --target rac2-title
python3 "$root/tools/ps5/title/package.py" "$vulkan" "$root/build-ps5/title/rac2-title" "$root/build-ps5/app"
