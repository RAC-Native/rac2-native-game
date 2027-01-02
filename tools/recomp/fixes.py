"""Fixes to the game's own code, applied to an image's words before it is translated.

Each one is a bug of the original that a run can reach (a crash on the console too, given the same state), found by
pattern so it covers every image that holds the code. Each fix says what it changes and why.
"""
import struct

# --- the sound slots (every level and front) --------------------------------------------------------------------
# The level's sound code keeps 52 slots of 0x70 bytes (0x1886d0 on). Its allocator returns the first free slot, the
# ordinary owners only among the first 42, and 52 when there is none. One caller checks `slti 0x34` (fine); the VAG
# stream's caller checks `bltz` and so takes 52 as a slot: the stream's handle lands past the table, on the count of
# the callback list that follows (0x189d90), and the next pass of that list calls through garbage. A busy fight (42
# sounds alive, level 22's boss) reaches it. Fix: the allocator returns -1 when full (what the stream's caller tests)
# and the `slti 0x34` after a call to it becomes `sltiu` (-1 fails it too).
_ALLOC_TAIL = (0x00851826, 0x24020034, 0x03E00008, 0x0083100B)  # xor v1,a0,a1; li v0,0x34; jr ra; movn v0,a0,v1
_LI_A1_52, _LI_A1_42, _LI_V0_M1 = 0x24050034, 0x2405002A, 0x2402FFFF


def _sound_slots(seg_words, log):
    allocs = []
    for seg, words in seg_words:
        for k in range(len(words) - 3):
            if tuple(words[k:k + 4]) != _ALLOC_TAIL:
                continue
            back = words[max(0, k - 40):k]
            if _LI_A1_52 not in back or _LI_A1_42 not in back:
                continue
            j = max(0, k - 40) + back.index(_LI_A1_52)
            words[k + 1] = _LI_V0_M1
            allocs.append(seg.addr + (j - 1) * 4)  # the function starts at the branch whose delay slot sets a1
    n = 0
    for start in allocs:
        jal = 0x0C000000 | ((start >> 2) & 0x03FFFFFF)
        for seg, words in seg_words:
            for k, w in enumerate(words):
                if w != jal:
                    continue
                for i in range(k + 1, min(k + 7, len(words))):
                    x = words[i]
                    if x >> 26 == 0x0A and x & 0xFFFF == 0x34:  # slti rt,rs,0x34 -> sltiu
                        words[i] = (0x0B << 26) | (x & 0x03FFFFFF)
                        n += 1
                        break
    if allocs:
        log("sound slots: allocator %s returns -1 when full, %d caller test(s) unsigned" %
            (", ".join("%08x" % a for a in allocs), n))


# --- the widescreen view (every level and front) ----------------------------------------------------------------
# Not a bug: the host's wide pictures (16:9 .. 32:9) and field of view (docs/widescreen.md). The camera's projection code
# reads the horizontal view scale from the camera (+0xb0), derives the vertical one (+0xb4 = +0xb0 x f1), and with the
# game's own (unused, NTSC) widescreen flag (0x1a7bb1) narrows the vertical one -- a cropped view. Instead, in a widened
# copy of the projection the host runs while the frame is drawn (runtime/recomp/rc_game.cpp, view_shadow), the
# horizontal one is widened by the picture's aspect over 4:3 and both by the field of view: hooks around the derivation
# (Image.hooks: a host call before the instruction there) and at the projection's return (the copy run after the game's),
# the game's flag left off. The game's own projection is never widened. Some cameras (level 0's) derive the next frame's
# scale from the current one before they call the projection (`jal <projection>` with `swc1 fX,0xb0(rY)` in its delay
# slot): each read of +0xb0 shortly before such a call first gets the camera's own scale back (the widened copy's may be
# there while the frame is drawn).
_VIEW = (0xC46000B0, 0x46010002, 0xE46000B4, 0x3C02001A, 0x90427BB1)  # lwc1 f0,0xb0(v1); mul.s f0,f0,f1; swc1 f0,0xb4(v1); lui v0,0x1a; lbu v0,0x7bb1(v0)


def _has_delay(w):
    op = w >> 26
    if op in (0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x14, 0x15, 0x16, 0x17, 0x01):
        return True
    if op == 0 and (w & 0x3F) in (0x08, 0x09):  # jr, jalr
        return True
    return op == 0x11 and (w >> 21) & 0x1F == 0x08  # bc1*


def _wide_view(image, seg_words, log):
    n = reads = 0
    for seg, words in seg_words:
        for k in range(len(words) - len(_VIEW) + 1):
            if tuple(words[k:k + len(_VIEW)]) != _VIEW:
                continue
            # the projection function's start (its `addiu sp,sp,-N`), and its callers that set the scale first
            start = next((i for i in range(k, max(k - 64, -1), -1) if words[i] >> 16 == 0x27BD and words[i] & 0x8000), None)
            if start is None:
                raise SystemExit("fixes: wide view at %08x: the projection's start not found" % (seg.addr + k * 4))
            # the derivation of +0xb8 from +0xb0 that follows (the side planes' scale, which the moby pass culls with):
            # jal <a> with f12 1, f13 +0xb0; jal <b> with f12 its result (in the delay slot, mov.s f12,f0); 1 / that
            jals = [i for i in range(k + 3, min(k + 48, len(words))) if words[i] >> 26 == 0x03][:2]
            if len(jals) != 2 or words[jals[1] + 1] != 0x46000306:
                raise SystemExit("fixes: wide view at %08x: the side scale's derivation not found" % (seg.addr + k * 4))
            a, b = ((seg.addr & 0xF0000000) | ((words[i] & 0x03FFFFFF) << 2) for i in jals)
            # its return (the first `jr ra` after the derivation): the widened copy is run from there
            ret = next((i for i in range(k + 3, min(k + 1000, len(words))) if words[i] == 0x03E00008), None)
            if ret is None:
                raise SystemExit("fixes: wide view at %08x: the projection's return not found" % (seg.addr + k * 4))
            image.hooks[seg.addr + ret * 4] = "rc::wide_view_end(c);"
            image.hooks[seg.addr + k * 4] = "rc::wide_view_in(c);"
            # (its start: the host derives the projection again when the setting changes, rc::wide_hud_scale)
            image.hooks[seg.addr + (k + 3) * 4] = "rc::wide_view_out(c, 0x%08xu, 0x%08xu, 0x%08xu);" % (seg.addr + start * 4, a, b)
            n += 1
            jal = (0x03 << 26) | (((seg.addr + start * 4) >> 2) & 0x03FFFFFF)
            for s2, w2 in seg_words:
                for c in range(len(w2) - 1):
                    if w2[c] != jal or w2[c + 1] >> 26 != 0x39 or w2[c + 1] & 0xFFFF != 0xB0:  # jal; swc1 fX,0xb0(rY)
                        continue
                    for r in range(max(c - 96, 0), c):
                        if w2[r] >> 26 == 0x31 and w2[r] & 0xFFFF == 0xB0:  # lwc1 fZ,0xb0(rW)
                            at = r - 1 if r > 0 and _has_delay(w2[r - 1]) else r  # (in a delay slot: before its branch)
                            image.hooks[s2.addr + at * 4] = "rc::wide_view_in(c);"
                            reads += 1
    if n:
        log("wide view: %d projection(s) hooked, %d scale read(s) restored first" % (n, reads))


# The moby pass (rac1-native's 0x255d18 loop, every level and front) culls each moby against the view's sides with
# the camera's widened scales (vf20.x = +0xb0, vf22.x = +0x1e0 = +0xb8) and notes the result in the moby (+0x31: drawn
# this frame), which the mobys' updates read the next frame (their effects, sounds, random numbers): a moby seen only
# in a wide view's side bands would update as no 4:3 frame lets it. On the path that draws it (`bne t0,zero,+3` before
# `sb at,0x31(s8)`, t0 the old +0x31) a host call before the branch does the side test again with the 4:3 scales
# (rc::moby_side_in); one where the two paths join (after the store) leaves +0x31 as the 4:3 pass would (cleared) for
# a moby in the bands only (rc::moby_side_out). The moby is still drawn.
_SB_DRAWN, _BNE_T0 = 0xA3C10031, 0x15000003  # sb at,0x31(s8); bne t0,zero,+3


def _moby_side(image, seg_words, log):
    n = 0
    for seg, words in seg_words:
        for k in range(3, len(words)):
            if words[k] != _SB_DRAWN or words[k - 1] != 0x20010001:  # addi at,zero,1
                continue
            b = next((i for i in (k - 2, k - 3) if words[i] == _BNE_T0), None)
            if b is None:
                continue
            image.hooks[seg.addr + b * 4] = "rc::moby_side_in(c);"
            image.hooks[seg.addr + (b + 4) * 4] = "rc::moby_side_out(c);"
            n += 1
    if n:
        log("wide view: %d moby side test(s) hooked" % n)


# The frame's drawing (every level and front: the function that draws the world, the mobys and the HUD and moves the
# camera between them, rac1-native's render pass): while it runs, the projection is the widened one (rc::view_window_*);
# before and after it, the game's own. Found by its start, the same in every image; a host call there and at its return.
_RENDER = (0x27BDFF90, 0x3C02001B, None, 0xFFB00040, 0xFFB10048, 0xFFB20050, 0xFFB30058, 0x10400008, 0xFFBF0060, 0x84420004,
           0x14400005)  # addiu sp,sp,-0x70; lui v0,0x1b; lw v0,X(v0); sd s0..s3; beq v0,zero; sd ra; lh v0,4(v0); bne


def _render_window(image, seg_words, log):
    n = 0
    for seg, words in seg_words:
        for k in range(len(words) - len(_RENDER)):
            if not all(p is None or words[k + i] == p for i, p in enumerate(_RENDER)):
                continue
            ret = next((i for i in range(k, min(k + 0x400, len(words))) if words[i] == 0x03E00008), None)  # jr ra
            if ret is None:
                raise SystemExit("fixes: the frame's drawing at %08x: no return" % (seg.addr + k * 4))
            image.hooks[seg.addr + k * 4] = "rc::view_window_open(c);"
            image.hooks[seg.addr + ret * 4] = "rc::view_window_close(c);"
            n += 1
    if n != 1 and image.name != "core":
        log("wide view: the frame's drawing found %d times" % n)


