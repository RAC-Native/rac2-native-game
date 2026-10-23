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
# Not a bug: the host's wide pictures (16:9, 21:9). The camera's projection code reads the horizontal view scale from the
# camera (+0xb0), derives the vertical one (+0xb4 = +0xb0 x f1), and with the game's own (unused, NTSC) widescreen flag
# (0x1a7bb1) narrows the vertical one -- a cropped view. Instead the host widens the horizontal one by the picture's
# aspect over 4:3 and keeps the vertical (runtime/recomp/rc_game.cpp, wide_view_*): hooks around the derivation
# (Image.hooks: a host call before the instruction there), the game's flag left off. The widened scale stays in the
# camera for the frame (the culling reads it too), but some cameras (level 0's) derive the next frame's scale from the
# current one before they call the projection (`jal <projection>` with `swc1 fX,0xb0(rY)` in its delay slot): each
# read of +0xb0 shortly before such a call first gets the camera's own scale back, or it would widen again every frame.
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
            image.hooks[seg.addr + k * 4] = "rc::wide_view_in(c);"
            # (its start: the host derives the projection again when the setting changes, rc::wide_hud_scale)
            image.hooks[seg.addr + (k + 3) * 4] = "rc::wide_view_out(c, 0x%08xu);" % (seg.addr + start * 4)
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


# The HUD's 3D models (the health frame, the icons, the pause menu's buttons) have their own projection, drawn by the
# EE as 2D: the GS narrows them with the rest of the 2D (gs::set_hud_squeeze). Its horizontal scale (cam+0x200 /
# cam+0xb0, kept at a gp word) is put back to the 4:3 one when it read the camera's widened +0xb0
# (rc::wide_hud_scale, before it is stored).
_HUD = (0xC4410204, 0xC4420200, 0, 0, 0x46030843, 0xC44000B0, 0, 0x46001083, 0x46000847)  # ... div.s f2,f2,f0; neg.s f1,f1


def _wide_hud(image, seg_words, log):
    n = 0
    for seg, words in seg_words:
        for k in range(len(words) - len(_HUD)):
            if tuple(words[k:k + len(_HUD)]) == _HUD and words[k + len(_HUD)] >> 16 == 0xE782:  # swc1 f2,X(gp)
                image.hooks[seg.addr + (k + len(_HUD)) * 4] = "rc::wide_hud_scale(c);"
                n += 1
    if n:
        log("wide view: %d HUD projection(s) hooked" % n)


def apply(image, log=print):
    seg_words = []
    for s in image.code_segments():
        seg_words.append((s, list(struct.unpack_from("<%dI" % (len(s.data) // 4), s.data, 0))))
    _sound_slots(seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    if not hasattr(image, "hooks"):
        image.hooks = {}
    _wide_view(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    _wide_hud(image, seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    for s, words in seg_words:
        s.orig = s.data  # the disc's bytes: the image's hash (the run time checks it against memory) is of them
        s.data = struct.pack("<%dI" % len(words), *words) + s.data[len(words) * 4:]
