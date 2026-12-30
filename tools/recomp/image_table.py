#!/usr/bin/env python3
"""The images' table (docs/image-table.md): where each image has the render path's globals and functions.

RC2's engine is linked again into every image (front, level00 .. level26), each at its own addresses: a hand port of one
of its functions serves all the copies by reading its addresses from this table, per image (rac1-native's `OV()`).

usage: image_table.py <iso> [--write src/game/image_table.inc]     (default: check the file against the disc)

How it is derived: the frame's drawing (render_frame, found by its start as tools/recomp/fixes.py _RENDER finds it) is
taken in every image and compared with level01's instruction by instruction, with the addresses masked (a `lui` that
builds an address, the offset of a load / store / addiu / ori on it or on gp, a `jal`'s target). Everything else must be
the same word, and the same layout (so its call sites are at the same offsets from its start in every image). Then each
address it uses is read back at its place: level01's address names it, and every place that uses one of level01's
addresses must give one address in every image (gp's offsets included: gp is derived from them). Its calls give the
callees by position; the callees listed in CALLEES are compared the same way (their own globals: the packet cursor, the
projection block).
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import images  # noqa: E402
import mips  # noqa: E402
import fixes  # noqa: E402

REF = "level01"
MEM_OPS = {0x1A, 0x1B, 0x1E, 0x1F, 0x31, 0x35, 0x36, 0x37, 0x39, 0x3D, 0x3E, 0x3F} | set(range(0x20, 0x30))
GP = 28

# level01's address -> the table's name (docs/port-render-inventory.md). The data render_frame and the callees below use.
GLOBALS = {
    0x001B2AE0: "level",           # the level's header (render_frame draws nothing but its first call while +4 is set)
    0x001B1F94: "flags",           # the render flags (rac1 0x15f3f4): 1 sky 2 tfrag 4 tie 8 shrub 0x10 mobys 0x20 effects ...
    0x001B209C: "vu1_program",     # the VU1 program loaded (rac1 0x15f5e0): -1 at the frame's start, 6 the mobys, 9 particles
    0x001B2008: "list_d880_n",     # the draw lists' counts (rac1 0x15f424 ..)
    0x001B200C: "list_da80_n",
    0x001B2010: "list_dc80_n",
    0x001B2014: "list_de80_n",
    0x001B2038: "callbacks_n",     # RC2's fifth list: its count
    0x001A8F40: "game_mode",       # (gp-0x60b0) 2: the mode-2 moby path, the subtitles
    0x001A8AC0: "screen_effects",  # (gp-0x6530) the screen effects' list
    0x0010FFB0: "moby_vu1_size",   # the moby VU1 programs' size (halfword) and its chain
    0x0010FFC0: "moby_vu1",
    0x001FF464: "debug",           # a debug word: the camera's position printed
    0x00138320: "pad",             # the pad's bits (a doubleword; 5: the print)
    0x00189E20: "debug_pos",       # a position printed (+0x80)
    0x001A8C38: "debug_fmt1",
    0x001A8C58: "debug_fmt2",
    0x001A7344: "screen_h",        # the print's line (its -0x36, -0x28)
    0x001B9380: "camera",          # the camera block (rac1 0x166c80): +0x140 its position
    0x001BBB30: "camera_work_copy",  # the previous camera's copy of the active camera's work block (rac1 0x169390); the work block 0x280 below it (rac1 0x169110)
    0x001B98D0: "camera_records",  # the 48 camera records, 0xa0 each (rac1's camera_view().cameras: 0x167150)
    0x001BC030: "camera_live",     # their live words, one each (camera_select)
    0x001AC6C0: "asin_coeffs",     # (gp-0x2930, asin_f) its four polynomial coefficients (rac1 0x160760)
    0x001B1D90: "level_rails",     # (gp+0x2da0) the grind rails, 0x20 each: the table's pointer (rac1 0x15f70c; lvd::rail)
    0x001B1F08: "level_camera_count",  # their number (rac1 0x15ef54; lvd::camera_count)
    0x001A8900: "camera_word_15ef40",  # (gp-0x66f0) camera_init's 0.85 (rac1's 0x15ef40, 0.75 there; role unknown)
    0x001B1F10: "camera_word_15ef5c",  # camera_masks' mask (gp+0x2f20; rac1 0x15ef5c)
    0x001BF930: "coll_hit_pushed",  # the collision's sphere pushed out (camera_collide_sweep)
    0x001A9030: "camera_ride_on",   # (cam6_step) the orbit camera may ride a moby (its w+0xf4)
    0x001B1D44: "camera_ride_up",   # (gp+0x2d54 .. +0x2d5c) its lengths along the moby's rows 2 and 0, its tilt in degrees
    0x001B1D48: "camera_ride_ahead",
    0x001B1D4C: "camera_ride_tilt",
    0x001B1F14: "camera_word_15ef60",  # its copy before | 0x80 (rac1 0x15ef60)
    0x001B1F0C: "camera_word_15ef58",  # camera_masks' second word (gp+0x2f1c; rac1 0x15ef58)
    0x0018B2F0: "camera_override_view",  # camera_update's override: the view's position, +0x10 its forward row
    0x001A7A44: "camera_flag_15edb4",    # (rac1 0x15edb4) set: camera_update crosses the rows again
    0x001C6240: "fog_regions",     # the fog regions, 0x80 each (rac1 0x17eec0)
    0x001B2040: "fog_params",      # the fog's colour (3 bytes) and near / far values (+4 .. +0x10; rac1 0x15f444)
    0x001A8908: "shake_roll_rate",  # (gp-0x66e8) camera_shake's roll: its rate, degrees a frame
    0x001A79F0: "level_id",        # the level's number (camera_masks compares it with 6)
    0x001BF920: "coll_hit_point",  # the collision's hit point (rac1's g_coll_state.hit.point; camera_ground_check)
    0x001B1F04: "level_cameras",   # the level cameras, 0x20 each: the table's pointer (rac1 0x15ef50; lvd::camera)
    0x001B9780: "tint_on",         # the colour tint: on, its colour (bytes) and alpha (gp-0x1770, gp-0x176d)
    0x001AD880: "tint_r",
    0x001AD883: "tint_a",
    0x001AD881: "tint_g",
    0x001AD882: "tint_b",
    0x001B1FA0: "fade_black",      # the black fade (0..1) and its clamp, the white fade
    0x001B1FA4: "fade_white",
    0x001A8A44: "flash_on",        # (gp-0x65ac, gp-0x6548) the screen flash's two words
    0x001A8AA8: "flash_arg",
    0x00100AE0: "vif0_chain",      # the VIF0 chain the frame ends with
    0x10000800: "timer1",          # (TIMER1's count)
    0x001A7B90: "pal",             # the video mode (0: NTSC)
    0x001B2090: "frame_time",      # the frame's time from the timer
    0x00226A00: "tfrag_lights",    # the lighting lists (tfrag, shrub)
    0x00220CA0: "shrub_lights",
    0x001B210C: "frame_end",       # cleared at the end
    0x001BD9C0: "projection",      # (fog_setup) the projection block (rac1 0x16ca40)
    0x001B2CC8: "packet_cursor",   # (packet_mark) the packet cursor (rac1 0x1611c0); its limit +4
    0x001B96F0: "camera_rows",     # (render_view_setup) the camera's rows: right, up, forward (rac1 0x166fd0)
    0x001BDA80: "proj_mats",       # (render_view_setup) the projection / clip matrices (rac1 0x16cb00)
    0x001A7BB1: "game_wide",       # (projection_setup) the game's own 16:9 option (a byte)
    0x001BDC80: "proj_vu",         # (projection_setup) the projection's rows for VU0 / VU1 (+0xb0, +0x1d0, +0x1e0, +0x1f0)
    0x001AC9E0: "proj_eps",        # (projection_setup) four floats: +-1/(1<<21)-ish epsilons, 0.5, a scale
    0x001ACED0: "proj_depth",      # (projection_setup) the depth scale (projection +0x210) copied here and below:
    0x0028FD90: "proj_depth2",
    0x0028E9F0: "proj_depth3",
    0x0028D2D0: "depth_range1",    # (projection_setup) the depth range's copies: +0x28 the scale, +0x2c 254.99, +0x30 / +0x34 far / near
    0x0028D280: "depth_range2",
    0x0028D080: "depth_range3",    # (+0x10 the scale, +0x14 / +0x18 far / near; +0xa0 / +0xa4 projection +0x1c0 / +0x1c4)
    0x0028D020: "proj_rows1",      # (projection_setup) copies of the projection's rows +0x1a0 / +0x190 / +0x1c0 ...
    0x0028D0E0: "proj_rows2",
    0x0028D310: "proj_rows3",
    0x001BDC40: "proj_view",
    0x001B255C: "moby_list",       # (moby_pass) the mobys' draw list, and the draw loop's output cursor (also gp+0x3568)
    0x001B2558: "moby_out",
    0x001B2CCC: "packet_limit",    # the packet cursor's limit (rac1 0x1611c8)
    0x001AA140: "moby_overflow",   # (moby_pass) the message when the packets passed their limit
    0x00100080: "vu0_chain",       # (moby_pass_start) the VU0 chain (its micro programs)
    0x001B2550: "moby_chain",      # (moby_pass_start) the packet cursor at the pass's start
    0x001B20B4: "packet_end",      # (moby_pass_start) the packet buffer's end: the limit is 64 KB below it
    0x001B20B0: "moby_records",    # (moby_pass_start) the draw loop's output buffer
    0x001A72D4: "tex_base_start",  # (moby_pass_start, the world passes) the first free GS word for the textures, copied to
    0x001A72D0: "tex_base",        # tex_base by each pass (rac1 0x15ee78 / 0x15ee74)
    0x001B2394: "moby_spr_src",    # (moby_draw_loop) the first toSPR's source and size: words read from these two
    0x001B2398: "moby_spr_src2",
    0x001BF740: "zone_masks",      # (moby_draw_loop) the visible zones' masks, 0x80 bytes (rac1 0x173d00)
    0x001B2590: "shadow_table",    # (moby_draw_loop) the shadow table, 0x40 bytes (rac1 0x1aeb80)
    0x001C7240: "light_block",     # (moby_draw_loop) the light block, 0x50 quadwords by toSPR (rac1 0x17fec0)
    0x001ACA60: "moby_tmpl",       # (moby_draw_loop) the chain head's template quadword (rac1 0x160810)
    0x001AA0B8: "moby_lod_bias",   # (moby_draw_loop) a word shifted by 10 into s7's high half (rac1: none)
    0x001B2574: "moby_lod_max",    # (moby_draw_loop) s7's low half (rac1 0x15fff0)
    0x0028D540: "moby_gs_tmpl",    # (moby_draw_loop) the colour fade's GS templates, 0x50 bytes (rac1 0x1c2ec0)
    0x001ACA70: "moby_chain_tmpl", # (moby_draw_loop) the chain templates, 0x70 bytes (rac1 0x160870)
    0x001AC740: "moby_vu1_setup",  # (moby_draw_loop) the VU1 set-up the chain's head refers to (rac1 0x1c2480)
    0x001FBBE0: "moby_end_word",   # (moby_draw_loop) read at the loop's end
    0x001B257C: "moby_shadow_count", # (moby_draw_loop) the deferred mobys whose shadow is seen (rac1 0x15fffc)
    0x001DEF00: "skin_regs",       # (moby_skin_all) where it keeps s0 .. s8, gp, sp, ra (the skinning uses them all)
    0x0025F410: "joint_masks",     # (moby_joints) 0x800 bytes to the scratchpad's 0x3800 (rac1 0x166080)
    0x001B2580: "moby_shadows_on", # (moby_pass_start clears it; moby_pass_end draws the shadows when set) (rac1 0x160000)
    # (the shrub pass: rac1's world_shrub_* 0x286c18 .., its generated world_cull.cpp)
    0x001B2AD4: "shrub_chain",     # (world_shrub_pass) the tag reserved at the pass's start (rac1 0x1604b0)
    0x001B2ADC: "shrub_tex_max",   # (world_shrub_packets) the frame's highest GS word offset of the shrubs' textures (rac1 0x1604b8)
    0x001AC090: "shrub_tex_msg",   # (world_shrub_packets) the message when the textures pass 0x400000
    0x001B2AD0: "shrub_tex_n",     # (world_shrub_texture_packets) the shrubs' textures' count
    0x001B1F98: "frame_counter",   # (rac1 0x15f3f8) the frame counter
    0x001B2AB0: "shrub_class_n",   # (world_shrub_cull) the shrub classes' count (rac1 0x16048c)
    0x001B2AB8: "shrub_bounds",    # (world_shrub_lighting) the instances' bounds (guess, rac1 0x160494)
    0x001B2AC0: "shrub_inst",      # (world_shrub_cull) the instances, 0x40 bytes each (rac1 0x16049c)
    0x001B2AC4: "shrub_colours",   # (world_shrub_cull) their colours (guess, rac1 0x1604a0)
    0x001B2AC8: "shrub_inst_end",  # (world_shrub_cull) (rac1 0x1604a4; guess: the instances' end)
    0x0021F120: "shrub_classes",   # (world_shrub_cull) the classes' table (rac1 0x1bc030)
    0x0028E8C0: "world_spr_tab",   # (world_shrub_cull, world_tie_cull) 0x100 bytes to the scratchpad (rac1 0x1c3ef0)
    0x001AD230: "world_spr_consts",  # (world_shrub_cull, world_tie_cull) 0x20 bytes to the scratchpad (rac1 0x1c3ff0)
    0x001ACE00: "shrub_gs_tmpl",   # (world_shrub_cull) 0xa0 bytes: six quadwords to the scratchpad's 0x3f00, four more (BLOCKS)
    0x00101850: "shrub_vu1_size",  # (world_shrub_cull) the shrub VU1 program's chain: its size (halfword) and its REF
    0x00101860: "shrub_vu1",
    0x001023D0: "shrub_vu1b_size", # (world_shrub_cull) a second VU1 chain, as the first
    0x001023E0: "shrub_vu1b",
    0x001AC880: "shrub_chain_tmpl",  # (world_shrub_cull) the chain's templates, 0x80 bytes (BLOCKS)
    0x00220AA0: "shrub_class_dist",  # (world_shrub_texture_packets) a word per class, read with the scratchpad's 0x3100 (rac1 0x1bcdb0)
    0x00220BA0: "shrub_end_queue", # (world_shrub_texture_packets, world_shrub_end) the classes whose records the end patches, -1 ended (rac1 0x1bceb0)
    0x002210A0: "shrub_class_tex", # (world_shrub_texture_packets) per class 16 texture indices, 0xff ended (rac1 0x1bd3b0)
    0x002206A0: "shrub_tex_table", # (world_shrub_texture_packets, world_shrub_end) two halfwords per texture (rac1 0x1bc9b0)
    0x002202A0: "shrub_tex_info",  # (world_shrub_texture_packets) the textures' GS packets' data (rac1 0x1bc5b0, guess)
    0x001ACA10: "tex_tmpl",        # (world_shrub_texture_packets, the tfrags') 0x50 bytes of GS packet templates (BLOCKS)
    0x001C7640: "light_block2",    # (world_shrub_lighting, the tfrags') (guess: the light block's second part)
    0x001A9480: "light_word",      # (world_shrub_lighting, the tfrags')
    # (the tfrag pass: rac1's world_tfrag_* 0x294058 ..)
    0x001B2BBC: "tfrag_chain",     # (world_tfrag_pass) the tag reserved at the pass's start (rac1 0x160f7c)
    0x001B2BC4: "tfrag_tex_max",   # (world_tfrag_packets) the frame's highest GS word offset of the tfrags' textures (rac1 0x160f84)
    0x001AD390: "tfrag_tex_msg",   # (world_tfrag_packets) the message when the textures pass 0x400000
    0x001B2B98: "tfrag_tex_n",     # (world_tfrag_texture_packets) the tfrags' textures' count
    0x00226000: "tfrag_tex_info",  # (world_tfrag_texture_packets) the textures' GS packets' data
    0x00226300: "tfrag_tex_table", # (world_tfrag_texture_packets, world_tfrag_end) two halfwords per texture (rac1 0x1c4d00)
    0x00226600: "tfrag_end_queue", # (world_tfrag_cull, world_tfrag_end) address, count pairs, a zero address ended (rac1 0x1c5000)
    0x001B2B90: "tfrag_entries",   # (world_tfrag_cull, world_tfrag_lighting) the 0x40-byte entries (rac1 0x160f4c)
    0x001B2B94: "tfrag_entry_n",   # (world_tfrag_cull) their count (rac1 0x160f50)
    0x001AD380: "tfrag_lod_vec",   # (world_tfrag_cull) a vector to VU0's vf22 (rac1 0x160f20)
    0x001B2BC0: "tfrag_word",      # (world_tfrag_cull) (rac1 0x160f80)
    0x001B2BB0: "tfrag_qword",     # (world_tfrag_cull) (rac1 0x160f70)
    0x001ACC80: "tfrag_tmpl",      # (world_tfrag_cull) 0x40 bytes of templates (BLOCKS; rac1 0x160a40)
    0x00103660: "tfrag_vu1_size",  # (world_tfrag_cull) the tfrag VU1 programs' chains: size (halfword) and REF, two of them
    0x00103670: "tfrag_vu1",
    0x00107110: "tfrag_vu1b_size",
    0x00107120: "tfrag_vu1b",
    0x001AC840: "tfrag_chain_tmpl",  # (world_tfrag_cull) the chain's templates (BLOCKS)
    # (the tie pass: its cull writes five lists, RC2's stages after it read them; docs/port-render-inventory.md)
    0x001ACD60: "tie_tail",        # (world_tie_pass) 0x20 bytes written at the packet cursor at the pass's end (rac1 0x1c3130)
    0x001B2BD0: "tie_class_n",     # (world_tie_cull, world_tie_texture_packets) the tie classes' count (rac1 0x160fbc)
    0x001B2BD4: "tie_inst",        # (the stages) the instances, 0x20 bytes each (rac1 0x160fc0)
    0x001B2BDC: "tie_inst_data",   # (world_tie_cull, world_tie_lighting) (guess: the instances' 0x40-byte data)
    0x001B2BE4: "tie_classes_p",   # (the chain builders, world_tie_lighting) (guess: the classes' table)
    0x001B2BE8: "tie_word_be8",    # (world_tie_cull, the chain builders)
    0x001B2C1C: "tie_word_c1c",    # (world_tie_cull) shifted by 4 into s1
    0x00226E00: "tie_end_queue",   # (world_tie_cull, world_tie_lighting, world_tie_end) the classes the end patches, -1 ended
    0x00229100: "tie_list_a",      # (the cull's lists, out by fromSPR: from the scratchpad's 0x2000, their bytes in tie_list_*_n)
    0x0022A100: "tie_list_c",      # (from 0x1800; read by world_tie_stage_spr and world_tie_lighting)
    0x0022A900: "tie_class_marks", # (0x800 bytes from 0x800; read by world_tie_chain_a)
    0x0022B100: "tie_list_b",      # (from 0x3800; read by world_tie_chain_b)
    0x0022B500: "tie_list_light",  # (from 0x3400; read by world_tie_lighting)
    0x001B2BEC: "tie_list_a_n",
    0x001B2BF0: "tie_list_c_n",
    0x001B2BF8: "tie_list_b_n",
    0x001B2BFC: "tie_list_light_n",
    0x00108F10: "tie_vu1_size",    # (world_tie_cull) the tie VU1 program's chain: its size (halfword) and its REF
    0x00108F20: "tie_vu1",
    0x0010AFF0: "tie_vu1b_size",   # (world_tie_chain_b) a second chain, as the first
    0x0010B000: "tie_vu1b",
    0x001AD3E0: "tie_cull_vec",    # (world_tie_cull) a vector to VU0
    0x0028D190: "tie_depth",       # (world_tie_cull) (guess: a depth range's copy, as depth_range1 .. 3)
    0x0028D1F0: "tie_depth_b",     # (world_tie_chain_b)
    0x001ACCD0: "tie_tmpl",        # (the chain builders) 0x120 bytes of templates (BLOCKS)
    0x001AD3D0: "tie_vec_a",       # (the chain builders) VU0's vectors
    0x001AD3F0: "tie_vec_b",
    0x001B2C00: "tie_tree_a",      # (world_tie_stage_spr) offsets into the tree it walks (tie_tree, 0x22b900)
    0x001B2C04: "tie_tree_b",
    0x001B2C08: "tie_tree_n",
    0x0022B900: "tie_tree",        # (world_tie_stage_spr) a tree over the instances, to the scratchpad's 0x2000
    0x001B2C10: "tie_tex_n",       # (world_tie_texture_packets) the ties' textures' count
    0x0022D900: "tie_tex_info",    # (world_tie_texture_packets) as shrub_tex_info
    0x0022DD00: "tie_tex_table",   # (world_tie_texture_packets, world_tie_end) as shrub_tex_table
    0x0022E100: "tie_class_dist",  # (world_tie_texture_packets) as shrub_class_dist
    0x0022E300: "tie_end_classes", # (world_tie_texture_packets, world_tie_end)
    0x0022E500: "tie_class_tex",   # (world_tie_texture_packets) as shrub_class_tex
    # (the collision tests: rac1's ovl_1e_1f.cpp names)
    0x001BF900: "coll_out",        # (segment_collide_v, sphere_collide_v) the result block (rac1 OUTB 0x173e40)
    0x001DEF60: "coll_grid",       # (the collision tests) the level's collision grid (rac1 GRID 0x19b7e0)
    0x0028BA20: "sky_angles",      # (sky_shell_rotate) the sky shells' angles (x y z, 12 bytes a shell; the first 10 shells)
    0x001B2B10: "sky_matrix",      # (sky_shells) the shell being drawn's rotation
    0x001B2390: "sky_speeds",      # (gp+0x33a0, sky_render) the shells' rotation speeds
    0x001C3B80: "coll_hits",       # (segment_collide_v) the hits' list (rac1 HITS 0x177f00)
    0x001C4B80: "coll_sphere_buf", # (sphere_collide_v) its buffer
    # (the game update's, docs/native-update.md)
    0x001B2568: "moby_first",       # (gp+0x3578, moby_updates) the frame's first visible moby, the queue's head
    0x001B2578: "moby_groups_n",    # (gp+0x3588, moby_visible_queue) the groups' count
    0x001FB020: "moby_group_lists", # (moby_visible_queue) per group its list of moby indices (halfwords, the last with bit 15)
    0x001FB3E0: "moby_queued_ids",  # (moby_visible_queue) the queued mobys with flag 0x1000 (addresses, 0-terminated)
    0x001B2088: "anim_sound_frame", # (gp+0x3098, moby_anim_advance) the frame counter whose low bits pick a moby's sound quarter
    0x001D9FC0: "anim_slot_roots",  # (moby_transform) the captured poses' root offsets (rac1 0x196d00)
    0x001FAF60: "grid_bits",        # (grid_bits_free / alloc) the grid's cells' allocation bits
    0x001DA0C0: "joint_mask",       # (moby_chain_pose) the joints flagged, +0x7f the count, +0x80 the chains' last joints (rac1 0x196e00)
    0x001DA1C0: "joint_tags",       # (moby_pose_masked) the toSPR chain's tags (rac1 0x196f00)
    0x001C3980: "grid_query_out",   # (mobys_in_sphere) the mobys found
    0x001B2180: "coll_mesh",        # (gp+0x3190, sphere_mesh_collide) the collision mesh it tests (rac1's *(gp-0x75e8))
    # (the camera, docs/native.md stage C: rac1's camera.cpp, its functions found by their code, BY_CODE)
    0x002A5E00: "camera_types",     # (camera_type_row) the type table, 0x14 a row: id, accept, init, update, exit (rac1 0x1ea880)
    0x001B1EC0: "camera_callbacks", # (camera_callbacks_run) the end-of-update callbacks queued (rac1 0x168ff0)
    0x001B1F00: "camera_callback_n",  # (camera_callbacks_run) their count (rac1 0x15ef4c)
    0x001B9610: "camera_transition",  # (camera_trans_start_from_end) the transition: mode, +2 state (rac1 0x166ef0)
    0x00232160: "flight_frames",    # (flight_frame_add) 128 of 0x20 bytes, a flying shot's: its last up, +0x10 its bend on a planet, +0x1c its moby
}

# a `lui` + `ori` that builds a constant below 0x2000000 rather than an address (port_body.py keeps it as it is): the same
# in every image, checked
CONSTANTS = {0x003FF000, 0x00010101, 0x000FFC00, 0x00020202, 0x00808080}

# the blocks a port reads at offsets from a named global (port_body.py writes `G.<name> + offset`): level01's address and
# size. Every address the table finds inside one must be at the same offset from the block's start in every image.
BLOCKS = {
    0x001ACE00: 0xa0, 0x001AC880: 0x80, 0x001ACA10: 0x50, 0x0028D2D0: 0x100, 0x001B9380: 0x480, 0x001BBB30: 0x280, 0x001ACC80: 0x40,
    0x001AC840: 0x40, 0x001ACCD0: 0x120,
    0x00189E20: 0x2400,  # (the player block, `debug_pos`: rac1's hero block 0x13f350 (hero.h); the camera's reads of it)
}

# level01's callee -> its name (by position in render_frame's calls; docs/port-render-inventory.md)
FUNCTIONS = {
    0x002E58A0: "dma_tag_0", 0x002D96D0: "render_view_setup", 0x003071F0: "moby_anim_lerp_slots",
    0x002DA358: "zones_update", 0x002DAE70: "render_static_packets", 0x002F1F70: "sky_render",
    0x0035F550: "world_tfrag_pass", 0x003721F8: "packet_mark", 0x00361098: "world_tie_pass",
    0x00371A70: "packet_ref_1c24f0", 0x00371A10: "packet_ref_1c24c0", 0x002DBBB0: "texture_block_begin",
    0x002DBCD0: "texture_block_end", 0x002DC550: "draw_list_dc80", 0x00350DC8: "world_shrub_pass",
    0x002DD3B8: "screen_effects_list", 0x002DC5C8: "draw_list_de80", 0x002DB080: "moby_pass_mode2",
    0x00307B60: "moby_pass", 0x00371678: "packet_ref", 0x002DC488: "draw_list_d880", 0x003717C8: "gs_write",
    0x002CFB68: "lens_flare_draw", 0x002DC7D0: "decals_draw", 0x0011AEA0: "flush_cache", 0x00325B58: "particles_draw",
    0x002DC690: "draw_list_da80", 0x002E2C50: "sparkles_draw", 0x002DC758: "callbacks_draw",
    0x002D09A0: "screen_effects_draw", 0x002E5C38: "packet_ref_151900", 0x00320B28: "state_test",
    0x002DCFD0: "screen_bars", 0x00302A10: "hud_callbacks", 0x002EF2D8: "hud_draw", 0x002EA520: "help_draw",
    0x002DCC90: "cutscene_subtitle_draw", 0x001234F0: "float_to_double", 0x00115DA8: "sprintf", 0x002DEC88: "text_draw",
    0x002DD490: "tint_draw", 0x002E45B8: "float_to_int", 0x002DD238: "screen_flash", 0x003712D8: "vif0_send",
    0x002E45A8: "int_to_float", 0x00371628: "dma_wait", 0x00360608: "world_tfrag_lighting",
    0x0035F4B0: "world_tfrag_end", 0x00364060: "world_tie_lighting", 0x00360FD8: "world_tie_end",
    0x00352840: "world_shrub_lighting", 0x00350CC0: "world_shrub_end", 0x00307680: "moby_texture_slots",
    0x002D99A8: "fog_setup",
    # (the callees' own: render_view_setup's libvu0 calls, fog_setup's projection)
    0x002E4050: "mat4_mul", 0x002E3510: "vec4_scale", 0x002E34E0: "vec3_scale", 0x002DA4F8: "projection_setup",
    # (projection_setup's: libvu0's atan2 (f12, f13) and tan (f12), a memcpy, the tfrag pass's view constants (guess))
    0x002E3B10: "vu0_atan2", 0x002E3A48: "vu0_tan", 0x002E3248: "memcpy", 0x0035F170: "tfrag_view_update",
    # (the moby pass's: its start, draw loop, end and theirs; the overflow message)
    0x00307968: "spr_moby_fill", 0x003079F0: "moby_pass_start", 0x0030DB30: "moby_draw_loop", 0x00307B20: "moby_pass_end",
    0x002A6CF0: "debug_printf", 0x00307590: "moby_textures_chain", 0x00307920: "moby_joints", 0x003077E8: "moby_shadows",
    0x00307990: "spr_moby_save", 0x003079C0: "spr_moby_load", 0x00307AA0: "moby_draw_list",
    # (the mode-2 path's: libvu0's matrix calls and its own helpers, not identified)
    0x00129178: "vu0_129178", 0x00129218: "vu0_129218", 0x001292C0: "vu0_1292c0", 0x00129368: "vu0_129368",
    0x002DAFD8: "mode2_2dafd8", 0x002DB060: "mode2_2db060", 0x002E02D8: "mode2_2e02d8", 0x002E32E8: "copy_qwords",
    0x00307EA8: "mode2_307ea8", 0x003719B0: "packet_ref_1c2f00",
    # (the joints' pass: the skinning loop, the pose, the skinning (src/game/moby_skin.cpp's sites))
    0x0030DA50: "moby_skin_all", 0x00309128: "moby_pose", 0x002D2818: "moby_skin",
    # (the shrub pass's: its cull and packet part, the textures' packets, the lighting list's copy)
    0x00350E30: "world_shrub_cull", 0x00350BA0: "world_shrub_packets", 0x00352590: "world_shrub_texture_packets",
    0x002E3340: "spr_to_ram",
    # (the tfrag pass's)
    0x0035F620: "world_tfrag_cull", 0x0035F388: "world_tfrag_packets", 0x00360248: "world_tfrag_visible_textures",
    0x003603B8: "world_tfrag_texture_packets", 0x002E3C50: "mat4_identity", 0x003716D0: "packet_vif_unpack",
    # (the tie pass's: its cull and packet part, then RC2's three stages (docs/port-render-inventory.md))
    0x003611F8: "world_tie_cull", 0x00360FA8: "world_tie_packets", 0x003634E8: "world_tie_texture_packets",
    0x00363798: "world_tie_stage_spr", 0x00362070: "world_tie_chain_a", 0x00362C20: "world_tie_chain_b",
    # (the collision tests, rac1's segment_collide_v 0x1efc70 / sphere_collide_v 0x1f0d60 and their tree walk 0x1efbd0: found after
    # the moby skinning, AT_OFFSET; the mobys' own test they call, guess)
    0x002D3BE0: "coll_tree_walk", 0x002D3C80: "segment_collide_v", 0x002D4CE0: "sphere_collide_v", 0x0030B358: "coll_moby_test",
    # (the sky: a shell's rotation (sky_render's shells loop, Aranos' own loop too: found at its offset from the shrubs'
    # lighting) and its own callees)
    0x00353080: "sky_shell_rotate", 0x002E4460: "angle_add", 0x002E3CF8: "mat4_rotate_xyz",
    0x003627F8: "tie_chain_sub1", 0x00362940: "tie_chain_sub2", 0x00362BF4: "tie_wait_from_spr",  # (world_tie_chain_a's
    # subroutines, which world_tie_chain_b calls too)
    # (the game update's mobys, docs/native-update.md: the update loop (found by its call of the visible queue, CALL_AT), the
    # visible queue, the animation step, the transform and its grid filing, rac1's 0x2648e0 / 0x250768 / 0x250480 / 0x250df8;
    # the joint chains' matrices, rac1's 0x24f8f0 / 0x253fa0 / 0x254108; the whole pose, rac1's 0x254b58; the grid's query of
    # the mobys near a point; found at their offsets from the moby pass and the skinning, AT_OFFSET)
    0x00322828: "moby_updates", 0x00308290: "moby_visible_queue", 0x00307F98: "moby_anim_advance",
    0x00308938: "moby_transform", 0x00308AD8: "moby_transform_kept", 0x00308658: "moby_grid_move",
    0x00308578: "grid_bits_free", 0x003085D8: "grid_bits_alloc",
    0x003072F0: "moby_chain_world", 0x00307390: "moby_chain_local", 0x00307418: "moby_chain_points",
    0x003074B8: "moby_chains_world", 0x0030C000: "moby_chain_points_pose", 0x0030C158: "moby_chain_pose",
    0x0030C2C0: "moby_pose_masked", 0x0030CD20: "moby_pose_local",
    0x002D68B8: "mobys_in_sphere", 0x00306368: "moby_sound_update", 0x00355780: "sound_event_start",
    0x002D59D0: "capsule_collide_v", 0x002D71E0: "sphere_mesh_collide",
    # (the camera's, rac1's camera.cpp names (docs/native.md stage C); found by their code, BY_CODE; abs_f its callee)
    0x002CD1E8: "camera_callbacks_run", 0x002CD2A0: "camera_spring", 0x002CD528: "camera_type_init",
    0x002CD9D8: "camera_type_exit", 0x002CDE80: "camera_trans_start_from_end", 0x002CF518: "camera_type_row",
    0x002E33E0: "abs_f", 0x002CD4C8: "camera_marker_update", 0x002CDE08: "camera_trans_end_from_start",
    0x00378820: "camera_marker_spawn", 0x00306250: "moby_retire", 0x002CD570: "camera_switch",
    0x002CD188: "sub_001eb128",  # (rac1's name: the work block and the active camera's record saved, rac1 0x1eb128)
    0x002CD810: "camera_accept", 0x002CDA20: "camera_select",
    0x003163C8: "point_in_box",  # (rac1's point_in_box, 0x25f960: the point inside the level's box idx)
    0x002CDB30: "camera_angles", 0x002CDD28: "camera_trans_hero_angles", 0x002CDEB8: "camera_trans_begin",
    0x002CE108: "camera_blend", 0x002CE2B0: "camera_orbit", 0x002CE890: "camera_trans_step",
    0x002CEB68: "camera_track", 0x002CF568: "camera_select_first",
    0x002CD258: "moby_table_find_by_uid",  # (rac1's name, 0x1eb1f8: the camera record of a type)
    0x002E3A60: "vu0_sin",  # (VU0 microprogram 0x192 on $f12, vu0_tan's neighbour (0x190): camera_fov_reset's f / vu0_tan)
    0x002CC838: "sub_002cc838",  # (RAC2's only: camera_init's, 32 bytes cleared 0x40 apart and gp+0x2f54 = -1)
    0x002E3438: "vec_clear", 0x002CF650: "camera_init",
    0x002CCDC0: "camera_fov_reset",
    # (the camera types 5 / 6 and their helpers: rac1's camera_types.cpp names)
    0x002CD128: "cam_angles_copy_turned",
    0x002CD388: "camera_angle_spring",
    0x002CF888: "camera_polar_point",
    0x002CF9B0: "camera_collide_sweep",
    0x003107B0: "cubic_interp",
    0x003109A0: "angle_cos_ease",
    0x00310A20: "vec3_cos_ease",
    0x00310B00: "angles_cos_ease",
    0x0042AA30: "cam5_init",
    0x0042AAF0: "cam5_step",
    0x0042AEE8: "cam5_update",
    0x0042AF48: "cam6_place",
    0x0042B080: "cam6_reset",
    0x0042B158: "cam6_step",
    0x0042B8B8: "cam6_init",
    0x0042B990: "cam7_init",
    0x0042BBF0: "cam7_track",
    0x0042C0E8: "cam7_aim",
    0x0042C2B8: "cam7_step",  # (found by cam7_update's call: its code alone is another's too)
    0x0042C308: "cam7_update",
    0x0042C3F0: "cam7_exit",
    0x002CD110: "cam_springs_clear",
    0x002E3428: "vec3_clear_xyz",
    0x002CF938: "sub_001ed630",
    0x002E3540: "vec3_div",
    0x002E3CD8: "euler_matrix",
    0x002CF340: "camera_update", 0x002CBBE8: "camera_override_on", 0x00314E80: "mat_to_euler_r",
    0x002CCF78: "sub_002ccf78",  # (RAC2's own: camera_update's last call, the block's +0x3d0 .. +0x3ea)
    0x002D1028: "camera_fog", 0x0030F308: "fog_region_at",  # (rac1 0x1ee6b8, and its sub_00256de0)
    0x002CF1A0: "camera_fade_black", 0x002CF258: "camera_fade_white", 0x00313998: "approach",
    0x002CE930: "camera_shake", 0x002E44F0: "angle_wrap", 0x003167D8: "quat_from_axis_sin", 0x002E4000: "mat3_mul",
    0x002CEFB0: "camera_masks", 0x002CEE60: "camera_ground_check",
    0x002D77E8: "sub_001f35d8",  # (rac1's name, 0x1f35d8: the hit's surface kind tested, 0 for water)
    0x00312608: "surface_height_at",  # (rac1's name: the water surface's height at a point)  # (RAC2's only: the view's projection words reset, camera_select_first's last call)
    0x0031A588: "planet_up",  # (the up at a place: away from the small planet's centre, z elsewhere)
    0x003743B8: "flight_frame_add",  # (RAC2's: a shot's velocity goes round a small planet with the up where it is, 0x374498)
    0x002E3A78: "asin_f",  # (rac::math's asin_f, math/vecmath.h: its coefficients, gp-0x2930 in L1, checked the same in every image)
    # (their libvu0-like callees: the same code in every image)
    0x002E3470: "vec3_add", 0x002E3F20: "mat4_from_rows3", 0x002E3918: "mat4_apply",
    0x002E34A0: "vec3_sub", 0x002E3560: "vec3_dot", 0x002E35A0: "vec3_length", 0x002E3738: "vec3_set_length",
    0x00316820: "vec_rotate_axis", 0x00314CB0: "mat_to_quat_at",
    0x00310908: "cos_ease", 0x002E40D8: "quat_nlerp", 0x002E4298: "quat_to_mat4", 0x002E4220: "quat_to_mat3",
    0x002E44A8: "angle_sub", 0x002E4460: "angle_add", 0x002E3588: "vec3_cross_ba", 0x002E30E0: "timer_tick_i32", 0x002E3110: "timer_tick_i16",
    0x002E34E0: "vec3_scale", 0x002E3F40: "mat3_copy", 0x00314D18: "quat_axis_angle", 0x00316748: "quat_rotate",
}
# the callees compared too (their globals in GLOBALS)
CALLEES = ("fog_setup", "packet_mark", "render_view_setup", "projection_setup", "moby_pass", "moby_pass_start", "moby_pass_end",
           "moby_pass_mode2", "moby_draw_list", "moby_draw_loop", "moby_joints", "moby_skin_all", "moby_pose",
           "world_shrub_pass", "world_shrub_cull", "world_shrub_packets", "world_shrub_texture_packets", "world_shrub_lighting",
           "world_shrub_end", "world_tfrag_pass", "world_tfrag_cull", "world_tfrag_packets", "world_tfrag_visible_textures",
           "world_tfrag_texture_packets", "world_tfrag_lighting", "world_tfrag_end", "world_tie_pass", "world_tie_cull",
           "world_tie_packets", "world_tie_texture_packets", "world_tie_stage_spr", "world_tie_chain_a", "world_tie_chain_b",
           "tie_chain_sub1", "tie_chain_sub2", "tie_wait_from_spr", "world_tie_lighting", "world_tie_end", "coll_tree_walk",
           "segment_collide_v", "sphere_collide_v", "sky_shell_rotate",
           "moby_visible_queue", "moby_updates", "moby_anim_advance", "moby_transform", "moby_transform_kept", "moby_grid_move",
           "grid_bits_free", "grid_bits_alloc", "moby_chain_world", "moby_chain_local", "moby_chain_points", "moby_chains_world",
           "moby_chain_points_pose", "moby_chain_pose", "moby_pose_masked", "moby_pose_local", "mobys_in_sphere",
           "capsule_collide_v", "sphere_mesh_collide",
           "camera_callbacks_run", "camera_spring", "camera_type_init", "camera_type_exit", "camera_trans_start_from_end",
           "camera_type_row", "camera_marker_update", "camera_trans_end_from_start", "camera_switch", "camera_accept", "camera_select",
           "camera_angles", "camera_trans_hero_angles", "camera_trans_begin", "asin_f", "flight_frame_add", "camera_blend", "camera_orbit",
           "camera_trans_step", "camera_track", "camera_select_first",
           "moby_table_find_by_uid", "camera_fov_reset", "camera_init",
           "camera_masks", "camera_ground_check", "camera_shake",
           "camera_fade_black", "camera_fade_white", "camera_fog", "camera_update",
           "cam_angles_copy_turned", "camera_angle_spring", "camera_polar_point", "camera_collide_sweep", "cubic_interp", "angle_cos_ease", "vec3_cos_ease", "angles_cos_ease", "cam5_init", "cam5_step", "cam5_update", "cam6_place", "cam6_reset", "cam6_step", "cam6_init", "cam7_init", "cam7_track", "cam7_aim", "cam7_update", "cam7_exit")

# callees an image has in another form or not at all (the front end's sky): not compared there, their functions and the globals
# only they use 0 in its row (a port reading them looks for 0 first)
# (the front end's moby code is laid out otherwise, AT_OFFSET does not reach it: the game update's ports serve the levels)
UPDATE = ("moby_visible_queue", "moby_updates", "moby_anim_advance", "moby_transform", "moby_transform_kept", "moby_grid_move",
          "grid_bits_free", "grid_bits_alloc", "moby_chain_world", "moby_chain_local", "moby_chain_points", "moby_chains_world",
          "moby_chain_points_pose", "moby_chain_pose", "moby_pose_masked", "moby_pose_local", "mobys_in_sphere", "capsule_collide_v",
          "sphere_mesh_collide")
NOT_IN = {"front": ("sky_shell_rotate", "flight_frame_add", "camera_type_row", "camera_select_first", "camera_fov_reset", "camera_init", "sub_002cc838", "camera_ground_check", "camera_masks", "sub_001f35d8", "surface_height_at", "camera_shake", "angle_wrap", "quat_from_axis_sin", "mat3_mul", "camera_fade_black", "camera_fade_white", "approach", "camera_fog", "fog_region_at", "camera_update", "camera_override_on", "mat_to_euler_r", "sub_002ccf78", "cam_angles_copy_turned", "camera_polar_point", "camera_collide_sweep", "angle_cos_ease", "vec3_cos_ease", "angles_cos_ease", "cam5_init", "cam5_step", "cam5_update", "cam6_place", "cam6_reset", "cam6_step", "cam6_init", "cam7_init", "cam7_track", "cam7_aim", "cam7_update", "cam7_exit") + UPDATE}  # (the front end's camera: no copy of camera_type_row's code; its camera_select_first and the projection reset it calls are its own)
NOT_IN["front2"] = NOT_IN["front"]  # (the same front end, linked again: G/MISC.WAD)
NOT_IN_GLOBALS = ("flight_frames", "camera_ride_on", "camera_ride_up", "camera_ride_ahead", "camera_ride_tilt", "camera_override_view", "camera_flag_15edb4", "fog_regions", "fog_params", "shake_roll_rate", "camera_word_15ef5c", "camera_word_15ef60", "camera_word_15ef58", "level_id", "coll_hit_point", "level_camera_count", "camera_word_15ef40", "sky_angles", "sky_matrix", "sky_speeds", "moby_first", "moby_groups_n", "moby_group_lists", "moby_queued_ids",
                  "anim_sound_frame", "anim_slot_roots", "grid_bits", "joint_mask", "joint_tags", "grid_query_out",
                  "coll_mesh")
NOT_IN_FUNCTIONS = ("flight_frame_add", "planet_up", "cam7_step", "timer_tick_i16", "cam_springs_clear", "vec3_clear_xyz", "sub_001ed630", "vec3_div", "euler_matrix", "sky_shell_rotate", "angle_add", "mat4_rotate_xyz", "vec3_add", "mat4_from_rows3", "mat4_apply", "moby_sound_update",
                    "sound_event_start", "camera_type_row", "camera_select_first", "camera_fov_reset", "vu0_sin", "camera_init", "sub_002cc838", "vec_clear", "camera_ground_check", "camera_masks", "sub_001f35d8", "surface_height_at", "camera_shake", "angle_wrap", "quat_from_axis_sin", "mat3_mul", "camera_fade_black", "camera_fade_white", "approach", "camera_fog", "fog_region_at", "camera_update", "camera_override_on", "mat_to_euler_r", "sub_002ccf78", "cam_angles_copy_turned", "camera_polar_point", "camera_collide_sweep", "angle_cos_ease", "vec3_cos_ease", "angles_cos_ease", "cam5_init", "cam5_step", "cam5_update", "cam6_place", "cam6_reset", "cam6_step", "cam6_init", "cam7_init", "cam7_track", "cam7_aim", "cam7_update", "cam7_exit") + UPDATE

_WORDS = {}


def words_of(seg):
    if id(seg) not in _WORDS:
        data = getattr(seg, "orig", seg.data)  # (the disc's bytes, before fixes.py's patches)
        _WORDS[id(seg)] = (seg, list(struct.unpack_from("<%dI" % (len(data) // 4), data, 0)))
    return _WORDS[id(seg)][1]


def find_render(im):
    found = []
    for seg in im.code_segments():
        w = words_of(seg)
        for k in range(len(w) - len(fixes._RENDER)):
            if all(p is None or w[k + i] == p for i, p in enumerate(fixes._RENDER)):
                found.append(seg.addr + 4 * k)
    return found


# a function whose code runs past its first `jr ra` (out-of-line blocks after it): its length in level01, in bytes
EXTENT = {"moby_draw_loop": 0x30F308 - 0x30DB30, "moby_pose": 0x309E40 - 0x309128,
          "world_tfrag_texture_packets": 0x360608 - 0x3603B8,
          # (the tie pass's: hand-written stages with their own subroutines after their returns)
          "world_tie_cull": 0x362070 - 0x3611F8, "world_tie_chain_a": 0x362C20 - 0x362070, "world_tie_chain_b": 0x3634E8 - 0x362C20,
          "world_tie_stage_spr": 0x364060 - 0x363798, "world_tie_lighting": 0x365188 - 0x364060,
          "coll_tree_walk": 0x2D3C80 - 0x2D3BE0, "segment_collide_v": 0x2D4CE0 - 0x2D3C80, "sphere_collide_v": 0x2D59D0 - 0x2D4CE0, "flight_frame_add": 0x374478 - 0x3743B8,
          # (the game update's: hand-written, their out-of-line blocks after their first returns)
          "moby_anim_advance": 0x308290 - 0x307F98, "moby_transform": 0x308AD8 - 0x308938, "moby_grid_move": 0x308938 - 0x308658,
          "grid_bits_free": 0x3085D8 - 0x308578, "mobys_in_sphere": 0x2D71E0 - 0x2D68B8}

# functions no call of the table's reaches, found at their offset from one that is (level01's: anchor, offset; the same in
# every image, checked by their code compared as the callees')
AT_OFFSET = {"coll_tree_walk": ("moby_skin", 0x2D3BE0 - 0x2D2818), "segment_collide_v": ("moby_skin", 0x2D3C80 - 0x2D2818),
             "sphere_collide_v": ("moby_skin", 0x2D4CE0 - 0x2D2818), "sky_shell_rotate": ("world_shrub_lighting", 0x353080 - 0x352840),
             "mobys_in_sphere": ("moby_skin", 0x2D68B8 - 0x2D2818), "capsule_collide_v": ("moby_skin", 0x2D59D0 - 0x2D2818),
             "sphere_mesh_collide": ("moby_skin", 0x2D71E0 - 0x2D2818)}
for _n, _a, _anchor, _la in (
        ("moby_visible_queue", 0x308290, "moby_pose", 0x309128), ("moby_anim_advance", 0x307F98, "moby_pose", 0x309128),
        ("moby_transform", 0x308938, "moby_pose", 0x309128), ("moby_transform_kept", 0x308AD8, "moby_pose", 0x309128),
        ("moby_grid_move", 0x308658, "moby_pose", 0x309128), ("grid_bits_free", 0x308578, "moby_pose", 0x309128),
        ("grid_bits_alloc", 0x3085D8, "moby_pose", 0x309128), ("moby_chain_points_pose", 0x30C000, "moby_pose", 0x309128),
        ("moby_chain_pose", 0x30C158, "moby_pose", 0x309128), ("moby_pose_masked", 0x30C2C0, "moby_pose", 0x309128),
        ("moby_pose_local", 0x30CD20, "moby_pose", 0x309128),
        ("moby_chain_world", 0x3072F0, "moby_anim_lerp_slots", 0x3071F0), ("moby_chain_local", 0x307390, "moby_anim_lerp_slots", 0x3071F0),
        ("moby_chain_points", 0x307418, "moby_anim_lerp_slots", 0x3071F0),
        ("moby_chains_world", 0x3074B8, "moby_anim_lerp_slots", 0x3071F0)):
    AT_OFFSET[_n] = (_anchor, _a - _la)  # (the levels' moby code: laid out alike around these, checked; not the front end's)

# functions found by their code: the one place in each image whose words are level01's copy's with the addresses masked (as
# the callees are compared), found by its words that use no address first (docs/native.md stage C: the camera's)
BY_CODE = ("camera_callbacks_run", "camera_spring", "camera_type_init", "camera_type_exit", "camera_trans_start_from_end",
           "camera_type_row", "camera_marker_update", "camera_trans_end_from_start", "camera_switch", "camera_accept", "camera_select",
           "camera_angles", "camera_trans_hero_angles", "camera_trans_begin", "asin_f", "flight_frame_add", "camera_blend", "camera_orbit",
           "camera_trans_step", "camera_track", "camera_select_first",
           "moby_table_find_by_uid", "camera_fov_reset", "camera_init",
           "camera_masks", "camera_ground_check", "camera_shake",
           "camera_fade_black", "camera_fade_white", "camera_fog", "camera_update",
           "cam_angles_copy_turned", "camera_angle_spring", "camera_polar_point", "camera_collide_sweep", "cubic_interp", "angle_cos_ease", "vec3_cos_ease", "angles_cos_ease", "cam5_init", "cam5_step", "cam5_update", "cam6_place", "cam6_reset", "cam6_step", "cam6_init", "cam7_init", "cam7_track", "cam7_aim", "cam7_update", "cam7_exit")


def find_by_code(im, name, ref):
    """the starts in `im` of the functions whose code is ref's (compare's masking)"""
    _KEEP[0] = KEEP_SAVED.get(name, ())
    try:
        ra, ua = refs(ref)
    finally:
        _KEEP[0] = ()
    kinds = {k for k, kind, _ in ra if kind != "der"}
    fixed = [(k, i.w) for k, i in enumerate(ref) if masked(i, k in kinds, k in ua) == i.w and i.w != 0]
    k0, w0 = fixed[0]
    pat = struct.pack("<I", w0)
    found = []
    for seg in im.code_segments():
        w = words_of(seg)
        data = getattr(seg, "orig", seg.data)
        pos = data.find(pat)
        while pos >= 0:
            if pos % 4 == 0:
                j = pos // 4 - k0
                if j >= 0 and j + len(ref) <= len(w) and all(w[j + k] == x for k, x in fixed):
                    cand = seg.addr + 4 * j
                    try:
                        compare(name, ref, function(im, cand, EXTENT.get(name)), REF, im.name)
                        found.append(cand)
                    except SystemExit:
                        pass
            pos = data.find(pat, pos + 1)
    return found


# functions found by a call they make: the one whose instruction at the offset calls the named function (level01's
# layout; its code compared as the others', exactly one such call site in each image matching)
CALL_AT = {"moby_updates": ("moby_visible_queue", 0x322834 - 0x322828)}


def function(im, start, size=None):
    """The instructions from start to its first `jr ra` and its delay slot (or `size` bytes)."""
    out = []
    a = start
    while size is None or a < start + size:
        w = im.word(a)
        if w is None:
            raise SystemExit("image_table: %s %08x: past the code" % (im.name, a))
        seg = next(s for s in im.all_segments() if s.addr <= a < s.end)
        w = words_of(seg)[(a - seg.addr) // 4]
        i = mips.Insn(a, w)
        out.append(i)
        if size is None and i.name == "JR" and i.rs == 31:
            seg_w = words_of(seg)
            out.append(mips.Insn(a + 4, seg_w[(a + 4 - seg.addr) // 4]))
            return out
        a += 4
        if len(out) > 4000:
            raise SystemExit("image_table: %s %08x: no return" % (im.name, start))
    return out


def writes(i):
    if i.name in ("LUI", "ADDIU", "ORI", "ADDI", "DADDIU", "ANDI", "XORI", "SLTI", "SLTIU") or i.name in mips.LOADS:
        return i.rt
    if i.op in (0, 0x1C) and i.name not in ("JR", "SYSCALL", "BREAK", "SYNC", "MTHI", "MTLO", "MTSA", "DIV", "DIVU", "MULT", "MULTU"):
        return i.rd
    if i.name in ("MFC1", "CFC1", "MFC0"):
        return i.rt
    return 0


def refs(ins, lui_of=None):
    """The addresses a function uses: [(index, kind, value)], kind 'abs' (a lui's address, completed by the
    instruction at index), 'gp' (an offset from gp), 'call' (a jal's target), 'der' (an address derived from one of
    those by an addiu / a move / a load's offset: compared as it is, but read back, so that what it reaches is checked
    against the table's other uses of that address); and the indices of the luis consumed.
    The registers are followed along the forward branches (a lui in a branch's delay slot reaches its target).
    `lui_of` (a dict), when given, gets for each 'abs' place the indices of the luis that may have set its register."""
    out, used = [], set()
    known = {}  # register -> (indices of the luis that may have set it, value, a lui's high half)
    pending = {}  # index -> the states branched there
    reachable = True
    start = ins[0].pc
    last_known = {}

    def merge(a, b):
        return {r: (a[r][0] | b[r][0], a[r][1], a[r][2]) for r in a if r in b and a[r][1:] == b[r][1:]}

    for k, i in enumerate(ins):
        ins_states = pending.pop(k, [])
        states = ([known] if reachable else []) + ins_states
        known = states[0] if states else {r: v for r, v in last_known.items() if r in _KEEP[0]}
        for st in states[1:]:
            known = merge(known, st)
        reachable = True
        val = None  # (a register written with an address)
        if i.name == "JAL":
            out.append((k, "call", i.jump_target))
        elif i.name == "J" and not start <= i.jump_target < ins[-1].pc + 4 and _TAIL[0]:  # (a tail call: TAIL_CALLS)
            out.append((k, "call", i.jump_target))
        elif i.name == "J":  # (a jump inside the function: its offset from the start, the same in every image)
            out.append((k, "jrel", (i.jump_target - start) & 0xFFFFFFFF))
        elif i.op in MEM_OPS or i.name in ("ADDIU", "ORI"):
            base = i.rs
            if base == GP:
                out.append((k, "gp", i.simm))
            elif base in known:
                js, v, is_lui = known[base]
                a = (v + (i.imm if i.name == "ORI" else i.simm)) & 0xFFFFFFFF
                out.append((k, "abs" if is_lui else "der", a))
                used |= js
                if lui_of is not None and is_lui:
                    lui_of[k] = js
                if i.name in ("ADDIU", "ORI"):
                    val = a
        elif i.name in ("DADDU", "ADDU", "OR") and i.rt == 0 and i.rs in known:  # (move: a lui's high half moves as one)
            val = known[i.rs]
        if states:
            last_known = known
        r = writes(i)
        known = dict(known)
        if i.name == "LUI":
            known[i.rt] = (frozenset([k]), i.imm << 16, True)
        elif r:
            known.pop(r, None)
            if isinstance(val, tuple):
                known[r] = val
            elif val is not None:
                known[r] = (frozenset(), val, False)
        if k > 0 and ins[k - 1].name in ("JAL", "JALR"):  # (after a call's delay slot: the callee's registers)
            known = {r: v for r, v in known.items() if r in (16, 17, 18, 19, 20, 21, 22, 23, 30)}
        if k > 0 and ins[k - 1].is_branch:  # (the delay slot done: the branch's target gets this state)
            b = ins[k - 1]
            t = (b.branch_target - start) // 4
            if t > k:
                pending.setdefault(t, []).append(known)
            if b.always:
                reachable = False
            # (a likely branch's delay slot runs only when taken: the fall-through keeps the state before it; the
            # state is kept as is, a lui there being the only difference, and none is in this file's functions)
    return out, used


def masked(i, ref_kinds, used):
    if i.name in ("JAL", "J"):
        return i.w & 0xFC000000
    if i.name == "LUI" and used:
        return i.w & 0xFFFF0000
    if ref_kinds:
        return i.w & 0xFFFF0000
    return i.w


# functions whose jumps out of their extent are tail calls (their targets named as the callees'), not jumps at a fixed offset
TAIL_CALLS = {"moby_anim_advance"}
_TAIL = [False]
# functions whose loop heads are reached only by a backward branch (refs() follows the forward ones), with the saved
# registers they set once before the loop and use in it: at such a head those keep what they held before the jump into
# the loop (camera_ground_check: s2, the camera block's lui)
KEEP_SAVED = {"camera_ground_check": (18,)}
_KEEP = [()]


def compare(name, a, b, a_im, b_im):
    """b's copy of a: the same words with the addresses masked, its refs at the same places. -> b's refs."""
    _TAIL[0] = name in TAIL_CALLS
    _KEEP[0] = KEEP_SAVED.get(name, ())
    try:
        return _compare(name, a, b, a_im, b_im)
    finally:
        _TAIL[0] = False
        _KEEP[0] = ()


def _compare(name, a, b, a_im, b_im):
    ra, ua = refs(a)
    rb, ub = refs(b)
    if len(a) != len(b):
        raise SystemExit("image_table: %s: %d instructions in %s, %d in %s" % (name, len(a), a_im, len(b), b_im))
    if [(k, kind) for k, kind, _ in ra] != [(k, kind) for k, kind, _ in rb] or ua != ub:
        raise SystemExit("image_table: %s: its addresses used differently in %s" % (name, b_im))
    for (k, kind, va), (_, _, vb) in zip(ra, rb):
        if kind == "jrel" and va != vb:
            raise SystemExit("image_table: %s +0x%x: a jump to +0x%x in %s, +0x%x in %s" % (name, 4 * k, va, a_im, vb, b_im))
    kinds = {k for k, kind, _ in ra if kind != "der"}
    for k, (x, y) in enumerate(zip(a, b)):
        if masked(x, k in kinds, k in ua) != masked(y, k in kinds, k in ub):
            raise SystemExit("image_table: %s +0x%x: %08x in %s, %08x in %s" % (name, 4 * k, x.w, a_im, y.w, b_im))
    return ra, rb


# Level services outside the render call tree. The gap test has no level01 copy.
LEVEL_CODE = {
    "moby_pose_capture": (REF, 0x309E40),
    "moby_pose_blend": (REF, 0x30AB00),
    "moby_coll_flag8": (REF, 0x311E38),
    "hit_rec_init": (REF, 0x311E60),
    "hit_rec_direction": (REF, 0x311E90),
    "moby_sphere_gap": ("level08", 0x31F288),
    "crate_update": (REF, 0x391080),
}

# The return PCs in crate_update and its settle routine, relative to level01's
# 0x390000 page as in crate_bridge.h. Resolve each target from its own call.
CRATE_CALLS = {
    "crate_stack": 0x10D4, "moby_take_hit": 0x10FC, "moby_is_crate": 0x115C,
    "crate_companion": 0x1228, "crate_reset_age": 0x1238, "crate_destroy": 0x12C0,
    "crate_cleanup": 0x12C8, "rand_float_range": 0x135C, "moby_list_hit": 0x14D4,
    "rand_range": 0x153C, "crate_respawn_test": 0x15B4, "crate_countdown": 0x15C8,
    "moby_show": 0x15EC, "group_first": 0x167C, "vec3_distance_xy": 0x16A8,
    "group_next": 0x16EC, "floor_height": 0x171C, "rand_mod": 0x1934,
    "platform_data": 0x1AB0, "platform_attach": 0x1AE4, "crate_invalid_link": 0x1D6C,
    "vec3_distance": 0x20E8,
}


def level_services(ims, im):
    sites = {}
    for name, (level, addr) in LEVEL_CODE.items():
        ref = function(ims[level], addr, EXTENT.get(name))
        matches = find_by_code(im, name, ref)
        if not matches and name == "moby_sphere_gap" and im.name != level:
            continue
        if len(matches) != 1:
            raise SystemExit("image_table: %s: %s found %d times" % (im.name, name, len(matches)))
        sites[name] = matches[0]
    for name, ret in CRATE_CALLS.items():
        call = im.word(sites["crate_update"] - 0x1080 + ret - 8)
        if call is None or call >> 26 != 3:
            raise SystemExit("image_table: %s: no call to %s" % (im.name, name))
        sites[name] = (call & 0x03FFFFFF) << 2
    return sites


def derive(iso):
    names = images.all_names()
    ims = {im.name: im for im in images.load(iso, names)}
    starts = {}
    for n in names[1:]:
        f = find_render(ims[n])
        if len(f) != 1:
            raise SystemExit("image_table: %s: the frame's drawing found %d times" % (n, len(f)))
        starts[n] = f[0]
    ref_fn = function(ims[REF], starts[REF])
    table = {}
    for n in names[1:]:
        fn = function(ims[n], starts[n])
        ra, rb = compare("render_frame", ref_fn, fn, REF, n)
        addr = {}   # level01's address -> this image's (abs and gp places; gp derived)
        gp_pairs = []
        calls = []
        for (k, kind, va), (_, _, vb) in zip(ra, rb):
            if kind == "call":
                calls.append((va, vb))
            elif kind == "abs" and va >= 0x02000000 and va >> 28 != 1 and vb != va:  # (a constant, not an address)
                raise SystemExit("image_table: %s: level01's constant %08x is %08x" % (n, va, vb))
            elif kind in ("abs", "der"):
                if addr.setdefault(va, vb) != vb:
                    raise SystemExit("image_table: %s: level01's %08x is %08x and %08x" % (n, va, addr[va], vb))
            else:
                gp_pairs.append((va, vb))
        fns = {}

        def callee(va, vb):
            if FUNCTIONS.get(va) is None:
                raise SystemExit("image_table: level01's callee %08x has no name" % va)
            if fns.setdefault(va, vb) != vb:
                raise SystemExit("image_table: %s: level01's callee %08x is %08x and %08x" % (n, va, fns[va], vb))
            if va < 0x200000 and vb != va:  # (the resident code: the same in every image)
                raise SystemExit("image_table: %s: the resident callee %08x at %08x" % (n, va, vb))

        for va, vb in calls:
            callee(va, vb)
        # the callees compared too (in order: one is found among the calls of those before it)
        for cname in CALLEES:
            if cname in NOT_IN.get(n, ()):
                continue
            if cname in AT_OFFSET:
                anchor, off = AT_OFFSET[cname]
                la_ = next(a for a, nm in FUNCTIONS.items() if nm == cname)
                fns[la_] = fns[next(a for a, nm in FUNCTIONS.items() if nm == anchor)] + off
            if cname in CALL_AT:
                target, off = CALL_AT[cname]
                la_ = next(a for a, nm in FUNCTIONS.items() if nm == cname)
                ta = fns[next(a for a, nm in FUNCTIONS.items() if nm == target)]
                jal = 0x0C000000 | ((ta >> 2) & 0x03FFFFFF)
                ref = function(ims[REF], la_, EXTENT.get(cname))
                found = []
                for seg in ims[n].code_segments():
                    w = words_of(seg)
                    for k in range(len(w)):
                        if w[k] != jal:
                            continue
                        cand = seg.addr + 4 * k - off
                        try:
                            compare(cname, ref, function(ims[n], cand, EXTENT.get(cname)), REF, n)
                        except SystemExit:
                            continue
                        found.append(cand)
                if len(found) != 1:
                    raise SystemExit("image_table: %s: %s found %d times by its call" % (n, cname, len(found)))
                fns[la_] = found[0]
            if cname in BY_CODE:
                la_ = next(a for a, nm in FUNCTIONS.items() if nm == cname)
                found = find_by_code(ims[n], cname, function(ims[REF], la_, EXTENT.get(cname)))
                if len(found) != 1:
                    raise SystemExit("image_table: %s: %s found %d times by its code" % (n, cname, len(found)))
                fns[la_] = found[0]
            la = next(a for a, nm in FUNCTIONS.items() if nm == cname)
            size = EXTENT.get(cname)
            fa = function(ims[REF], la, size)
            ca, cb = compare(cname, fa, function(ims[n], fns[la], size), REF, n)
            for (k, kind, va), (_, _, vb) in zip(ca, cb):
                if kind == "abs" and la <= va < fa[-1].pc + 4:  # (a code address of its own: a return address it stores)
                    if vb - fns[la] != va - la:
                        raise SystemExit("image_table: %s: %s: its code address +0x%x is +0x%x" % (n, cname, va - la, vb - fns[la]))
                    continue
                if kind == "abs" and (va >= 0x02000000 and va >> 28 != 1 or va in CONSTANTS) and vb != va:  # (a constant)
                    raise SystemExit("image_table: %s: %s: level01's constant %08x is %08x" % (n, cname, va, vb))
                if kind == "abs" and va in CONSTANTS:
                    continue
                if kind in ("abs", "der") and addr.setdefault(va, vb) != vb:
                    raise SystemExit("image_table: %s: level01's %08x is %08x and %08x" % (n, va, addr[va], vb))
                if kind == "gp":
                    gp_pairs.append((va, vb))
                if kind == "call" and la <= va < fa[-1].pc + 4:  # (its own subroutine: at the same offset)
                    if vb - fns[la] != va - la:
                        raise SystemExit("image_table: %s: %s: its subroutine +0x%x is +0x%x" % (n, cname, va - la, vb - fns[la]))
                elif kind == "call":
                    callee(va, vb)
        table[n] = (starts[n], addr, gp_pairs, fns, calls)
    # gp: level01's (0x1aeff0, the resident code's) and each image's, from the places that use one address both ways
    gp_ref = 0x1AEFF0
    out = {}
    for n, (start, addr, gp_pairs, fns, calls) in table.items():
        gps = set()
        for va, vb in gp_pairs:
            a1 = (gp_ref + va) & 0xFFFFFFFF
            if a1 in addr:
                gps.add((addr[a1] - vb) & 0xFFFFFFFF)
        if len(gps) != 1:
            raise SystemExit("image_table: %s: gp not one value: %s" % (n, sorted(map(hex, gps))))
        gp = gps.pop()
        for va, vb in gp_pairs:
            a1 = (gp_ref + va) & 0xFFFFFFFF
            if addr.setdefault(a1, (gp + vb) & 0xFFFFFFFF) != (gp + vb) & 0xFFFFFFFF:
                raise SystemExit("image_table: %s: level01's gp%+x is %08x and gp%+x" % (n, va, addr[a1], vb))
        for va, vb in addr.items():  # (the blocks: each address in one at its offset)
            for base, size in BLOCKS.items():
                if base < va < base + size and (base not in addr or addr[base] + (va - base) != vb):
                    raise SystemExit("image_table: %s: level01's %08x (block %08x +0x%x) is %08x" % (n, va, base, va - base, vb))
        missing = [hex(a) for a in GLOBALS if a not in addr and not (n in NOT_IN and GLOBALS[a] in NOT_IN_GLOBALS)]
        if missing:
            raise SystemExit("image_table: %s: not found: %s" % (n, missing))
        services = level_services(ims, ims[n]) if n.startswith("level") else {}
        out[n] = (start, gp, addr, fns, services)
    return out, [k for k, i in enumerate(ref_fn) if i.name == "JAL"], starts[REF]


def emit(out):
    """The .inc: the fields (name, level01's address) as X-macros, then one row per image."""
    lines = ["// Generated by tools/recomp/image_table.py from the disc (SCUS-97268 v1.01), which checks it: do not edit.",
             "// docs/image-table.md. X(name, level01's address); src/game/image_table.h makes them a struct.",
             "#define RAC2_IMAGE_GLOBALS(X) \\"]
    lines += ["    X(%s, 0x%08x) \\" % (nm, a) for a, nm in GLOBALS.items()]
    lines += ["", "#define RAC2_IMAGE_FUNCTIONS(X) \\"]
    lines += ["    X(%s, 0x%08x) \\" % (nm, a) for a, nm in FUNCTIONS.items()]
    services = [*LEVEL_CODE, *CRATE_CALLS]
    ref = out[REF][4]
    lines += ["    X(%s, 0x%08x) \\" % (nm, ref.get(nm, 0)) for nm in services]
    lines += ["", "// {image, render_frame, gp, {globals}, {functions}}", "#define RAC2_IMAGE_ROWS \\"]
    for n in sorted(out):
        start, gp, addr, fns, sites = out[n]
        g = ", ".join("0x%08x" % addr.get(a, 0) for a in GLOBALS)
        f = ", ".join("0x%08x" % (fns[a] if a in fns or FUNCTIONS[a] not in NOT_IN_FUNCTIONS or n not in NOT_IN else 0) for a in FUNCTIONS)
        f += "".join(", 0x%08x" % sites.get(nm, 0) for nm in services)
        lines.append('    {"%s", 0x%08x, 0x%08x, {%s}, {%s}}, \\' % (n, start, gp, g, f))
    return "\n".join(lines) + "\n\n// (the end of RAC2_IMAGE_ROWS)\n"


def dump(iso, name):
    """(--dump <callee>) level01's addresses a callee uses, with their places: for naming them in GLOBALS"""
    im = images.load(iso, ["core", REF])[1]
    la = next(a for a, nm in FUNCTIONS.items() if nm == name)
    ins = function(im, la, EXTENT.get(name))
    r, _ = refs(ins)
    for k, kind, v in r:
        if kind != "der":
            print("%08x %-4s %08x %s%s" % (ins[k].pc, kind, v if kind != "gp" else (0x1AEFF0 + v) & 0xFFFFFFFF,
                                          "(gp%+#x) " % v if kind == "gp" else "", GLOBALS.get(v if kind != "gp" else (0x1AEFF0 + v) & 0xFFFFFFFF, "")))


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    if len(argv) > 3 and argv[2] == "--dump":
        return dump(argv[1], argv[3])
    iso = argv[1]
    write = argv[3] if len(argv) > 3 and argv[2] == "--write" else None
    out, jals, start = derive(iso)
    text = emit(out)
    path = write or os.path.join(HERE, "..", "..", "src", "game", "image_table.inc")
    n_glob = len(GLOBALS)
    print("image_table: render_frame in %d images, %d calls (%d functions), %d globals each: all found, one address each"
          % (len(out), len(jals), len(FUNCTIONS) + len(LEVEL_CODE) + len(CRATE_CALLS), n_glob))
    if write:
        with open(path, "w") as f:
            f.write(text)
        print("image_table: wrote", path)
        return
    with open(path) as f:
        if f.read() != text:
            raise SystemExit("image_table: %s differs from the disc's (run with --write)" % path)
    print("image_table: %s matches the disc" % path)


if __name__ == "__main__":
    main(sys.argv)