# The HUD's 3D models (the health frame, the icons, the pause menu's buttons) have their own projection, drawn by the
# EE as 2D: the GS narrows them with the rest of the 2D (gs::set_hud_squeeze), all of what the model draw appends to the
# HUD's packets and to the 3D's (their cursors before and after: rc::hud_model_in / out), depth tested as they are. Its horizontal scale (cam+0x200 /
# cam+0xb0, kept at a gp word) is put back to the 4:3 one when it read the camera's widened +0xb0
# (rc::wide_hud_scale, before it is stored).
_HUD = (0xC4410204, 0xC4420200, 0, 0, 0x46030843, 0xC44000B0, 0, 0x46001083, 0x46000847)  # ... div.s f2,f2,f0; neg.s f1,f1


def _wide_hud(image, seg_words, log):
    n = 0
    for seg, words in seg_words:
        for k in range(len(words) - len(_HUD)):
            if tuple(words[k:k + len(_HUD)]) == _HUD and words[k + len(_HUD)] >> 16 == 0xE782:  # swc1 f2,X(gp)
                image.hooks[seg.addr + (k + len(_HUD)) * 4] = "rc::wide_hud_scale(c);"
                # the model draw it is in (its start, its return): what it sends the GS meanwhile is the HUD's
                start = next((i for i in range(k, max(k - 200, -1), -1) if words[i] >> 16 == 0x27BD and words[i] & 0x8000), None)
                ret = next((i for i in range(k, min(k + 400, len(words))) if words[i] == 0x03E00008), None)
                if start is None or ret is None:
                    raise SystemExit("fixes: the HUD's model draw at %08x: its start or return not found" % (seg.addr + k * 4))
                cur = _hud_cursor(seg_words)
                if cur is None:
                    raise SystemExit("fixes: the HUD's model draw at %08x: the packet cursor not found" % (seg.addr + k * 4))
                # the 3D packets' cursor it appends to too (the first `lw rX,off(gp)` in it; the moby pass's)
                gpo = next((words[i] & 0xFFFF for i in range(start, ret) if words[i] >> 26 == 0x23 and (words[i] >> 21) & 31 == 28), None)
                if gpo is None:
                    raise SystemExit("fixes: the HUD's model draw at %08x: the 3D packets' cursor not found" % (seg.addr + k * 4))
                image.hooks[seg.addr + start * 4] = "rc::hud_model_in(c, 0x%08xu, 0x%04xu);" % (cur, gpo)
                image.hooks[seg.addr + ret * 4] = "rc::hud_model_out(c, 0x%08xu, 0x%04xu);" % (cur, gpo)
                n += 1
    if n:
        log("wide view: %d HUD projection(s) hooked" % n)


# The HUD's elements in a wide picture (Options > Graphics > HUD; runtime/recomp/rc_game.cpp, hud_*): the HUD's draw
# calls its 13 slots (0x90 bytes, the draw function at +0x18, the layout flags at +0x60: 4 anchored left, 8 right), as
# rac1's hud_draw. A host call before each slot's draw notes the 2D packet cursor (the word the HUD's sprites append to,
# found from them: `lui 0x535; ori 0x3106` builds their GIF tag's registers, then `lw rX,cursor` and `sw t3,0(rX)`), one
# after it the cursor again: the GS replica moves that element's primitives toward the picture's side.
_HUD_LOOP = (0x8E020018, 0x50400004, 0x2631FFFF, 0x0040F809, 0x0200202D, 0x2631FFFF)  # lw v0,0x18(s0); beql; ...; jalr v0; move a0,s0


def _hud_cursor(seg_words):
    found = {}
    for seg, words in seg_words:
        for k in range(len(words) - 1):
            if (words[k] & 0xFFE0FFFF) != 0x3C000535 or (words[k + 1] & 0xFC00FFFF) != 0x34003106:
                continue
            his = {}
            for i in range(k + 2, min(k + 40, len(words))):
                w = words[i]
                if w >> 26 == 0x0F:  # lui rt,imm
                    his[(w >> 16) & 31] = (w & 0xFFFF) << 16
                elif w >> 26 == 0x23 and (w >> 21) & 31 in his:  # lw rt,off(rs)
                    rx = (w >> 16) & 31
                    a = (his[(w >> 21) & 31] + ((w & 0xFFFF) ^ 0x8000) - 0x8000) & 0xFFFFFFFF
                    for j in range(i + 1, min(i + 12, len(words))):
                        x = words[j]
                        if x >> 26 == 0x2B and (x >> 21) & 31 == rx and x & 0xFFFF == 0:  # sw ..,0(rX)
                            found[a] = found.get(a, 0) + 1
                            break
    return max(found, key=found.get) if found else None


# The HUD's widgets (the top bar: health, the weapon, the bolts and their count) are drawn by four widget classes' draw
# functions, back to back in each level's code: a model, a bar, a sprite, a text (level02 0x457080, 0x4572a8, 0x457588,
# 0x4577d8), each taking the widget (a0), whose first word points to its place on the 512 x 448 screen (x, y floats).
# They are called directly from the many HUD functions, so the hooks are in them: a host call at each one's start notes
# the place and the packet cursor, one at each of its returns the cursor again. The model's is found by its model draw
# (below), the others at the same distances from it in every level.
_HUD_MODEL = (0x8CA60004, 0xC4CF0004, 0x8CA30000, 0x8CA70038, 0x46007BC2, 0x8CA2000C, 0xC46D0004, 0x8C450000, 0xC4CE0000,
              0xC4F00000)  # lw a2,4(a1); lwc1 f15,4(a2); lw v1,0(a1); ...; lwc1 f16,0(a3) -- then jal <draw>; lwc1 f12,0(v1)
_HUD_WIDGETS = ((0, 0x70), (0x228, 0x188), (0x508, 0xF8), (0x758, 0x114))  # (offset from the model's, size)


