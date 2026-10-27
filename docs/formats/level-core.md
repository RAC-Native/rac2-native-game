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
  - 0: none in this level's data. Every level has six such moby textures: the hero's, from `ARMOR.WAD` (below).
- **+12:** low halfword mip 2's 256-byte page of `gs_ram` (0xffff none); high halfword 0xffff.

The texels are T8, stored linearly (not GS-swizzled): mip 0 (w × h), then mip 1 (w/2 × h/2). One texture on the disc
(level 11, moby 118, 64×64) has an 8×8 image at its mip-2 page instead of a 16×16: it is exported with mips 0 and 1
only. The palette is 256
CT32 colours in the GS's CSM1 order (index i is at `(i & 0xe7) | (i & 8) << 1 | (i & 0x10) >> 1`), alpha
0..0x80.

The `gs_ram` table (16 bytes an entry) lists what the level puts in VRAM: the format (0 CT32, i.e. a palette of
0x400 bytes; 0x13 T8), width | height << 16, the offset in the `gs_ram` blob, and its destination. Palettes and the
small mips (e.g. 32×32 for a 128×128 texture) alternate.

The particles' and effects' textures (index +0x50 / +0x58, 16 bytes each) are in their banks (index +0x64 / +0x68):
- **A particle's record:** palette, 0, texels, side (square).
- **An effect's record:** palette, texels, width, height.

Both are offsets from the bank; T8, one mip, the palette CT32 in CSM1's order (Wrench's `ParticleTextureEntry` /
`FxTextureEntry`). The effects hold the fonts and the HUD's button icons.

## The export and its check

`rac2-extract <iso> export <dir> [level ...]` writes each level's tfrag, moby, tie, shrub, particle and effect textures as
`<dir>/level<n>/textures_<kind>.mrpt` (`src/formats/mrp_textures.h`).
- The setup's step 5 writes them to `assets/generated/mrp/`: 27 levels, 143 MB, about a second.
- `rac2-extract texture <mrpt> <index> <out.pam> [mip]` dumps one, for looking at.

`RAC2_MRP_ASSET_CHECK=<dir>` (testing; `runtime/mrp/asset_check.cpp`) looks for every T8 texture with a CT32 CLUT
that the GS replica decodes among the exported images, by content (each mip through its palette).
- On level 22 (scripted run, 4,400 vsyncs), with the sky, the particles and the effects: 128 distinct textures, 116 of
  them exported ones.
- The 11 of an exported size that were not found are decodes of VRAM that holds no texture then (loading) and the
  menus' (other WADs).

## Tie classes

The class header (Going Commando's; Wrench's `GcUyaDlTieClassHeader` is the same layout, cross-checked on level 22):
- **+0x00:** the three LODs' packet tables (offsets from the class).
- **+0x0c:** their packet counts, then the texture count.
- **+0x10..0x18:** the near / mid / far distances.
- **+0x1c:** the ad-gif table (0x50 bytes a texture).
- **+0x40:** the scale.
- **+0x50:** the bounding sphere.

A packet table entry (16 bytes): the data's offset (from the table), the shader count, then `control_count`,
`control_size`, `vert_ofs`, `vert_size` (quadwords) and more.

The packet as the tie program (micro image 884397c4944830c3) finds it in VU1 memory before start 6 (a capture of
level 22, class 8, LOD 1, packet 0):
- **qw 0:** the packet's first 16 bytes, as they are.
- **qw 1 onward:** the ad-gifs of its textures. The EE copies them from the class's table with the textures' VRAM
  addresses, so they are runtime values.
- **qw 0xb..0x13:** packet bytes 0x20..0x44 (the unpack header, then the strips at 0x2c: vertex count, GIF tag
  offset, ...), V4-8 unsigned, one quadword each.
- **qw 0x30 onward:** the vertices (`vert_ofs * 16`, `vert_size` quadwords), V4-16 signed, two quadwords each.

