# Porting the render path: an inventory

What rac1-native's hand-ported render path (its docs/rendering.md) maps to in Going Commando's code: for each function
from `render_frame` down to the passes and their main callees, its counterpart in the recompiled images, how sure the
match is, what differs, and what rac2-native already hooks there. Then a port order, the data structures, the open
questions.

## How it was matched

- **The frame's drawing** was found from `tools/recomp/fixes.py` `_render_window` (the function whose start is
  `addiu sp,-0x70; lui v0,0x1b; lw v0,X(v0); ...; lh v0,4(v0)`, rac1's `render_frame` test of the level pointer):
  L1:0x2db388. Its body is rac1's 0x1f85b8 almost call for call: the same flag bits, the same packet marks
  (`0x02010000`, `0x02020000`, `0x02040000`, `0x02080000`), `vif0_send(0x100ae0)`, the DMA waits on 2 / 4 / 8 / 0x10,
  then the lighting and end routines per pass, then the fog.
- **Outward from there** by the call graph: each callee's own callees and constants against rac1's port (the camera's
  quadwords loaded at the same offsets, `-1024` in the tfrag pass's view, the VIF / GIF tags, the scratchpad layout).
- **Across images**: the call list of the frame's drawing is the same length (87 calls) in front, L1 and L22, so each
  callee was carried over by position, then each pass's callees the same way (`L22` and `front` columns below).
- Addresses: `L1:` level01's overlay, `L22:` level22's, `front:` the front end; `core:` the resident code. The engine is
  linked again into every image; the other 25 levels were not mapped one by one (same method, by position).
- Confidence: **high** (same position, same constants / arguments / callees), **medium** (same position and shape, not
  checked line by line), **guess** (said so).

## The frame

| rac1 (address, file) | RC2: L1 / L22 / front | conf. | differences | rac2 today |
|---|---|---|---|---|
| `render_frame` 0x1f85b8, ovl/overlay_entry.cpp | 0x2db388 / 0x2ebe10 / 0x27bd70 | high | flags at gp+0x2fa4 (L1 0x1b1f94; rac1 0x15f3f4), the same bits: 1 sky, 2 tfrag, 4 tie, 8 shrub, 0x10 mobys, 0x20 effects, 0x40 tints, 0x80 HUD. No render-enables table (rac1's 0x169ff0 tests are gone: only the flags and the lists' counts). No profiler marks. No PAL tie branch (rac1 0x295d48). No `shadows_draw` block (flag 0x20, before the mobys). Flag 0x10: when gp-0x60b0 == 2, 0x2db080 instead of the moby pass. Five draw lists, not four. Flags 0x180: a state test 0x320b28(3), then `screen_bars`. A debug print of two positions (camera +0x140; behind a debug word 0x1ff464 and pad bits) before the texture block ends | `_render_window`: `rc::view_window_open` at its start, `view_window_close` at its return (the widened projection while it runs) |
| `render_frame_gate` 0x1f8e30, overlay_entry.cpp | 0x2dba90 (0x100ff), 0x2dbab8 (0x7f), 0x2dbae0, 0x2dbb48 (0xf0, black tint first) | medium | RC2 has one wrapper per frame kind, each writing the flags and calling the frame; called from the overlay's main loop (L1:0x2a5f88, rac1's 0x245c28) per game mode | none |
| `sub_00200fd8` 0x200fd8 (DMA tag cnt 0x15), ovl_20.cpp | 0x2e58a0 / 0x2f5ec8 / 0x284f40 | medium | takes a0 (0 here) | none |
| `render_static_packets` 0x1f8450, render_passes.cpp | 0x2dae70 / 0x2eb8f8 / 0x27b858 | medium | two DIRECT packets from 0x14xxxx, as rac1's 0x13cfc0 / 0x13cf10 | none |
| `packet_mark` 0x2a13a0, render_passes.cpp | 0x3721f8 / 0x37f6b8 / 0x2fcf90 | high | same marks | none |
| `texture_block_begin` 0x1f9060 | 0x2dbbb0 / 0x2ec638 / 0x27c540 | high | same argument (1 around a draw list, 0 for the overlay block) | none |
| `texture_block_end` 0x1f9178 | 0x2dbcd0 / 0x2ec758 / 0x27c660 | high | | none |
| `packet_ref_1c24f0` 0x2a0e50, `packet_ref_1c24c0` 0x2a0df0 | 0x371a70, 0x371a10 / 0x37ef30, 0x37eed0 / 0x2fc808, 0x2fc7a8 | high | | none |
| `packet_ref` 0x2a0a58 (the moby VU1 programs, `0x10faa0`) | 0x371678 / 0x37eb38 / 0x2fc410 | high | programs at 0x10ffc0, size at 0x10ffb0 (rac1 0x10faa0 / 0x10fa90) | none |
| `packet_ref_1c2f00` 0x2a0d90 | 0x3719b0 / 0x37ee70 / 0x2fc748 | high | | none |
| `packet_ref_151900` 0x2012f0 | 0x2e5c38 / 0x2f6260 / 0x2852d8 | medium | a REF of 0x26 quadwords at 0x1a6600; not gated (rac1: EN+0x48) | none |
| `sub_002a0ba8` 0x2a0ba8 (one GS register by A+D) | 0x3717c8 / 0x37ec88 / 0x2fc560 | high | | none |
| `packet_vif_unpack` 0x2a0ab0 | 0x3716d0 / 0x37eb90 / 0x2fc468 | high | | none |
| `vif0_send` 0x2a0700 | 0x3712d8 / 0x37e798 / 0x2fc070 | high | same chains (0x100ae0, 0x100080) | the host's VIF0 (generated) |
| `dma_wait` 0x2a09d8 | 0x371628 / 0x37eae8 / 0x2fc3c0 | high | | the host's DMA is done at once |
| `fog_setup` 0x1f7170, level_setup.cpp | 0x2d99a8 / 0x2ea430 / 0x279ff0 | medium | | none |
| the tints: `sub_001fa050` 0x1fa050, `screen_flash` 0x1f9df8 | 0x2dd490, 0x2dd238 / 0x2edf18, 0x2edcc0 / 0x27ddc0, 0x27db68 | high | the same three tints (colour, black fade, white fade) | none |

