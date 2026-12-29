# The PS5 (branch `port/ps5`)

A port in progress, for a console that already runs homebrew. It uses the public
[ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk); nothing of Sony's SDK, no key and no game data is here.

## State

| Step | State |
| --- | --- |
| The engine's platform (`rac::platform`), the game's runtime and the tests compiled for the PS5 | done |
| `rac2-boot`, the game without a picture | runs (PS5 Pro, 14.40: the test app, 600 vsyncs) |
| The app: picture (Vulkan, Mesa's RADV for the PS5), sound, controller | played (PS5 Pro, 14.40) |
| The movies (FFmpeg) | played, as wide as the screen (`RAC2_MOVIE_FILL=0` in env.txt: their 4:3 shape) |

## Building

On macOS: `brew install cmake ninja llvm@18` (it has lld too). The game's code must have been translated from your disc already
(`./setup.sh`). Then:

```sh
tools/ps5/build.sh
```

The SDK is installed in `.toolchain/ps5`: release v0.50 with the start code of a later commit, which adds firmware 14.23, 14.40
and 14.42. `build-ps5/` holds what is built from your disc: do not share it.

## Trying it

With the console's ELF loader running (port 9021) and `socat` on the computer (`brew install socat`), one at a time, each before the next:

```sh
export PS5_HOST=<the console's address>
deploy=.toolchain/ps5/sdk/bin/prospero-deploy
$deploy build-ps5/platform/platform_smoke     # memory, fibers, threads, files: ends with PASS
$deploy build-ps5/rac2-runtime-tests          # the PS2's hardware layer
$deploy build-ps5/rac2-mmi-tests              # the EE's 128-bit operations
$deploy build-ps5/rac2-boot                   # the game, without a picture
```

`rac2-boot` reads its arguments from `/data/rac2-native/boot.args` (a payload is given none), a line each; `NAME=value` is an
environment variable. Copy your disc image to the console by FTP first:

```
/data/rac2-native/rac2.iso
--frames
600
```

The settings and the saves are in `/data/rac2-native` too (`RAC2_HOME=<dir>` to change it).

## The app

The game with its picture (Vulkan), sound and the DualSense, started from the home screen:

```sh
tools/ps5/title.sh     # Linux; build-ps5/app/PPSA99402/   (TITLE=tests: the tests above in one app instead)
```

For the launcher's app (rac-native-launcher's `ps5/README.md`), after `./setup.sh`, on any system with Docker:

```sh
python3 tools/setup.py --ps5 --out ~/Desktop            # build it; the console's files in ~/Desktop/PPSA99402
python3 tools/setup.py --ps5 --send 192.168.1.20        # or sent to the console by FTP: only what changed
```

The desktop launcher's *PS5* page runs the same two (`engine/tools/ps5/ps5_setup.py`, `--help`).

The app by itself, without the launcher: copy the folder `PPSA99402` to `/data/homebrew/` on the console (kstuff and ShadowMountPlus running), and your disc image into it
as `rac2.iso`. An app sees its own folder (`/app0`), not the rest of `/data`. In `data/`, or in the app's storage when the folder
cannot be written: the settings, the saves, the shaders' cache and the log, `game.txt` (the run before it: `game.prev.txt`; the
test app's is `results.txt`). A log that ends with `STOPPED in ...` tells the signal that stopped it. `data/env.txt`, a line
`NAME=value` each, sets the game's variables without another build (`RAC2_RENDERER=replica`, `RAC2_NO_AUDIO=1`).
The app has the code and the assets made from your disc: do not share it.

### In the launcher's app

rac-native-launcher's `ps5/` (branch `port/ps5`) makes an app that holds the launcher and the games, one tile for all:

```sh
APP=<rac-native-launcher>/dist/ps5/PPSA99402 tools/ps5/title.sh     # the game in it: games/rac2/rac2.bin and its assets
```

The launcher starts the game with `--launcher`: its data is then in `data/rac2/`, and the disc image's path in `launch.txt` there.
The touchpad and OPTIONS held for a second end the game, which becomes the launcher again (alone, the app closes).

How it is made: PS5_Vulkan's recipe ([PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan), GPL-3.0-or-later, fetched, not copied
here) makes the fake-signed program that homebrew loaders start, so it runs only on a console that already runs homebrew. The
Vulkan driver is RADV, from the same author's Mesa, linked in: there is no loader, so `tools/ps5/title/vk_calls.py` makes the
functions the renderer calls by name. SDL3's drivers for the display, the sound and the pad are in `tools/ps5/title/sdl`.
`tools/ps5/title/link.sh` refuses a program that names a function no module of an app gives.

## What differs from the other systems

- The hand-written context switch only: the kernel's `ucontext_t` is not the one of the SDK's headers.
- `MADV_DONTNEED` keeps a page's bytes (Linux gives zeros): `memory_discard` maps the pages anew.
- No helper programs, no updater: the setup runs on the computer.
- libc++ 18: no `std::atomic_ref`, no `from_chars` for a `double`; a thread's own variable is aligned to 32 bytes at most.
- The programs link the SDK's start code (GPL-3.0-or-later): a PS5 build handed out is under that licence.

## The engine

The engine's part is on rac-engine's `port/ps5`, from v0.1.25, the release `engine/` is pinned to. The pin does not move
([Branches](branches.md)): check out `port/ps5` in `engine/`, or build with `RAC_ENGINE_DIR=<a rac-engine checkout>`.
