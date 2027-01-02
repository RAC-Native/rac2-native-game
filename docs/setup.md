# Setup

From a fresh clone and your own disc image to the game, with one command: **`./setup.sh`** on macOS and Linux,
**`setup.cmd`** on Windows. Both run `tools/setup.py`, which:

1. checks the system and says what to install (with the command to run);
2. checks your disc image (and remembers its path in `assets/iso-path.txt`);
3. translates the game's code from your disc into C++ (`tools/recomp/recomp.py` into `build/gen/`), with the functions the
   levels repeat written once (`engine/tools/codegen/fold_images.py`: 52 MB of source for 719);
4. builds the game (`build/rac2-native`);
5. writes the new renderer's assets from your disc (`build/rac2-extract <image> export assets/generated/mrp`), then prepares the
   [mods](mods.md) in `mods/`, if there are any (one that fails does not stop the setup);
6. offers to start the game.

It can be run again at any time (after a `git pull`, say): the build only recompiles what changed, and the code is
translated again only when the disc or the recompiler's sources (`tools/recomp/`, `tools/codegen/`, `tools/disc/`, the engine's `fold_images.py`)
changed since it last ran. The record is `assets/setup-state.json`. Nothing it makes goes into the repository (the
`tools/git-hooks/pre-commit` hook refuses it: `git config core.hooksPath tools/git-hooks` once per clone).

## What you need

### Your game disc, as an ISO image

*Ratchet & Clank: Going Commando*, the North American disc (`SCUS-97268`, v1.01), as a plain `.iso` dump (not
`.chd`, `.cso` or `.bin`/`.cue`). The European and Japanese discs are recognised but not supported yet to play; they can
give the game their voices (below).

### Other discs, for their voices (optional)

The North American disc speaks English only. The European disc (`SCES-51607`) adds French, German, Spanish and Italian
voices, the Japanese one (`SCPS-15056`) Japanese voices: Options > Language > Voice ([Language](languages.md)). Give them
to the setup with `--data-disc <image>` (once per disc), or put them beside your game's image or in `assets/iso/`: the
game finds them there by itself. The texts in the five European languages are on the North American disc already.

### The tools and libraries

| | macOS | Debian / Ubuntu | Fedora | Arch |
|---|---|---|---|---|
| build | `cmake ninja` (Homebrew), Apple's clang | `cmake ninja-build clang lld pkg-config` | `cmake ninja-build clang lld pkgconf-pkg-config` | `cmake ninja clang lld pkgconf` |
| Vulkan | (none: Metal draws) | `libvulkan-dev` | `vulkan-loader-devel vulkan-headers` | `vulkan-icd-loader vulkan-headers` |
| shaders | (none: Metal compiles them when the game starts) | `glslc` | `glslc` | `shaderc` |
| window, sound, gamepads | `sdl3` | `libsdl3-dev` | `SDL3-devel` | `sdl3` |
| movies (optional) | `ffmpeg` | `libavcodec-dev` | `libavcodec-free-devel` | `ffmpeg` |
| Vulkan driver | (none: Metal is the system's) | `mesa-vulkan-drivers` (or the GPU vendor's) | `mesa-vulkan-drivers` | your GPU's (`vulkan-radeon`, `vulkan-intel`, NVIDIA's) |

The setup lists what is missing and prints the command that installs it (on Linux it offers to run it; on macOS it
runs `brew install` when you agree). Python 3.8 or newer runs the setup. SDL3 is in Debian trixie and Ubuntu 25.04 or
newer, not in Ubuntu 24.04. Without FFmpeg the game is built without the movies (`-DRAC2_MOVIES=OFF`).

## Step by step

```sh
git clone https://github.com/RAC-Native/rac2-native-game.git && cd rac2-native-game
./setup.sh --iso ~/Games/going-commando.iso
```

Then, to play: `./build/rac2-native <your image>.iso` (the setup prints the line, and offers to start it).

