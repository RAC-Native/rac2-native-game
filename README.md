# rac2-native

A native port of **Ratchet & Clank: Going Commando** (PlayStation 2, 2003) in C++, for Windows and Linux (Vulkan) and
macOS (Apple Silicon, Metal).

At setup, a static recompiler translates the game's code from your own disc into C++: the resident code, the
front end, all 27 level overlays, and the VU micro programs. The North American release is the one supported
(`SCUS-97268`, v1.01). The PS2's hardware is replaced at a high level, and the GS draws on the GPU (Metal on macOS,
Vulkan elsewhere). It is not an
emulator: the game's code runs as native code. The hardware layer comes from
[rac1-native](https://github.com/RAC-Native/rac1-native-game). Hand ports of single functions, proved against
the original code in an R5900 interpreter (the oracle), can replace generated functions one at a time.

**Status (0.2.0):** the game is playable from start to end, with audio and the FMV movies, on the shared engine of
the native ports, [rac-engine](https://github.com/RAC-Native/rac-engine) (the submodule `engine/`, pinned to an engine
release), with HD menus, the Modern control style and saves on the engine's memory card. It is tested on
Linux (x86-64); Windows (Clang) and macOS (arm64) are built for every change, and 0.1.0 was playtested on Windows. What
changed is in the [Changelog](CHANGELOG.md); the known issues are in the
[issues](https://github.com/RAC-Native/rac2-native-game/issues). See [Plan](docs/plan.md).

**Get it with git, not a zip** (`git clone --recursive`), and run `git submodule update --init` after each pull
([Setup](docs/setup.md#the-dev-branch-the-engine-submodule)); a zip still works, as the setup then fetches the engine
its sources pin. The released game is on `main`, the work in progress on `dev` ([Branches](docs/branches.md)). The
easiest way to install and update it is the [RAC Native Launcher](https://github.com/RAC-Native/rac-native-launcher).

## Legal

This repository contains no game assets and no code or data copied from the game: the game's code is translated from
your own disc on your machine, and the few functions ported by hand are reimplementations. You need your own copy of the game as an ISO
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
build/rac2-extract iso/<your image>.iso export assets/generated/mrp   # the new renderer's assets
build/rac2-native iso/<your image>.iso
```

The setup needs nothing but the disc: the VU micro programs are rebuilt from it too (`tools/codegen/vu`). The
recompiled code stays in `build/gen`; do not share it.

How long it takes, on an M3 Max: the recompiler runs on every core in about 30 s (`RAC2_RECOMP_JOBS=<n>` limits it),
then the setup writes the functions the levels repeat once (one process, 1.2 GB of memory; 2.6 minutes on a Ryzen AI 9 HX 470),
which leaves about 90 MB of C++ to compile instead of 700. A rebuild after a change compiles only the files that changed. To build only the game, use `cmake --build build --target rac2-native`.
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

## If the game crashes

A window says so and gives the path of a report: a text file in the `crash-reports` folder beside your saves. Attach it to an
[issue](https://github.com/RAC-Native/rac2-native-game/issues) and say what you were doing. It holds the versions, your graphics
card and driver, the level and where in the code the game stopped; your user name is taken out, and nothing is ever sent.

## How we use AI

RAC Native is a fan project led by people and built with heavy use of AI coding tools, mainly Claude. AI writes much of the code. We decide what to build, set the direction and playtest the games. The code is public, so you can judge it for yourself.

## Licence

MIT (`LICENSE`, RAC-Native contributors, see [CREDITS.md](CREDITS.md)); third parties in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