## The view

| rac1 | RC2: L1 / L22 / front | conf. | differences | rac2 today |
|---|---|---|---|---|
| `render_view_setup` 0x1f6e48, overlay_entry.cpp | 0x2d96d0 / 0x2ea158 / 0x279d18 | high | writes the same block layout (below): the rotation, +0x40 / +0x80 / +0xc0 / +0x100 products, the camera times 1024 | none; also called by the mode-2 moby path |
| `projection_setup` 0x1f7980, render_setup.cpp | 0x2da4f8 / 0x2eaf80 / 0x27ab40 | high | reads the game's 16:9 byte 0x1a7bb1 (rac1 has none) | `_wide_view`: `wide_view_in` / `wide_view_out(c, 0x2da4f8, ...)` / `wide_view_end` (runtime/recomp/rc_game.cpp) |
| `screen_setup` 0x1f7848 | 0x2da3a8 (L1) | guess | by position only (just before the projection, as in rac1) | none |
| `zones_update` 0x1f77f8 | 0x2da358 / 0x2eade0 / 0x27a9a0 | high | the same fill of 0x80 bytes with -1, or `zones_from_camera` (L1 0x2d9c40) | none |
| `world_to_screen` 0x1f6c38, screen_effects.h | 0x2d9590 (L1) | medium | called by the lens flare and the screen effects, just before the view setup as in rac1 | none |
| `moby_anim_lerp_slots_validate` 0x24f6e0 | 0x3071f0 / 0x316990 / 0x29fb20 | medium | tests moby +0x42 (rac1 +0x52, the animation block 0x10 lower); also reads +0x31, +0x43, the class's +0x48 and loads 1.0 (guess: it does more than validate) | none |