How long it takes: about 5 minutes on an M3 Max, about 11 on 6 arm64 cores (README.md). The build uses one compile
job per core, but no more than one per GB of free memory (the generated code's largest files need about that).

### All the options

| | |
|---|---|
| `--iso <path>` | your disc image (the first time; later runs use the one remembered, or `RAC2_ISO`) |
| `--data-disc <path>` | the European or Japanese disc, for its voices (kept in `assets/data-discs.txt`; again for the other) |
| `--force` | translate the game's code again, even if it is up to date |
| `-j N` | parallel jobs (the recompiler and the build) |
| `--no-build` | skip the build |
| `--mods` | only prepare the mods in `mods/` for the game already built ([Mods](mods.md)) |
| `--play` / `--no-play` | start the game at the end without asking / do not offer to |
| `--check` | change nothing: print what a setup would redo now; exit status 10 when that is something |
| `--update` | update to the latest version, then set it up (below) |
| `--channel stable` / `development` | with `--update`: the latest release, or the latest commits on `main`; kept for the next updates |

The logs of the last run are in `build/setup-recomp.log` and `build/setup-build.log`.

## Updating

**`./setup.sh --update`** (Windows: **`setup.cmd --update`**) brings the game to the latest version and sets it up:

1. The new sources: in a git clone, `git fetch`, then the release's tag checked out, or `dev` fast-forwarded on the
   development channel (from `main` or a release, the clone switches to `dev`). A clone with local changes or commits of its own is never overwritten (the update stops), and
   a clone on another branch is left as it is. Without git (a zip download, or a clone git cannot read: Git not
   installed on Windows, "dubious ownership"), GitHub's source zip is downloaded and unpacked over the folder instead:
   it leaves `assets/`, `build/`, `.git/`, `.toolchain/` and every file of yours alone, removes only the files the
   previous archive brought, and asks first when one of its files was edited.
2. The setup of the new sources, in a new process (the new `tools/setup.py`): the code translated again when the
   recompiler changed, then the build.
3. If that fails, the previous sources and `build/rac2-native` are put back (the next setup then translates the code
   again, as `build/gen/` may hold the new version's).

The channel is `stable` (the latest release) unless `--channel development` was given once; while there is no
release, the update takes `main`. No GitHub login is needed; when GitHub limits requests without one, the update
uses the GitHub CLI's login (`gh auth login`) or a token in `GH_TOKEN`, if there is one.

## The `dev` branch: the engine submodule

The released game (`main`) needs nothing more than the steps above. The branch `dev` (the work toward the shared
engine, [RAC2 Native](native.md); `native/1.0` until 2026-12-19) also builds `engine/`, the git submodule
[rac-engine](https://github.com/RAC-Native/rac-engine), at the engine release the branch names (a tag `vX.Y.Z`, also in
`RAC_GAME_ENGINE_VERSION`: [Branches](branches.md)). Two things follow:

- **Use git, not a zip.** GitHub's "Download ZIP" (and the update's zip, above) does not contain the submodule: `engine/`
  is left empty, or keeps whatever engine was copied there before.

  ```sh
  git clone -b dev --recurse-submodules https://github.com/RAC-Native/rac2-native-game.git
  ```

- **After every `git pull`, update the submodule too**, because the branch moves to newer engine releases often:

  ```sh
  git submodule update --init
  git submodule status    # no "+" or "-" before engine: engine/ is at the commit the branch names
  ```

**From a zip, the setup fetches the engine itself**: the zip carries the commit it was made from
(`tools/source-commit.txt`); in a folder without git the setup asks GitHub which engine commit that one pins and downloads
that engine into `engine/` (an engine already there is moved to `build/engine-previous/` first). The folder can have any
name. No GitHub login is needed. A git clone is still the better way.

**The symptom of a wrong engine:** the configure step stops with
`rac-engine: RAC_GAME_MODULES names 'gs'; the modules are: ...` (or another module name). The game asks for an engine
module that the engine in `engine/` does not have yet: that `engine/` is an older or another branch's engine, not the
one `dev` names. The two commands above fix it; then run the setup again
([issue #33](https://github.com/RAC-Native/rac2-native-game/issues/33)).

## On Windows

The Windows build is made with **clang** from **MSYS2** (its CLANG64 environment), not with Visual Studio's compiler.
The game has been played on Windows by its playtesters (0.1.0); the setup's scripts are tested there less than on Linux.

1. Get the repository and **double-click `setup.cmd`** in its folder (or drop your disc image on it, or run
   `setup.cmd --iso "C:\Users\you\Games\going-commando.iso"`).

   Nothing needs to be installed first. The first time, the setup downloads the tools that build the game (about
   1 GB, a few minutes): a private copy of [MSYS2](https://www.msys2.org) in the repository's `.toolchain\` folder,
   with Python, clang, CMake, Ninja, SDL3, the Vulkan headers and loader, glslc, SPIRV-Cross, DXC (for
   [DirectX 12](d3d12.md)) and FFmpeg
   (`tools\windows\toolchain.ps1`, the same as rac1-native's). Nothing is installed elsewhere: deleting
   `.toolchain\` removes it. Then `tools/setup.py` runs, with the same steps as on Linux, and the result is
   `build\rac2-native.exe`, with the DLLs it needs copied beside it.

   With your own MSYS2, the setup can also run from its **CLANG64** shell (`./setup.sh`, or `setup.cmd`): it then
   uses that shell's tools and tells you which packages to install.

2. **Play**: double-click **`play.cmd`**: it starts the game with the disc image the setup was given. It first checks
   that the setup is up to date (`tools/setup.py --check`): after a new version, or when a setup did not finish, a
   window offers to run the setup again (**Run the setup**) or to start the game as it is (**Play anyway**).

The settings, the controls and the memory card are in `%APPDATA%\rac2-native\` (instead of
`~/.local/share/rac2-native/` on Linux, `~/Library/Application Support/rac2-native/` on macOS). The Vulkan driver is the GPU's own (its Windows driver).

## The graphics card

On a machine with two GPUs (a laptop's integrated one and a discrete or external card) the game draws on the discrete one.
Options > Display > GPU chooses another, from the next start; `RAC2_GPU=<part of its name>` (`RAC2_GPU=890m`,
`RAC2_GPU=4070`) does it for one run. The log's `[gpu]` lines say which card was used and why (docs/graphics.md "GPU").

## Your saves

The memory card is a folder, as in rac1-native and rac3-native: `~/.local/share/rac2-native/memcard`
(`%APPDATA%\rac2-native\memcard` on Windows, `~/Library/Application Support/rac2-native/memcard` on macOS). The
game's own folder on it is `BASCUS-97268RATCHET`. Every save is written beside the old one and renamed over it.
Releases before the engine's memory card kept the saves in the game folder's `saves/mc0`: the first run copies them
to the card (when the card has no `BASCUS-97268RATCHET` yet) and leaves the old folder as it was. `RAC2_SAVE_DIR`
(the card is then `$RAC2_SAVE_DIR/mc0`) or `RAC2_MEMCARD_DIR` (the card itself) choose another place.

## Your PS2 saves

The saves of the PS2 game go to and from the port with three commands. `<card>` is a memory card image (`.ps2`), one of PCSX2's
folder memory cards, or a plain folder with the `BASCUS-97268RATCHET` folder in it. Close the game and the emulator first.

```bash
./build/rac2-native --save-list <card>      # what is on it
./build/rac2-native --save-import <card>    # its saves to the port
./build/rac2-native --save-export <card>    # the port's saves to it (a .ps2 file that does not exist is made)
```

The game's save folder moves whole, with every slot in it. One already there is replaced only with `--force`, and the old one
is kept (`memcard-backup` beside the port's `memcard`). Only the North American disc's saves are imported; the other
regions' are listed. The commands are the engine's ([engine/docs/ps2-card.md](../engine/docs/ps2-card.md)).

## Ratchet & Clank 1's saves

Going Commando looks for Ratchet & Clank saves when the special vendor's window opens (the second vendor of level 4), and gives the
Bomb Glove, the Walloper, the Decoy Glove, the Visibomb Gun and the Tesla Claw at no cost, each one that a save of it owns (any slot,
American, European or Japanese disc); without one they are sold at their full price. It does not remember the saves: they must still be
there when the weapon is taken. The game finds rac1-native's saves by itself in rac1-native's own place (`~/.local/share/rac1-native/memcard`,
`%APPDATA%\rac1-native\memcard` on Windows, or `$RAC1_MEMCARD_DIR`). Saves kept elsewhere (an older
rac1-native's `saves` folder, a copy of a PS2 card's `BASCUS-97199RATCHET` folder) are given with a line in
`settings.ini`: `rc1_saves=<the folder>` (the folder holding `BASCUS-97199RATCHET`, or the game folder holding
`saves`; `RAC2_RC1_SAVES` does the same for one run). They are only read, never written; a damaged one is passed over.
`earlier_saves=0` in the same file turns the search off.

## By hand

The steps the setup runs, for macOS and Linux (README.md):

```sh
cmake -S . -B build -G Ninja && cmake --build build      # the tools and the runtime
build/rac2-extract <your image>.iso identify             # checks the disc
python3 tools/recomp/recomp.py <your image>.iso build/gen   # the game's code, from your disc
cmake -S . -B build && cmake --build build                # links the game into rac2-native
build/rac2-extract <your image>.iso export assets/generated/mrp   # the new renderer's assets
```

Without the setup the levels' code is as `recomp.py` writes it, each level with its own copy of every function: it runs the
same, with about 700 MB of C++ to compile and a program four times the size.
