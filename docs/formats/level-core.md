# A level's core data (MRP phase 3)

What the MRP's exporter reads from a level, measured on `LEVEL22.WAD` (SCUS-97268 v1.01). The data WAD's ranges
(docs/formats/disc.md) give `core_index`, `gs_ram` and `core_data`; `core_index` and `core_data` are WAD LZ
compressed, and `gs_ram` is stored raw. Offsets below are in the decompressed blobs.

## The index (`core_index`)

| Offset | Field | Level 22 |
|---|---|---|
| 0x00 | `gs_ram` table: count, offset (16 bytes an entry) | 0x183 @ 0x3500 |
| 0x08 | tfrags: offset in `core_data` | 0 |
| 0x0c | occlusion | 0x9acc0 |
| 0x10 | sky | 0x357280 |
| 0x14 | collision | 0x3a8ec0 |
| 0x18 | moby classes: count, offset (32 bytes each) | 0xb0 @ 0xc0 |
| 0x20 | tie classes (32 bytes each) | 0xe @ 0x16c0 |
| 0x28 | shrub classes (48 bytes each) | 0xf @ 0x1880 |
| 0x30 | tfrag textures (16 bytes each) | 0x11 @ 0x1b50 |
| 0x38 | moby textures | 0x93 @ 0x1c60 |
| 0x40 | tie textures | 0x37 @ 0x2590 |
| 0x48 | shrub textures | 0x26 @ 0x2900 |
| 0x50 | particle textures | 0x56 @ 0x2b60 |
| 0x58 | effect textures | 0x44 @ 0x30c0 |
| 0x60 | the textures' texels: base offset in `core_data` | 0x3fe000 |
| 0x64 | the particle bank | 0x680600 |
| 0x68 | the effect bank | 0x6afe00 |
| 0x88 | `core_data` compressed size | 0x7cec60 |
| 0x8c | `core_data` decompressed size | 0xda04b0 |

0x6c..0x84 are not identified yet (0x4db0, 0x5000, 0x5f1850, 0x5e40, 0xc2c100, 0x92, 8).

## Class records

- **Moby, tie (32 bytes):** the class data's offset in `core_data` (0 for a class with no data in the level), the
  class id, two zero words, then 16 bytes of texture remap: the class's local texture k → an index into its
  kind's texture table, 0xff for none.
- **Shrub (48 bytes):** the same 32 bytes, then 16 more (zero on level 22).

## Textures

A texture record (16 bytes):
- **+0:** the texels' offset from the texel base (index +0x60).
- **+4:** width | height << 16.
- **+8:** low halfword the mip levels; high halfword the palette, in 256-byte pages of `gs_ram`.
  - 3: mips 0 and 1 in `core_data`, and mip 2 in `gs_ram`.
  - 1: mip 0 only.
  - 0: none in this level's data. Every level has six such moby textures, all 256×256 / 128×128 / 64×64, probably the hero's from another WAD; not exported yet.
- **+12:** low halfword mip 2's 256-byte page of `gs_ram` (0xffff none); high halfword 0xffff.

The texels are T8, stored linearly (not GS-swizzled): mip 0 (w × h), then mip 1 (w/2 × h/2). One texture on the disc
(level 11, moby 118, 64×64) has an 8×8 image at its mip-2 page instead of a 16×16: it is exported with mips 0 and 1
only. The particles' and effects' texture records are another layout (their banks, index +0x64 / +0x68): not decoded
yet. The palette is 256
CT32 colours in the GS's CSM1 order (index i is at `(i & 0xe7) | (i & 8) << 1 | (i & 0x10) >> 1`), alpha
0..0x80.

The `gs_ram` table (16 bytes an entry) lists what the level puts in VRAM: the format (0 CT32, i.e. a palette of
0x400 bytes; 0x13 T8), width | height << 16, the offset in the `gs_ram` blob, and its destination. Palettes and the
small mips (e.g. 32×32 for a 128×128 texture) alternate.

## The export and its check

`rac2-extract <iso> export <dir> [level ...]` writes each level's tfrag, moby, tie and shrub textures as
`<dir>/level<n>/textures_<kind>.mrpt` (`src/formats/mrp_textures.h`).
- The setup's step 5 writes them to `assets/generated/mrp/`: 27 levels, 143 MB, about a second.
- `rac2-extract texture <mrpt> <index> <out.pam> [mip]` dumps one, for looking at.

`RAC2_MRP_ASSET_CHECK=<dir>` (testing; `runtime/mrp/asset_check.cpp`) looks for every T8 texture with a CT32 CLUT
that the GS replica decodes among the exported images, by content (each mip through its palette).
- On level 22 (scripted run, 4,400 vsyncs): 128 distinct textures, 107 of them exported ones.
- The 15 of an exported size that were not found are all decoded before the level loads: the boot's and the menus', from other WADs.