## The world passes

The VU1 programs these passes feed are the ones docs/mrp.md lists (tie e69a…, shrub 617e…, tfrag f42c… / c7b7978a…,
rac1's tfrag program). The passes' EE side is rac1's in shape; the tie pass is not.

| rac1 | RC2: L1 / L22 / front | conf. | differences | rac2 today |
|---|---|---|---|---|
| `world_tfrag_pass` 0x294240, assets/generated/…/world_cull.cpp | 0x35f550 / 0x36ca48 / 0x2ef3b0 | high | the same view (identity, camera × -1024, the product) unpacked to VU1 at 5 and 0x14d; the lighting list copied out by the scratchpad's DMA (`spr_to_ram` 0x2e3340, rac1's 0x1ff180) to 0x226a00 (rac1 0x1c5400); no enables test | **ported** (`src/game/ovl/world_tfrag.cpp`, docs/image-table.md "The world passes"); VU1: `vu1_tfrag.cpp` records (phase 1), the MRP's tfrag compute shader |
| `world_tfrag_cull` 0x294368 | 0x35f620 / 0x36cb18 / 0x2ef480 | high | camera +0x140, +0x0.. and the view at +0x100..+0x130 in vf28..31, vf12..15 | ported |
| `world_tfrag_packets` 0x294058 | 0x35f388 / 0x36c880 / 0x2ef1e8 | high | same callees | ported |
| `world_tfrag_visible_textures` 0x294f90 | 0x360248 / 0x36d740 / 0x2f00a8 | high | | ported |
| `world_tfrag_texture_packets` 0x295100 | 0x3603b8 / 0x36d8b0 / 0x2f0218 | high | | ported |
| `world_tfrag_lighting` 0x295350, assets/generated/…/world_lighting.cpp | 0x360608 / 0x36db00 / 0x2f0468 | high | list 0x226a00 (L1), 0x2271c0 (L22) | ported |
| `world_tfrag_end` 0x2941a0 | 0x35f4b0 / 0x36c9a8 / 0x2ef310 | medium | | ported |
| `world_tie_pass` 0x295c80 | 0x361098 / 0x36e590 / 0x2f0ef8 | high (the pass), see below | starts with a GS write (TEST_1, 0x47); after the cull and the packet part, three more stages (below, "The tie pass's stages"). rac1's cull 0x295fa0 builds the chain itself. The lighting list is not copied out here: the cull writes it to RAM itself (tie_list_light) | **ported** (`src/game/ovl/world_tie.cpp`); VU1: `vu1_tie.cpp` (start 0), `tie_mrp` templates and records |
| `world_tie_cull` 0x295fa0 | 0x3611f8 / 0x36e850 / 0x2f1010 | medium | camera +0x140, +0x0.., +0x80..+0xb0; 916 instructions against rac1's ~1400: culling and LOD only, five lists written out by fromSPR at its end, the chain left to the stages after | ported |
| `world_tie_packets` 0x2959f8 | 0x360fa8 / 0x36e4a0 / 0x2f0e08 | high | | ported |
| `world_tie_texture_packets` 0x297478 | 0x3634e8 / 0x370b40 / 0x2f3300 | high | | ported |
| (none) | 0x363798, 0x362070, 0x362c20 / 0x370df0, 0x36f6c8, 0x370278 / 0x2f35b0, 0x2f1e88, 0x2f2a38 | high | RC2 only: a stage that keeps the instances' state (no chain) and two chain builders, one per list ("The tie pass's stages") | ported |
| `world_tie_lighting` 0x297728 | 0x364060 / 0x3716b8 / 0x2f3e78 | medium | no list argument (rac1: 0x1c7300) | ported |
| `world_tie_end` 0x295b38 | 0x360fd8 / 0x36e4d0 / 0x2f0e38 | medium | | ported |
| `world_shrub_pass` 0x286e60 | 0x350dc8 / 0x35e380 / 0x2e11c0 | high | lighting list by the scratchpad's DMA (`spr_to_ram`) to 0x220ca0 (rac1 0x1bcfb0), before the packet part, not after | **ported** (`src/game/ovl/world_shrub.cpp`); VU1: `vu1_shrub.cpp` (start 0x63) |
| `world_shrub_cull` 0x286f10 | 0x350e30 / 0x35e3e8 / 0x2e1228 | high | the tie cull's camera loads | ported |
| `world_shrub_packets` 0x286c18 | 0x350ba0 / 0x35e158 / 0x2e0f98 | high | | ported |
| `world_shrub_texture_packets` 0x288658 | 0x352590 / 0x35fb48 / 0x2e2988 | high | | ported |
| `world_shrub_lighting` 0x288908 | 0x352840 / 0x35fdf8 / 0x2e2c38 | high | list 0x220ca0 (L1), 0x221460 (L22) | ported |
| `world_shrub_end` 0x286d58 | 0x350cc0 / 0x35e278 / 0x2e10b8 | medium | | ported |
| `world_pass` (host wrapper), `mrpw::scene_note_pass` | — | — | rac1's host wrapper around each pass: notes the chain range for the MRP's world walk. RC2 has no equivalent yet: its world records come from the VU1 hand ports | — |

