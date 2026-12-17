# Third-party software

## Code this project derives from

| Component | Licence | What |
|---|---|---|
| [rac1-native](https://github.com/daino-selvatico/rac1-native-game) | MIT, © 2026 Daino Selvatico | `runtime/` (EE memory, coroutine, FPU rounding, R5900 and VU interpreters, VIF, GS replica, SIF, IOP sound), `src/platform/`, `src/io/`, `tools/codegen/` — adapted (renamed, macOS / AArch64 support) |
| [ReRAC](https://github.com/re-rac/rerac) | ISC, © 2026 ReRAC contributors (below) | the WAD LZ algorithm of its `wad.rs`, in the engine's `src/rac/formats/wad_lz.cpp` and `tools/disc/rac2disc.py` |
| [OpenGOAL](https://github.com/open-goal/jak-project) | ISC, © 2020-2026 OpenGOAL Team (`third_party/989snd/LICENSE`) | the GS local-memory layout tables in `runtime/gs/gs_emu.cpp`, as its `common/texture/texture_conversion.h` has them |

Format knowledge was cross-checked against [Wrench](https://github.com/chaoticgd/wrench) (GPL-3.0): reference only, no code copied.

### ReRAC's licence

```
ISC License

Copyright (c) 2026 ReRAC contributors

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
```

## Included in `third_party/`

| Component | Licence |
|---|---|
| `989snd/`: [OpenGOAL](https://github.com/open-goal/jak-project)'s reimplementation of the 989snd sound driver, as adapted by rac1-native | ISC, © OpenGOAL Team (`third_party/989snd/LICENSE`) |
| `gamecontrollerdb/`: [SDL_GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB) (not built: a source of lines for a player's own `gamecontrollerdb.txt`) | zlib (`third_party/gamecontrollerdb/LICENSE`) |

## Downloaded at configure time (`cmake/dependencies.cmake`, pinned and hash-checked)

| Library | Version | Licence |
|---|---|---|
| [GLM](https://github.com/g-truc/glm) | 1.0.1 | MIT |
| [sse2neon](https://github.com/DLTcollab/sse2neon) | 1.8.0 | MIT |
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.91.4 (docking) | MIT |
| [miniaudio](https://github.com/mackron/miniaudio) | 0.11.25 (fetched, not used yet) | public domain / MIT-0 |

## System libraries

Vulkan (Linux, Windows), Metal (macOS, the system's),
SDL3 (zlib), FFmpeg (LGPL, optional).

## Not included

Nothing from Ratchet & Clank: Going Commando, the PS2 or Sony. Every piece of game data, and the code generated
from the game's own code, is made on the player's machine from their own disc.
