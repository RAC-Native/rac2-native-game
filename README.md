# rac2-native

A native port of **Ratchet & Clank: Going Commando** (PlayStation 2, 2003) in C++, for Windows and Linux first, with later
support restarted for MacOS (Apple Silicon, Metal), then Linux and Windows (Vulkan).

At setup, a static recompiler translates the game's code from your own disc into C++: the resident code, the
front end, all 27 level overlays, and the VU micro programs. The North American release is the one supported
(`SCUS-97268`, v1.01). The PS2's hardware is replaced at a high level, and the GS draws on the GPU (Metal on macOS,
Vulkan elsewhere). It is not an
emulator: the game's code runs as native code. The hardware layer comes from
[rac1-native](https://github.com/daino-selvatico/rac1-native-game). Hand ports of single functions, proved against
the original code in an R5900 interpreter (the oracle), can replace generated functions one at a time.

**Status (Current):** the game is playable from start to end on Windows arm64/Clang and not yet fully playtested on Linux
arm64. The game can be played naturally or from the boot to every level via debug tools, with audio and the FMV movies, at 1x
to 4x resolution. The game runs on the MRP (Modern Rendering Pipeline) established by RAC1-Native with some notable bugs.

**Status (Old):** the game is playable on macOS arm64, from the boot to every level, with audio and the FMV movies, at 1x
to 4x resolution. Linux (arm64 and x86-64) builds and runs headless; the window on Linux is not tested yet. See
[Plan](docs/plan.md).

## Legal

This repository contains no game assets and none of the game's code. You need your own copy of the game as an ISO
image. *Ratchet & Clank* is a trademark of Sony Interactive Entertainment; this project is not affiliated with,
authorised or endorsed by Sony Interactive Entertainment or Insomniac Games.

## Setup

One command checks your system (and says what to install), checks your disc, translates the game's code from it and
builds the game: **`./setup.sh --iso <your image>.iso`** on macOS and Linux, **`setup.cmd`** on Windows (double-click
it: it prepares its own tools in `.toolchain\`, a private MSYS2), then `play.cmd` to play. Re-run it after a
`git pull`, or let it update the game: `./setup.sh --update` (`setup.cmd --update`). See [Setup](docs/setup.md). The steps by hand follow.

## Build (macOS)

```sh
brew install cmake ninja sdl3 ffmpeg
cmake -S . -B build -G Ninja && cmake --build build      # the tools and the runtime
build/rac2-extract iso/<your image>.iso identify          # checks the disc
python3 tools/recomp/recomp.py iso/<your image>.iso build/gen   # the game's code, from your disc
cmake -S . -B build && cmake --build build                # links the game into rac2-native
build/rac2-native iso/<your image>.iso
```

The setup needs nothing but the disc: the VU micro programs are rebuilt from it too (`tools/codegen/vu`). The
recompiled code stays in `build/gen`; do not share it.

How long it takes, on an M3 Max: the recompiler runs on every core in about 30 s (`RAC2_RECOMP_JOBS=<n>` limits it),
then the build compiles about 700 MB of generated C++ in about 4 minutes. From a fresh clone, the whole setup takes
about 5 minutes. A rebuild after a change
compiles only the files that changed. To build only the game, use `cmake --build build --target rac2-native`.
`rac2-boot` is the headless test runner.

FFmpeg's libavcodec decodes the FMV movies. Configure with `-DRAC2_MOVIES=OFF` to build without it; the movies are
then skipped. In the game, START skips a movie.

On macOS the game draws through Metal, with shaders written in Metal's language (`src/render/metal/shaders`, compiled
when the game starts); nothing of Vulkan is built there. Linux and Windows draw through Vulkan (`src/render/vk`, GLSL
shaders compiled by glslc).

F1 shows the overlay (the frame rate, the settings), F2 (or R3) the debug tools: the profiler, where each thread's and
the GPU's time goes ([Profiler](docs/profiler.md)), the game held or stepped vsync by vsync, the hero, the bolts, the
levels' warp, the unlocks, the renderer's switches and layers ([src/_devtools](src/_devtools/README.md)).

## Build (Linux)

The same steps, with these packages (Debian/Ubuntu). It has been tested on arm64 and x86-64 from a bare Debian trixie
container (headless: `rac2-boot`): the whole setup takes about 11 minutes on 6 arm64 cores (`cmake --build build -j
6`; give each compile job about 1 GB of memory), and the frames match the Mac's. `tools/linux/Dockerfile` provides
that container (`docker build --platform linux/amd64 ...` for x86-64).

```sh
sudo apt install git clang lld cmake ninja-build python3 libvulkan-dev glslc libsdl3-dev libavcodec-dev mesa-vulkan-drivers
```

### Steam Deck (not tested yet)

SteamOS's system is read-only; build in a Debian container with distrobox (part of SteamOS), from the Desktop mode's
terminal. The container shares the screen, the GPU (Mesa's RADV) and the gamepad.

```sh
distrobox create -i debian:trixie -n rac2 && distrobox enter rac2
sudo apt install git clang lld cmake ninja-build python3 libvulkan-dev glslc libsdl3-dev libavcodec-dev mesa-vulkan-drivers
export CC=clang CXX=clang++
# then the build steps above (cmake --build build -j 4: the Deck has 4 cores and 16 GB)
```

From the Game mode: add a non-Steam game whose command is `distrobox enter rac2 -- <path>/build/rac2-native <path>/<your
image>.iso`.

## Licence

MIT (`LICENSE`); third parties in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