Start 6 turns them into floats in place: the position by ITOF0 (its w the GS packet slot), s t q by ITOF12 (their w,
a dual's second slot, by ITOF0).

So the exporter decodes the packet directly (`src/formats/tie_class`), as the program's lists have it:
- **The lists:** singles and duals are two quadwords each (s16 x y z slot; s t q slot2), morphing singles and duals
  three (x y z slot; the delta; s t q slot2). Each list runs up to the vertex whose slot is its end marker (unpack
  header +4..+7, 0 for no such list), plus the vertices the program's pipelined loop has already loaded then
  (3 singles, 2 duals).
- **The strips:** at +0x2c, four bytes each: the vertex count, 0, the GIF tag's quadword in the GS packet, flags. A
  strip's vertex i is the vertex whose slot (or dual slot) is tag + 1 + 3i.
- **The textures:** the first ad-gif at the GS packet's start uses source +0x10 (/0x50: the class's local texture);
  each destination at +0x00 starts the next source's.

`world.mrpw` (`src/formats/mrp_world.h`) holds them. `RAC2_MRP_ASSET_CHECK` matches every tie template the hand
port interns (`mrp::g_tie_intern_hook`) against the exported packets, by vertices and strips (with
`RAC2_MRP_SHRUB=0`, so that the shrubs' templates do not count): levels 22, 1, 4 and 13, 128 to 1024+ templates
each, all exported. The T8 textures not found on levels 1 and 4 are decodes of VRAM that holds no texture then
(loading), and the menus'.

## Shrub classes

The class header (0x40 bytes):
- **+0x00:** the bounding sphere.
- **+0x10:** the mip distance.
- **+0x20:** the scale.
- **+0x24:** the o_class.
- **+0x28:** the packet count.

The packets' (offset, size) pairs follow at +0x40; a packet is at class + 0x10 + its offset:
- **+0x00:** its header: the texture prims, the GIF tags, the vertices n, and the vertices' quadword.
- **+0x10:** the GIF tags, 16 bytes each (the tag's 12 bytes, then the GS packet quadword it goes to).
- **After the tags:** the texture prims, 0x40 each (+0x0c their GS packet quadword, +0x30 TEX0).
- **At the vertices' quadword:** the packet carries its own VIF codes: STMOD and an UNPACK V4-16 of n quadwords, then
  array A (s16 x y z slot); the next pair, then array B (s16 s t q, the colour's index; bit 15: a strip's end).

The shrub program (micro image 0a0a7b2a73fe6325) has them after start 0x011 / 0x015 as A = ITOF0, B = ITOF12 with
its w the integer. As with the ties, a slot several vertices write is the last's.

## Tfrags

`core_data` + index +0x08: the block.
- **+0:** the table's offset from the block.
- **+4:** the count.
- **Each entry (0x40 bytes):** the bounding sphere; +0x10 its data's offset from the table; +0x14 lod 2's list,
  +0x16 the shared list, +0x1a lod 0's, +0x1c the texture prims (0x50 each), +0x1e the colours; +0x20..0x23 the
  lists' sizes; +0x24..0x26 the colours per LOD; +0x28 the textures; +0x2a where the colours go.

It is Ratchet & Clank 1's block, and the program (c7b7978a49046dbd) is RC1's: `src/formats/tfrag` is
rac1-native's `decode_tfrag_block`. `runtime/mrp/tfrag_assets` derives an entry's three images (far: lod 2's list;
mid: the shared list to lod 1's end; near: the shared list's common part, then lod 0's) by running the lists on a VU1's
memory, as rac1-native's `tfrag_image`.

## Moby classes

The class header (0x48 bytes, Going Commando's; Wrench's `MobyClassHeader`, cross-checked on level 22):
- **+0x00:** the packet table (from the class). 0 for the classes of another layout: the hero's and its gadgets'
  (ids 0..2), which come from `ARMOR.WAD` and `GADGET.WAD`.
- **+0x04:** the high, low and metal packet counts.
- **+0x08:** the joints.
- **+0x14:** the skeleton.
- **+0x1c:** the joints' table.
- **+0x24:** the scale.
- **+0x30:** the bounding sphere.

A packet table entry (16 bytes): the VIF list (offset, quadwords, the textures' UNPACK offset), the vertex data
(offset, quadwords), the vertices sent to VU1.
- **The vertex data** is the skinning's: the header of halfwords (matrix transfers, 2-way, 3-way, single records,
  duplicates, slots, the records' offset, tail), as `runtime/mrp/moby_mrp`'s `skin_decode` reads it. A skinning
  record's parts point at it.
- **The VIF list** is the moby program's chunk (addresses TOPS-relative, B = TOPS - 0x164): s t by a masked V2-16
  into kStq + 1.., the header, indices and A+D list by V4-8 at kHead, the textures' A+D by V4-32. The positions and
  the colours come from the skinning, through the chain.

`src/formats/moby_class` decodes them; `mobys.mrpm` (`src/formats/mrp_mobys.h`) holds a level's.

## The world's check

`RAC2_MRP_ASSET_CHECK` also matches:
- every tie and shrub template the hand ports intern, against the exported packets (vertices and strips);
- with `RAC2_MRP_TFRAG=2` (the records made), every tfrag record's image, against the exported images. Left out of
  the comparison are the frame's quadwords (the view matrix at +5..+8, the lit colours) and the texture prims'
  quadwords, into which the game writes the textures' VRAM addresses.

Results:

| Level | Tie and shrub templates | Tfrag images |
|---|---|---|
| 1 | 1,024, all exported | |
| 4 | 1,024, all exported | 16,384, all exported |
| 13 | 1,024, all exported | |
| 20 | 512, all exported | |
| 22 | 256, all exported | 2,048, all exported |

For the mobys (with `RAC2_MRP_MOBY=1`, the skinning by the reference), the check matches:
- every skinning part the records point at (its vertex data, byte for byte);
- every chunk the moby hand port draws (its index block, at kHead).

Level 22: 193 of 256 distinct parts exported; the 63 others are all the hero's (`ARMOR.WAD`). Level 4: 96 of 176;
of the 80 others, 63 are the hero's and 17 its gadgets' (`GADGET.WAD`). With the hero and the gadgets (below): all,
256 of 256 and 176 of 176, and every chunk.

## The hero and its gadgets

**`ARMOR.WAD`** (Wrench's `GcArmorWadHeader`):
- **The header:** its size (0xf8), its sector, then 15 armors, each two sector ranges: the mesh, then the textures.
- **The mesh:** a 16-byte header (high / low / metal counts, the packet table's offset), then packets of the level
  classes' layout.
- **The textures:** a count, the offsets, then PIF2 images: "PIF2", a hash, width, height, PSM (0x13), 0, 0, the
  mips (1); the palette (256 CT32 colours in CSM1's order), the texels.
- **The level's side:** its moby class 0 (the hero) holds the skeleton only, and its six moby texture records with no
  mips ("elsewhere") are the armor's. The game puts them in VRAM as 8H (T8 in the upper byte of 32-bit words).

**`GADGET.WAD`** (not in Wrench; read here):
- **The header:** its size (0x3c8), its sector, then 5-word records: the moby class id, the mesh's sectors (first,
  count), and another range (animation data: "SBlk").
- **The mesh:** 16 bytes, then a WAD LZ stream: a moby class of the level's layout.
- **The textures:** the level's moby textures, by the level's record of the gadget's class (offset 0, its texture
  remap).

The export writes `armor/armor<k>.mrpm`, `armor/textures_armor<k>.mrpt` and `gadgets/gadgets.mrpm`: 15 armors (855
packets), 48 gadget classes (797 packets). The check finds the armors' textures among the replica's decodes as 8H
(level 4: 3 of them drawn).

On level 4, before the "last writer" rule for slots (a small packet's padding repeats a vertex), 13 templates had a
strip differing in that vertex.

## The sky

Index +0x10: the sky, in `core_data` (Wrench's Ratchet & Clank / Going Commando layout, cross-checked on the data).
- **The header (0x40 bytes):** the colour, clear screen, the shells, the sprites (two counts), the textures, the
  effects, then the texture table, the texels' base, the effects, the sprites, and the shells' offsets (8). All
  offsets are from the sky.
- **A texture (16 bytes):** the palette's and the texels' offsets (from the texels' base), width, height. T8, the
  palette CT32 in CSM1's order.
- **A shell:** a 16-byte header (the clusters, flags), then the clusters, 0x20 each: the bounding sphere, the data
  (from the sky), the vertex count, the triangle count, then the vertices' (s16 x y z alpha), s t's (s16) and
  triangles' (three indices and a texture) offsets in the data.

`src/formats/sky` decodes it; `sky.mrps` holds a level's: every level, 1 to 9 textures, 384 to 5,536 triangles, each
triangle's indices within its cluster.
- **Textures:** the check finds the sky's textures among the replica's decodes (level 22: 4 of the 5).
- **Geometry:** the sky's VU1 program was not among the captures; it is to be proved when the MRP draws it.
