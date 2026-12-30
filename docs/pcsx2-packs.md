# PCSX2 texture packs in RAC2

## Playing with a PCSX2 pack

In the launcher, open the game's **Settings > Textures**. Choose the folder named
after the disc, its `replacements` directory or the ZIP. It stays in place and starts
enabled. **Options > Mods** shares that switch. Removing a launcher selection leaves
its files alone. No pack is included. Missing images use the game's own textures.

Manual installation is also supported. Keep the pack's original names. For example, put the folder at
`mods/textures/SCES-51607/replacements/` or drop `SCES-51607.zip` in `mods/`.
Use the serial on your own pack. The game recognizes its supported regions separately.
A named folder above `textures` lets you install several packs for one serial.
Upper and lower case both work. No setup or conversion is required.

Open **Options > Mods** from the title, switch on the PCSX2 row and restart. Manually installed packs start off.
For each key the first enabled pack in folder order with a readable file wins. Broken or unmatched
entries leave the original in place when no other entry matches. PNG and DDS work. Keep the
game's HD fonts and icons selected to use them. Different disc regions, mip choices and animated
palettes can leave some surfaces unchanged. Large packs use smaller mip levels to limit memory.
See the [engine report](../engine/docs/pcsx2-packs.md) for limits and diagnostic results.

## Original investigation


Source map and observations at ac8cd6e. These observations predate the integration.

## From the disc to the renderer

* `src/formats/level_core.cpp` reads the index, GS RAM and data ranges from the level WAD. In the engine
  `rac/formats/level_core.cpp` recovers T8 dimensions, raw palette and mips from the class tables and the
  particle/effect banks. `src/formats/moby_class.cpp::read_pifs` reads armor PIF2 headers and retains only
  the base image. Check the original list and draw state for extra mip levels.
* `src/setup/extract_main.cpp` writes six tables per level and the armor files. Unlike the other games,
  `src/formats/mrp_textures.cpp` stores CT32 palette words in **index order**. Hash as stored with
  `read_textures_by_index` or undo CSM1 once after `read_textures`. Likewise the sky's MRPS file,
  read by `src/formats/sky.cpp`. Capture before `runtime/mrp/sky_native.cpp` expands it.
* `src/native/level_adapter.cpp` and `moby_adapter.cpp` load terrain, ties, shrubs and mobys before
  handing the tables to the engine's level renderer. Capture before it groups textures and makes missing
  mips. In `runtime/mrp/texture_assets.cpp::build`, a second route, the original table is read before
  `mods_file` selects the display table. Preserve each key there. The first decoded image wins in the
  existing image index. Two originals with identical RGBA can have different index bytes or unused
  palette entries. Keep the source reference through `rac/gs_gpu/gs_core.cpp` and avoid guessing on ties.
* The engine's `rac/gs/gs_replica.cpp` owns the GS data. `texture_at_kick` can see raw blocks and CLUT,
  while `kick_textures` and `packed_tris` know CLAMP and the mip state. Capture before the content cache
  loses provenance or `absent_level` supplies repeated texels. `runtime/gs/gs_emu.cpp` supplies hooks.
  The menu and HUD reader `runtime/mrp/chain_2d.cpp` shares these uploads and decodes. Effect marks
  in `fx_native.cpp` describe producers. Exclude frame copies and screen passes. In
  `runtime/recomp/rc_gpu.cpp` keep `font_packet` and `rc_font.cpp` in charge of host lettering and icons.
* `runtime/kernel/mods.cpp` uses the engine's installed mods. Give a recognized pack a data-only row
  without requiring the MRPT cook. Preserve the existing table mods and their platform choices.

## Reproduction

Run the engine prototype's `census.py` with `--mrp assets/generated/mrp`. The normal US tables matched
4,452 of 5,345 names in a local SCES-51607 pack. A separate export from the PAL disc using
`rac2-extract <iso> export <scratch>` matched 4,453. The comparison uses those PAL tables only for the
offline test. The executable runs the US build. Six moby slots per level have no stored mips, 162 across
27 tables. No armor record matched directly. Seven shared a palette, insufficient to identify their pixels.

Check the native and original graphics paths with a level load, armor change, fonts and icons independently
enabled, sky, particle and screen effects. Compare the same mod order with full textures on and off.

The separate in-bounds window check on the 256×128 effect sheets matched 109 region keys from PAL data
and 76 from US data. This larger regional difference in the original UI reinforces the need to check the
active palette and preserve host font and icon selection.

The scratch US build ran to 4,100 vsyncs with `RAC2_WARP=1` and the pause/map pad script. Against
the PAL pack, the single-level GS probe matched 89 of 1,713 distinct names on the replica and 90 of
923 on MRP. Their union matched 90 of 1,843, including 18 regions. Three whole T8 hits were missing
from the US offline comparison. The probe misses native arrays and does not assemble live mip chains.
Trace the selected levels and active CLUT before making a decision about a draw. No art was substituted.
