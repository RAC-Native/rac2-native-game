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
    0x001A72D4: "moby_word_src",   # (moby_pass_start) a word copied at the pass's start (users not identified)
    0x001A72D0: "moby_word",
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
    0x001B257C: "moby_last",       # (moby_draw_loop) written at the loop's end
    0x001DEF00: "skin_regs",       # (moby_skin_all) where it keeps s0 .. s8, gp, sp, ra (the skinning uses them all)
    0x0025F410: "joint_masks",     # (moby_joints) 0x800 bytes to the scratchpad's 0x3800 (rac1 0x166080)
    0x001B2580: "moby_shadows_on", # (moby_pass_start clears it; moby_pass_end draws the shadows when set) (rac1 0x160000)       # (render_view_setup) the rotation's rows and the camera times 1024 (rac1 0x16ccc0)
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
}
# the callees compared too (their globals in GLOBALS)
CALLEES = ("fog_setup", "packet_mark", "render_view_setup", "projection_setup", "moby_pass", "moby_pass_start", "moby_pass_end",
           "moby_pass_mode2", "moby_draw_list", "moby_draw_loop", "moby_joints", "moby_skin_all", "moby_pose")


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
EXTENT = {"moby_draw_loop": 0x30F308 - 0x30DB30, "moby_pose": 0x309E40 - 0x309128}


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


def refs(ins):
    """The addresses a function uses: [(index, kind, value)], kind 'abs' (a lui's address, completed by the
    instruction at index), 'gp' (an offset from gp), 'call' (a jal's target), 'der' (an address derived from one of
    those by an addiu / a move / a load's offset: compared as it is, but read back, so that what it reaches is checked
    against the table's other uses of that address); and the indices of the luis consumed.
    The registers are followed along the forward branches (a lui in a branch's delay slot reaches its target)."""
    out, used = [], set()
    known = {}  # register -> (indices of the luis that may have set it, value, a lui's high half)
    pending = {}  # index -> the states branched there
    reachable = True
    start = ins[0].pc

    def merge(a, b):
        return {r: (a[r][0] | b[r][0], a[r][1], a[r][2]) for r in a if r in b and a[r][1:] == b[r][1:]}

    for k, i in enumerate(ins):
        ins_states = pending.pop(k, [])
        states = ([known] if reachable else []) + ins_states
        known = states[0] if states else {}
        for st in states[1:]:
            known = merge(known, st)
        reachable = True
        val = None  # (a register written with an address)
        if i.name == "JAL":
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
                if i.name in ("ADDIU", "ORI"):
                    val = a
        elif i.name in ("DADDU", "ADDU", "OR") and i.rt == 0 and i.rs in known:  # (move: a lui's high half moves as one)
            val = known[i.rs]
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


def compare(name, a, b, a_im, b_im):
    """b's copy of a: the same words with the addresses masked, its refs at the same places. -> b's refs."""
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
            la = next(a for a, nm in FUNCTIONS.items() if nm == cname)
            size = EXTENT.get(cname)
            ca, cb = compare(cname, function(ims[REF], la, size), function(ims[n], fns[la], size), REF, n)
            for (k, kind, va), (_, _, vb) in zip(ca, cb):
                if kind == "abs" and va >= 0x02000000 and va >> 28 != 1 and vb != va:  # (a constant, not an address)
                    raise SystemExit("image_table: %s: %s: level01's constant %08x is %08x" % (n, cname, va, vb))
                if kind in ("abs", "der") and addr.setdefault(va, vb) != vb:
                    raise SystemExit("image_table: %s: level01's %08x is %08x and %08x" % (n, va, addr[va], vb))
                if kind == "gp":
                    gp_pairs.append((va, vb))
                if kind == "call":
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
        missing = [hex(a) for a in GLOBALS if a not in addr]
        if missing:
            raise SystemExit("image_table: %s: not found: %s" % (n, missing))
        out[n] = (start, gp, addr, fns)
    return out, [k for k, i in enumerate(ref_fn) if i.name == "JAL"], starts[REF]


def emit(out):
    """The .inc: the fields (name, level01's address) as X-macros, then one row per image."""
    lines = ["// Generated by tools/recomp/image_table.py from the disc (SCUS-97268 v1.01), which checks it: do not edit.",
             "// docs/image-table.md. X(name, level01's address); src/game/image_table.h makes them a struct.",
             "#define RAC2_IMAGE_GLOBALS(X) \\"]
    lines += ["    X(%s, 0x%08x) \\" % (nm, a) for a, nm in GLOBALS.items()]
    lines += ["", "#define RAC2_IMAGE_FUNCTIONS(X) \\"]
    lines += ["    X(%s, 0x%08x) \\" % (nm, a) for a, nm in FUNCTIONS.items()]
    lines += ["", "// {image, render_frame, gp, {globals}, {functions}}", "#define RAC2_IMAGE_ROWS \\"]
    for n in sorted(out):
        start, gp, addr, fns = out[n]
        g = ", ".join("0x%08x" % addr[a] for a in GLOBALS)
        f = ", ".join("0x%08x" % fns[a] for a in FUNCTIONS)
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
          % (len(out), len(jals), len(set(FUNCTIONS.values())), n_glob))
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
