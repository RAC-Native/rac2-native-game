#!/usr/bin/env bash
# rac2-boot and the tests for the PS5, as payloads (docs/ps5.md):
#   tools/ps5/build.sh [the generated code's folder, build/gen unless given]
# The payload SDK goes in .toolchain/ps5 the first time (the engine's tools/ps5/setup-sdk.sh), SDL3 beside it; the build in
# build-ps5/. JOBS=<n>: the compile jobs (each may take 1 GB of memory).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
gen=${1:-$root/build/gen}
engine=${RAC_ENGINE_DIR:-$root/engine}
tools=$root/.toolchain/ps5
sdl_version=3.4.8

if [ -z "${LLVM_CONFIG:-}" ] && command -v brew >/dev/null && brew --prefix llvm@18 >/dev/null 2>&1; then
    export LLVM_CONFIG="$(brew --prefix llvm@18)/bin/llvm-config"
fi
[ -d "$gen" ] || { echo "no generated code in $gen: run ./setup.sh first" >&2; exit 1; }
[ -d "$tools/sdk" ] || "$engine/tools/ps5/setup-sdk.sh" "$tools/sdk"
export PS5_PAYLOAD_SDK=$tools/sdk
cmake=$PS5_PAYLOAD_SDK/bin/prospero-cmake

# (SDL3 with its dummy video and audio: rac2-boot has no window)
if [ ! -d "$tools/sdl3" ]; then
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    git clone -q --depth 1 -b "release-$sdl_version" https://github.com/libsdl-org/SDL "$work/src"
    "$cmake" -S "$work/src" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$tools/sdl3" \
        -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_UNIX_CONSOLE_BUILD=ON -DSDL_VULKAN=OFF -DSDL_OPENGL=OFF \
        -DSDL_OPENGLES=OFF -DSDL_CAMERA=OFF -DSDL_HIDAPI=OFF -DSDL_DBUS=OFF -DSDL_X11=OFF -DSDL_WAYLAND=OFF >/dev/null
    cmake --build "$work/build" --target install >/dev/null
fi

"$cmake" -S "$root" -B "$root/build-ps5" -G Ninja -DCMAKE_BUILD_TYPE=Release -DRAC2_MOVIES=OFF -DRAC2_DEVTOOLS=OFF \
    -DRAC2_GEN_DIR="$gen" -DRAC_ENGINE_DIR="$engine" -DSDL3_DIR="$tools/sdl3/lib/cmake/SDL3"
cmake --build "$root/build-ps5" ${JOBS:+-j "$JOBS"} --target rac2-boot rac2-runtime-tests rac2-mmi-tests
"$cmake" -S "$engine/tests/ps5" -B "$root/build-ps5/platform" -G Ninja >/dev/null
cmake --build "$root/build-ps5/platform" --target platform_smoke
echo "built: build-ps5/platform/platform_smoke, build-ps5/rac2-runtime-tests, build-ps5/rac2-mmi-tests, build-ps5/rac2-boot"
