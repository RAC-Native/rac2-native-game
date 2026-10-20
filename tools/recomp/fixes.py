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


def apply(image, log=print):
    seg_words = []
    for s in image.code_segments():
        seg_words.append((s, list(struct.unpack_from("<%dI" % (len(s.data) // 4), s.data, 0))))
    _sound_slots(seg_words, lambda m: log("[%s] %s" % (image.name, m)))
    for s, words in seg_words:
        s.orig = s.data  # the disc's bytes: the image's hash (the run time checks it against memory) is of them
        s.data = struct.pack("<%dI" % len(words), *words) + s.data[len(words) * 4:]
