# rac2-native

A native port of **Ratchet & Clank: Going Commando** (PlayStation 2, 2003) in C++, for macOS first (Apple Silicon,
Vulkan through MoltenVK), then Linux and Windows.

At setup, a static recompiler translates the game's code from your own disc into C++: the resident code, the
front end, all 27 level overlays, and the VU micro programs. The North American release is the one supported
(`SCUS-97268`, v1.01). The PS2's hardware is replaced at a high level, and the GS draws through Vulkan. It is not an
emulator: the game's code runs as native code. The hardware layer comes from
[rac1-native](https://github.com/daino-selvatico/rac1-native-game). Hand ports of single functions, proved against
the original code in an R5900 interpreter (the oracle), can replace generated functions one at a time.

**Status:** the game is playable on macOS arm64, from the boot to every level, with audio and the FMV movies, at 1x
to 4x resolution. Linux arm64 builds and runs. See [Plan](docs/plan.md).

## Legal

This repository contains no game assets and none of the game's code. You need your own copy of the game as an ISO
image. *Ratchet & Clank* is a trademark of Sony Interactive Entertainment; this project is not affiliated with,
authorised or endorsed by Sony Interactive Entertainment or Insomniac Games.

## Build (macOS)

```sh
brew install cmake ninja molten-vk vulkan-loader vulkan-headers glslang shaderc sdl3 ffmpeg
cmake -S . -B build -G Ninja && cmake --build build      # the tools and the runtime
build/rac2-extract iso/<your image>.iso identify          # checks the disc
python3 tools/recomp/recomp.py iso/<your image>.iso build/gen   # the game's code, from your disc
cmake -S . -B build && cmake --build build                # links the game into rac2-native
build/rac2-native iso/<your image>.iso
```

The recompiled code stays in `build/gen`; do not share it. The setup takes a few minutes and needs nothing but the disc:
the VU micro programs are rebuilt from it too (`tools/codegen/vu`). FFmpeg's libavcodec decodes the movies
(`-DRAC2_MOVIES=OFF` builds without it, and the movies are then skipped).

## Build (Linux)

The same steps, with these packages (Debian/Ubuntu); tested on arm64 so far. `tools/linux/Dockerfile` is that
environment in a container.

```sh
sudo apt install clang lld cmake ninja-build python3 libvulkan-dev glslc libsdl3-dev libavcodec-dev mesa-vulkan-drivers
```

## Licence

MIT (`LICENSE`); third parties in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
