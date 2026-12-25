# Mods (in preparation)

A mod changes what the game reads from your disc, without changing the disc. The reading side is in place: with a mod's build in
`assets/generated/mods/`, the game reads it in place of the disc's data. The rest is not there yet ([What is left](#what-is-left)), so mods are
not offered to players. **With no mod, or with `RAC2_MODS=0`, the game reads exactly what it read before.**

The list, the choices, the cooking and the rules are the engine's, the same in every game: `engine/docs/mods-menu.md`.

## What works

- **Texture tables** of the full textures (Options > Graphics, the MRP's): `mods/<mod>/textures/<path>/`, a table exported by `engine/tools/cook/textures.py` with its PNGs edited
  (`<path>` under `assets/generated`, without `.mrpt`). A picture that several levels share is taken
  from the first level that has it, so it is edited there. The PS2's own drawing of the textures does not change.
- **Sectors of the disc**: `assets/generated/mods/<mod>/sectors/<first sector, 8 hex digits>.bin` with its `.orig`, taken only when this disc's
  sectors are the ones it replaces. Nothing makes them from a mod's sources yet.

Try one by hand, from the repository's root:

```
python3 engine/tools/cook/textures.py export assets/generated/mrp/level1/textures_tie.mrpt mods/mine/textures/mrp/level1/textures_tie
cmake --build build --target rac2-modcook && ./build/rac2-modcook mods assets/generated/mods assets engine/tools
```

`RAC2_MODS_DIR=<folder>` reads every build of another folder. The choices are in `mods.txt` in the game's settings folder (`<mod> off`); a run
with `RAC2_HEADLESS` reads none, and `RAC2_MODS_FILE=<file>` gives it some. The log says what is used (`[mods] ...`).

## The code

`runtime/kernel/mods.cpp` (the folders, the builds over the disc's reads), `runtime/kernel/mod_steps.h` (what is cooked),
`src/setup/mod_cook.cpp` (`rac2-modcook`), the hook in `runtime/kernel/disc.cpp`. On made-up mods, with no disc:
`cmake --build build --target rac2-mods-test && ./build/rac2-mods-test`.

## What is left

- The Mods page in the menus (the engine's `rac/mods/menu.h` has its rows and words; `rac3-native-game`'s `src/enhance/mods_page.cpp` is a page over it).
- The setup cooking `mods/` as its last step.
- The levels as a source to edit: the engine's `rac3_gameplay.py` reads the third game's gameplay file, this game's needs its own.
- A run with the game and a real mod: only the made-up test ran.
