# rac2-native

A native port of **Ratchet & Clank: Going Commando** (PlayStation 2, 2003) in C++, for macOS first (Apple Silicon,
Vulkan through MoltenVK), then Linux and Windows.

The game's own code is ported to C++ function by function from the North American release (`SCUS-97268`, v1.01),
and each port is proved against the original code in an R5900 interpreter (the oracle), the method of
[rac1-native](https://github.com/daino-selvatico/rac1-native-game), whose hardware layer this project starts from.
It is not an emulator: no MIPS code runs while you play.

**Status:** the very beginning. The hardware layer builds and passes its host checks on macOS arm64; the disc is
read, its levels' code overlays found and loaded into Ghidra. Nothing of the game runs yet. See [Plan](docs/plan.md).

## Legal

This repository contains no game assets and none of the game's code. You need your own copy of the game as an ISO
image. *Ratchet & Clank* is a trademark of Sony Interactive Entertainment; this project is not affiliated with,
authorised or endorsed by Sony Interactive Entertainment or Insomniac Games.

## Build (macOS)

```sh
brew install cmake ninja molten-vk vulkan-loader vulkan-headers glslang shaderc sdl3 ffmpeg
cmake -S . -B build -G Ninja && cmake --build build
build/rac2-runtime-tests
build/rac2-extract iso/<your image>.iso identify
```

## Licence

MIT (`LICENSE`); third parties in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
