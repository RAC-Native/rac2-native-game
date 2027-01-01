# Mods (in preparation)

**[PCSX2 texture packs](pcsx2-packs.md)** can be installed directly as folders or serial ZIPs.
Turn each one on in **Options > Mods** at the title, then restart. The setup and build instructions
below apply to native mods.


A mod changes what the game reads from your disc, without changing the disc. Each mod is a folder in `mods/`; the setup prepares it
(`./setup.sh --mods` does only that), and the main menu's **Options > Mods** turns it on or off from the next start. One mod was tried with
the game (the example below), and only two things can be changed ([What is left](#what-is-left)), so mods are not offered to players. **With no mod, or with `RAC2_MODS=0`, the game reads exactly what it read before.**

The list, the choices, the cooking and the rules are the engine's, the same in every game: `engine/docs/mods-menu.md`.

## The page

Options > Mods is in the main menu only, and only when `mods/` holds a mod (or `assets/generated/mods/` its build). A row for each: its
name, on or off, and in the help its description, or why it is not loaded. Left, right or cross switches it, and it applies at the next start; a mod with
code of its own asks for cross twice. It works in both the HD and the classic menus, in the game's five languages. With
`RAC2_PAUSE_SECTIONS=0` (the old separate pages) it is not shown.

## What works

- **Texture tables** of the full textures, with either World Renderer (Options > Display): `mods/<mod>/textures/<path>/`, a table exported by `engine/tools/cook/textures.py` with its PNGs edited
  (`<path>` under `assets/generated`, without `.mrpt`). A picture that several levels share is taken
  from the first level that has it, so it is edited there. The PS2's own drawing of the textures does not change.
- **Sectors of the disc**: `assets/generated/mods/<mod>/sectors/<first sector, 8 hex digits>.bin` with its `.orig`, taken only when this disc's
  sectors are the ones it replaces. Nothing makes them from a mod's sources yet.

Try one, from the repository's root, after the setup:

```
python3 engine/tools/cook/textures.py export assets/generated/mrp/level1/textures_tie.mrpt mods/mine/textures/mrp/level1/textures_tie
./setup.sh --mods
```

`RAC2_MODS_DIR=<folder>` reads every build of another folder. The choices are in `mods.txt` in the game's settings folder (`<mod> off`); a run
with `RAC2_HEADLESS` reads none, and `RAC2_MODS_FILE=<file>` gives it some. The log says what is used (`[mods] ...`).

## The code

`runtime/kernel/mods.cpp` (the folders, the builds over the disc's reads), `runtime/kernel/mod_steps.h` (what is cooked),
`src/setup/mod_cook.cpp` (`rac2-modcook`, called by `tools/setup.py`), the hook in `runtime/kernel/disc.cpp`, the page
`src/host/mods_menu.cpp` (its place in the menu: `menu_set_title_page` in `runtime/recomp/rc_menu.h`). On made-up mods, with no disc:
`cmake --build build --target rac2-mods-test rac2-mods-menu-test`, then `./build/rac2-mods-test` and `./build/rac2-mods-menu-test`.

## What is left

- The levels as a source to edit: the engine's `rac3_gameplay.py` reads the third game's gameplay file, this game's needs its own.
- A look at the page itself. The example, every tie picture of level 1 recoloured, was seen in the game on Windows: on, off, and with
  `RAC2_MODS=0` (2026-12-25).
