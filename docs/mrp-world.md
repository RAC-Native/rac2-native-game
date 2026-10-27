# The world drawn natively by the MRP

Step 2 of docs/mrp-parity.md's order from 2026-10-27: the world (tfrags, ties, shrubs) drawn by the MRP from its own data,
in its own projection, as rac1-native's world renderer (its docs/rendering.md, "The world on the GPU").
`RAC2_MRP_WORLD=native` (the default with `RAC2_RENDERER=mrp`; the debug menu's Rendering tab, "World: drawn natively by the
MRP"); `RAC2_MRP_WORLD=replica` (or 0) keeps the records drawn at the GS's positions, as before: the reference.

## Where the world came from before

Measured on level 4 at 32:9 (`RAC2_PASS_STATS=4200`, vsyncs 4,200 .. 4,500): the world's three VU1 programs already reached
the MRP only as records (the tie program 3,293 primitives a vsync, 4,148 pixels of them the replica's: none of its
triangles; the shrubs' 607 / 607, the tfrags' 296 / 296 -- one "pixel" a record). What was still the replica's way:
- **the positions**: each vertex divided by w, FTOI4'd (1/16 of a GS pixel) and read as the GS reads XYZF2, 16 bits less
  XYOFFSET, then drawn at that pixel with w = 1. A vertex behind the camera or far past the screen's side has no such
  position (it wraps at 16 bits); nothing clipped the ties' and shrubs' triangles but the game's culling, as on the PS2;
- **the templates**: the vertices from VU1's memory, where the class's packet had been unpacked by the program;
- **the ties whose texture lies in a target** (the 8H textures inside the 24-bit frame, the levels' terrain textures): their
  triangles made on the CPU (`draw_tie_cpu`) and drawn as the replica's, at their GS positions.

The game's culling is already the widened view's (docs/widescreen.md: the passes run on the widened projection while the
frame is drawn), and the depth already 1 / w (docs/mrp-frame.md).

## What the native world does

- **The clip space** (`tie_main.glsl`, push flag 28): a tie's or shrub's record's rows give the vertex's clip vector, which
  goes to the GPU as it is, homogeneous: x and y mapped from the GS's screen to the target (`(x + (0.5 - XYOFFSET) w) * 2 /
  size - w`), z the MRP's depth constant (0.125, so that the depth is 0.125 / w), w the vertex's. The GPU clips each
  triangle at the MRP's near plane (w = 0.125: depth 1) and at the view's sides and top and bottom -- the widened view's,
  since the rows are the widened projection's. Texture coordinates stay the GS's (s / w, t / w, 1 / w, interpolated
  linearly on the screen and divided per pixel): the same perspective, now also for the clipped parts.
- **The tfrags** (`mrp_tfrag.comp`, the record header's fourth word): the position as the program has it before FTOI4
  (not snapped to 1/16 of a GS pixel), as the ties', so that terrain and ties meet without a crack. Their triangles keep
  the program's own clipping (the far form's ADC: a triangle with a vertex past the guard band is not drawn), and every
  vertex of a drawn triangle is in front of the camera; `RAC2_MRP_TFRAG_GPU_VERIFY=1` turns this off (it compares the GS's
  positions bit for bit).
- **The templates from `world.mrpw`** (`runtime/mrp/world_assets.{h,cpp}`): every level's tie and shrub packets indexed by
  their content at the start (`formats::tie_packet_key`: the vertices and the strips, on a thread of its own: 42,479
  packets, 38,889 distinct, from the 27 levels); a template the VU1 stage meets is matched by its vertices and its plan's strips and drawn with the
  exported packet's geometry (`TieTemplate::asset_class`, the class's id). `RAC2_MRP_STATS=1` prints the counts: levels
  1, 4, 22 and Aranos, every template found, none whose exported vertices differ from VU1's memory's.
- **The ties whose texture lies in a target**: drawn on the GPU as the rest unless their texels are a copy of the target's
  (a 32-bit or 16-bit texture inside a 32-bit or 16-bit frame: the copy's coverage needs their triangles), as the tfrags'
  since the tfrag work (docs/mrp-frame.md, "Where it is not used").

- **The groups' textures from their class** (`world_group_texture`): a group's first strip's local texture (a shrub's: the
  texture prim it follows, whose TEX0 on the disc holds the local texture in its TBP0 field) through the class's remap into the
  level's `textures_tie.mrpt` / `textures_shrub.mrpt`, the mip the one of the GS decode's size. Checked texel by texel against the
  decode at its first sight: a group the game draws with another texture than its class's keeps the one found by the decode's
  content (levels 1, 4, 22, Aranos: 0 / 7 / 6 / 3 decodes of 183 .. 2,375, Aranos's glass floor among them). The class's
  texture ids carry bit 40, apart from `texture_assets.h`'s (file << 16 | index) in VkGs's image cache: without it a class's
  texture took another's cached image (Aranos at 16:9: the floor drawn with the wrong texture, 26 % of the pixels).
  `RAC2_MRP_WORLD_TEX_CHECK=1` prints the misses. `RAC2_MRP_STATS` splits the groups of type 9 made on the CPU: on the four
  levels the world's are 0; all of them are moby chunks' (31,000 .. 182,000 every 300 vsyncs).

## What is not the MRP's yet

- **The instances still come from the VU1 stage's records**: the passes' chains (`world_tie_chain_a / b`, the shrub and
  tfrag passes) are still sent to VU1, whose class unpacks (the tie program's starts 6 / 8, the shrubs' 0x11 / 0x15) run as
  the generated ports, and the hand ports of the instance starts hand their records on. The records are the passes' visible
  lists exactly (the chains are built from them), with the instances' rows, morph factors, fogs and lit colours as the
  chains carry them. Taking them from the lists themselves (rac1-native's `WorldVisible`) and leaving the chains out needs
  the GS state each group draws with -- the textures' TEX0 (VRAM addresses the game writes into the classes' ad-gifs at
  run time), CLAMP, ALPHA, TEST, fog -- made by the MRP from the class (its `textures` remap and the `.mrpt` files) instead
  of by the GS replica's state machine from the chain. The textures are now the class's; what is left of that state is the
  context's registers and the class packet's A+D writes (`TiePlan::ad`), which the GS stage applies (`Gs::tie_draw`), and the
  decode it makes (`texture_at_kick`), now only the class texture's check. The way there, as rac1-native's: the world passes'
  chain ranges noted at the passes' end, that part of the chain not sent to VU1 (`vif1_sink`) but walked on a private VU1
  (`vu1::Vu1`, `vif1_command`) that only the world's programs run on, its records drawn with the class's state. What must be
  shown first: that VU1's and the GS's state after the world (micro memory, the program word gp+0x30ac, the GS's registers) is
  not read by what follows.
- **The groups made on the CPU** (a texture copied from a target, AFAIL with coverage, no room): still the GS's positions.
- **The moby chunks** keep their own path (docs/mrp-frame.md, "The mobys drawn natively").

## How it was checked

The scripted run (`tools/test/pad_scripted_run.txt`, `RAC2_VCLOCK=1`, a fresh copy of the saves), `RAC2_MRP_WORLD=native`
against `replica`, the MRP's published picture (`RAC2_DUMP_PICTURE`) at 16:9 (1920 x 1080) and 32:9 (2560 x 720), levels 1, 4,
22 and Aranos (level 0, no warp): levels 1, 4, 22 to vsync 4,500 (pictures every 150 from 3,900), Aranos to 7,000 (from 6,150).

| | templates from `world.mrpw` | not found | vertices differing | pixels off by more than 8, 32:9 / 16:9 |
|---|---|---|---|---|
| level 1 | 2,048 | 0 | 0 | 0.19 .. 0.36 % / 0.21 .. 0.32 % |
| level 4 | 8,192 | 0 | 0 | 0.45 .. 1.69 % / 0.37 .. 1.34 % |
| level 22 | 256 | 0 | 0 | 0.08 .. 0.45 % / 0.10 .. 0.40 % |
| Aranos | 256 | 0 | 0 | 0.04 .. 0.20 % / 0.03 .. 0.18 % |

(The first pictures, before the levels' 3D, are the same.) The differences, seen in crops of each frame's worst 40 x 40 tile:
- **the edges of ties and tfrags**: no longer snapped to 1/16 of a GS pixel (at 32:9, 5 window pixels a GS pixel: about a third
  of a window pixel), so they move by a fraction of a pixel and are straighter: a thin line of differences along every
  edge, nothing else on the world's surfaces;
- **the run's own**: rain, fire and smoke, a spinning dish and its reflection (level 4), a robot's arm (level 22): the two runs
  of a pair diverge there as any two scripted runs do after vsync ~3,300 (docs/mrp-frame.md);
- nothing missing at the sides of a 32:9 view, no geometry through walls, nothing in front of the ship's inside on Aranos
  (its mountains beyond the windows, as the replica's).

Also level 1 at 32:9 with `RAC2_FOV=150` and level 4 at 32:9 (vsyncs 3,800 .. 4,600): the same kinds of difference only (at
most 0.27 % / 1.32 % of the pixels).

## The world's chain: does anything after it read the state it leaves?

Before the world's chain can be sent to a VU1 of its own (rac1-native's way), what follows it must not read the state it leaves in
VU1 (data and micro memory, registers, the VIF's) or in the GS (its registers). The check (`runtime/mrp/world_chain.h`):
- `render_frame` notes the packet buffer's range each world pass (tfrag, tie, shrub) writes its chain into; the DMA's sink
  (`rc_gpu.cpp` `vif1_sink`) tells the world's VIF1 data by its tag's address and sends a mark through the stages where it
  begins and ends;
- `RAC2_MRP_WORLD_STATE_CHECK=1`: every primitive and record the GS stage makes is hashed (its type, its drawing state, its
  vertices; a record's rows, colours, template), a line per vsync (`[world-check]`);
- `=2`: the same, with the world run as on a VU1 and a GS of its own -- at each mark the state outside the world kept and the
  world's own put in (as its last run left it), and the other way round at its end;
- `RAC2_MRP_WORLD_STATE_DUMP=<vsync>`: that vsync's primitives one by one, their state and record fields;
  `RAC2_MRP_WORLD_STATE_ALPHA=1`: ALPHA hashed as the blend reads it (its selectors, FIX only when C selects it).

Level 4, the scripted run to vsync 4,500 (`RAC2_VCLOCK=1`): two runs with `=1` give the same 4,500 lines (the check is
deterministic); `=1` against `=2` differ from vsync 3,973, the first frame with the world, on. **What reads the world's state**
(vsync 3,973, 3,536 primitives, those after the world compared one by one):
- **the mobys read the GS's ALPHA_1 the shrubs leave**: every moby chunk after the world (186 in that vsync) draws with ALPHA
  0x8044 (the shrubs') where without the world it is 0x2000000044. The two blend alike (A Cs, B Cd, C As, D Cd): only FIX and
  bits the GS ignores differ, so the picture is the same;
- **the first moby chunk after the world reads TEX1_1, CLAMP_1 and MIPTBP1_1 the last shrub group leaves**: TEX1 ff9200000128,
  CLAMP 0x19000000, MIPTBP1 0x6c17071ba04000 with the world; TEX1 ff9000000260, CLAMP 5 (both clamped), MIPTBP1 0x40000400004000
  without it. Its own A+D writes set them from its next group on (the chunks after it are the same either way). This one
  changes how that group samples (repeat against clamp, the mip settings): the original draws it with the shrubs' state;
- VU1's state: nothing found -- every record after the world (rows, colours, vertices, templates) the same.

So the world's chain cannot simply be left out: the GS registers it leaves (ALPHA_1, TEX1_1, CLAMP_1, MIPTBP1_1, at least) must
reach what follows. Only level 4 was checked so far.


### The world's chain on a VU1 of its own (`RAC2_MRP_WORLD_CHAIN=1`, the default since the data memory is VU1's)

The world's VIF1 data (the noted ranges) run on a VU1 of the world's own (`vu1::set_vu1_instead` on the VU1 stage's thread: it
starts as VU1 was at the first world's chain, then keeps what the world leaves; `data_gen` rises across both), every other VIF1
datum on VU1 itself; at the world's end the GS registers it changed written as their last values (an element on the GS stage;
while the world's GS work is still the replica's that is the same register file).

Checked against `RAC2_MRP_WORLD_CHAIN=0` with `RAC2_MRP_WORLD_STATE_CHECK=1`, level 4 to vsync 4,500: different from vsync 3,974
(the second frame with the world) on. **The world reads VU1 memory it does not write**: the tfrag records (the program's image,
0x148 quadwords from XTOP) differ, 123 of them in that vsync. Most only in their last quadwords (0x13e .. 0x147), some from
0x5f .. 0xd1 on; in two of those the first group's TEX0 is another (TBP 0x6ce0 on VU1 itself, 0x4000 on the world's own) -- a
texture drawn differently. The tfrag program reads memory its record's unpacks leave as it was; on VU1 itself that is what the
programs run after the world in the frame before (the mobys, the effects) wrote there. Running the sky's chain on the world's VU1
too (`RAC2_MRP_WORLD_SKY=1`, testing, as rac1-native's walk takes it) changes nothing. Level 4 only.

**The data memory as VU1's.** At each run of the world's chain the world's VU1 gets VU1's data memory (16 KB), and VU1 gets the
world's back at its end: the world reads what it read before (what the programs after it in the frame before wrote, and what its
own runs before in the frame wrote: the tfrag, tie and shrub chains come between other chains), and what follows it does not read
what it leaves (above). Its micro memory, its registers and the VIF's state stay its own. (A copy in at the start alone was not
enough: the world's runs of a frame then lost what the runs before wrote, level 4 different from the first world frame.)

`RAC2_MRP_WORLD_STATE_CHECK=1`, `RAC2_MRP_WORLD_CHAIN=1` against `=0`, every primitive and record per vsync: levels 1, 4 and 22 to
vsync 4,500, Aranos to 7,000 -- **the same, every vsync** (the world's chain's runs 1,542 .. 9,051). So the default now: the
world's VIF1 data no longer touch VU1's micro memory or registers. The GS registers the world changed are written after it as
their last values (`world_gs_chain`); while the world's GS work is the replica's on the same register file that element writes
what is already there -- it is the place the world's own drawing state will be handed on from.

## The world's own drawing state (`runtime/mrp/world_state.h`)

The world's groups are drawn with a GS state the MRP makes: a register file of the world's own, the GS's at the start of each
run of the world's chain, then every register write the world's GIF data make (read by the MRP's own parser: the tags' PRE,
PACKED's PRIM, TEX0 / CLAMP and A+D, REGLIST; IMAGE skipped) and each group's A+D writes and PRIM from its record (a tie's or
shrub's plan, a tfrag's layout). A group's drawing state is taken from it as the GS takes it at a kick (the PRIM in force,
PRMODECONT, its context's registers) and replaces the replica's for the group (`Gs::set_world_hooks`, before its texture is read).
At the world's end the element after it writes into the GS's register file the last values of what the world changed: the world's
own registers for the drawing state and the context, the replica's for the vertices' (RGBAQ, ST, UV, XYZ*, FOG, which the world's
file does not follow). The registers so forwarded on the four levels: PRIM, RGBAQ, TEX0_1, CLAMP_1, TEX1_1, MIPTBP1_1, ALPHA_1,
TEST_1, BITBLTBUF, TRXREG.

`RAC2_MRP_WORLD_STATE_CHECK=3` compares every group's state field by field with the replica's, and the register file at each
world's end:

| level | vsyncs | groups | fields different | registers different at the ends | primitives and records per vsync against `RAC2_MRP_WORLD_CHAIN=0` |
|---|---|---|---|---|---|
| 1 | 4,500 | 848,008 | 0 | 0 (1,584 ends) | the same |
| 4 | 4,500 | 1,078,870 | 0 | 0 (1,584 ends) | the same |
| 22 | 4,500 | 833,908 | 0 | 0 (1,542 ends) | the same |
| Aranos | 7,000 | 2,474,792 | 0 | 0 (8,748 ends) | the same |
