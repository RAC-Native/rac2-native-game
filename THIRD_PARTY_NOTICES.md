# Third-party software

## Code this project derives from

| Component | Licence | What |
|---|---|---|
| [rac1-native](https://github.com/daino-selvatico/rac1-native-game) | MIT, © 2026 Daino Selvatico | `runtime/` (EE memory, coroutine, FPU rounding, R5900 and VU interpreters, VIF, GS replica, SIF, IOP sound), `src/platform/`, `src/io/`, `tests/oracle/oracle_env.*`, `tools/codegen/` — adapted (renamed, macOS / AArch64 support) |
| [ReRAC](https://github.com/re-rac/rerac) | ISC, © 2026 ReRAC contributors | the WAD LZ algorithm in `src/formats/wad_lz.cpp` and `tools/disc/rac2disc.py` |

Format knowledge was cross-checked against [Wrench](https://github.com/chaoticgd/wrench) (GPL-3.0): reference only, no code copied.

## Included in `third_party/`

| Component | Licence |
|---|---|
| `989snd/`: [OpenGOAL](https://github.com/open-goal/jak-project)'s reimplementation of the 989snd sound driver, as adapted by rac1-native | ISC, © OpenGOAL Team (`third_party/989snd/LICENSE`) |
| `gamecontrollerdb/`: [SDL_GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB) | zlib |

## Downloaded at configure time (`cmake/dependencies.cmake`, pinned and hash-checked)

| Library | Version | Licence |
|---|---|---|
| [GLM](https://github.com/g-truc/glm) | 1.0.1 | MIT |
| [sse2neon](https://github.com/DLTcollab/sse2neon) | 1.8.0 | MIT |
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.91.4 (docking) | MIT |
| [miniaudio](https://github.com/mackron/miniaudio) | 0.11.25 | public domain / MIT-0 |
| [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) (macOS only: a build tool that turns the shaders into Metal's language; nothing of it is linked into the game) | vulkan-sdk-1.4.363.0 | Apache-2.0 |
| Roboto Medium (the font in Dear ImGui's `misc/fonts`, embedded in rac2-native for the graphics menu) | from Dear ImGui 1.91.4 | Apache-2.0 |

## System libraries

Vulkan (Linux, Windows; on macOS optional: the Vulkan loader and MoltenVK, Apache-2.0), Metal (macOS, the system's),
SDL3 (zlib), FFmpeg (LGPL, optional).

## Not included

Nothing from Ratchet & Clank: Going Commando, the PS2 or Sony. Every piece of game data, and the code generated
from the game's own code, is made on the player's machine from their own disc.
