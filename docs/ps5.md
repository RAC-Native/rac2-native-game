# The PS5 (branch `port/ps5`)

A port in progress, for a console that already runs homebrew. It uses the public
[ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk); nothing of Sony's SDK, no key and no game data is here.

## State

| Step | State |
| --- | --- |
| The engine's platform (`rac::platform`), the game's runtime and the tests compiled for the PS5 | done |
| `rac2-boot`, the game without a picture | compiled; **not yet run on a console** |
| Picture (Vulkan, Mesa's RADV for the PS5), sound, controller | to do |
| A title of its own (icon, `/data/homebrew`) and the movies (FFmpeg) | to do |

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

## What differs from the other systems

- The hand-written context switch only: the kernel's `ucontext_t` is not the one of the SDK's headers.
- `MADV_DONTNEED` keeps a page's bytes (Linux gives zeros): `memory_discard` maps the pages anew.
- No helper programs, no updater: the setup runs on the computer.
- libc++ 18: no `std::atomic_ref`, no `from_chars` for a `double`; a thread's own variable is aligned to 32 bytes at most.
- The programs link the SDK's start code (GPL-3.0-or-later): a PS5 build handed out is under that licence.

## The engine

The engine's part is on rac-engine's `port/ps5`, from v0.1.25, the release `engine/` is pinned to. The pin does not move
([Branches](branches.md)): check out `port/ps5` in `engine/`, or build with `RAC_ENGINE_DIR=<a rac-engine checkout>`.
