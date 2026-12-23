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

- **The instances still come from the VU1 stage's records** (written before 2026-11-09: the tie and shrub instances now come from
  the chain itself, below, "The instances straight from the chain"): the passes' chains (`world_tie_chain_a / b`, the shrub and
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
- **The groups made on the CPU** (a texture copied from a target, AFAIL with coverage, no room): still the GS's positions, but
  clipped as the GPU clips the others (`tie_triangles`, `runtime/mrp/tie_mrp.cpp`: at w = 0.125 and at the GS window's sides).
  Before 13 December they were divided as they were: a vertex behind the camera landed anywhere and the 16 bits wrapped, a
  triangle across the whole screen. "No room" is not rare: the templates' buffer (64 MB, every template drawn since it was last
  emptied) fills once in level 4's tour. The records of the game's clipping chain also get the GS's Z, which their rows do not
  have (z = w - 2): with it the drawing took them for another projection's and put them at the far plane. Forced with
  `RAC2_MRP_TIE_TPL_MB=1` on levels 1, 4 and 7 (Radeon 890M), pixels more than 32 / 255 off the normal run's: 736,593 to 22,
  1,386,301 to 519 and 991,184 to 4,371 in the worst picture of each.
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

## The instances straight from the chain (`runtime/mrp/world_direct.h`, 2026-11-09)

The tie and shrub instances no longer go through VU1 to become the MRP's records. The DMAC's walk of the frame's VIF1 chain asks
`world_direct_chain` at each tag (`rc_hw.h` `hw_set_vif1_chain_hook`); in the tie pass's `world_tie_chain_a` part and in the shrub
pass's chain (their ranges noted by `world_tie_pass` and `world_shrub_pass`, each the frame's and the frame before's, checked by
their first tag still being there) it reads a class's block whole:
- **ties**: the class part up to its MSCAL 6 / 8 (the REFs of the class's LOD packet, unpacked), then its instances, three tags
  each -- the matrix's REF (6 quadwords: the rows, +4.x the morph factor, +4.y the alpha, +5.w the fog), the colours' REF (V4-8, a
  colour a vertex), the start's CNT (MSCAL 0);
- **shrubs**: the class (a REF of its packet with BASE / OFFSET, a CNT with MSCAL 0x11 or 0x15), then its batches -- a CNT unpacking
  the count, per instance the matrix's REF (5 quadwords, the fifth overwritten by colour 0, whose alpha is the instance's) and the
  colours' REF, a CNT with MSCALF 0x63.

A block's key is its class part's tags and the data they send (the ad-gifs hold run-time texture addresses). The first time a
key is met its block goes to VU1 as before, the key ahead of it in the VU1 stage's queue (`Stage::kWorldKey`); the record the
hand port makes for its first instance (`tie_put`) tells the key's template and start. From then on the walk makes that class's
records itself -- the rows as operands (row 3 clamped), the morph factor, FTOI4 of the fog, the colours' bytes (a shrub's by the
template's colour index, B's w; its fog worked out on the VU1 stage with the pass's constants, vf29 / vf30, `world_direct_shrub_fog`)
-- and puts them in the VU1 stage's queue in the data's order (`Stage::kTie`, `Stage::kShrubRaw`), the tags of those instances
not handed on at all. A block is left to VU1 whole when an instance is one the hand port does not draw as a record (a tie's alpha
other than 0x80, a shrub class of 6 vertices, colours fewer than the vertices name).

