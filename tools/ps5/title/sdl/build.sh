#!/usr/bin/env bash
# SDL3 for a PS5 title, with the drivers beside this script: build.sh <the payload SDK> <PS5_Vulkan> <install folder>
set -euo pipefail
sdk=$1 vulkan=$2 out=$3
here=$(cd "$(dirname "$0")" && pwd)
version=3.4.8
export PS5_PAYLOAD_SDK=$sdk
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
git -c advice.detachedHead=false clone -q --depth 1 -b "release-$version" https://github.com/libsdl-org/SDL "$work/src"
# (SDL's virtual gamepads, which the pad's driver makes, are offered with its HIDAPI only, which a title cannot have)
sed -i.orig 's/\(dep_option(SDL_VIRTUAL_JOYSTICK .* ON \)SDL_HIDAPI OFF)/\1"TRUE" OFF)/' "$work/src/CMakeLists.txt"
! cmp -s "$work/src/CMakeLists.txt" "$work/src/CMakeLists.txt.orig" || { echo "SDL $version: no virtual gamepad option" >&2; exit 1; }
"$sdk/bin/prospero-cmake" -S "$work/src" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$work/install" \
    -DCMAKE_C_FLAGS="-DSDL_VIDEO_DRIVER_PRIVATE=1 -DSDL_AUDIO_DRIVER_PRIVATE=1" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF \
    -DSDL_UNIX_CONSOLE_BUILD=ON -DSDL_VULKAN=ON -DSDL_RENDER_VULKAN=OFF -DSDL_GPU=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF \
    -DSDL_CAMERA=OFF -DSDL_HIDAPI=OFF -DSDL_VIRTUAL_JOYSTICK=ON -DSDL_DBUS=OFF -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF \
    -DSDL_OFFSCREEN=OFF -DSDL_DUMMYVIDEO=OFF -DSDL_OSS=OFF -DSDL_SNDIO=OFF >"$work/log" 2>&1 || { tail -20 "$work/log" >&2; exit 1; }
cmake --build "$work/build" --target install >"$work/log" 2>&1 || { grep -E 'error' "$work/log" | head -20 >&2; exit 1; }
grep -q 'define SDL_JOYSTICK_VIRTUAL' "$work"/build/include-config-*/build_config/SDL_build_config.h || { echo "SDL $version: built without virtual gamepads" >&2; exit 1; }
for f in ps5_video ps5_audio ps5_pad; do
    PS5_PAYLOAD_SDK=$sdk PS5_CLANG=${PS5_CLANG:-$("${LLVM_CONFIG:-llvm-config}" --bindir)/clang} sh "$vulkan/tooling/prospero-clang18" -std=gnu11 -O2 -Wall \
        -Wno-unused-parameter -DSDL_VIDEO_DRIVER_PRIVATE=1 -DSDL_AUDIO_DRIVER_PRIVATE=1 -DUSING_GENERATED_CONFIG_H -fPIC \
        -I"$(echo "$work"/build/include-config-*/build_config)" -I"$work/src/include/build_config" -I"$work/src/include" -I"$work/src/src" \
        -I"$work/src/src/video/khronos" -c "$here/$f.c" -o "$work/$f.o"
done
"$sdk/bin/prospero-ar" rcs "$work/install/lib/libps5sdl.a" "$work"/ps5_*.o
rm -rf "$out"
mkdir -p "$(dirname "$out")"
mv "$work/install" "$out"
