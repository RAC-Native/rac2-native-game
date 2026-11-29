# gamecontrollerdb

`gamecontrollerdb.txt` is the community game controller database of
[SDL_GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB) (zlib licence, see `LICENSE`),
unmodified, copied from rac1-native (2026-09-18).

rac2-native does not build or load this copy: SDL3 has its own mappings, and a player's extra mappings go in
`gamecontrollerdb.txt` in the settings folder (loaded at start, before the pads are opened; `docs/controls.md`). This
file is a ready source of lines for that file.
