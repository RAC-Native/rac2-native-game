# Changelog

What changed in each release. Releases are source only: you build the game with `./setup.sh` (`setup.cmd` on Windows)
from your own disc (the North American `SCUS-97268`, v1.01). Issue numbers refer to this repository's issues. The
engine's own changes are in [engine/CHANGELOG.md](engine/CHANGELOG.md).

## 0.2.3

A fix for the freeze in Joba's arena.

- **Joba's arena no longer freezes** (#118, and very likely #132). With the American disc, one of the announcer's remarks, on a streak
  of kills, is not on the disc in the form the game can play. The game asked for it again without end: the sound effects and the voices
  went, and the game stopped or stayed on a black screen after the last round. That remark is now half a second of silence and
  the game goes on, as on the PS2.
- **The Insomniac Museum's messages no longer stop the sound** (#42). The same kind of line: the second time you heard a certain
  developer, every message after it stayed silent.
- Nothing else changes: the same game. The engine is v0.1.35, which is v0.1.30 with this fix. Your saves and settings are kept.

## 0.2.2

A build fix for recent compilers.

- **The game builds with Clang 23** too (Arch Linux and other systems that already have it). The setup stopped in
  `engine/src/rac/gs_gpu/gs_core.cpp` with "use of undeclared identifier 'LONG_MAX'" (rac-native-launcher #37): a header that
  older compilers brought along by themselves is now named.
- Nothing else changes: the same game. The engine is v0.1.30, which is v0.1.25 with that one line. If 0.2.1 already runs for
  you, this version brings nothing new.

## 0.2.1

A Windows fix.

- **Windows: the game no longer closes at its start when its DLLs are missing.** The game needs about 80 DLLs beside its
  program, copied there after the build. When that copy failed once (an antivirus holding a file, for example), nothing copied
  them again: the game closed at once with error 0xC0000135, without a log, and the setup still said everything was fine.
  Every setup now copies them again and checks that none is missing, also when the game is built already; when one cannot
  be put in place, the setup stops and says which file and why (rac1-native-game #251). An install with this problem is
  fixed by updating to 0.2.1 from the launcher, or by running `setup.cmd` again; saves and settings are kept.
- Nothing else changes: the same engine (v0.1.25) and the same game.

## 0.2.0

Going Commando now runs on the shared engine of the native ports, [rac-engine](https://github.com/RAC-Native/rac-engine),
like rac1-native and rac3-native: the hardware layer, the GS, sound and movies, the memory card, the menus' mouse and the
control styles are the engine's, and the game's code is translated from your disc as before.

### Menus
- HD menus (on by default, the original look in Options): the title, pause, inventory and memory card screens drawn at
  the window's resolution over the paused scene, with sharp type and PlayStation button prompts.
- Exit to Desktop on the title screen and in the pause menu, with Yes and No asked explicitly.
- The mouse in the menus (Controls > Mouse > Mouse in Menus turns it off).
- Pause on Focus Loss (Off by default): the game pauses while its window is in the background.
- The Options in sections, the same in the title menu and in the pause menu.

### Controls
- The Modern control style: L2 aims over the shoulder, R2 fires, the shots go to the reticle, with Aim Height, small
  planets and magnet surfaces handled, and Square swinging the wrench while aiming (#40, #45).
- The Lock-Strafe Mode, and Lock-On (L2 + R2) on a single key or button (#30).
- Direct mouse: the mouse turns the camera by its angle, as in rac1-native.
- Next and previous weapon on the mouse wheel (it can be bound), a Controller row to choose the gamepad, Quick Select
  Rings with two more rings of eight.
- Vibration: Off, Low or High.

### Gameplay options
- Options > Advanced: Skip Cutscenes (Original or Always), Fades (Original or Fast), Buy All Ammo.

### Saves
- Saves on the engine's memory card, in the data folder's `memcard` (as RAC1, RAC3 and Deadlocked). The 0.1.0 saves
  in `saves/mc0` are copied there once, and they stay where they were.
- A save is written beside the old one and replaces it only once complete: a save that fails no longer damages the
  previous one.

### Graphics and speed
- The levels' code is written once for what the 27 levels repeat: the program is a quarter of the size, and the build
  much shorter.
- No more plants or mobys missing at 32:9, no level whose memory grows without end, no Vulkan device lost on NVIDIA from
  the window's pictures.
- Options > Graphics > Ambient Occlusion has **HBAO** beside MXAO and MXAO 1/2 (MXAO stays the default). The occlusion's
  shaders are now the engine's, shared with RAC1; with the same setting the pictures are as before.

### Fixed
- "Quit Game" from a level's front end no longer closes the program.
- Load from the title screen found no saves on the new memory card.
- "&" in "Audio and Language" was drawn as the Cross button (#53).
- The memory card screens and the menus showed the language a save was made in until the next level: the language
  chosen in Options now wins.
- Windows: a DLL both beside the program and in the compiler's folder stopped the build; a missing include broke the
  build on some systems (#46).

### Setup
- `./setup.sh --update` follows `dev` on the Development channel, and an update is not blocked by a moved `engine/`.
- From a zip download (no git), the setup fetches the engine its sources pin.
- The setup refuses code generated from another version of its tools.

### Known issues
- After an Insomniac Museum message, the sound effects can stop and the music stays quieter (#42).
- Armour can seem to let several hits through in a row; the invulnerability after a hit matches the PS2's, and a case
  that shows it is still wanted (#29).
- Some mobys can be drawn with wrong colours ("Rainbow Horror", #28).
- Modern: RAC1's weapon fixes (the Walloper's and others) are not in Going Commando yet (#40).
- Open areas run slower than in rac1-native and rac3-native (#47).
- Windows and macOS are built for every change but not retested for this release.
- The rest is in the [issues](https://github.com/RAC-Native/rac2-native-game/issues).

## 0.1.0

The first release: the whole game from start to end, with audio and the FMV movies, on the MRP (1x to 4x resolution,
widescreen and wider views, ambient occlusion), keyboard and mouse with rebinding, gamepads, Game Speed. See the
[release](https://github.com/RAC-Native/rac2-native-game/releases/tag/v0.1.0).
