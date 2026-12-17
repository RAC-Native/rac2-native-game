# The disc (SCUS-97268 v1.01)

Measured on the player's disc with `tools/disc/rac2disc.py`. Addresses are EE addresses.

## Files

ISO 9660. `SYSTEM.CNF` (`BOOT2 = cdrom0:\SCUS_972.68;1`, `VER = 1.01`, `VMODE = NTSC`), the boot ELF
`SCUS_972.68`, `RC2.HDR` (the table of contents, also at sector 1001), `IOPRP255.IMG`, and under `G/`: the global
WADs (`MISC`, `HUD`, `BONUS`, `AUDIO`, `SPACE`, `SCENE`, `GADGET`, `ARMOR`, `MPEG*`) and, per level n,
`LEVELn.WAD`, `AUDIOn.WAD`, `SCENEn.WAD` (n = 0..26).

## The boot ELF

Two program headers: 0x100080 (0x251f40 bytes, RWX) and 0x1800000 (0x15b63 bytes: `legal.data`, `mc1.data`).
Section headers are kept, with names: `.vutext` 0x100080, `core.text` 0x115200, `core.data` 0x133b80,
`core.rdata` 0x13a200, `core.bss` 0x13c080, `core.lit` 0x1a7480 (the resident part), then the front end's
overlay: `.lit` 0x1a7c80, `.bss` 0x1b1380, `.data` 0x238c80, `lvl.vtbl` 0x26e880, `lvl.camvtbl` 0x26e900,
`lvl.sndvtbl` 0x26e980, `.text` 0x26ea00..0x351fc0. `.reginfo`'s gp is 0x1aeff0. The `.DVP.overlay..*`
sections are VU microcode.

## A level WAD

Header (0x60 bytes): `header_size` (0x60), `sector`, `id`, `reverb`, then sector ranges (offset in the file,
sectors): `data`, `sound_bank`, `gameplay`, `occlusion`, three chunks and three chunk sound banks.

The data WAD starts with byte ranges (offset, size): `overlay`, `core_index`, `gs_ram`, `hud_header`, five
`hud_banks`, `core_data`, `transition_textures`. The overlay is stored raw (not WAD-compressed).

## The code overlay ("ratchet executable")

16-byte headers `{dest, size, type, entry}`, each followed by `size` bytes (type 1: data; type 8: zeroes, stored
in the file too), up to an empty header. Every level's overlay has seven sections, the first at 0x1a7c80:
`.lit`, `.bss`, `.data`, `lvl.vtbl`, `lvl.camvtbl`, `lvl.sndvtbl`, `.text`; their addresses after the first
differ per level (level 1, Oozla: `.data` 0x25cf00, `.text` 0x2a5f80..0x44a908, entry 0x2a5f88).

## WAD LZ

`"WAD"`, u32 total size (header included), 9 bytes, then packets (literal runs, three kinds of match, pad
packets to a 0x1000 boundary). The algorithm is ReRAC's (ISC): the engine's `rac/formats/wad_lz.cpp`.
