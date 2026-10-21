# A Linux build environment (Debian trixie, clang), for checking the Linux build; the game runs headless in it
# (rac2-boot; the GS on Mesa's lavapipe with RAC2_GPU_GS=1). From the repository's root:
#   docker build -t rac2-linux tools/linux
#   docker run --rm -v "$PWD":/src -v "$PWD/iso":/iso:ro -w /src rac2-linux bash -c '
#     export CC=clang CXX=clang++
#     cmake -S . -B build-linux -G Ninja && cmake --build build-linux
#     python3 tools/recomp/recomp.py /iso/<your image>.iso build-linux/gen
#     cmake -S . -B build-linux && cmake --build build-linux
#     build-linux/rac2-boot /iso/<your image>.iso --frames 3000'
FROM debian:trixie
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    clang lld cmake ninja-build python3 git ca-certificates \
    libvulkan-dev glslc libsdl3-dev libavcodec-dev mesa-vulkan-drivers vulkan-tools \
    && rm -rf /var/lib/apt/lists/*
