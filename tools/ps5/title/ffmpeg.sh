#!/usr/bin/env bash
# FFmpeg's MPEG-2 decoder (LGPL-2.1-or-later) for the games' movies on the PS5, in <dir>: ffmpeg.sh <PS5_Vulkan> <dir>. C alone.
set -euo pipefail
version=n7.1.1
sha256=f117507dc501f2a6c11f9241d8d0c3213846cfad91764361af37befd6b6c523d
export PS5_PAYLOAD_SDK=$1/.deps/native/ps5-payload-sdk
export LLVM_CONFIG=${LLVM_CONFIG:-$(command -v llvm-config-18 || command -v llvm-config)}
tools=$PS5_PAYLOAD_SDK/bin
mkdir -p "$2"
out=$(cd "$2" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
curl -fsSL -o "$work/ffmpeg.tgz" "https://github.com/FFmpeg/FFmpeg/archive/refs/tags/$version.tar.gz"
echo "$sha256  $work/ffmpeg.tgz" | sha256sum -c - >/dev/null
tar xzf "$work/ffmpeg.tgz" -C "$work"
cd "$work/FFmpeg-$version"
./configure --prefix="$out" --enable-cross-compile --arch=x86_64 --target-os=freebsd --cc="$tools/prospero-clang" --ar="$tools/prospero-ar" \
    --ranlib=true --nm="$tools/prospero-nm" --strip=true --disable-everything --disable-programs --disable-doc --disable-network \
    --disable-avformat --disable-avdevice --disable-avfilter --disable-swscale --disable-swresample --disable-postproc --disable-x86asm \
    --disable-inline-asm --disable-autodetect --disable-debug --enable-pic --enable-static --disable-shared \
    --enable-decoder=mpeg2video,mpeg1video --enable-parser=mpegvideo --extra-cflags="-O2 -march=znver2" >"$work/log" 2>&1 || { tail -20 "$work/log" >&2; exit 1; }
make -j"${JOBS:-4}" >"$work/log" 2>&1 || { grep -E 'error' "$work/log" >&2; exit 1; }
make install >/dev/null 2>&1