### The tie pass's stages

The open question of the inventory's first version, worked out from the code (L1 addresses; the names are the images'
table's, `tools/recomp/image_table.py`):

- **The cull** (0x3611f8) decides only: the visible instances go into five lists on the scratchpad, written out by
  fromSPR at its end: `tie_list_a` (0x229100, from 0x2000), `tie_class_marks` (0x22a900, 0x800 bytes from 0x800: a mark
  per class), `tie_list_b` (0x22b100, from 0x3800), `tie_list_c` (0x22a100, from 0x1800) and `tie_list_light` (0x22b500,
  from 0x3400), their sizes in bytes at gp+0x3bfc, 0x3c08, 0x3c00, 0x3c0c.
- **The packet part** (0x360fa8) comes next: the textures' uploads and the REF of 0x1c2f00 only (no tag reserved by the
  pass, no highest offset kept).
- **0x363798** (`world_tie_stage_spr`): lists a and c to the scratchpad, a byte per instance marked at 0x1000, then a
  tree over the instances (`tie_tree`, 0x22b900, its offsets at gp+0x3c10 .. 0x3c18) walked to keep each instance's state
  (the 0x20-byte instance's +0x14 halfword and +0x1f byte). No chain: scratchpad DMA only.
- **0x362070** (`world_tie_chain_a`) and **0x362c20** (`world_tie_chain_b`): the VU1 chain, one per list (a, and b after
  the second VU1 program's upload, 0x10aff0 / 0x10b000), per class: the class's packets, the instances' matrices
  and colours, MSCAL 6 / 8. chain_b calls chain_a's subroutines (0x3627f8, 0x362940, 0x362bf4). Each of these
  hand-written functions has its own subroutines (DMA waits, helpers) after its first `jr ra`.
- **The lighting** (0x364060) reads lists c and light back; it has no list argument.
- The pass ends with a fixed 0x20-byte tail (0x1acd60) at the packet cursor.

## The sky

| rac1 | RC2: L1 / L22 / front | conf. | differences | rac2 today |
|---|---|---|---|---|
| `sky_render` 0x23d968 (dispatcher per level), ovl/sky_levels.cpp, generated sky_ee.cpp | 0x2f1f70 / 0x301f98 / 0x291268 | medium | one shape on both levels mapped: three calls (L1 0x3533b8, 0x353150, 0x353428), then two GS writes; front's has one call more. Whether RC2 also dispatches per level (rac1's twenty variants) was not checked | none (the sky program fe3067f86e1fab03 takes its depth from GS Z in the MRP frame) |

## The mobys

| rac1 | RC2: L1 / L22 / front | conf. | differences | rac2 today |
|---|---|---|---|---|
| `moby_pass` 0x250038, ovl/moby_pass.cpp | 0x307b60 / 0x317300 / 0x2a03c0 | high | no enables test around the draw loop; the overflow message (0x2a6cf0) kept | none |
| `moby_pass_start` 0x24fe50 | 0x3079f0 / 0x317190 / 0x2a0250 | high | the same MPG ref, VU0 chain 0x100080, GS write 0x47; **no chain slot reserved for the textures' upload** (rac1's 0x15ffcc) | none |
| `spr_moby_fill` 0x24fdc8, pause_menu_draw.cpp | 0x307968 / 0x317108 / 0x2a01c8 | high | 0x3c0 bytes of 0x40000000 (rac1 0x380) | none |
| `spr_moby_save` 0x24fdf0, `spr_moby_load` 0x24fe20 | 0x307990, 0x3079c0 (L1) | high | to / from 0x1dxxxx | none |
| `moby_draw_loop` 0x2559c0, ovl/moby_draw.cpp | 0x30db30 / 0x31d2d0 / 0x2a4e68 | high | the same register set-up (vf24..31 from the camera block, vf19..23 from the projection block), the same scratchpad map (0x2600 counters, 0x2c00 records, 0x3300 shadow table, 0x3800 visibility masks, 0x2000 the light block by SPR DMA, 0x50 quadwords); one more SPR DMA at its start; moby fields below; no calls (rac1's neither) | `_moby_side`: `moby_side_in` / `moby_side_out` at the +0x31 store (the 4:3 side test) |
| `moby_draw_list` 0x24ff08 | 0x307aa0 / 0x317240 / 0x2a0300 | high | called by the mode-2 path and by L1 0x3440e8 (a level's code) | none |
| (none) | 0x2db080 / 0x2ebb08 / 0x27ba68 | guess | RC2 only, flag 0x10 when gp-0x60b0 == 2: a moby list drawn with a view of its own (its own `render_view_setup` / `projection_setup` calls and libvu0 matrix calls), then `moby_pass`. Guess: a menu or a cinematic view | none |
| `moby_pass_end` 0x24ff88 | 0x307b20 / 0x3172c0 / 0x2a0380 | high | textures chain, joints, shadows; **no sub-mesh colour fill** (rac1's 0x255870; consistent with docs/mrp-roadmap.md: no colour table) | none |
| `moby_textures_chain` 0x24f9c8 | 0x307590 / 0x316d30 / 0x29fdf0 | high | | none |
| `moby_textures` 0x2555c0 | 0x30d7a0 / 0x31cf40 / 0x2a4ad8 | high | | none |
| `moby_joints` 0x24fd80, generated moby_skin.cpp | 0x307920 / 0x3170c0 / 0x2a0180 | high | the scratchpad's 0x3800 from 0x26xxxx (rac1 0x166080) | none |
| `moby_skin_all` 0x2558e0 | 0x30da50 / 0x31d1f0 / 0x2a4d88 | high | | `_moby_skin`: `rc::moby_pose` / `rc::moby_skinned` (runtime/recomp/rc_mrp.cpp) |
| `moby_pose` 0x250fe0, ovl/moby_joints.cpp | 0x309128 / 0x3188c8 / 0x2a1738 | high | | none |
| `moby_skin` 0x1ee858 (VU0 0x100090) | 0x2d2818 / 0x2e32a0 / 0x274d90 | high (docs/mrp-roadmap.md: word for word) | the copies differ in their globals | overrides.txt, every image: `src/game/ovl/moby_skin.cpp` (`runtime/mrp/moby_mrp`'s reference with `RAC2_MRP_MOBY=1`) |
| `moby_texture_slots` 0x24fad0 | 0x307680 / 0x316e20 / 0x29fee0 | medium | | none |
| `moby_shadows` 0x24fc38, ovl/moby_shadows.cpp | 0x3077e8 / 0x316f88 / 0x2a0048 | medium | the same gate (a word moby_pass_start clears: L1 0x1b2580, rac1 0x160000) | none |
| `moby_submesh_fill` 0x255870 | — | — | not called by RC2's pass end | — |
| moby VU1 0x10faa8 (moby_vu1.cpp) | program 7cd6461a1108d0ef | — | | `vu1_moby.cpp` (start 0xe) |

## Effects and 2D (the overlay block)

All between `texture_block_begin(0)` and `texture_block_end` (rac1's `render_frame_overlay`, inlined in both).

| rac1 | RC2: L1 / L22 / front | conf. | differences | rac2 today |
|---|---|---|---|---|
| `draw_list_d880` 0x1f9430, render_passes.cpp | 0x2dc488 / 0x2ecf10 / 0x27ce18 | high | count 0x1b2008, list 0x1be8c0 (L1) | none |
| `draw_list_dc80` 0x1f94a8 (after the ties) | 0x2dc550 / 0x2ecfd8 / 0x27cee0 | high | count 0x1b2010, list 0x1becc0 | none |
| `draw_list_de80` 0x1f9520 (after the shrubs) | 0x2dc5c8 / 0x2ed050 / 0x27cf58 | high | count 0x1b2014, list 0x1beec0 | none |
| `draw_list_da80` 0x1f95e8 | 0x2dc690 / 0x2ed118 / 0x27d020 | high | count 0x1b200c, list 0x1beac0 | none |
| (none) | 0x2dc758 / 0x2ed1e0 / 0x27d0e8 | high (what it is) | RC2 only: up to n callbacks (0x1b2018) with their arguments (0x1b2028), count 0x1b2038, after the sparkles | none |
| `lens_flare_draw` 0x1ed880, screen_effects.cpp | 0x2cfb68 / 0x2e05f0 / 0x2725e0 | medium | | none |
| `decals_draw` 0x1f9660, quad_draw.cpp | 0x2dc7d0 / 0x2ed258 / 0x27d160 | medium | | none |
| `particles_draw` 0x267c98, particles_draw.cpp | 0x325b58 / 0x333348 / 0x2b9420 | medium | after it the current-program word is 9 (rac1 8) | the particle VU1 program: generated port, GS Z depth in the MRP frame |
| `sparkles_draw` 0x1fead8 | 0x2e2c50 / 0x2f3260 / 0x2824b8 | medium | | none |
| `screen_effects_draw` 0x1ee040 | 0x2d09a0 / 0x2e1428 / 0x273418 | medium | its entry draw (rac1 0x1edc38) L1 0x2d0238 | none |
| screen effects list 0x1f9f78 (rac1: host) | 0x2dd3b8 / 0x2ede40 / 0x27dce8 | medium | after the shrubs, argument gp-0x6530 (rac1 0x15f330) | none |
| `hud_draw` 0x23af48, hud.cpp | 0x2ef2d8 / 0x2ff6d8 / 0x28e458 | high | the slot loop (0x90 per slot) | `_hud_sides`: `hud_slot_in` / `hud_slot_out` |
| (none) | 0x302a10 / 0x312590 / 0x29bf08 | guess | RC2 only, before the HUD: lists of callbacks (`jalr`) | none |
| `help_draw` 0x2047b0, help.cpp | 0x2ea520 / 0x2fab48 / 0x289aa8 | guess | by position | none |
| `screen_bars` 0x1f9bd8 | 0x2dcfd0 / 0x2eda58 / 0x27d900 | high | up to 0x34 lines (rac1 0x18); none when the game's 16:9 byte is set; gated by flags 0x180, not 0x80 | none |
| `cutscene_subtitle_draw` 0x1f9a20, cutscene.cpp | 0x2dcc90 / 0x2ed718 / 0x27d5c0 | medium | gated by 0x1a8f40 == 2 (rac1 0x15f5c4) | none |
| HUD 3D models (rac1: in the HUD's elements) | L1 0x376898 | medium | | `_wide_hud`: `wide_hud_scale`, `hud_model_in` / `out` |
| `shadows_draw` 0x1fca48 (VU1 program 7) | not found | — | not called by RC2's frame; whether RC2 has baked shadow meshes elsewhere is open | — |
| `render_pass_297e28` (flag 0x10000, empty) | — | — | no flag 0x10000 test in RC2's frame | — |

## Port order

What unblocks a native MRP (docs/mrp-frame.md A3 / A4) fastest, each step proved by the oracle before the next:

1. **Per-image addresses** (done: docs/image-table.md). Every function above has 28 copies whose globals differ, so `same <image> <address>` does
   not cover them (overrides.txt already lists the skinning per image). A table of the globals per image (rac1's
   `OV()` through its overlay maps), built by matching the copies' code with their globals masked, is the first piece.
2. **`render_frame` and its gates** (`render_frame` done, docs/image-table.md; the gates not) (L1 0x2db388): a port that calls the generated passes through the dispatch. It
   replaces `_render_window`'s two hooks with code, and gives the MRP its frame boundaries, the pass order and a place
   per pass to note what the frame drew (rac1's `world_pass` wrapper). Small, mostly calls and flags.
3. **`render_view_setup` + `projection_setup`** (done: docs/image-table.md, the widened view still by its hooks): the camera and projection blocks the MRP's one projection reads, and
   the widescreen as rac1's `render_view_projection` instead of `_wide_view`'s patching of the generated code.
4. **The moby pass** (`moby_pass` / start / end, `moby_draw_list`, the draw loop with its observer done: docs/image-table.md; the skinning not): `moby_pass` / `start` / `end`, `moby_draw_list`, then the draw loop 0x30db30 with a draw observer
   (rac1's `g_moby_draw_observer`: class, LOD, rows, lights, tint per moby). With the pose / skin records the
   `_moby_skin` hooks already give, the mobys can be skinned on the GPU, and `g_moby_mrp_skip` (the skinning, the
   texture slots, the textures' uploads) follows. The draw loop is the largest single function here (~1000 instructions)
   and touches DMA registers.
5. **The world passes** (done: docs/image-table.md "The world passes"): shrub, then tfrag (rac1's shape: the generated
   rac1 code is a direct guide), then tie (the most different). The world's records still come from the VU1 hand ports.
6. **Sky, effects, draw lists, HUD**: the GS replica keeps drawing them; port them when the effects are taken back into
   the 3D (rac1's mrp_fx) or for the options (LOD, widened view).

## Data structures

Confirmed in the code (L1 unless said; gp is 0x1aeff0 in front, L1 and L22):

- **Packet cursor** (rac1 0x1611c0): gp+0x3cd8 = L1 0x1b2cc8, L22 0x1b2888, front 0x1b22a8; its limit +4
  (rac1 0x1611c8).
- **Render flags** (rac1 0x15f3f4): gp+0x2fa4 = L1 0x1b1f94 (L22 code reads gp+0x2b64). Current VU1 program word
  (rac1 0x15f5e0): gp+0x30ac = L1 0x1b209c (-1 at the frame's start, 6 the mobys, 9 the particles).
- **Camera block** (rac1 0x166c80): L1 0x1b9380, L22 0x1b9b40, front 0x1b5200. Same layout as rac1: +0x0 the
  world-to-view rotation, +0x40 / +0x80 / +0xc0 / +0x100 its products, +0x140 the camera position. With +0x0..+0x20, the tfrag cull
  reads +0x100..+0x130, the tie and shrub culls +0x80..+0xb0, the moby loop +0x40..+0x70.
- **Projection block** (rac1 0x16ca40): L1 0x1bd9c0, L22 0x1be180, front 0x1b9040. Same layout: +0xa0, +0xb0 (the
  horizontal scale rc_game widens), +0xb4, +0xb8 / +0xbc (the side scales), +0x1c0 (the scale of the +0x100 rows),
  +0x1d0..+0x1f0 (the moby loop's vf21..23). rc_game's comments call it "the camera".
- **Draw lists** (rac1 0x15f424.. counts, 0x16d880.. lists): counts L1 0x1b2008 / 0x1b200c / 0x1b2010 / 0x1b2014,
  lists 0x1be8c0 / 0x1beac0 / 0x1becc0 / 0x1beec0 (0x200 apart as rac1's; guess: functions then arguments, as rac1's); RC2's fifth: 0x1b2018 / 0x1b2028 / 0x1b2038.
- **Lighting lists**: tfrag 0x226a00 (L22 0x2271c0), shrub 0x220ca0 (L22 0x221460), 0x40 quadwords copied from the
  scratchpad by `spr_to_ram`; tie: written by its cull (`tie_list_light`, 0x22b500, and `tie_list_c`, 0x22a100).
- **Moby** (stride 0x100, as rac1's). The draw loop reads +0x0, +0x10 (position), +0x20, +0x22, +0x23, +0x24 (class
  pointer), +0x2c, +0x31 (drawn this frame), +0x34, +0x36, +0x37, +0x38, +0xc0..+0xe0 (rotation rows), +0x132: the
  same offsets as rac1's loop. rac1's +0x50 / +0x54 / +0x60..+0x6c / +0x72 / +0x73 are read at +0x40 / +0x44 /
  +0x50..+0x5c / +0x62 / +0x63 (0x10 lower), and +0x52 at +0x42 in the lerp slots. rac1's +0x7f, +0x84, +0x88, +0x90
  (the colour), +0xbd have no counterpart found; RC2 reads +0x58, +0x5c, +0x7c (halfword) and +0x7e instead (guess: some
  of the same fields, moved). Class id +0xaa: from docs/mrp-roadmap.md, not rechecked here.
- **Moby scratchpad** (the draw loop's): as rac1's map (moby_draw.cpp's header), with the group depths 0x3c0 bytes
  instead of 0x380.

## Open questions

- **The tie pass's split**: answered ("The tie pass's stages"). Still open: the exact meaning of the instances' state
  the first stage keeps (guess: a fade or LOD memory), and the two lists' split (a / b: guess, near and far).
- **The baked shadow meshes**: rac1's `shadows_draw` (flag 0x20, VU1 program 7) has no call in RC2's frame. Gone, or
  drawn from a draw list?
- **The mode-2 moby path** (0x2db080, gp-0x60b0 == 2) and the callback lists (0x2dc758, 0x302a10): what uses them.
- **The moby fields** not matched (rac1 +0x7f, +0x84, +0x88, +0x90, +0xbd); the moby colour the MRP needs (rac1 +0x90)
  in particular.
- **The sky**: one dispatcher per level as rac1's, or one function? front's has one more call.
- **Proof of ports that touch the hardware**: the oracle runs the original on the EE interpreter and cannot check
  functions that reach DMA (docs/oracle.md). `render_frame` (`dma_wait`, `vif0_send`), the moby loop (D_SPR registers)
  and the world culls (scratchpad DMA) do. They are proved by the port checker (docs/oracle.md, "Ports that start
  DMA", `RAC2_PORT_CHECK`), which runs both natively from the same state and compares the DMA chains too.
- **25 more levels**: the columns give L1, L22 and front; the others are by the same method, not yet listed. The
  per-image table of step 1 would generate them.