def _hud_sides(image, seg_words, log):
    cur = None
    n = 0
    for seg, words in seg_words:
        for k in range(len(words) - len(_HUD_MODEL) - 2):
            if tuple(words[k:k + len(_HUD_MODEL)]) != _HUD_MODEL:
                continue
            j = k + len(_HUD_MODEL)
            if words[j] >> 26 != 0x03 or words[j + 1] != 0xC46C0000:
                continue
            if cur is None:
                cur = _hud_cursor(seg_words)
            if cur is None:
                continue
            m = k
            while m > 0 and k - m < 40 and words[m] >> 16 != 0x27BD:  # addiu sp,sp,-n: the model widget's start
                m -= 1
            for off, size in _HUD_WIDGETS:
                f = m + off // 4
                if words[f] >> 16 != 0x27BD or not (words[f] & 0x8000):
                    raise SystemExit("fixes: HUD widget at %08x: not a function's start" % (seg.addr + f * 4))
                rets = [i for i in range(f, f + size // 4) if words[i] == 0x03E00008]  # jr ra
                if not rets:
                    raise SystemExit("fixes: HUD widget at %08x: no return" % (seg.addr + f * 4))
                image.hooks[seg.addr + f * 4] = "rc::hud_widget_in(c, 0x%08xu);" % cur
                for i in rets:
                    image.hooks[seg.addr + i * 4] = "rc::hud_widget_out(c, 0x%08xu);" % cur
                n += 1
    for seg, words in seg_words:
        for k in range(len(words) - len(_HUD_LOOP)):
            if tuple(words[k:k + len(_HUD_LOOP)]) != _HUD_LOOP or words[k + 7] != 0x26100090:  # addiu s0,s0,0x90
                continue
            if cur is None:
                cur = _hud_cursor(seg_words)
                if cur is None:
                    raise SystemExit("fixes: HUD at %08x: the packet cursor not found" % (seg.addr + k * 4))
            image.hooks[seg.addr + (k + 3) * 4] = "rc::hud_slot_in(c, 0x%08xu);" % cur
            image.hooks[seg.addr + (k + 5) * 4] = "rc::hud_slot_out(c, 0x%08xu);" % cur
            n += 1
    if n:
        log("wide HUD: %d hook pair(s) (the slots, the widgets), the packet cursor %08x" % (n, cur))


# Two of the top bar's right corner's draws are not widgets' (level00's addresses): the main bolt counter's thousands
# separators, drawn by the top bar's function itself between its widgets (from its read of the bolts, 0x4436b8, to its
# read of 0x1a7a32, 0x44380c), and the bolts just picked up (their box, two models, and their number, under the counter):
# a function of their own (0x2f5e30, found by its places' constants, li s0,0x1f3 and li s6,0x1ba). Each is a right
# corner's element (rc::hud_element_in / out).
_BOLTS_READ = (0x3C03001A, 0x8C6379F8, 0x8C530000, 0x2862000A)  # lui v1,0x1a; lw v1,0x79f8(v1); lw s3,0(v0); slti v0,v1,10
_BOLTS_READ_END = (0x3C02001A, 0x90427A32)  # lui v0,0x1a; lbu v0,0x7a32(v0)
_PICKUP = (0x241001F3, 0x241601BA)  # li s0,0x1f3; li s6,0x1ba


def _hud_bolts(image, seg_words, log):
    cur = None
    n = 0
    for seg, words in seg_words:
        for k in range(len(words) - len(_BOLTS_READ)):
            if tuple(words[k:k + len(_BOLTS_READ)]) != _BOLTS_READ:
                continue
            e = next((i for i in range(k, min(k + 120, len(words) - 1)) if tuple(words[i:i + 2]) == _BOLTS_READ_END), None)
            if e is None:
                raise SystemExit("fixes: the bolt counter at %08x: its end not found" % (seg.addr + k * 4))
            cur = cur or _hud_cursor(seg_words)
            image.hooks[seg.addr + k * 4] = "rc::hud_element_in(c, 0x%08xu, 2);" % cur
            image.hooks[seg.addr + e * 4] = "rc::hud_element_out(c, 0x%08xu);" % cur
            n += 1
        first = next((k for k in range(len(words)) if words[k] == _PICKUP[0]), None)
        if first is None or _PICKUP[1] not in words[first:first + 0x100]:
            continue
        start = next((i for i in range(first, max(first - 200, -1), -1) if words[i] >> 16 == 0x27BD and words[i] & 0x8000), None)
        if start is None:
            raise SystemExit("fixes: the bolts picked up at %08x: the function's start not found" % (seg.addr + first * 4))
        frame = 0x10000 - (words[start] & 0xFFFF)
        # its returns: up to the one that pops its frame (jr ra; addiu sp,sp,frame) past its last place constant
        last = max(i for i in range(first, min(first + 0x200, len(words))) if words[i] in _PICKUP)
        end = next((i for i in range(last, min(last + 400, len(words) - 1)) if words[i] == 0x03E00008 and words[i + 1] == 0x27BD0000 | frame), None)
        if end is None:
            raise SystemExit("fixes: the bolts picked up at %08x: the function's return not found" % (seg.addr + first * 4))
        cur = cur or _hud_cursor(seg_words)
        image.hooks[seg.addr + start * 4] = "rc::hud_element_in(c, 0x%08xu, 2);" % cur
        for i in range(start, end + 1):
            if words[i] == 0x03E00008:
                image.hooks[seg.addr + i * 4] = "rc::hud_element_out(c, 0x%08xu);" % cur
        n += 1
    if n:
        log("wide HUD: %d bolt counter part(s) at the right corner" % n)


# Options > Graphics (runtime/recomp/rc_menu.cpp; level13's addresses below): the pause menu's Options list gets a Graphics
# entry and its page, a copy of the Camera page. Every level's code holds the pause menu (one object, its widgets at the
# same offsets); the front end's too. Host calls at the starts of:
#  - the text lookup (0x2fecb8: id -> string), which may answer itself (our texts);
#  - the list widget's set-lists (0x44af68: its three lists, a1..a3; the Options list's is a2), given the tables the list
#    widget reads per list (0x20 bytes each): the help texts' ids (from the help lookup 0x44af80) and the icons' indices
#    (from the list select 0x44b038);
#  - the list widget's update (0x44b2e8: a0 the widget, a1 the pad's new presses; reached through the menu object's thunks,
#    `lui a0,3; ori a0,a0,0xbe08`: the list widget's place in it);
#  - the Camera widget's update (0x445fb8, a1 the presses) and draw (0x446160), which may run our page instead: found by
#    the draw's four rows' texts (0x2de2, 0x2de1, 0x2f18, 0x31e4), the update through the menu object's thunk to the same
#    widget; given themselves (the hooks run the original too), the menu's state (the current page at +0x14: from the
#    Camera page's update, which calls the widget's through that thunk) and the menu's sound (the update's `jal` between
#    `move a1,zero` and `move a2,zero`).
# Host calls only: the game's code is not changed.
_TEXT = (0x27BDFFF0, 0xFFB00000, 0xFFBF0008, -1, 0x0080802D, 0x0040182D, 0x04600005, ~0x8F82, 0x00031900, 0x00621821,
         0x10000008, 0x8C620000, 0x34029C40)  # ...; ori v0,zero,0x9c40 (-1: any word, ~X: any low half after the high X)
_SET_LISTS = (0xAC8702F8, 0xAC8502F0, 0x03E00008, 0xAC8602F4)  # sw a3,0x2f8(a0); sw a1,0x2f0(a0); jr ra; sw a2,0x2f4(a0)
_HELP_LOOKUP = (0x0080402D, 0x24070002, 0x8D0502FC, ~0x3C04, ~0x2484)  # move t0,a0; li a3,2; lw a1,0x2fc(t0); lui a0; addiu a0
_LIST_SELECT = (0x27BDFFD0, 0xFFB10008, 0xFFB00000, 0x00A0882D, 0xFFB20010, 0x0080802D, 0xFFBF0018, 0x2E220003, ~0x1040,
                0xE7B40020, 0x00111080, ~0x2784, 0x0040282D, ~0x3C03, 0x00441021, ~0x2463)  # ...; lui v1; addu; addiu v1
# the menu object's thunks: `lw v0,<the object>; a0 = v0 + <offset>; jal <method>`, passing a0 on as a1 (_THUNK_A1) or not
_THUNK_A1 = (0x27BDFFF0, ~0x3C02, ~0x8C42, 0xFFBF0000, 0x14400003, 0x0080282D, 0x10000005, 0x0000102D, ~0x3C04, ~0x3484, -1,
             0x00442021)
_THUNK = (0x27BDFFF0, ~0x3C02, ~0x8C42, 0x10400005, 0xFFBF0000, ~0x3C04, ~0x3484, -1, 0x00442021)
_LIST_WIDGET = 0x3BE08
_TITLE_WIDGET = 0x3E1D8  # the title's Options list's
_CAMERA_ROWS = (0x24042DE2, 0x24042DE1, 0x24042F18, 0x240431E4)  # li a0,<the rows' texts>
# the display page's icon loop: the 4th row's model, the others' (xori v1,s0,3; li v0,0xeaa6; movz v0,s3,v1; lw a2,0x178(s1))
_DISPLAY_ICON = (0x3A030003, 0x3402EAA6, 0x0263100A, 0x8E260178)
_DISPLAY_LIST = (0x31E4, 0x31E5, 0x2D9A, 0x2D99)  # the display list's entries' texts: 16:9, Progressive Scan, Vibration, Subtitles


def _match(words, k, pat):
    for i, p in enumerate(pat):
        w = words[k + i]
        if p == -1:
            continue
        if p < 0:
            if w >> 16 != ~p:
                return False
        elif w != p:
            return False
    return True


# The mouse in the menus (runtime/recomp/rc_menu_pointer.cpp; docs/menu-mouse.md; level01's addresses): one host call at the
# start of the menu's frame (0x33a0e0, which runs the phase the menu is in: entering, a page, leaving), before any widget's
# update. Given the menu's state and its sound (_options_menu's), where the pointer to the menu object is, and the updates of
# the widgets whose code is the page's own, by their first words: the host knows by them what a widget's record is. (The
# menu object's parts it finds itself, by the thunks the updates call.)
_MENU_FRAME = (0x27BDFFF0, ~0x3C02, 0xFFB00000, ~0x2447, 0xFFBF0008, 0x0040802D, 0x24047CFF, 0x00E0282D, 0x8CE20120)
# (in rc_menu_pointer.cpp's order: enum Update)
_MENU_WIDGETS = (
    ("the lists' update", (0x27BDFFD0, ~0x3C02, 0xFFB20020, 0x0000402D, 0xFFB00010, 0x0040902D, 0xFFB10018, ~0x2442, 0xFFBF0028,
                           0x0080802D, ~0x8C43, 0x8E050034, 0x8C6200E8, 0x84A40000, 0x00501026, 0x10800026)),  # 0x3456f8
    ("the extras' lists' update", (0x27BDFFF0, ~0x3C02, 0xFFBF0000, 0x0080302D, ~0x8C43, 0x8C6400E8, 0x14860054, ~0x3C02, 0x2404FFBF,
                                   0x0040382D, ~0x2442, ~0x8C43, 0x00641824, 0x10600006)),  # 0x33c7a0
    ("the Save slots' update", (0x27BDFFD0, ~0x3C02, 0xFFB00000, 0xFFB10008, 0x0080802D, 0xFFB20010, ~0x2451, 0xFFB30018, 0x0040902D,
                                0xFFB40020, 0xFFBF0028, 0x8E230014, 0x8C6200E8, 0x1450010E)),  # 0x34c390
    ("the Load slots' update", (0x27BDFFD0, ~0x3C02, ~0x8C42, 0xFFB10008, 0xFFB00000, 0x0080882D, 0xFFB20010, 0xFFB30018, 0xFFBF0028,
                                0xFFB40020, 0x10400006, 0x8E340040, ~0x3C04, 0x0280282D, 0x3484CAA8)),  # 0x34c820
    ("the New Game slots' update", (0x27BDFFC0, ~0x3C02, 0xFFB00000, 0xFFB10008, 0x0080802D, 0xFFB20010, ~0x2451, 0xFFB30018, 0x0040902D,
                                    0xFFB40020, 0xFFB50028, 0xFFBF0030, 0x8E230014, 0x8C6200E8, 0x1450016B)),  # 0x34cc38
    ("the question's update", (~0x3C03, ~0x8C63, 0x24020010, 0x1062000A, 0x24020001, 0x10620009, ~0x3C02, ~0x3C03, 0x0000102D, ~0x2463,
                               ~0x8C64, 0x8C8500E0, 0x03E00008, ~0xAC65)),  # 0x34b3b0
    ("the ship's destinations' update", (0x27BDFFB0, 0xFFB30018, 0xFFBE0040, 0xFFB00000, 0xFFB10008, 0xFFB20010, 0xFFB40020, 0xFFB50028,
                                         0xFFB60030, 0xFFB70038, 0xFFBF0048, -1, ~0x3C1E, ~0x3C02, ~0x3C03, ~0x2445)),  # 0x346770
    ("the missions' update", (0x27BDFFB0, ~0x3C02, 0xFFB30018, ~0x2446, 0xFFB60030, ~0x3C03, 0xFFB70038, 0x0060B02D, 0xFFB00000, 0x0040B82D,
                              0xFFB10008, ~0x2463, 0xFFB20010, 0x0080982D)),  # 0x346ed0
    ("the lists' draw", (0x27BDFF90, ~0x3C02, 0xFFB00020, ~0x2442, 0xFFB30038, ~0x3C03, 0xFFB10028, 0x0080982D, 0xFFB20030, ~0x2463,
                         0xFFB40040, 0x2410000C)),  # 0x345a68
)


# the ship's map's list, whose entries are as tall as their texts: its draw (0x347ce8) with an entry's top known, and its bottom
_MENU_ROW = (0x0044800B, 0x8E220030, 0x3C030001, 0x00431024, 0x5440000C, 0x8E220034, 0x12600009, 0x97A2000A)
_MENU_ROW_END = (0x97A2000A, 0x3C040001, 0x97A5000E, 0x24420002, 0x8E260030, 0x00A21821, 0x00C41024, 0x14400015, 0xA7A3000A)


def _menu_pointer(image, find, hi_lo, state, snd, tables, log):
    frame = find(_MENU_FRAME)
    found = [find(pat) for _, pat in _MENU_WIDGETS]
    missing = [name for (name, _), f in zip(_MENU_WIDGETS, found) if len(f) != 1]
    if len(frame) != 1 or hi_lo(frame[0][1][1], frame[0][1][3]) != state:
        missing.append("the menu's frame")
    objects = {hi_lo(w[1], w[2]) for _, w in find(_THUNK) + find(_THUNK_A1)}
    if len(objects) != 1:
        missing.append("the menu object's pointer (%d)" % len(objects))
    rows = [find(_MENU_ROW), find(_MENU_ROW_END)]
    if len(rows[0]) != 1 or len(rows[1]) != 1:
        missing.append("the ship's list's entries (%d, %d)" % (len(rows[0]), len(rows[1])))
    if missing:
        raise SystemExit("fixes: the mouse in the menus: %s not found" % ", ".join(missing))
    addr = frame[0][0]
    call = ("{ const uint32_t w[] = {%s}; const uint32_t tables[] = {%s}; "
            "rc::menu_pointer(c, 0x%08xu, 0x%08xu, 0x%08xu, w, tables); }") % (
        ", ".join("0x%08xu" % f[0][0] for f in found), ", ".join("0x%08xu" % t for t in tables),
        state, next(iter(objects)), snd)
    image.hooks[addr] = image.hooks[addr] + " " + call if addr in image.hooks else call
    image.hooks[rows[0][0][0] + 4] = "rc::menu_row_in(c);"
    image.hooks[rows[1][0][0] + 4] = "rc::menu_row_out(c);"
    log("the mouse in the menus: the menu's frame %08x hooked" % addr)


def _options_menu(image, seg_words, log):
    word = {}
    for seg, words in seg_words:
        for k, w in enumerate(words):
            word[seg.addr + k * 4] = w

    def find(pat):
        out = []
        for seg, words in seg_words:
            first = pat[0]
            for k in range(len(words) - len(pat)):
                if (words[k] == first or first < 0) and _match(words, k, pat):
                    out.append((seg.addr + k * 4, words[k:k + len(pat)]))
        return out

    def hi_lo(hi, lo):  # lui's half and a sign-extended low half
        return ((hi & 0xFFFF) << 16) + ((lo & 0xFFFF) ^ 0x8000) - 0x8000 & 0xFFFFFFFF

    def target(w):  # a jal's
        return (w & 0x03FFFFFF) << 2

    text = find(_TEXT)
    lists = find(_SET_LISTS)
    help_lookup = find(_HELP_LOOKUP)
    select = find(_LIST_SELECT)
    if not (text or lists or help_lookup or select):
        return  # (no pause menu in this image)
    thunks_a1 = [(a, (w[8] & 0xFFFF) << 16 | (w[9] & 0xFFFF), target(w[10])) for a, w in find(_THUNK_A1)]
    thunks = [(a, (w[5] & 0xFFFF) << 16 | (w[6] & 0xFFFF), target(w[7])) for a, w in find(_THUNK)]
    list_updates = {t for _, off, t in thunks_a1 if off == _LIST_WIDGET}
    draws = sorted({(off, t) for _, off, t in thunks
                    if all(any(word.get(t + i) == r for i in range(0, 0x400, 4)) for r in _CAMERA_ROWS)})
    missing = [name for name, found in (("the text lookup", len(text) == 1), ("the set-lists", len(lists) == 1),
                                       ("the help lookup", len(help_lookup) == 1), ("the list select", len(select) == 1),
                                       ("the list update", len(list_updates) == 1), ("the Camera draw", len(draws) == 1))
               if not found]
    if not missing:
        cam, draw = draws[0]
        updates = {(a, t) for a, off, t in thunks_a1 if off == cam}
        if len({t for _, t in updates}) != 1:
            missing.append("the Camera update")
    if not missing:
        update = next(iter(updates))[1]
        jals = {0x0C000000 | (a >> 2) for a, _ in updates}
        state = snd = None
        for a, w in word.items():  # the Camera page's update: `lui a0; addiu a0,a0; lw v0,0x14(a0)` before its call
            if w not in jals:
                continue
            for i in range(a - 4, a - 0x140, -4):
                if word.get(i) == 0x8C820014 and word.get(i - 4, 0) >> 16 == 0x2484:
                    lui = next((word[j] for j in range(i - 8, i - 0x28, -4) if word.get(j, 0) >> 16 == 0x3C04), None)
                    if lui is not None:
                        state = hi_lo(lui, word[i - 4])
                    break
        for i in range(update, update + 0x100, 4):  # the menu's sound: jal between move a1,zero and move a2,zero
            if word.get(i, 0) >> 26 == 0x03 and word.get(i - 4) == 0x0000282D and word.get(i + 4) == 0x0000302D:
                snd = target(word[i])
                break
        if state is None:
            missing.append("the menu's state")
        if snd is None:
            missing.append("the menu's sound")
    if missing:
        raise SystemExit("fixes: Options > Graphics: %s not found" % ", ".join(missing))
    h, s = help_lookup[0][1], select[0][1]
    image.hooks[text[0][0]] = "if (rc::menu_text(c)) return;"
    image.hooks[lists[0][0]] = "rc::menu_lists(c, 0x%08xu, 0x%08xu);" % (hi_lo(h[3], h[4]), hi_lo(s[13], s[15]))
    image.hooks[next(iter(list_updates))] = "rc::menu_list_update(c);"
    image.hooks[update] = "if (rc::menu_page_update(c, 0x%08xu, 0x%08xu, 0x%08xu)) return;" % (update, state, snd)
    image.hooks[draw] = "if (rc::menu_page_draw(c, 0x%08xu, 0x%08xu)) return;" % (draw, state)
    # the game's own 16:9 hidden (the host's Aspect Ratio widens the view instead; rc_game.cpp keeps it off): the Camera
    # page's last row (its draw's 4th call after `li a0,0x31e4`: the text's lookup, its value's, the sprintf, the draw)
    # drawn empty, and the display list's 16:9 and Progressive Scan entries dropped as the list is set
    rows = [next(i for i in range(draw, draw + 0x400, 4) if word.get(i) == r) for r in _CAMERA_ROWS]
    jals = [[i for i in range(r, r + 0x80, 4) if word.get(i, 0) >> 26 == 0x03][:4] for r in rows]
    if len(jals[3]) != 4 or len(jals[2]) != 4 or word[jals[3][3]] != word[jals[2][3]]:
        raise SystemExit("fixes: Options: the Camera page's 16:9 row's draw not found")
    image.hooks[jals[3][3]] = "rc::menu_wide_row(c);"
    # our pages' rows past their count (the Graphics page when Original) drawn empty: each row's draw, the same call
    for k in range(3):
        if len(jals[k]) == 4 and word[jals[k][3]] == word[jals[3][3]]:
            image.hooks[jals[k][3]] = "rc::menu_row(c, %d);" % k
        else:
            log("Options: the Camera page's row %d's draw not found: shown as \":\" past our rows" % k)
    display = []
    for seg in image.segments:
        d = seg.data
        for k in range(0, len(d) - 5 * 0x14, 4):
            if all(struct.unpack_from("<I", d, k + i * 0x14 + 4)[0] == t for i, t in enumerate(_DISPLAY_LIST)) and \
                    struct.unpack_from("<I", d, k + 4 * 0x14 + 4)[0] == 0:
                display.append(seg.addr + k)
    sets = [a + 8 for a, w in word.items() if len(display) == 1 and w >> 16 == 0x3C05  # lui a1; addiu a1,a1; jal
            and word.get(a + 4, 0) >> 16 == 0x24A5 and hi_lo(w, word[a + 4]) == display[0] and word.get(a + 8, 0) >> 26 == 0x03
            and word.get(a + 12) == 0x00902021]  # (its delay slot: addu a0,a0,s0, the page's widget)
    if len(sets) != 1:
        raise SystemExit("fixes: Options: the display list (%d) or its setting (%d) not found" % (len(display), len(sets)))
    # (the title's Options page: our pages in its list too, copies of this image's Camera page: the Options list's entry 0x2d98)
    camera = [struct.unpack_from("<I", seg.data, k + 8)[0] for seg in image.segments for k in range(0, len(seg.data) - 12, 4)
              if struct.unpack_from("<2I", seg.data, k) == (0x2D98, 3)]
    enter = next(a for a in range(sets[0], sets[0] - 0x100, -4) if word.get(a, 0) >> 16 == 0x27BD and word[a] & 0x8000)
    title_updates = {t for _, off, t in thunks_a1 if off == _TITLE_WIDGET}
    if len(camera) != 1 or len(title_updates) != 1:
        raise SystemExit("fixes: Options: the title's list: %d Camera pages, %d updates" % (len(camera), len(title_updates)))
    image.hooks[sets[0]] = "rc::menu_display_list(c, 0x%08xu, 0x%08xu, 0x%08xu);" % (state, enter, camera[0])
    image.hooks[next(iter(title_updates))] = "rc::menu_title_update(c);"
    # its icons: the last row's model (0xea9e, closed at the bottom; the game's for its 4th row) for the last row left
    icons = [a for a, _ in find(_DISPLAY_ICON)]
    if len(icons) != 1:
        raise SystemExit("fixes: Options: the display page's icon model choice not found (%d)" % len(icons))
    image.hooks[icons[0] + 12] = "rc::menu_display_icon(c);"
    # The existing menu-frame hook carries this image's text and font tables.
    # Camera draw -> centred label -> width and texture lookup. Only addresses
    # are emitted. The level supplies the language, pixels and palette at run time.
    def callee(pc):
        if word.get(pc, 0) >> 26 != 3:
            raise SystemExit("fixes: menu label call missing at %08x" % pc)
        return target(word[pc])

    def address(a, b, hi, lo):
        if word.get(a, 0) >> 16 != hi or word.get(b, 0) >> 16 != lo:
            raise SystemExit("fixes: menu table reference missing at %08x / %08x" % (a, b))
        return hi_lo(word[a], word[b])

    search = callee(text[0][0] + 0x0c)
    label = callee(draw + 0x180)
    width = callee(label + 0x34)
    texture = callee(label + 0x44)
    tables = (address(search + 0x1c, search + 0x20, 0x3c03, 0x8c63),
              address(width + 4, width + 0x10, 0x3c06, 0x24c6),
              address(texture + 0x3fc, texture + 0x404, 0x3c02, 0x2442),
              address(texture + 0x4cc, texture + 0x4d0, 0x3c07, 0x8ce7))
    _menu_pointer(image, find, hi_lo, state, snd, tables, log)
    log("options menu: Graphics hooked (the Camera widget's update %08x, draw %08x; the menu's state %08x); the game's "
        "16:9 hidden (the Camera row's draw %08x, the display list %08x set at %08x)" % (update, draw, state, jals[1][3],
                                                                                        display[0], sets[0]))


# The 2D from the game's calls (runtime/mrp/d2_native.h, runtime/recomp/rc_2d.cpp): the textured rectangle (level 1's 0x2dd870 --
# a0 / a1 its first texel, a2 / a3 its texels across and down, t0 its four colours, t1 TEX0, f12 .. f15 its place and size), found
# by its packet's register list (CLAMP_1, TEX0_1, PRIM, then RGBAQ / UV / XYZ2 four times, CLAMP_1: `ori s1,zero,0x8531`,
# `dsll s1,s1,0x11`, `ori s1,s1,0xa62a`) and its PRIM (`li s0,0x15c`). A host call at its start and one at its return (its one
# `jr ra` popping its frame) with the 2D packet cursor: its primitive made from its arguments.
_D2_RECT = (0x34118531, 0x00118C78, 0x3631A62A)


def _d2_rect(image, seg_words, log):
    n = 0
    cur = None
    for seg, words in seg_words:
        for k in range(len(words) - len(_D2_RECT)):
            if tuple(words[k:k + len(_D2_RECT)]) != _D2_RECT or 0x2410015C not in words[k:k + 12]:
                continue
            start = next((i for i in range(k, max(k - 120, -1), -1) if words[i] >> 16 == 0x27BD and words[i] & 0x8000), None)
            if start is None:
                raise SystemExit("fixes: the 2D rectangle at %08x: its start not found" % (seg.addr + k * 4))
            frame = 0x10000 - (words[start] & 0xFFFF)
            ret = next((i for i in range(k, min(k + 200, len(words) - 1)) if words[i] == 0x03E00008 and words[i + 1] == 0x27BD0000 | frame), None)
            if ret is None:
                raise SystemExit("fixes: the 2D rectangle at %08x: its return not found" % (seg.addr + k * 4))
            cur = cur or _hud_cursor(seg_words)
            if cur is None:
                raise SystemExit("fixes: the 2D rectangle at %08x: the packet cursor not found" % (seg.addr + k * 4))
            if not any(w >> 26 == 0x23 and (w & 0xFFFF) == (cur & 0xFFFF) for w in words[start:ret]):
                raise SystemExit("fixes: the 2D rectangle at %08x does not use the packet cursor %08x" % (seg.addr + start * 4, cur))
            for a, call in ((start, "rc::d2_rect_in(c, 0x%08xu);" % cur), (ret, "rc::d2_rect_out(c, 0x%08xu);" % cur)):
                addr = seg.addr + a * 4
                image.hooks[addr] = image.hooks[addr] + " " + call if addr in image.hooks else call
            n += 1
    if n:
        log("2D calls: %d textured rectangle(s) hooked (the packet cursor %08x)" % (n, cur))


# (testing) RAC2_RECOMP_TRACE=<image>:<addr>,...: a host call at those functions' starts that prints the call
# (rc::trace_call: its arguments and return address). Only for a run made for it: regenerate without it after.
# The MRP's mobys (docs/mrp-roadmap.md, phase 2; runtime/recomp/rc_mrp.cpp): the moby skinning's loop (rac1-native's
# moby_skin_all 0x2558e0, every level and front) calls the pose (rac1's 0x250fe0) then the skinning (0x1ee858) per ring record.
# A host call after the pose (a0 the record again, `mfc1 a0,f0`) and one after the skinning (before the loop's `lw at,0(v0)`).
# Host calls only: the game's code is not changed.
_SKIN_LOOP = (0x8C810000, 0, 0x1020000B, 0, None, 0x44050800, 0x44040000, 0, None, 0x44050800, 0x8C410000, 0x20440000, 0x1420FFF7)


def _moby_skin(image, seg_words, log):
    n = 0
    for seg, words in seg_words:
        for k in range(len(words) - len(_SKIN_LOOP) + 1):
            if all((words[k + i] >> 26 == 0x03) if p is None else words[k + i] == p for i, p in enumerate(_SKIN_LOOP)):
                image.hooks[seg.addr + (k + 7) * 4] = "rc::moby_pose(c);"
                image.hooks[seg.addr + (k + 10) * 4] = "rc::moby_skinned(c);"
                n += 1
    if n:
        log("mrp: %d moby skinning loop(s) hooked" % n)


def _traces(image, log):
    import os
    for one in filter(None, os.environ.get("RAC2_RECOMP_TRACE", "").split(",")):
        name, addr = one.split(":")[:2]
        if name == image.name:
            image.hooks[int(addr, 16)] = "rc::trace_call(c, 0x%08xu);" % int(addr, 16)
            log("trace: %s" % addr)


# The ship's HUD in the space battles (Feltzin, Hrugis, Gorn, Wupash: level05 0x41df58, level10 0x421790, level15 0x42e1b0, level25
# 0x40d208): one function draws all of it -- the top bar (the ships' box, the shield, the weapon's box), the enemy and wave panels,
# the radar -- not through the slots or the widgets. It is found by its icons: five calls of the icon draw (a0 the icon, a1 / a2 its
# place, a3 / t0 its size: 30 x 30), at x 0x15 (the left box's) and 0x1ce (the right box's). A host call at its start and one at its
# return note its packets as the ship's HUD (side 4): the GS replica moves each of its primitives by its own place
# (runtime/gs/gs_emu.cpp, Gs::squeeze_2d_).
def _ship_hud(image, seg_words, log):
    n = 0
    cur = None
    for seg, words in seg_words:
        starts = [i for i, w in enumerate(words) if w >> 16 == 0x27BD and w & 0x8000]  # addiu sp,sp,-n
        for si, start in enumerate(starts):
            end = starts[si + 1] if si + 1 < len(starts) else len(words)
            body = words[start:end]
            if 0x240501CE not in body or 0x24050015 not in body:  # li a1,0x1ce; li a1,0x15
                continue
            calls = {}
            for w in body:
                if w >> 26 == 0x03:
                    calls[w] = calls.get(w, 0) + 1
            if 5 not in calls.values():  # (the icon draw)
                continue
            frame = 0x10000 - (words[start] & 0xFFFF)
            rets = [i for i in range(start, end - 1) if words[i] == 0x03E00008 and words[i + 1] == 0x27BD0000 | frame]
            if len(rets) != 1:
                raise SystemExit("fixes: the ship's HUD at %08x: %d returns" % (seg.addr + start * 4, len(rets)))
            cur = cur or _hud_cursor(seg_words)
            if cur is None:
                raise SystemExit("fixes: the ship's HUD at %08x: the packet cursor not found" % (seg.addr + start * 4))
            for a, call in ((start, "rc::hud_element_in(c, 0x%08xu, 4u);" % cur), (rets[0], "rc::hud_element_out(c, 0x%08xu);" % cur)):
                addr = seg.addr + a * 4
                image.hooks[addr] = image.hooks[addr] + " " + call if addr in image.hooks else call
            n += 1
            log("ship's HUD: %08x hooked (the packet cursor %08x)" % (seg.addr + start * 4, cur))
    return n


# A lock-on box (the ship's, in the space battles and the orbits: level05 0x444df8, level10 0x446bf8, level15 0x451790, level22,
# level23, level25): four corners turned about its middle (f12, f13), the reticle's texture (`li a0,0x3f`, 0x41 on level 20) drawn
# four times by one corner draw (`li a0,0x3f; li a1,0x3f` before each). Drawn on the 4:3 screen at the widened view's place of the
# enemy, depth tested as the world: the 2D's narrowing left it out, stretched. A host call at its start (its middle) and one at its
# return note its packets: the GS replica narrows them about its middle (rc::hud_lock_in, Gs::squeeze_2d_).
def _lock_box(image, seg_words, log):
    n = 0
    cur = None
    for seg, words in seg_words:
        starts = [i for i, w in enumerate(words) if w >> 16 == 0x27BD and w & 0x8000]  # addiu sp,sp,-n
        for si, start in enumerate(starts):
            end = starts[si + 1] if si + 1 < len(starts) else len(words)
            body = words[start:end]
            if body.count(0x2404003F) < 5 or body.count(0x2405003F) != 4:  # li a0,0x3f; li a1,0x3f
                continue
            calls = {}
            for w in body:
                if w >> 26 == 0x03:
                    calls[w] = calls.get(w, 0) + 1
            if 4 not in calls.values():  # (the corner draw)
                continue
            frame = 0x10000 - (words[start] & 0xFFFF)
            rets = [i for i in range(start, end - 1) if words[i] == 0x03E00008 and words[i + 1] == 0x27BD0000 | frame]
            if len(rets) != 1:
                raise SystemExit("fixes: the lock-on box at %08x: %d returns" % (seg.addr + start * 4, len(rets)))
            cur = cur or _hud_cursor(seg_words)
            if cur is None:
                raise SystemExit("fixes: the lock-on box at %08x: the packet cursor not found" % (seg.addr + start * 4))
            for a, call in ((start, "rc::hud_lock_in(c, 0x%08xu);" % cur), (rets[0], "rc::hud_lock_out(c, 0x%08xu);" % cur)):
                addr = seg.addr + a * 4
                image.hooks[addr] = image.hooks[addr] + " " + call if addr in image.hooks else call
            n += 1
            log("lock-on box: %08x hooked (the packet cursor %08x)" % (seg.addr + start * 4, cur))
    return n


# --- the voices' place (every level and front) ------------------------------------------------------------------
# Not a bug: Options > Language's Voice (runtime/kernel/languages.h). The sound player (level 2's 0x333d60) finds a sound's
# sectors by its id: 1000 .. in AUDIO.WAD's first table, 2000 .. in the level's sound table, both a line in five
# languages in a row read at `id + (lang ? lang - 1 : 0)` with the text's byte (0x1a7bb4). Not every disc's tables have
# the five (the North American level 11's lines are English alone: a place further is the next line), so the game reads
# a line's first place, which the host writes with the voice language's (its lines matched by their names): the byte's
# load becomes `move v0,zero`. With English text (the byte 0) it reads what it read.
_VOICE_PLACE = (0x3C02001A, 0x90427BB4, 0x3C030015, 0x2463B540, 0x2444FFFF, 0x0082100B)  # lui v0,0x1a; lbu v0,0x7bb4(v0); lui v1,0x15; addiu v1,v1,-0x4ac0; addiu a0,v0,-1; movn v0,a0,v0
_VOICE_BASES = (0x2442FC18, 0x2442F830)  # addiu v0,v0,-0x3e8 (1000 ..) / -0x7d0 (2000 ..)
_MOVE_V0_ZERO = 0x0000102D


def _voice_place(seg_words, log):
    found = []
    for seg, words in seg_words:
        for k in range(len(words) - len(_VOICE_PLACE)):
            if tuple(words[k:k + len(_VOICE_PLACE)]) == _VOICE_PLACE and words[k + len(_VOICE_PLACE)] in _VOICE_BASES:
                words[k + 1] = _MOVE_V0_ZERO
                found.append(seg.addr + (k + 1) * 4)
    if found:
        if len(found) != 2:
            raise SystemExit("fixes: the voices' place: %d reads (two expected)" % len(found))
        log("voices' place: %s read the first" % ", ".join("%08x" % a for a in found))


# --- skipping the scenes (every level and front) ------------------------------------------------------------------
# Not a bug: Options > Advanced > Skip Cutscenes (docs/graphics.md). Start ends a scene or a movie in the fronts and on the
# first planet (0x1a79f0, the level, not over 0); on the others only when 0x1a7a08's high half or 0x1a7478 is not 0 (what the two
# hold is not known); L1+L2+R1+R2 with another key always does. The
# test is in two places of the scenes' update and one of the movies' player (a level has the three, the fronts two), the same four
# words in all. A host call before its `and v0,v0,v1` makes the first word allow it when the setting is Always
# (rc::skip_scenes_in): the skip itself is the game's.
_SKIP_TEST = (0x3C02001A, 0x8C427A08, 0x3C03FFFF, 0x00431024)  # lui v0,0x1a; lw v0,0x7a08(v0); lui v1,0xffff; and v0,v0,v1


def _skip_scenes(image, seg_words, log):
    found = []
    for seg, words in seg_words:
        for k in range(len(words) - len(_SKIP_TEST)):
            if tuple(words[k:k + len(_SKIP_TEST)]) == _SKIP_TEST and words[k + 4] >> 16 == 0x1440:  # bne v0,zero
                found.append(seg.addr + (k + 3) * 4)
    for a in found:
        if a in image.hooks:
            raise SystemExit("fixes: skip cutscenes: %08x has a hook already" % a)
        image.hooks[a] = "rc::skip_scenes_in(c);"
    if found:
        if len(found) != (2 if image.name.startswith("front") else 3):
            raise SystemExit("fixes: skip cutscenes: %d tests in %s" % (len(found), image.name))
        log("skip cutscenes: %s" % ", ".join("%08x" % a for a in found))


# --- the screen's fade (every level and front) ----------------------------------------------------------------------
# Not a bug: Options > Advanced > Fades (docs/graphics.md). The fade to black (L1 0x2dc9a0, rac1's 0x1f9838) draws as many
# frames as it is asked for (4 to 16) with the game held; asked for none, it only clears the frame's packets. A host call after
# its `move v0,a0` (the count) makes it none when the setting is Fast (rc::fade_in).
_FADE = (0x27BDFFD0, 0x0080102D, 0xFFB00000, 0x24040001, 0xFFB10008, 0xFFB20010, 0xFFB30018, 0xFFB40020, 0xFFBF0028)


def _fades(image, seg_words, log):
    found = []
    for seg, words in seg_words:
        for k in range(len(words) - len(_FADE) - 2):
            if words[k] == _FADE[0] and tuple(words[k:k + len(_FADE)]) == _FADE and words[k + 10] == 0x2450FFFF:  # addiu s0,v0,-1
                found.append(seg.addr + k * 4)
    if not found:
        return
    if len(found) != 1 or found[0] + 8 in image.hooks:
        raise SystemExit("fixes: fades: %d in %s, or hooked already" % (len(found), image.name))
    image.hooks[found[0] + 8] = "rc::fade_in(c);"
    log("fades: %08x" % found[0])


# --- the vendor's Buy All Ammo (every level and front) ----------------------------------------------------------------
# Not a bug: Options > Advanced > Buy All Ammo (docs/graphics.md, runtime/recomp/rc_vendor.cpp). Six host calls in the vendor's
# code (level 1's 0x3673d0, the list's making: its table of the items, its end; 0x36aa28, the list's keys; 0x369738, the purchase;
# 0x36d0f8, the name and the price shown): what each does is there. Found by level 1's words, the immediates of the addresses
# and the calls' targets left out; each must be there once. (what, the hook's place from the first word, the call, the words)
_VENDOR = (
    ("the items", 0xc, "rc::vendor_items_in(c);", (
        0x240500E0, 0x02031821, 0x26A437A0, 0x90620000, 0x00451018, 0x00441021, 0x8C430000, 0x106000E9,)),
    ("the list", 0x8, "rc::vendor_list_in(c);", (
        0x55C0FFAE, 0x8FC20740, 0xDFB00010, 0xDFB10018, 0xDFB20020, 0xDFB30028, 0xDFB40030, 0xDFB50038,
        0xDFB60040, 0xDFB70048, 0xDFBE0050, 0xDFBF0058, 0x03E00008, 0x27BD0060,)),
    ("the keys", 0x24, "rc::vendor_keys_in(c);", (
        0x27BDFFD0, 0x3C030023, 0xFFB00000, 0xFFB30018, 0x2470FEC0, 0xFFB10008, 0xFFB20010, 0xFFB40020,
        0xFFBF0028, 0x8E020084, 0x144000DE, 0x0060982D, 0x3C030014, 0x0060A02D,)),
    ("the purchase", 0x0, "rc::vendor_buy_in(c);", (
        0x27BDFED0, 0x3C020023, 0xFFB000E0, 0x2447FEC0, 0xFFB50108, 0x0080802D, 0xFFB100E8, 0x0040A82D,
        0xFFB200F0, 0xFFB300F8, 0x24040001, 0xFFB40100, 0xFFB60110, 0xFFB70118, 0xFFBF0120, 0x8CE30084,)),
    ("the name", 0x14, "rc::vendor_name_in(c);", (
        0x03A0202D, 0x0220282D, 0x0200302D, 0x0C04576A, 0x0040382D, 0x3C014389, 0x44810800, 0x340680F0,
        0x00063438, 0x34C6F0F0, 0x3C01001B, 0xC4202CA0, 0x03A0382D, 0x3C013F00,)),
    ("the price", 0x18, "rc::vendor_price_in(c);", (
        0x00531021, 0x90430000, 0x00741018, 0x00521821, 0x0C0DAEEE, 0x94650088, 0x8EC30080, 0x3C058020,
        0x3C04001A, 0x8C8479F8, 0x34A520F0, 0x007E1018, 0x00551821, 0x8C620000, 0x00531021, 0x90430000,
        0x00741018, 0x00521821, 0x94620088, 0x0082202A,)),
)


def _vendor_mask(w):
    op = w >> 26
    if op in (2, 3):  # j, jal
        return 0xFC000000
    if op in (0x09, 0x0F, 0x19) or op >= 0x20:  # addiu, lui, daddiu, the loads and stores
        return 0xFFFF0000
    return 0xFFFFFFFF


def _vendor(image, seg_words, log):
    hooks = []
    for what, off, call, sig in _VENDOR:
        mask = [_vendor_mask(w) for w in sig]
        want = [w & m for w, m in zip(sig, mask)]
        found = []
        for seg, words in seg_words:
            for k in range(len(words) - len(sig)):
                if words[k] & mask[0] == want[0] and all(words[k + j] & mask[j] == want[j] for j in range(1, len(sig))):
                    found.append(seg.addr + k * 4 + off)
        if len(found) > 1 or any(a in image.hooks for a in found):
            raise SystemExit("fixes: the vendor's %s: %d in %s, or hooked already" % (what, len(found), image.name))
        hooks += [(a, call) for a in found]
    if not hooks:
        return
    if len(hooks) != len(_VENDOR):
        raise SystemExit("fixes: the vendor: %d of %d places in %s" % (len(hooks), len(_VENDOR), image.name))
    for a, call in hooks:
        image.hooks[a] = call
    log("vendor: %s" % ", ".join("%08x" % a for a, _ in hooks))


# Not a bug: Options > Advanced > Quick Select Rings (docs/graphics.md, runtime/recomp/rc_rings.cpp): ten places of the quick
# select, of the pause menu's page that edits it and of the items' start, by their code in level 1 (0x2ecbb0, 0x2ecbe8,
# 0x2ecc80, 0x2ed650, 0x2ed818, 0x2eda38, 0x445d38, 0x2e8bd8, 0x34e58c, 0x4384d0). %(sound)s and %(text)s: the game's functions, from
# the calls of them 0x5f0 past the update's start and 0xd4 past the first item's
_RINGS = (
    ("the table filled", 0x30, "rc::rings_fill_out(c);", (
        0x8CE40000, 0x24C6FFFF, 0x24E70004, 0xACA40018, 0x00891821, 0x90620000, 0x00481818, 0x006A1021,
        0x9443003C, 0xACA30000, 0x04C1FFF5, 0x24A5001C, 0x03E00008, 0x00000000,)),
    ("the table kept", 0x0, "if (rc::rings_commit_in(c)) return;", (
        0x3C07001B, 0x8CE722D4, 0x0000302D, 0x3C04001A, 0x248473B8, 0x24050007, 0x8CE20000, 0x24A5FFFF,
        0x8C830000, 0x00C21021, 0x8C420018, 0x10620002, 0x24C6001C, 0xAC820000, 0x04A1FFF7,)),
    ("the update", 0x0, "rc::rings_update_in(c, %(sound)s);", (
        0x27BDFF80, 0x3C02001B, 0x8C428FF4, 0xFFB10008, 0xFFB00000, 0x0080882D, 0xFFB20010, 0xFFB30018,
        0xFFB40020, 0xFFB50028, 0xFFB60030, 0xFFB70038, 0xFFBF0040, 0xE7B80070, 0xE7B70068, 0xE7B60060,
        0xE7B50058, 0x14400211,)),
    ("the drawing", 0x20, "rc::rings_draw_in(c, %(text)s);", (
        0x8EA30054, 0x8EA20050, 0x02A0202D, 0xAFA30054, 0x27A50050, 0xAFA20050, 0x0C0BB138, 0x27A60054,
        0x3C03001B, 0x8C6322D0,)),
    ("the first item", 0x1C, "c.set32(6, static_cast<int32_t>(rc::rings_item(c, W(c, 6))));", (
        0x3C04001A, 0x248473B8, 0x0060B02D, 0x3C020014, 0x00641821, 0x0040F02D, 0x8C660000, 0x24429568,
        0x240500E0, 0x3C030026, 0x00C21021, 0x0060B82D,)),
    ("the second item", 0x18, "c.set32(3, static_cast<int32_t>(rc::rings_item(c, W(c, 3))));", (
        0x3C03001A, 0x246373B8, 0x27C49568, 0x02C31021, 0x240500E0, 0x8C430000, 0x26E637A0, 0x00641821,
        0x90620000, 0x00451018, 0x00461021, 0x94430088,)),
    ("a place's colour", 0x18, "rc::rings_place_in(c);", (
        0x10800028, 0x00A2800A, 0x2402001C, 0x8C840000, 0x02221018, 0x00441021, 0x8C430000, 0x10600022,
        0x02122018, 0x8C460018, 0x240400E0, 0x3C020014,)),
    ("a new item", 0x1C, "rc::rings_add_in(c);", (
        0x8C43000C, 0x5460001E, 0xDFB00000, 0x0C0BA290, 0x0200202D, 0x5440001A, 0xDFB00000, 0x3C02001A,
        0x8C4273B8, 0x1040000E, 0x0000182D, 0x1050000D, 0x28620008, 0x3C04001A,)),
    ("a new game", 0x10, "rc::rings_new_game();", (
        0x2402001E, 0x2403002A, 0x8FB83704, 0x3C01001A, 0xAC2273B8, 0x3C01001A, 0xAC2373BC, 0x3C01001A,
        0xA4207A1A, 0x3C01001A, 0xAC207A1C, 0x3C01001A,)),
    ("the page", 0x0, "rc::rings_page_in(c, %(sound)s);", (
        0x27BDFEE0, 0x24060008, 0xFFB200D0, 0x0080902D, 0xAFA500AC, 0xE7B40110, 0x03A0202D, 0xFFB000C0,
        0xFFB100C8, 0xFFB300D8, 0xFFB400E0, 0xFFB500E8, 0xFFB600F0, 0xFFB700F8, 0xFFBE0100, 0xFFBF0108,)),
)


# With Quick Select pause on the game waits a few frames, Triangle held, before it opens the quick select (0x2f19c0 in level 1); let go
# before, it drops the press at this pattern's `sw zero` (+0x34). Tap Triangle (src/game/hero/weapon_step.cpp) counts it as its tap
_RING_WAIT = (0x14400008, 0x3C030014, 0x8C628320, 0x30420010, 0x10400008, 0x8F82A3C0, 0x24420001, 0x10000006,
              0xAF82A3C0, 0x8C628320, 0x30420010, 0x14400003, 0xDFBF0000, 0xAF80A3C0, 0xDFBF0000)


def _ring_wait(image, seg_words, log):
    mask = [_vendor_mask(w) for w in _RING_WAIT]
    at = [seg.addr + k * 4 for seg, words in seg_words for k in range(len(words) - len(_RING_WAIT))
          if all(words[k + j] & m == w & m for j, (w, m) in enumerate(zip(_RING_WAIT, mask)))]
    if len(at) != 1:
        raise SystemExit("fixes: the quick select's wait: %d places in %s" % (len(at), image.name))
    image.hooks[at[0] + 0x34] = "rc::rings_let_go();"
    log("the quick select's wait dropped at %08x" % (at[0] + 0x34))


def _rings(image, seg_words, log):
    at, words_at = {}, {}
    for seg, words in seg_words:
        for what, _, _, sig in _RINGS:
            mask = [_vendor_mask(w) for w in sig]
            want = [w & m for w, m in zip(sig, mask)]
            for k in range(len(words) - len(sig)):
                if words[k] & mask[0] == want[0] and all(words[k + j] & mask[j] == want[j] for j in range(1, len(sig))):
                    if what in at:
                        raise SystemExit("fixes: the rings' %s twice in %s" % (what, image.name))
                    at[what], words_at[what] = seg.addr + k * 4, (words, k)
    if not at:
        return
    if len(at) != len(_RINGS):
        raise SystemExit("fixes: the rings: %d of %d places in %s" % (len(at), len(_RINGS), image.name))

    def callee(what, off):
        words, k = words_at[what]
        w = words[k + off // 4]
        if w >> 26 != 3:
            raise SystemExit("fixes: the rings: no call %#x past %s in %s" % (off, what, image.name))
        return "0x%08xu" % ((w & 0x3FFFFFF) * 4)

    fns = {"sound": callee("the update", 0x5F0), "text": callee("the first item", 0xD4)}
    for what, off, call, _ in _RINGS:
        a, text = at[what] + off, call % fns
        # (the sides' hooks may be there already: the quick select is one of the HUD's elements)
        image.hooks[a] = image.hooks[a] + " " + text if a in image.hooks else text
    log("rings: %s" % ", ".join("%08x" % a for a in at.values()))
    # Both front ends have a separate, unused copy of the inventory UI.
    if image.name.startswith("level"):
        _save_fields(image, seg_words)
        _ring_wait(image, seg_words, log)
        _weapon_pages(image, words_at["the page"], at["the page"], fns)


def _save_fields(image, seg_words):
    # The field serializer copies the body (s1), advances the descriptor
    # (s0) by 16, rounds both lengths up to words and checks for a sentinel.
    # Hook the return from memcpy, before the checksum is computed.
    sites = []
    for seg, words in seg_words:
        for i in range(2, len(words) - 9):
            if words[i] >> 16 != (35 << 10 | 16 << 5 | 2):  # lw v0, size(s0)
                continue
            if (words[i] & 65535 == 4 and words[i - 2] >> 26 == 3 and
                    words[i + 1] == (9 << 26 | 16 << 21 | 16 << 16 | 16) and
                    words[i + 4] & 65535 == words[i + 5] & 65535 == 3 and
                    words[i + 8] >> 26 == 5):
                sites.append(seg.addr + i * 4)
    if len(sites) != 1:
        raise SystemExit("save fields: expected one copy in " + image.name)
    image.hooks[sites[0]] = "rc::rings_save_copy(c);"


def _weapon_pages(image, anchor, page, fns):
    # The two widgets and the grid painter live in one menu module. Check
    # their call sites before using offsets from the Quick Select update.
    words, k = anchor

    def word(pc):
        return words[k + (pc - 0x4384d0) // 4]

    def relocated(pc):
        return page + pc - 0x4384d0

    def pair(hi, lo):
        a, b = word(hi), word(lo)
        if a >> 26 != 15 or b >> 26 not in (9, 35) or (a >> 16 & 31) != (b >> 21 & 31):
            raise SystemExit("weapon pages: missing list in " + image.name)
        return ((a & 65535) << 16) + ((b & 65535) ^ 32768) - 32768

    def hook(pc, call):
        site = relocated(pc)
        image.hooks[site] = (image.hooks.get(site, "") + " " + call).strip()

    for site, dest in ((0x438ac4, 0x439300), (0x438ad8, 0x4394a8), (0x438c8c, 0x438dd0),
                       (0x438c84, 0x438f70), (0x438f40, 0x42fb40), (0x43f55c, 0x43f598),
                       (0x440784, 0x43fbf0), (0x44078c, 0x43fda0)):
        if word(site) != (3 << 26 | relocated(dest) >> 2):
            raise SystemExit("weapon pages: unexpected call in " + image.name)

    if word(0x440684) >> 26 != 3:
        raise SystemExit("weapon pages: missing held item accessor in " + image.name)
    # (the last: where the grid's painter keeps its bar's place under an icon, two integers)
    data = "{0x%08xu, 0x%08xu, 0x%08xu, %s, %s, 0x%08xu, 0x%08xu, 0x%08xu, 0x%08xu}" % (
        page, pair(0x438e94, 0x438eb0), pair(0x439068, 0x439078), fns["sound"], fns["text"],
        pair(0x438e98, 0x438e9c), pair(0x440680, 0x440688), (word(0x440684) & 0x3ffffff) * 4,
        pair(0x430204, 0x43021c))
    # The shell still runs (wheel, animated widgets, streaming). Only one
    # implementation handles each update and each draw.
    for pc in (0x439300, 0x4394a8):
        hook(pc, "if (rc::quick_input(c, %s)) return;" % data)
    for pc, gadget in ((0x438dd0, "false"), (0x438f70, "true")):
        hook(pc, "if (rc::quick_grid(c, %s, %s)) return;" % (gadget, data))
    hook(0x42fdbc, "rc::quick_owned(c);")
    hook(0x438c94, "rc::quick_cursor(c, true);")
    hook(0x438c9c, "rc::quick_cursor(c, false);")
    hook(0x43f5e8, "rc::weapons_input(c, %s);" % data)
    hook(0x43f970, "rc::weapons_selected(c);")
    hook(0x43f984, "rc::weapons_owned(c, false);")
    hook(0x43f9ac, "rc::weapons_owned(c, true);")
    hook(0x43fa08, "rc::weapons_ammo(c);")
    hook(0x440228, "if (rc::weapons_grid(c, %s)) return;" % data)



# --- the bug fixes (docs/bug-fixes.md) ----------------------------------------------------------------------------
# Bugs of the original that a later disc fixed, each a row of Options > Gameplay, off by default (runtime/recomp/rc_bug_fixes.cpp).
# Host calls only, which do nothing while the fix is off: the game's code is not changed.
#
# The Museum's exit (kFixMuseumExit), four places:
#  - the shortcuts' menu (every level and front): its last entry, `li a0,21` and the call that goes to a level, before which the
#    other entries note how the level is arrived at and this one does not: a call before that `jal`;
#  - the test that gives that entry (every level and front): a call before its branch on v0;
#  - the teleporter (levels 13 and 21): a call before the `jal` that goes to Boldan or to the Museum, and one where its state
#    becomes 1, which its first update and the end of an arrival by another teleporter share (the host tells them by the state).
_MUSEUM_ENTRY = (0x24020001, 0x24040017, 0x10000002, ~0xAF82, 0x24040015, -1, 0x24050001)  # ...; li a0,21; jal; li a1,1
_MUSEUM_UNLOCK = (~0x8F82, 0x10400003, 0x24020001, ~0x3C01, ~0xA022, 0x03E00008, 0x0000102D)  # lw v0,X(gp); beqz v0; ...; jr ra
_TELEPORT_GO = (0x14400002, 0x2404000D, 0x24040015, -1, 0x24050001)  # bnez v0; li a0,13; li a0,21; jal; li a1,1
_TELEPORT_READY = (0x460F03C2, 0x10000004, 0xDFB00010, 0x24020001, 0xA2620020, 0xDFB00010, 0xDFB10018)  # ...; li v0,1; sb v0,0x20(s3)

# The floating things that sink (kFixSinking): classes 2503 and 3174, their update's call of the function that takes the last
# offset (s1 + 0x24) off the object's height and adds the new one: a call before that `jal`, once or twice in some levels.
_FLOAT = (0xC62C0030, 0x26250020, 0x460D0342, 0x3C01BF80, 0x44817000, -1, 0x26260024)  # lwc1 f12,0x30(s1); ...; jal; a2 = s1+0x24

# The new outfit's message (kFixOutfitMessage): every level's test of the first skill point after one is earned: a call before its
# branch on v0.
_OUTFIT = (0x90427A60, 0x10400003, 0x24041B8F, -1, 0x2405FFFF, 0x2402012C)  # lbu v0,0x7a60(v0); beqz v0; li a0,7055; jal; ...

# The hero during a camera shot (kFixCameraShots): class 737's update, levels 1, 18, 19 and 20, a call before its frame's `jal`, given
# the function that sets the hero's state: the `jal` of a call every level has once.
_SHOT = (0xA22000BC, 0x10400003, 0x00000000, 0x3C01001B, ~0xAC23, -1, 0x0200202D, -1, 0x26040010, 0x10000017)  # ...; jal; move a0,s0
_HERO_STATE = (0x2402FFFF, 0x12620003, 0x0260202D, -1, 0x24050002, 0x8E422290, 0x90450041)  # ...; move a0,s3; jal; li a1,2; ...

# The OmniWrench on Aranos (kFixAranosWrench): level 14's object that gives it asks twice whether the wrench is below level 2, as it is
# made and as the hero comes near: a call before each `slti`.
_WRENCH = (0x90820004, 0x28420002, 0x38420001)  # lbu v0,4(a0); slti v0,v0,2; xori v0,v0,1


def _bug_fixes(image, seg_words, log):
    def find(pat, call_at=None):
        return [seg.addr + k * 4 for seg, words in seg_words for k in range(len(words) - len(pat))
                if _match(words, k, pat) and (call_at is None or words[k + call_at] >> 26 == 0x03)]

    def hook(addr, call):
        image.hooks[addr] = image.hooks[addr] + " " + call if addr in image.hooks else call

    entry, unlock = find(_MUSEUM_ENTRY, 5), find(_MUSEUM_UNLOCK)
    go, ready = find(_TELEPORT_GO, 3), find(_TELEPORT_READY)
    if len(entry) > 1 or len(entry) != len(unlock) or len(go) > 1 or len(go) != len(ready):
        raise SystemExit("fixes: the Museum's exit: %d entries, %d unlocks, %d exits, %d starts in %s" % (
            len(entry), len(unlock), len(go), len(ready), image.name))
    if entry:
        hook(entry[0] + 5 * 4, "rc::fix_museum_shortcut(c);")
        hook(unlock[0] + 1 * 4, "rc::fix_museum_unlock(c);")
        log("bug fixes: the Museum's shortcut at %08x, its test at %08x" % (entry[0], unlock[0]))
    outfit = find(_OUTFIT, 3)
    if len(outfit) > 1:
        raise SystemExit("fixes: the outfit's message: %d places in %s" % (len(outfit), image.name))
    for a in outfit:
        hook(a + 1 * 4, "rc::fix_outfit_message(c);")
        log("bug fixes: the outfit's message at %08x" % a)
    shot, state = find(_SHOT, 5), find(_HERO_STATE, 3)
    if len(shot) > 1 or shot and len(state) != 1:
        raise SystemExit("fixes: the camera shots: %d places, %d of the hero's state in %s" % (len(shot), len(state), image.name))
    if shot:
        word = next(words[(state[0] - seg.addr) // 4 + 3] for seg, words in seg_words if 0 <= state[0] - seg.addr < len(words) * 4)
        function = (state[0] & 0xF0000000) | (word & 0x03FFFFFF) << 2
        hook(shot[0] + 5 * 4, "rc::fix_camera_shot(c, 0x%08xu);" % function)
        log("bug fixes: the camera shots at %08x, the hero's state %08x" % (shot[0], function))
    floats = find(_FLOAT, 5)
    for a in floats:
        hook(a + 5 * 4, "rc::fix_sinking(c, rc::W(c, 17) + 0x24);")
    if floats:
        log("bug fixes: the floating things' height at %s" % " ".join("%08x" % a for a in floats))
    wrench = find(_WRENCH)
    if len(wrench) not in (0, 2):
        raise SystemExit("fixes: the wrench on Aranos: %d places in %s" % (len(wrench), image.name))
    for a in wrench:
        hook(a + 1 * 4, "rc::fix_aranos_wrench(c);")
    if wrench:
        log("bug fixes: the wrench on Aranos at %s" % " ".join("%08x" % a for a in wrench))
    if go:
        hook(go[0] + 3 * 4, "rc::fix_museum_exit(c);")
        hook(ready[0] + 3 * 4, "rc::fix_museum_arrival(rc::W(c, 19));")
        log("bug fixes: the Museum's exit at %08x, its start at %08x" % (go[0], ready[0]))


# The armour shop's models (always on: without it the game can close, #139). As it opens, the shop takes 0x2800 bytes for what it shows
# from the packet buffer the last frame was drawn in: its mobys at +0x1000, 0x100 bytes each. It clears only the end of them (+0x2400,
# 0x400 bytes), and on Grelbin it then draws two mobys more than it makes. The original's frames end before that place; at the most Level
# of Detail they reach it, and the two were read from the packets. A call before `addiu a0,v0,0x1000`, v0 the shop's memory.
_ARMOR_SHOP = (0x8E020014, 0x24050400, 0x24441000, 0x24462400, 0x24430800)  # lw v0,0x14(s0); li a1,0x400; addiu a0,v0,0x1000; addiu a2,v0,0x2400


def _armor_shop(image, seg_words, log):
    at = [seg.addr + k * 4 for seg, words in seg_words for k in range(len(words) - len(_ARMOR_SHOP)) if _match(words, k, _ARMOR_SHOP)]
    if len(at) > 1 or image.name.startswith("level") and not at:
        raise SystemExit("fixes: the armour shop: %d places in %s" % (len(at), image.name))
    for a in at:
        image.hooks[a + 2 * 4] = "rc::armor_shop_clear(c);"
        log("the armour shop's memory at %08x" % a)


# Options > Audio and Language > Corrected Texts (runtime/kernel/corrected_texts.h): the text lookup asks the host already
# (_options_menu), but the hints in play read the table themselves, once to measure their box and once to draw it: a call after each
# `lw s?,0(v0)`, v0 the text's entry {string, id}. Host calls that change nothing while the row is off.
_HINT_MEASURE = (0x00431021, 0x240601E0, 0x8C510000, 0x2407002C, 0xAFA80000)  # addu v0,v0,v1; li a2,480; lw s1,0(v0); li a3,44; sw t0,0(sp)
_HINT_DRAW = (0x00451021, 0x2407002C, 0x8C500000, 0x24C500F0, 0x01465021)  # addu v0,v0,a1; li a3,44; lw s0,0(v0); addiu a1,a2,240; addu


def _corrected_texts(image, seg_words, log):
    sites = [[seg.addr + k * 4 for seg, words in seg_words for k in range(len(words) - len(pat)) if _match(words, k, pat)]
             for pat in (_HINT_MEASURE, _HINT_DRAW)]
    if [len(s) for s in sites] not in ([0, 0], [1, 1]):  # (one alone would draw a text in another's box)
        raise SystemExit("fixes: the hints' texts: %d, %d places in %s" % (len(sites[0]), len(sites[1]), image.name))
    for found, register in zip(sites, (17, 16)):
        for a in found:
            image.hooks[a + 3 * 4] = "rc::text_read(c, %d);" % register
    if sites[0]:
        log("the hints' texts read at %08x and %08x" % (sites[0][0] + 8, sites[1][0] + 8))


def apply(image, log=print):
    seg_words = []
    for s in image.code_segments():
        seg_words.append((s, list(struct.unpack_from("<%dI" % (len(s.data) // 4), s.data, 0))))
    _sound_slots(seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    if not hasattr(image, "hooks"):
        image.hooks = {}
    _wide_view(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _wide_hud(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _moby_side(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _render_window(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _hud_sides(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _hud_bolts(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _ship_hud(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _lock_box(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _voice_place(seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _moby_skin(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _d2_rect(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _skip_scenes(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _fades(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _vendor(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _rings(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _options_menu(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _bug_fixes(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _armor_shop(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))


    _corrected_texts(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _traces(image, lambda m: log("[%s] %s" % (image.name, m)))
    if image.name == "level01":  # (testing, RAC2_SHADOW_PROBE: the skinning's shadow mesh phase, docs/mrp-frame.md)
        image.hooks[0x2D3870] = "rc::shadow_probe(c);"
    for s, words in seg_words:
        s.orig = s.data  # the disc's bytes: the image's hash (the run time checks it against memory) is of them
        s.data = struct.pack("<%dI" % len(words), *words) + s.data[len(words) * 4:]