**VU1's memory stays the original's.** The first version left whole blocks out of VU1. Level 4 then differed at vsync 2,170 and
the game's thread stopped at 2,172; with the shrubs too the GPU's ring timed out (`[gs-vk] vkQueueSubmit failed (-4)`). The
records were right (`RAC2_MRP_WORLD_SHADOW=1`: each made from the chain and compared with the VU1 stage's for the same instance,
the chain drawn as before -- level 4, 1,048,576 records, 0 different); what changed was what the programs after the world read of
VU1's data memory: the next frame's first tfrag records read quadwords their unpacks do not write (docs/mrp-performance.md, "The
VU1 stage and the MRP reader"), and a shrub class of 6 vertices one colour from outside its record. On VU1 those hold what the
ties' and shrubs' unpacks and class programs left -- with them gone, other data, and with it a tfrag drawn from garbage. So a block
still sends VU1 what decides its memory: the class part (the unpack and the class start, as before) and its last instances --
a tie block's last two (the records' unpacks fill the VIF's double buffer, the last two both halves; an instance handed on as a
record has no vertex written by the program), a shrub block's batches from the first whose record area a later batch of the same
half does not write over whole (the areas alternate batch after batch) and at least its last two. The instances before them are
records made by the walk, and VU1 is told how many it left out (`Stage::kTieSkip`, `Stage::kShrubSkip`): `vu1_tie_skip` /
`vu1_shrub_skip` (src/game) apply what their tags and starts leave besides that memory -- the VIF's STMOD and TOPS double buffer,
the data memory's write count (`data_gen`), the instance draw's registers (the output buffers' and records' rotation, the end
markers; the shrubs' kick offsets and the record base at mem[1].y).

`RAC2_MRP_WORLD_VU_HASH=<file>` writes, at each end of the world's chain, a hash of the world's VU1 -- its 16 KB of data memory,
its registers, the VIF's state; `RAC2_MRP_WORLD_VU_REF=<file>` compares a run's with them and stops at the first that differs.
Against `RAC2_MRP_WORLD_DIRECT=0`, the scripted run to vsync 3,000 (level 4 to 2,400), the same every time:

| level | the world's runs compared | tie instances made by the walk | shrub instances | blocks left to VU1 whole (unknown classes among them) |
|---|---|---|---|---|
| 1 | 2,856 | 1,364,180 | 5,516,250 | 100,116 ties (923), 51,880 shrubs (12,369) |
| 4 | 1,056 | 257,054 | 544,595 | 105,570 ties (2,730), 19,134 shrubs (778) |
| 7 | 2,856 | 559,566 | 2,079,015 | 127,325 ties (2,311), 29,466 shrubs (2,457) |
| 12 | 2,856 | 1,071,089 | 2,847,515 | 94,120 ties (921), 9,151 shrubs (307) |
| 17 | 2,856 | 683,871 | 973,315 | 137,741 ties (1,373), 56,903 shrubs (1,164) |
| 22 | 2,814 | 865,009 | 85,210 | 39,727 ties (3,636), 108,336 shrubs (690) |

(The counts are the walk's report at its last power of two; a tie block of two instances or fewer has nothing to leave out.)
The other levels but 18 (2, 3, 5, 6, 8 .. 11, 13 .. 16, 19 .. 21, 23 .. 26), the same way to vsync 2,800: the same at every
run's end. Level 14 first stopped at its fourth run: a chain built at vsync 2,048 and sent at 2,060, past a loading pause, is
not the world's for the DMA's sink (`world_chain_at` keeps a range 4 vsyncs) and goes to VU1 itself; the walk now takes only what
the sink takes for the world's too.
The pictures (2560 x 720 at 32:9, levels 1, 4 and 22 every 300 vsyncs from 2,400 to 3,300): the same as the build before's, byte
for byte, 12 of 12 -- what differs from `RAC2_RENDERER=replica` differed before, as above. The
port checker's runs, the state check of level 1 (`RAC2_MRP_WORLD_STATE_CHECK=1`: every primitive and record the same, vsync by
vsync, to 2,700, the ties straight from the chain) and the shadow comparison above agree.

Switches: `RAC2_MRP_WORLD_DIRECT` 3 (the default with the world drawn natively: ties and shrubs), 1 the ties only, 0 as before;
`RAC2_MRP_WORLD_SHADOW=1` (testing, above); `RAC2_MRP_WORLD_DUMP=<vsync>` (testing: that vsync's world tags, their VIF codes, the
blocks and what was done with them); `RAC2_MRP_WORLD_STATE_TFRAG=1` (testing, with `RAC2_MRP_WORLD_STATE_CHECK`: a tfrag's record
hashed by the packets it draws, not its image's bytes).

What it is not yet: the passes still build their chain (the culls and chain builders kept instruction for instruction), and
the walk reads it back -- one pass over the tags, on the game's thread, where VU1's interpreter of the VIF codes and the hand
ports' copies used to run; the tfrags went through VU1 (below, "The tfrags straight from the chain" and "The world off VU1");
the sky's and the far shrubs' chains likewise.

## The tfrags straight from the chain (`runtime/mrp/world_tfrag_direct.h`, 2026-11-09)

The walk above hands the tfrag pass's chain (its range noted by `world_tfrag_pass`: its reserved tag to the cursor at its end) to a
VU1 of its own on the game's thread. What that chain holds (level 1, every frame):
- the visible textures' uploads (DIRECT), the view unpacked at 5 and 0x14d, an MPG of the tfrag program (image c7b7978a49046dbd,
  938 quadwords) ending in its start 0x000 (registers only: vi14, vi1, vf3, vf4 from 0x298), the constants at 0x290;
- per piece three REFs whose data are VIF codes themselves (UNPACK V4-16 / V4-32 / V3-16 / V4-8 with STROW and STMOD 1's offsets,
  the cycles 4/4 and 2/1) and a CNT with FLUSHA, MSCAL 0x006 .. 0x014;
- then BASE 0, OFFSET 0 and an MPG of another program (5be2f08edb5dd722, 479 quadwords: the clipping program, for the pieces the
  cull put in its clip list), its constants, and its pieces with MSCAL 0x002 -- whose program writes its output buffers (0x2a0 ..)
  and kicks GS packets, drawn as before.

The walk's VU1 takes the VIF codes as VU1 does (`vu1::vif1_command`; the starts' VIF part as `start_program`'s; the MPGs into its own
micro memory, not counted in `g_micro_gen`, the VU1 stage's ports' key). At a start of the tfrag program -- while that micro memory
holds its code as the hand port's registration checks it (`src/game/ports.cpp`: the program's range and the emitter's) -- the record
is made from its memory as `vu1_tfrag` makes it, and the input buffer left as `tfrag_after` leaves it. The record goes into the VU1
stage's queue (`Stage::kTfragRec`, on to the reader as `tfrag_put`'s), the tags the walk took are not handed on. Where the walk's
records end -- it leaves the tfrag chain, the DMAC's chain stops (`rc_hw.h`: the hook asked once more with `kDmaChainEnd`), or a tag
comes that the walk does not take -- what they wrote goes to the VU1 stage (`Stage::kTfragSync`: the quadwords, the VIF's fields
their codes set, `data_gen`'s rise) and is applied there before anything after it. VU1 takes: the other program's starts, the tfrag
program's 0x000 / 0x002, a tag with DIRECT or MPG among the walk's codes, more than one start in a tag; the walk then follows that tag
(another program's start: nothing of the memory known any more). A record is made by the walk only when every quadword its expansion
reads (`tfrag_after_reads`: the steps' accesses and the emission's walk without its arithmetic) was written in this run and lies in
its image or the constants; otherwise VU1 makes it, what the walk wrote before handed on. The VIF's state before the run is not the
walk's: the codes that need a field not set in the run (a cycle, BASE and OFFSET before a TOPS-relative unpack or a start) give the
run to VU1; the run's first unpacks take STMOD 0, as the game's chain does (checked at each run's begin item).

**What a record reads.** On levels 1 and 7 every record (31,396 and 22,091) reads only its own piece's unpacks, the view's four rows
and the constants: a piece's record image is the level's data for it, the frame's view and the pass's constants -- nothing left in
VU1's memory by the pieces before it or by other programs. (The tfrag reads of other programs' memory the world's own VU1 showed, in
"The world's chain on a VU1 of its own" above, are of quadwords the expansion does not read.) The clipping program's pieces: at most
9 a run on level 1, 7 on level 7 (its list holds 127; the cull drops the next ones).

Checked:
- `RAC2_MRP_WORLD_TFRAG_SHADOW=1` (testing: the chain sent to VU1 as before, the walk's records compared with VU1's -- their start and
  base, their packets (`tfrag_expand`), the quadwords the expansion reads -- and each sync's quadwords and VIF fields with VU1's at that
  point): levels 1 and 7 to vsync 3,000,
  12, 17, 19, 22, 2, 9 and 14 to 2,600 -- 66,240 / 57,800 / 59,885 / 162,804 / 107,366 / 11,987 / 66,347 / 83,813 / 35,417 records,
  0 different; 10,765 / 8,767 / 1,491 / 4,292 / 7,758 / 2,685 / 3,598 / 4,806 / 8,341 syncs, 0 different; none read a quadword the
  run had not written. (Level 14's 18 VU1 records with none of the walk's: its chain sent past the loading pause, not the world's.)
- the world's VU1 against the build before's (`RAC2_MRP_WORLD_VU_REF`, above): the same at every end of the world's chain -- levels 1 (2,856 runs), 4 (2,256), 7 (1,656), 12 (1,656),
  14 (1,623), 17 (1,656), 22 (1,614); on level 17 the walk took 547,954 of the tfrag chain's 560,670 tags (to its 512th run), on level
  1 139,596 of 191,578 (the rest: the textures' uploads, the MPGs, the clipping program's pieces). The first version did not hand
  on the VIF's `next_pc` (MSCNT's address, the last MSCAL's): levels 12 and 22, whose runs end with a start of the walk's, differed
  in it
- the pictures (2560 x 720, every 300 vsyncs from 2,400 to 3,600, levels 1, 4, 22): the same as the build before's, byte for byte, 15
  of 15; the EE's memory (level 1, vsyncs 2,200, 2,500, 2,700): the same, byte for byte

**Why it was off** (now on by default in its lean form, without `tfrag_after` and the reads' check: "The world off VU1" below). Against the build before, at the player's settings (5120 x 1440, the scripted pad, host frames 2,401 .. 3,000, one pair
a level, the machine shared): the game's thread +0.3 .. +2.0 ms a frame (levels 1, 7, 12, 19, 17: 14.4 -> 14.7, 14.3 -> 15.7, 13.3 ->
15.0, 13.7 -> 15.8, 12.6 -> 14.5), the VU1 stage 0 .. -1.8 ms (12.7 -> 11.6, 12.4 -> 12.4, 12.2 -> 10.4, 11.1 -> 10.3, 15.1 -> 14.7), the
vsyncs a second within the machine's spread. The walk does on the game's thread what the VU1 stage did -- the unpacks (STMOD 1's offsets take
`unpack`'s general loop), the record's 0x148 quadwords copied, `tfrag_after` -- and adds its own (the reads checked, the sync): on level
17 its game's thread spent about what the VU1 stage saved. What would cut the work rather than move it follows from what a record reads:
the pieces' images kept per piece (the level's data do not change), the reader and the GPU given the piece, its start, the view and the
constants each frame -- rac1-native's resident tfrag plans -- and the VU1 memory the run leaves (the sync) shown not to be read before
it is left out.

## The world off VU1 (`RAC2_MRP_WORLD_RESIDENT`, 3 by default, 2026-11-09)

The two sections above kept the world's VU1 the original's quadword for quadword: a tie block still sent VU1 its class part and its
last two instances, a shrub block its class and its last batches, and the walk's tfrag records stayed off (their game-thread cost).
That exactness was for what reads VU1's memory later -- and what reads it is now known: every tfrag record reads only its own piece's
unpacks, the view and the constants (above), and nothing after the world reads what it leaves ("The world's chain: does anything after
it read the state it leaves?"). So the world's programs need not run at all for what the walk draws itself:
- **bit 1, the ties' and shrubs' blocks taken whole** (the ties' from the last block VU1 draws in the frame on, below): a block of a known class (its key learnt once, at its first sight, from the
  record VU1's hand port makes -- the template that from then on lies in the GPU's template buffer, `tie_tpl_`) becomes its instances'
  records and nothing else: no class unpack, no class start, no instance start on VU1; per frame only the instances (rows, morph
  factor, fog, colours) go to the MRP, the vertices worked out by `tie.vert` from the resident template. A block with few instances
  is taken too (before, a tie block of two instances or fewer and a shrub block with no batch to leave out went to VU1 whole);
- **bit 2, the tfrag records made by the walk "lean"** (`world_tfrag_direct.h` `tfrag_direct_lean`, `lean_tag`): a run's setup --
  the textures' uploads, the view, the MPG of the tfrag program and its start 0x000, the constants -- goes to VU1 as before and the
  walk's VU1 follows it; from the run's first piece on the pieces' tags are the walk's alone: their unpacks into the walk's VU1 (the
  pieces' formats -- V4-16 / V4-32 / V3-16 / V4-8, STMOD 1's row added, the cycles 4/4 and 2/1 -- on a loop per format, `fast_unpack`,
  the words `vu1.cpp`'s `unpack` writes), each start's record put in the VU1 stage's queue straight from that memory (its image and the
  constants: one copy on each thread, `Stage::kTfragRec` with bit 30) -- no `tfrag_after`, no check of the reads, and nothing of the
  pieces' memory handed on (nothing reads it), only the VIF's state before anything VU1 takes (one `Stage::kTfragSync` a run). From an
  MPG of another program on (the clipping program, after the pieces) the run is VU1's, the walk not following. `RAC2_MRP_WORLD_TFRAG=0`
  turns the walk's tfrags off.

0 is the path before (the world's VU1 the original's, the tfrags through VU1).

**What a skipped class still owes VU1.** VU1 draws what the walk does not take: a class not learnt yet, a shrub class of 6 vertices,
an instance the hand port does not draw as a record. Those read registers the classes before them leave:
- the shrub program's class start (0x011 / 0x015, `vu1_shrub.cpp` `vu1_shrub_class_skip`) swaps its class buffer, `vi11 = 0x7a -
  vi11` (0x002 / 0x078), while the chain picks the buffer the class is unpacked into by its BASE (BASE then OFFSET 0: TOPS = BASE at
  once) -- the two alternate together. With classes left out and nothing told, the next class VU1 drew looked for its header in the
  other buffer: a count from another class's data, the generated port looping on it, the stage's queue growing to 7 GB in two
  seconds (level 1, vsync 2,051). Each class taken whole now sends the VU1 stage an entry (in `Stage::kShrubSkip`'s counts: bit
  31, the start and the BASE) that does what the class start leaves for the next: the VIF's BASE, OFFSET and start, vi11 swapped,
  vf17's x and z (the output buffers: `vf0 - vf17.x - vf17.y + vf30.x`, the VU's arithmetic), the record base at mem[1].y (0x17b /
  0x0ee) -- and its batches' entries as before (the record areas' alternation, vf17's rotation). The rest the next class start sets
  anew (vf28, vi12, vi13; vf29 / vf30, the fog's constants, are the pass's: start 0x000);
- the tie program's class start (0x006 / 0x008) turns its output buffers too: vf21 from (x, y, x, y) to (y, t, y, t), t = vf23.x - x -
  y, three buffers (0x162, 0x22e, 0x2fa), the rest set from the class's header (measured on level 7: every register a class start
  changed, before and after). With classes left out and nothing told, level 7 hung at vsync 2,048 (a class VU1 drew after them looping
  on the VU1 stage's thread). A block taken whole sends `Stage::kTieSkip` its class part's starts besides its instances (bit 31,
  `vu1_tie_skip`): their VIF part and vf21 turned. And the tie chain is taken whole only **after the last block VU1 must draw** in the
  frame (`tie_scan`, at the chain's first block: a class not learnt yet -- the keys hold the frame's texture addresses, so a class is
  learnt anew now and then --, an instance not a record, a tag that starts the program outside a block): the blocks up to it go as
  before, VU1's state the original's. `world_tie_chain_b`'s chain, after it, runs the same program on what chain a left;
- **the blended ties**: some classes are preceded by a sequence of their own -- MSCAL 0x004, MSCALF 0x00c, a CNT of data, MSCAL
  0x00e (alpha 0x68: ties drawn blended over others) --, which the walk took for part of the next class part; learnt with it, the
  class's block taken whole left those draws out (level 7: 7 primitives a frame). A class part is now only REFs and the starts
  0x004 and 0x006 / 0x008; any other start makes the tag one VU1 draws;
- **the program**: the shrub chain loads a second program midway (an MPG of 202c265b05300479, image 367c030231d09959, no hand port:
  its instances drawn by the generated port, the far shrubs' pixels), whose classes are the same data and tags as the first
  program's. A class key now holds the program the walk last passed an MPG of (`note_program`); without it the walk drew 202c's
  blocks as 617e's records (level 1: 17 primitives a frame different).

**What still differs: a 6-vertex shrub's vertex 3.** The shrub program draws a class of 6 vertices on a path that adds the record's
base twice to vertex 3's colour index (`vu1_shrub.cpp`: the hand port does the same): that colour is read from VU1 memory outside the
record -- 2r + 10 + i, in the other record area or the output buffers, what earlier classes' records and packets left there. With
those classes no longer on VU1 the quadword there is another stale one, so that one vertex's colour differs from the original's.
Level 1, vsync 2,060: 46 of the 70 such records. `RAC2_MRP_WORLD_STATE_SHRUB6=1` (testing, with `RAC2_MRP_WORLD_STATE_CHECK`)
leaves that colour out of the hash. The pictures below show none of it (25 of 25 the same).

**The near-camera variants (bit 4, 2026-11-10).** Two more programs draw the world's instances near the camera, for their clipping:
`world_tie_chain_b`'s chain (the clipping program 736ffd33c9602310, after its MPG and start 0x010) and the shrub chain's second program
(202c265b05300479, after its MPG; its class start the same as 617e's, instruction for instance, its init loading three constants
more). Their blocks are the same tags and class data as the plain programs' -- chain b's class part one REF more (V4-8 at 0x01e, the
clipping program's own), left out of its key -- but **their rows are the view's clip space**, not the GS's: the clipping program clips
in it, then puts the vertex on the screen with a viewport its setup unpacks (chain b: 10 quadwords at 0x3c6, +7 the centre, +8 the
scale; the shrubs: 6 quadwords at 0, +4 the centre, +3 the scale: (2048, 2048) and (1024, 832), the guard band 4 times the screen;
measured from the matrices -- chain a's translation ~1.3e7 / w ~6,600, chain b's ~160 / ~160). Drawn as the plain programs' records
with `clip_to_gs`: x' = x * scale.x + w * centre.x, y' likewise, z and w as they are (the native world's depth is 1 / w), the fog as the
record has it. Before that conversion a near rock wall on level 1 was missing and a sign on level 7 covered the screen black.
- chain b is the walk's past its last VU1 block, as chain a (its own scan); its classes are learnt from chain a's (its program has no
  hand port: chain b sends no keys), so a class seen only near the camera stays VU1's;
- the second shrub program's blocks are the walk's whole when the first program's template of their class is known (the same rule:
  no keys of their own), VU1 told of their class starts as the first program's (`vu1_shrub_class_skip`).
The GPU now clips what the clipping programs clipped: the pictures differ there, on the nearest objects only. Against polish's, every
300 vsyncs from 2,400 (bit 4 on, the default): levels 1, 4, 7 0 .. 0.04 % of the pixels off by more than 8 (0.8 .. 11 % by less: the
near rock wall's, the stones', a post's texels and edges, now clipped and interpolated by the GPU), level 21 the same, level 22 the
same but at 3,600 -- the camera against a tie wall filling the screen: 67 % of the pixels off, by 1 for most (0.27 % by more than 8).
Before the conversion of the rows (the first try): 20 % and 82 % of the pixels, the wall missing, the sign black. With bit 4 off
(`RAC2_MRP_WORLD_RESIDENT=3`) the state check is as before: levels 1 and 7 to 2,800, the same every vsync. EE memory (levels 1 and 7,
the default): the same as polish's.

| level | 736ffd33 (chain b's ties) | 202c265b (the near shrubs) | VU1 stage, ms a frame (polish -> this, bits 1 2 4) |
|---|---|---|---|
| 1 | 0.81 -> 0.11 | 0.98 -> 0.39 | 10.49 -> 6.34 |
| 7 | 1.35 -> 0.27 | 0.48 -> 0.00 | 11.51 -> 7.56 |
| 4 | 1.08 -> 1.02 | 0.17 -> 0.15 | 13.32 -> 8.87 |

(VU1 ms a vsync, `RAC2_PASS_STATS=2400`, one run each.) Level 4's chain b keeps a class every frame that is seen only near the camera
(never in chain a: not learnt), so its blocks before that one stay VU1's; templates for those from `world.mrpw`'s exported packets
(by their content, as the native world finds its templates' geometry) would take them too.

**Not done**: the tfrags' clipping program (2a1b011291666a63, image 5be2f08edb5dd722: the clip list's pieces, 0.29 ms of VU1 a vsync on
level 1) still runs on VU1 -- its pieces would need a tfrag start of the plain program's (their form: near or far) and their view as
the plain program's, neither found yet. The ties' blocks before a frame's last VU1 block (above) and the classes seen only near the
camera too. The templates are learnt at a class's first sight, not at the level's load: the class keys hold the frame's texture
addresses, which the level's data do not.

**Checked** (`RAC2_MRP_WORLD_STATE_CHECK=1`, `RAC2_MRP_WORLD_STATE_TFRAG=1`, `RAC2_MRP_WORLD_STATE_SHRUB6=1`, `RAC2_MRP_WORLD_RESIDENT=3`
against `=0`, every primitive and record per vsync, the scripted run): levels 1, 7, 21 and 22 to vsync 2,800 (level 21 also to 3,310), level 4 to 2,400 -- **the same, every vsync**. Taken whole by the walk
on those runs (its reports at their last power of two): level 1 904,866 tie and 4,205,458 shrub instances, 31,396 tfrag records; level 21
290,627 / 507,904 / 709,632; level 22 873,643 / 467,023 / 11,259; level 4 395,797 / 852,984 / 12,702. The tie chains taken whole from
their first block: level 7, 182 of 512 (the rest from after their last block VU1 draws: the blended ties are on screen in most frames).
- The pictures (2560 x 720 at 32:9, every 300 vsyncs from 2,400 to 3,600, an empty memory card): levels 1, 4, 7, 21, 22 the same as
  polish b054b6c's, byte for byte, 25 of 25 -- once, level 21 at 3,300 differed in 2.9 % of its pixels by 8 at most, with the state
  check the same to 3,310; the same binary again: 5 of 5 the same (the drawing's, not the world's data).
- The EE's memory (levels 1 and 7, vsyncs 2,200, 2,500, 2,700): the same as polish's, byte for byte.
- Tried and dropped (every known tie block taken whole wherever it lies, VU1 told of the skipped class starts' vf21):
  level 7 hung at vsync 2,051 -- a tie class start leaves more than vf21 that a later VU1 block reads; hence the split above.

**Measured** (polish b054b6c against this; `RAC2_PASS_STATS=2400`, vsyncs 2,400 .. 3,010, and the profiler in the same runs; the scripted run, 5120 x 1440, two runs a level interleaved, the
machine shared with other sessions' builds and runs (the VU1 stage's time is the profiler's, host frames 2,401 .. 3,000):

| level | VU1 stage, ms a frame | all VU1 programs | shrubs (617e) | ties (e69a) | tfrags (f42c) | the game's thread | vsyncs a second |
|---|---|---|---|---|---|---|---|
| 1 | 10.67 -> 7.56 | 6.05 -> 4.03 | 1.40 -> 0.15 | 0.92 -> 0.08 | 0.11 -> 0.00 | 13.20 -> 13.11 | 42.5 -> 39.0 |
| 7 | 11.35 -> 9.07 | 6.56 -> 4.94 | 0.88 -> 0.04 | 2.18 -> 1.37 | 0.09 -> 0.00 | 14.25 -> 14.55 | 52.7 -> 52.0 |
| 21 | 14.64 -> 9.98 | 8.31 -> 5.70 | 0.29 -> 0.01 | 0.72 -> 0.18 | 1.77 -> 0.00 | 10.04 -> 11.05 | 64.0 -> 67.5 |
| 4 | 11.46 -> 8.41 | 6.66 -> 4.63 | 1.02 -> 0.08 | 2.96 -> 1.93 | 0.12 -> 0.00 | 13.72 -> 13.54 | 57.6 -> 57.5 |
| 22 | 8.31 -> 6.79 | 4.43 -> 3.16 | 1.15 -> 0.01 | 1.32 -> 1.19 | 0.05 -> 0.00 | 11.00 -> 10.56 | 51.6 -> 57.4 |

(The programs' column: `RAC2_PASS_STATS`, the VU1 time a vsync; the VU1 stage's other time is the VIF's codes and the records' items.)
What is left of the ties on levels 4, 7 and 22 is the blocks before the frame's last block VU1 draws (the blended ties, above). Level
21 was the VU1 stage's (docs/mrp-performance.md's idle sweep): its tfrags are now the walk's, the game's thread +1.0 ms for them
(the lean walk first cost +4.0: the run's memory handed on, three copies of each record, `vu1.cpp`'s general unpack loop for STMOD 1
-- now the setup VU1's, one copy, a loop per format). The other levels are the MRP reader's or the GPU's; their vsyncs a second move
with the machine (level 1: the reader's time, the bound there, varied 22.6 .. 27.0 ms between runs of either build; sampled, its
functions' shares are the same in both).

## The ties and shrubs batched for the MRP reader (`RAC2_MRP_TIE_BATCH`, 1 by default, 2026-11-10)

With the world off VU1 the MRP reader bound levels 1, 3, 4, 12 and 17; sampled on level 1 (`RAC2_SAMPLE_THREAD="MRP reader"`,
polish 52625d5), `Gs::tie_draw` held 40 % of its time and the records' intake (`tie_get`: the record, its colours copied) another 15
.. 20 %. Its cost is per primitive -- one per group of each instance: the group's A+D writes and state, the mip levels from the
instance's |w| bounds, the texture's lookup, the primitive copied to the drawing's queue with its textures' shared pointers (their
atomic counts 12 % of tie_draw), the GS memory's lock per record. The GPU already draws them from the templates it keeps (`tie.vert`:
per vertex its instance's record and its template's vertex).

Now the GS stage gathers the world's records of one template that come one after another (`gs_stage`: up to 256, the same start,
not a moby chunk, not ADC'd) and hands them to `Gs::tie_draw_batch` at once: per group its state worked out once (the template's),
the instances' mip levels each, and one primitive of type 9 per run of instances whose levels are the same (`Primitive::tie_n`,
`tie_b0`: the instances in the first record's `TieDraw::batch`). The drawing (`GsCore::draw_inner`, shared code: a loop) writes the
group's vertex references for each instance in turn -- its record in `tie_inst`, then (instance, vertex) per vertex, as before --,
and takes a batch apart into its instances wherever one instance's own path is needed (drawn on the CPU, a texture inside its
target, the coverage checks, the vertex check). So the order changes within a batch only: a template's groups each for every
instance, where the PS2 drew every group of one instance, then the next. `RAC2_MRP_TIE_BATCH=0` draws each record as before; the
world's state check turns it off (it reads each primitive; `RAC2_DUAL` did too, until the engine's GS).

A first try took the batch's mip levels together (one primitive per group): the uploaded levels' base moved, the texels 1 .. 2 off on
every tie (21 % of the pixels on level 1). A second reused the primitive the sink had taken: blurred textures, foliage missing.

Checked against polish 52625d5 (2560 x 720, every 300 vsyncs from 2,400 to 3,600): levels 3, 17, 22 the same, byte for byte; level 1
0.007 .. 0.08 % of the pixels off (0 .. 0.014 % by more than 8: the hanging moss, alpha-blended, its groups in another order), 4 and 7
0.001 .. 0.011 %, 12 0.03 .. 0.06 % and at 3,600 2.6 % by 8 at most (edges where coplanar groups meet). EE memory on levels 1 and 7
(vsyncs 2,200, 2,500, 2,700): the same.

The profiler, host frames 2,401 .. 3,000, 5120 x 1440, one run each on the shared machine, polish -> this:

| level | MRP reader, ms a frame | drawing | vsyncs a second |
|---|---|---|---|
| 1 | 30.84 -> 13.80 | 25.11 -> 11.61 | 32.1 -> 59.6 |
| 3 | 13.71 -> 12.57 | 12.33 -> 9.94 | 65.1 -> 61.0 |
| 4 | 15.12 -> 13.81 | 15.01 -> 12.21 | 56.4 -> 48.1 |
| 12 | 24.47 -> 14.11 | 20.83 -> 13.17 | 40.5 -> 57.6 |
| 17 | 15.82 -> 15.05 | 14.85 -> 13.29 | 47.1 -> 50.0 |

On levels 3, 4 and 17 the ties were a small part of the reader (the mobys', the 2D's): they move with the machine there. Level 4
again, two pairs interleaved: 42.3 -> 45.9 and 46.0 -> 47.4 vsyncs a second (the reader 17.1 / 19.5 -> 14.9 / 14.2 ms, the drawing
17.0 / 20.4 -> 12.7 / 12.4), the GPU its bound now.

**Still not done** (asked in the same round): the templates at the level's load from `world.mrpw`, the classes seen only near the
camera, the tfrags' clipping program. All three need what VU1 makes of a class or a piece without VU1: `world.mrpw` holds a class's
geometry (what `world_asset_geometry` puts into a template), but a template is also its GIF packet as the class start writes it into
the output buffers (the skeleton, the vertex slots, the groups' A+D writes and strips: `TieTemplate::skel`, `slot`, `plan`) -- made
today by the tie program on VU1 at a class's first sight. Making it from the class's packet in EE memory means the class start's
layout done natively (the next step for both: a near-only class then learnt from chain b's own data); the clipping tfrags need their
pieces mapped to the plain program's starts. With the VU1 stage the bound on no level, they would cut VU1 time only (0.1 .. 1.0 ms a
vsync: 736ffd33 on level 4, 2a1b0112 0.1 .. 0.3).

## The world's walk on the game's thread (`RAC2_MRP_WALK_FAST`, 3 by default, 2026-11-10)

With the reader cheap (above) the game's thread binds levels 2, 3, 7, 9, 12, 17, 26. Sampled on its own CPU time (`RAC2_SAMPLE_THREAD=
"game (rac2-boot)"`, `RAC2_SAMPLE_CLOCK=cpu`, vsyncs 2,400 .. 3,010, polish b3b3aac) and put on source lines (addr2line -i, the first
frame in the walk's files): `world_direct_chain` was 24 % of the thread on level 5 and 12 % on level 2, `tfrag_direct_tag` 2 .. 4 %,
the lighting's VU0 micro program (`world_tie_lighting`'s three VCALLMS) 1.6 .. 2.4 %. The walk's lines that cost were misses of the
cache, not arithmetic:
- per tie block and frame, `class_hash`'s map (`seen[sig]`), `known`'s map (`mine.find`) and the template's vertex count
  (`k.t->verts.size()`): three lookups in node-based maps and a pointer chase, 7.5 % of level 5's thread; the class data compared
  with last frame's (`memcmp`), 3 %;
- the instances' tags read twice (the parse, then the IRQ test and the records), the class part's starts counted again per block;
- each shrub block's template walked for the colours its vertices name (`need`), and per instance the vertices' colour indices read
  52 bytes apart;
- `direct_tie` / `direct_shrub`: a colour vector filled with zeros, copied in, then copied again by `Stage::put`, whose own resize
  zero-filled every record's bytes before they were written (the "vectors resized and zero-filled");
- the lean tfrag walk unpacking every piece into its own VU1 (`fast_unpack`, 5 KB written a piece) to copy the 5.2 KB record into
  the VU1 stage's queue, which copied it again into the GS stage's.

Bit 1 (the ties and shrubs):
- one flat open-addressed table per class signature (`ClassSlot`, 32,768 slots, the data last hashed in one arena): its key (the
  same keys as `class_hash`'s), the template the VU1 stage learnt for its kind's key, the template's vertex count and the shrubs'
  colour count -- one probe a block;
- `tie_parse` keeps each instance's matrix and colour addresses, the colour counts and the least matrix size as it reads the tags; the
  whole block's records and the VU1 skip are made from those;
- a template's colour indices kept as one list (by template, they live as long as the GS);
- the records written straight into the VU1 stage's batch (`Stage::put_open`); the stages' batches no longer zero-filled (an
  allocator that leaves a resize's bytes as they are -- `rc_gpu.cpp`, shared, small).

Bit 2 (with the lean tfrag walk, `world_resident_mode` bit 2): the game's thread keeps only the VIF's state of the walk's VU1 (the
unpacks' registers, the starts' double buffer) and hands each tag it takes or follows on as it is, with that state before it
(`Stage::kTfragRaw`, a new kind at the enum's end); the VU1 stage keeps a VU1 of the walk's of its own, replays the tags on it (the
same `fast_unpack` / `vif1_command`) and makes each start's record from its memory as `record_raw` did. The same records in the same
places of the data; the game's thread copies a tag's packed data (V4-16 / V3-16 / V4-8) instead of 5.2 KB a piece.

`RAC2_MRP_WALK_FAST=1`: bit 1 only; `0`: as before.

### The lighting's VU0 program native (`src/game/ovl/world_tie_light.cpp`)

`world_tie_lighting` (the ties' lighting lists) calls VU0's micro 0x058 and 0x084 for four instances each, in a software-pipelined
loop, and 0x0b0 for the last one. 0x058 and 0x084 ran on the generated program's fast form with its cycle-by-cycle pipeline; 0x0b0 has no fast entry and its
run goes past the generated program's range (0x0b1 .. 0x0c8): the interpreter (`execute_cop2_instruction` in the samples). All three are straight runs (no
branch; 0x0b0's an RSQRT whose Q the run reads later). They are now C++ on four lanes, transcribed from `vu2cpp.py`'s
instruction-by-instruction form of the image (fce451ebf0c49264) -- one statement an instruction, its address beside it -- with
vun's operand / result clamping (`cop4`, `fin`), no fused multiply-add, the MAC flag the last FMAC op's and the status flag's sticky
bits every op's (`vun::FinAcc`), RSQRT's flags at its issue. `vu0::call` runs a program to its end at the VCALLMS; this does the same.
It runs only while VU0's micro memory holds those 113 instructions (checked each call), else `vu0::call`.
`RAC2_TIE_LIGHT_CHECK=1` runs both from the same state and compares every register, ACC, I, Q and the flags;
`RAC2_TIE_LIGHT_SELFTEST=<n>` (testing) puts n random states per entry (zeros, denormals, Inf / NaN, integers, floats of every size)
through both at the first call; `RAC2_GENERATED=world_tie_light` runs VU0's program instead.

Checked: level 2 to vsync 2,700, 262,144 calls (0x058 133,989, 0x084 128,155), 0 differ; level 5 to 2,900, 262,144+ calls, 0
differ; the self-test, 20,000 random states per entry, 0 differ -- 0x0b0 there only: no call of it on level 2 or 5 (the loop around it
is another list's, per vertex).

Time a call (the self-test's 200,000 states per entry, one after the other): 0x058 104 -> 78 ns, 0x084 106 -> 77, 0x0b0 1,971 -> 49.
A first version clamped every operand and compared the micro memory with the expected code at every call (904 bytes): it was slower
than the generated program (116 ns a call before the comparison). Now the code is compared only when VU0's micro memory may have
changed (`vu0::micro_gen()`, a count the MPGs already kept for `port_for`: a one-line accessor in `runtime/vu/vu0.{h,cpp}`, shared) and
an operand one of the run's own ops wrote is not clamped again (the generated fast form's rule).

**Measured** against polish b3b3aac, the scripted run, 5120 x 1440. The game's thread's own CPU (`RAC2_SAMPLE_CLOCK=cpu`, a sample every
0.5 ms of it, vsyncs 2,400 .. 3,010; ms a vsync; one run each -- CPU time, so the machine's load moves it little):

| level | the thread | dma_send | world_direct_chain | tfrag_direct_tag | world_tie_lighting |
|---|---|---|---|---|---|
| 2 | 5.90 -> 5.79 | 1.73 -> 1.36 | 0.71 -> 0.46 | 0.25 -> 0.11 | 0.15 -> 0.13 |
| 3 | 6.80 -> 6.44 | 2.25 -> 1.89 | 0.74 -> 0.50 | 0.36 -> 0.15 | 0.01 -> 0.01 |
| 5 | 5.08 -> 4.25 | 1.90 -> 1.34 | 1.06 -> 0.65 | 0.09 -> 0.03 | 0.10 -> 0.06 |
| 7 | 6.44 -> 6.09 | 2.13 -> 1.85 | 1.11 -> 0.83 | 0.14 -> 0.07 | 0.03 -> 0.01 |
| 12 | 6.58 -> 6.22 | 2.50 -> 2.10 | 1.46 -> 1.16 | 0.37 -> 0.14 | 0.01 -> 0.01 |

Vsyncs a second and the game's thread busy (the profiler, ms a host frame, wall time), host frames 2,401 .. 3,000, the two builds
back to back, twice (the build before the lighting's last speed-up; the machine loaded: load 6, another project's runs):

| level | vsyncs a second, 1st pair | 2nd pair | game busy, 1st pair | 2nd pair | busiest after |
|---|---|---|---|---|---|
| 2 | 83.0 -> 75.4 | 82.4 -> 85.4 | 11.2 -> 12.7 | 12.0 -> 11.6 | game |
| 3 | 76.8 -> 72.0 | 76.2 -> 71.0 | 12.5 -> 13.4 | 12.7 -> 13.6 | game |
| 5 | 94.2 -> 86.9 | 94.0 -> 96.4 | 9.6 -> 10.7 | 9.9 -> 9.2 | game / GPU |
| 7 | 62.7 -> 69.8 | 62.1 -> 68.0 | 13.7 -> 12.9 | 13.7 -> 13.1 | game |
| 12 | 65.3 -> 66.5 | 65.8 -> 63.1 | 13.2 -> 12.9 | 13.2 -> 12.5 | GPU |

Level 7 gains in both pairs; 2 and 5 move both ways; level 3 is lower in both: its thread's busy wall time up 0.9 ms while its CPU
time went down 0.36 ms, so it waited for a core more (perhaps the VU1 stage's added work -- the tfrag pieces' unpacks moved there --
competing on a loaded machine). Not understood further; an idle sweep would tell.

**Still not done** (the leftovers, asked again): the templates at the level's load from `world.mrpw`, the classes seen only near the
camera (level 4), the tfrags' clipping program 2a1b0112. Unchanged from "The ties and shrubs batched" above: each needs what VU1
makes of a class or a piece made without VU1 (the class start's GIF layout; the clipping pieces' plain-program start and view), and
the VU1 stage binds no level. This round went to the game's thread, which binds.

**Checked**:
- Pictures (2560 x 720 at 32:9, every 300 vsyncs from 2,400 to 3,600, an empty memory card) against polish's: levels 1, 2, 7, 12, 17,
  22 the same, byte for byte; level 5 the same but at 2,400: 0.93 % of the pixels off by exactly 1, spread over a cutscene's blurred
  cockpit. Not the records': every tfrag record the same (their running hash), and bit 2's items sent to the VU1 stage and ignored
  there (the records still made on the game's thread) give the same difference -- the MRP's picture depends on where the VU1 stage's
  batches are cut (256 KB of items; more bytes in the queue move the cuts). Bit 1 alone: level 5 the same at every vsync.
- `RAC2_MRP_WALK_FAST=0` against the default: levels 1, 2, 5, 7 to 3,000 the same (level 5's 2,400 as above).
- EE memory on levels 1, 7, 22 at vsyncs 2,200, 2,500, 2,700: the same.
- The tie and shrub stats (instances drawn, classes let through) the same apart from the classes learnt a frame earlier or later.


## The ties' and shrubs' GPU pass (2026-11-10, sixth round)

The world's ties and shrubs are the GS's biggest pass on most levels (`RAC2_GPU_PASSES`). Where its time goes, level 4 (vsyncs
2,400 .. 3,000, 5120 x 1440; 3.98 ms a vsync, 1,700 draws, 967 K vertices, 314 K triangles, 13.6 M fragments): the GPU's clocks move
between runs with the machine's load (every pass by 10 .. 20 %), so each run's pass is read against a pass of fixed work in the same
run, the game's untextured full-screen sprites (`EE full-screen, untextured`: 96 vertices, 7.4 M fragments), as a ratio:

| testing variant (not kept), level 4 | ties / reference | |
|---|---|---|
| as it was | 7.20 | |
| no rasterization (the pipeline's rasterizer discard): the vertices and draws alone | 1.22 | 17 % |
| untextured | 5.45 | the texture reads 24 % |
| the depth test before the shader for every draw (the alpha-tested too, wrong) | 6.48 | the alpha test's late depth 10 % |
| AFAIL's second half not drawn (wrong) | 6.08 | 16 % (134 draws, 1.5 M fragments) |

The vertices' share differs by level: level 1 31 % (2.29 M vertices a vsync, 742 K triangles), level 22 5 % (362 K).

**Kept** (each with its switch, the old path at 0):
- **The world's ties and shrubs drawn indexed** (`RAC2_MRP_TIE_INDEXED`, 1 by default). They were drawn as triangle lists, every
  triangle's corner a vertex of its own: tie.vert ran up to three times for one vertex of a strip. Now each template group keeps its
  distinct references (`TiePlanRef::uref`, gouraud and flat apart: a flat triangle's corner carries its third vertex's colour) and the
  triangles' indices into them (`uidx`); an instance's group puts its distinct references and the indices (32 bits, a batch's own
  buffer, `Slot::idx`) and a batch is one `vkCmdDrawIndexed`. The same triangles in the same order, their corners in the same order.
  The coverage, check and moby paths as before; Metal draws as before (`GsCaps::indexed`).
- **tie.vert's world vertex without the GS's position** (`RAC2_MRP_TIE_VS_FAST`, 1 by default; flag 29 for a world tie): the world drawn
  natively takes its position from the clip vector, so the GS's position (Q times the clip vector, FTOI4, 16 bits, Z) is not worked
  out (its outputs the same; about 1 % of level 1's pass).

**Tried, not kept**: the depth tested before the shader for draws that discard but write no depth (AFAIL's failing half: the depth
test early is exact there) -- the fragments shaded the same (the failing half covers the pixels the passing half has just drawn at the
same depth), no time gained; each batch's instances nearest first (by their origin's w) -- the same fragments shaded, level 1's pass
slower.

**Measured** against polish 8c79917, the scripted run, 5120 x 1440, vsyncs 2,400 .. 3,000, two pairs per level (the machine loaded:
load 5 .. 9, another project on the same GPU), the ties' pass as its ratio to the fixed pass (ms a vsync in brackets):

| level | 1st pair | 2nd pair | vertices a vsync |
|---|---|---|---|
| 1 | 9.94 -> 9.49 (5.48 -> 5.64) | 9.55 -> 8.90 (5.20 -> 4.87) | 2.29 M |
| 4 | 7.17 -> 6.51 (3.92 -> 3.45) | 6.82 -> 6.77 (3.64 -> 3.59) | 0.97 M |
| 7 | 7.23 -> 6.65 (3.74 -> 3.37) | 7.44 -> 6.63 (3.66 -> 3.37) | 1.24 M |
| 11 | 8.77 -> 8.83 (4.58 -> 4.65) | | 0.55 M |
| 22 | 7.39 -> 7.41 (3.85 -> 3.87) | | 0.36 M |

5 .. 11 % where the vertices weigh (levels 1, 4, 7), nothing where they do not (11, 22: their pass is fragments -- 30 M on level
11). The drawing thread's CPU (samples of its own CPU time, level 1): 10,517 -> 10,492 samples, the same. Vsyncs a second moved with
the load, both ways, by up to 7 % (L1 65.4 -> 61.2 with the game's thread slower too; L4 71.5 -> 66.7, L7 52.4 -> 43.8 with 6 ms a frame
waiting for the shared GPU): not read as anything; none of these levels is GPU-bound on these runs (the drawing thread on 1, the
game's on 4, 7, 11).

**Checked**: the pictures (2560 x 720 at 32:9, every 300 vsyncs from 2,400 to 3,600) on levels 1, 4, 7, 11, 22 the same as polish's,
byte for byte (and level 1 with each switch at 0 against both on); EE memory on levels 1 and 7 at 2,200, 2,500, 2,700 the same.

**What is left in the pass** (level 4's split above): the texture reads (24 %: `gs_main.glsl`'s two mip levels blended, each one
`textureLod` -- or four reads at a wrap, an edge, a region --, from the mip atlases), AFAIL's second half (16 %), the alpha test's late
depth (10 %), rasterization. A depth pre-pass gains nothing for the alpha-tested classes (they decide their depth in the shader) and the
opaque ones are depth-tested before the shader already; the textures' cost wants the mip levels as the GPU's own (one trilinear fetch:
the pictures would change by the GPU's 8-bit weights), and the second half wants its pixels known without drawing the primitive again.

**The leftovers** (templates at the level's load from `world.mrpw`, the classes seen only near the camera, the tfrags' clipping program
2a1b0112): not done this round either; the reasons are those in "The ties and shrubs batched" above.

## The VU1 stage on level 17, and the classes seen only near the camera (2026-11-11, seventh round)

**What the VU1 stage spends on level 17** (polish 82a3265, the thread's own CPU time sampled, `RAC2_SAMPLE_CLOCK=cpu`, vsyncs 3,200
.. 4,200; each sample to the first of these its stack holds): the mobys' native path 74 % (`moby_put` -- the records to the reader --,
`direct_run`, `skin_into`, `moby_groups_q`, the copies and the templates' maps: runtime/mrp/moby_*, the mobys' own code), the generated
VU1 programs 8.6 %, the VIF's commands 6.7 %, the walk's tfrag tags 2.3 %, the hand ports 2.0 %. The programs by their own frames:
3da36d8b (the moby program's second range) 3.7 %, 2a1b0112 (the tfrags' clipping program) 2.3 %, 6d1a5829 (the second range of
736ffd33, chain b's) 1.6 %, 202c265b 0.7 %. `RAC2_PASS_STATS` (vsyncs 3,000 .. 4,500) agrees: all VU1 programs 1.48 ms a vsync, the
moby program 0.94 of it, 2a1b0112 0.14, 736ffd33 0.12. So no VU1 program binds the stage; the mobys' path does, and the mobys' session
has it.

**The tfrags' clipping program** (2a1b011291666a63, image 5be2f08edb5dd722, start 0x002; read with a disassembly of the image): its
input is the plain program's piece as it is -- the header, the view at +5 .. +8, the constants at 0x290 --, and its emitter is the plain
program's far form (0x652) line for line, but for two things: the texture coordinates' bias from the piece (`+1.w` of the vertex info's
base) instead of the constants' (`vf2.z`), and a triangle with a vertex past the guard band is not given ADC but clipped -- the four
pipeline slots branch (0x11e, 0x144, 0x16a, 0x190) to a Sutherland-Hodgman clipper (0x2c0 .. 0x387: the six planes through a jump table
at 0x373, the polygon in buffers at 0x3ce .., a stack at 0x3f8) that kicks its own packet. It already runs as the generated port's
fast form (basic blocks); an exact hand port (the far emitter of `tfrag_mrp.cpp` and ~300 instructions of the clipper, with the
status flags it tests and Q's latency) would save part of its 0.14 ms a vsync on level 17 (0.03 .. 0.08 on levels 1, 4, 7, 21: the
table in docs/mrp.md). Drawing its pieces as the plain far records with the GPU clipping them instead takes it off VU1 whole, but
`mrp_tfrag.comp` puts the vertices out divided by w and drops a triangle past the guard band (ADC): the pieces would need the clip
vector out and the GPU's clipping, and the pictures would change where they are drawn (the nearest ground). Neither done.

**The classes seen only near the camera** (`RAC2_MRP_TIE_B_LEARN`, 1 by default, with `world_resident_mode` bit 4). A
`world_tie_chain_b` block (the clipping program 736ffd33c9602310) is drawn with chain a's template of its class, known under the same
key; a class that never shows in chain a was never learnt -- chain b's program has no hand port to learn from --, so its blocks, and
the blocks before them in chain b, stayed on VU1 (level 4: chain b taken whole in 0 of 512 frames). Such a class is now learnt on the
VU1 stage from its own class part:
- at chain a's first block the walk tells the VU1 stage to keep a copy of its VU1 (`Stage::kTieSnap`): chain a's program
  (884397c4944830c3) and its constants loaded. Chain b's setup overwrites those constants (its viewport, 10 quadwords at 0x3c6), and
  the passes between the two chains load other programs, so the copy is taken there;
- a chain b block of a class not known sends its class part in chain a's form -- its tags' codes and data without the clipping
  program's REF (V4-8 at 0x01e), as its key is made (`Stage::kTieLearn`, a few tries a key);
- the VU1 stage replays it on a copy of that copy: the unpacks, start 0x004 (an E-bit NOP behind a jump out of the port's range: its
  VIF part only -- the generated port's resolver would look in VU1's own micro memory, which holds another program then), the class
  start 0x006 / 0x008 (chain a's program's generated port); then the instance draw's first steps (`vu1_tie_learn`, src/game/render/vu1_tie.cpp:
  the output buffers swapped, the end markers moved, the lists walked, the template built and interned as `vu1_tie_instance` does),
  nothing drawn. The template is known under the walk's key from then on (`world_direct_learn`), and the next frames take the block
  whole as any chain b block of a known class: its rows turned to the GS's by chain b's viewport, the GPU clipping it.

`RAC2_MRP_TIE_B_LEARN=2` (testing) learns so the classes chain a taught too and compares: level 4 to vsync 3,010, 175 classes learnt
from chain b's class part, the same template as chain a's every time (the templates are interned: the same pointer), 75 learnt that
chain a never showed. `RAC2_MRP_TIE_B_LEARN=0` is the path before.

Level 4 (`RAC2_PASS_STATS=2400`, vsyncs 2,400 .. 3,010): chain b taken whole in 508 of 512 frames (0 before); 736ffd33's VU1 time 0.89 ->
0.01 ms a vsync (135 -> 2.4 runs), its GS replica 0.40 -> 0.00; all VU1 programs 3.95 -> 3.13 ms.

**Pictures** (2560 x 720 at 32:9, every 300 vsyncs, an empty memory card) against polish 82a3265: levels 1 (2,400 .. 3,600) and 17
(2,400 .. 4,200) the same byte for byte; level 4 the same with the switch at 0, and with it on the same at 3,000 .. 3,600 and off at
2,400 and 2,700 in 8.4 and 9.2 % of the pixels, 0.05 and 0.07 % by more than 8 -- all of them on the rock wall at the right edge, a
chain b class now drawn as a record and clipped by the GPU (the wall's texels and edges, as for chain b's classes chain a taught: "The
near-camera variants" above); level 17 at 4,500 0.18 % (a tie at the bottom right, by 56 at most); level 22 at 3,600 0.14 % (the top
ten rows: the camera against a tie wall). Level 22 at 2,700 (18 % of the pixels, by 6 at most, spread over the whole picture) and
Aranos at 6,300 (1.8 %, by 2 at most) differed once and were the same on a second run of the new binary (and the base's twice): the
run's, not the change's. EE memory on levels 1, 7, 22 at 2,200, 2,500, 2,700: the same.

**Vsyncs a second** (5120 x 1440, the scripted pad, base / new interleaved, two pairs, load 3 .. 4): level 4 88.6 / 88.5 and 91.0 /
90.0 -- the GPU binds it (95 %); its VU1 stage 8.74 -> 7.69 and 8.57 -> 8.08 ms a frame. Level 17, host frames 1,801 .. 3,000: 112.8 /
106.0 and 109.3 / 108.2; 3,301 .. 4,500: 138.4 / 139.7 and 136.9 / 137.7 -- the GPU binds it on these runs too (90 .. 99 %), its VU1
stage the same (4.6 .. 7.1 ms; 736ffd33 0.12 -> 0.01 ms a vsync, `RAC2_PASS_STATS` from 3,000). Levels 1 and 7 within the noise
(85.6 / 82.7, 87.2 / 86.7; 86.5 / 88.5, 86.0 / 81.8).

**Not done**: the templates at the level's load (`world.mrpw`'s exported packets): the class keys hold the frame's texture addresses,
so a template made at load has no key to be found by -- the replay above needs the class part as the frame sends it. The tfrags'
clipping program: above. Chain a's blocks before a blended tie (the sequence MSCAL 0x004, MSCALF 0x00c, a CNT, MSCAL 0x00e, read from
the image: 0x00c writes five quadwords of GS state -- the blending -- into both output buffers, i.e. into the packet the class before
left there, and 0x00e rewrites an instance's colours' alpha and runs the instance draw on that class) stay VU1's: the blended draw is
the previous class's, so that class must be in VU1's memory. On level 4 chain a was taken whole in 225 of 512 frames: 17 kept off by a class not learnt yet, the other 270
by a blended tie (the tie program's instance draw 1,418 runs a vsync, 1.63 ms of VU1); a record of the previous class's template with those five
quadwords patched in (another template, interned) and the colours' alpha rewritten would take them too.

## The tie cull against the original (the port checker's 148 of 300)

`RAC2_PORT_CHECK=world_tie_cull` on level 1 (the scripted pad, `RAC2_LOD=0`, an empty memory card: the level from vsync ~2,100)
matched the original in 148 of 300 calls: list b (the instances for the clipping program, `tie_list_b_n` at L1 0x1b2bf8) one
instance shorter (0x40 bytes against 0x50), that instance in list a. It is not the port's: the same run with
`RAC2_MRP_WORLD=replica` matches 300 of 300 (fromSPR 3,983 transfers compared). With the world drawn natively the tie and tfrag
culls send an instance whose bounds cross only the sides of the PS2's guard band (not the near plane: clip bits 0x820820 clear)
to the plain program instead of the clipping one, and the ties' also when list b (64 entries) is full -- the original drops those
(5d7149b, "32:9 tie/tfrag culling": at 32:9 list b filled and ties at the sides vanished). The GPU clips them at the view's sides
and the MRP's near plane, so they are drawn whole. `RAC2_MRP_WORLD_SIDES=0` (testing) puts the original's choice back; the
checker then matches.

**The engine-drawn ties sway as the original's** (2026-12-18): the ties' cull copies the wind to the scratchpad (0x3e00 the lean,
the flutter, where the gusts lean; 0x3e10 how much of it comes and goes, the reach squared and its inverse, what the stiff take;
0x3e20 the clock) and sways the classes whose flags ask (0x3618b0); `native::wind_seen` reads the same words as rac::scene::Wind
for the frame (`src/native/world_draw.cpp`). The cull's sine table (0x3d00) is the negative one, so the flutter goes in turned;
every instance's phase is 0 (the cull's a3 >> 9). Level 7 at 1280x720, the ties alone against the reference: at vsync 3600 31,244
pixels differed (Grelbin's trees a few pixels apart), 12,340 now; levels 1 and 4 the same as before. Left: a strip of 3 columns
at the left edge, in every level and frame, only while the engine draws the ties (not with RAC2_NATIVE_WORLD_KINDS=0).

**Since 2026-12-17 the ties take the original's choice** (Anya's 2055218, rac2 #26): a tie whose box crosses any side goes
to list b and its clipping program again; only list b full (64) still sends it to the plain program. The side-only shortcut below
was the "world tearing" near the camera of #26 (on Anya's RTX 3060 at 4:3; not reproduced here). Checked: levels 1, 2 and 3 at
1280x960, 175 pictures each, with and without the shortcut (`RAC2_MRP_WORLD_SIDES=0`, the same choice): at most 81 pixels of
1,228,800 differ, no part missing; the cost at 5120x1440 on the 890M (levels 1, 4, 7, twice each): the GS's GPU time and the
game thread's within the runs' own spread (10.3 .. 10.4, 10.8 .. 10.9, 8.9 .. 9.0 ms a frame either way). The tfrag cull keeps
its own change (below).

**Which is right, from the code.** The generated code (the original's instructions, `world_tie.cpp` at L1 0x00361c44 .. 0x00361c4c):
`or v1,v1,a0` gathers the clip flags of the instance's bounding box tests, `slti t6,v1,0x1` sets t6 -- the plain program, list a --
only when no flag is set at all; with any flag set the instance goes to list b (0x10 bytes an entry: the 0x50 against 0x40). The
port's three lines after it (`world_tie.cpp:826`) set t6 also when none of the flags is a near-plane one (0x820820: the -z bit of
each of the four tests) or list b's cursor (0x70003f98) has reached its end (0x70003c00). So 0x50 is the original's choice and
0x40 the change, by design: the port is not wrong against what it means to do, and the instance is drawn either way -- by the
clipping program, or by the plain one with the GPU clipping it. For the ties that is all (their triangles are clipped in clip
space, docs above). The tfrag cull's same change (`world_tfrag.cpp:658`) is not alike: a tfrag piece crossing the guard band's
sides goes to the pieces the plain program draws, and one far enough for the far form (0x006 / 0x00c / 0x014) keeps that form's
own clipping -- a triangle with a vertex past the guard band gets ADC and is not drawn (`mrp_tfrag.comp`) -- where the original's
clipping program would have drawn its part inside. Counted (`RAC2_MRP_TFRAG_ADC_COUNT=1`, testing, with the walk's
records in the shadow mode): levels 1 and 19 to vsync 3,000, every far-form record's vertices -- none with ADC, with the change and
without it (31,396 and 93,806 records): it drops no terrain there.

Other places where the original itself drops world pieces: the tfrag cull's clip list holds 127 pieces (0x70003d00 .. 0x70003efc;
the next ones are not drawn): the most seen in a run were 21 (level 19), 19 (14), 11 (9), 9 (1), 7 (7), 6 (2, 17), 4 (22), 3 (12)
-- never full. The tie cull's list b holds 64; past it the port draws the instance with the plain program (above). The pictures of
level 1 with `RAC2_MRP_WORLD_SIDES=0` against the default (every 300 vsyncs from 2,400): 0 .. 0.10 % of the pixels off by more than
8, in the hanging foliage and a vine (drawn by the clipping programs at the GS's positions with the original's choice), no part of
the world missing in either.

## The world passes as native code (not done)

Asked for (2026-11-09): the culls and passes (`world_tie_cull`, the shrub and tfrag ones) rewritten for a modern CPU -- SoA, four
lanes, no scratchpad round trips -- with the game's memory outside the packet buffers the same. Not done in this round. Measured
first: on level 17 the game's thread spends 1 % of its time in `world_tie_cull` and 0.2 % in `world_tfrag_cull` (the hand ports'
VU0 code already on four lanes, docs/mrp-performance.md); 43 % goes to `dma_send` -- the chain's data copied into the VU1 stage's
queue -- which a native pass only shortens if it hands the MRP its visible lists instead of a chain. That is the step worth doing
with it: the passes' lists (and the tfrag pieces with their starts) given to the MRP as records, the chain still built for the game's
own state (the lighting lists, the end queue) but not sent through the DMA's sink. The port checker (`RAC2_PORT_CHECK`, docs/oracle.md)
is the oracle for each rewritten function: level 1 now gives `world_tfrag_cull`, `world_tie_chain_a` and `world_tie_chain_b` 200 of
200 calls and `world_tie_cull` 148 of 200 -- the guard-band change above, 200 of 200 with `RAC2_MRP_WORLD_SIDES=0`.
