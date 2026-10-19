# Plan

The goal: Ratchet & Clank: Going Commando (`SCUS-97268` v1.01) running natively on macOS (Apple Silicon,
Vulkan through MoltenVK) from the player's own ISO, the game's code ported to C++ function by function and each
port proved against the original by the oracle, as rac1-native did for the first game. Linux and Windows follow
from the same code (Vulkan is native there).

## The rules (from rac1-native, unchanged)

1. Every function in `src/game/` ports one original function and carries `// orig: 0xADDR` (`L<n>:0xADDR` for
   code only in level n's overlay, `front:0xADDR` for the boot ELF's own overlay).
2. Same control flow, same state at the same EE addresses, every constant quotable. An unported callee is a
   `TODO_PORT(0xADDR)` stub; nothing is guessed.
3. A port is done when the oracle shows the same memory writes and return value as the original on recorded states.
4. No game data and no code generated from the game's code in the repository: the setup makes it from the disc.
5. Openly invented tools live in `src/_devtools/`.

## What the disc holds (docs/formats/disc.md)

* The boot ELF `SCUS_972.68` (sections still named): resident code and data (`.vutext` 0x100080, `core.*`
  0x115200..0x1a7c80) and its own overlay, the front end (`.lit` 0x1a7c80 ... `.text` 0x26ea00..0x351fc0).
* 27 level WADs, `G/LEVEL0.WAD`..`LEVEL26.WAD`. Each level's data WAD starts with the code overlay: a ratchet
  executable of seven sections loaded from 0x1a7c80 (`.lit`, `.bss`, `.data`, `lvl.vtbl`, `lvl.camvtbl`,
  `lvl.sndvtbl`, `.text`), the engine relinked per level plus the level's own classes.

## Milestones

| # | Milestone | State |
|---|---|---|
| M0 | Repository, build on macOS arm64, rac1-native's hardware layer adapted (AArch64 coroutine, FPCR rounding, NEON) | done |
| M1 | Disc: identify, read the level WADs, the overlays; Ghidra programs of the front end and every level | in progress |
| M2 | Function maps: resident code named; each level's overlay matched to a reference level (the `OV` macros' maps) | |
| M3 | Oracle: RAM snapshots from PCSX2 (macOS), the interpreter on Going Commando's code, the batch framework | |
| M4 | Host: SDL3 window, Vulkan renderer (MoltenVK), the GS replica for 2D, audio out, input | shell done (window, Vulkan, ImGui) |
| M5 | Boot: `main`, the kernel calls, the IOP servers, the disc reads; the boot sequence and the front end's menus | |
| M6 | The first level (Oozla, level 1) drawn: tfrag, tie, shrub, sky, mobies through the ported render code | |
| M7 | Oozla playable: the hero, camera, mobies' updates, collision, weapons, HUD | |
| M8 | The rest of the game, planet by planet; Linux and Windows builds | |

The reference level for the overlay maps is chosen in M2 (Oozla, level 1, is the likely one: the first planet).
