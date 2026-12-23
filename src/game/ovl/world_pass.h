// What the world passes' ports share (world_shrub.cpp, world_tfrag.cpp): the address halves of a lui / addiu pair, a call
// of a function's copy with its return address, and the passes' packet part (rac1-native's world_pass_packets).
#ifndef RAC2_GAME_WORLD_PASS_H
#define RAC2_GAME_WORLD_PASS_H

#include "game/image_table.h"

#include <runtime/recomp/rc_ops.h>

#include <cstdint>

namespace rac2::game::world {

using rc::Ctx;

// the halves a lui / addiu pair builds an address from
inline uint32_t hi(uint32_t a) { return (a + 0x8000u) & 0xffff0000u; }
inline int32_t lo(uint32_t a) { return static_cast<int16_t>(a & 0xffffu); }

// a call of the function's copy: its return address at `ret` from the copy's start
struct Fn {
    Ctx& c;
    uint32_t start;
    void call(uint32_t ret, uint32_t fn) const {
        c.set32(31, static_cast<int32_t>(start + ret));
        rc::call(c, fn);
    }
    void set(int r, uint32_t v) const { c.set32(r, static_cast<int32_t>(v)); }
};

// (host) The pass whose chain starts at `start` left out of the picture, the engine draws what is in it: its first tag a NEXT to the
// packet cursor. What it wrote stays, the lighting may write in it
inline void pass_skipped(const ImageTable::Globals& G, uint32_t start) {
    rc::wr<uint32_t>(start + 0x0, 0x20000000u);
    rc::wr<uint32_t>(start + 0x4, rc::rd<uint32_t>(G.packet_cursor));
    rc::wr<uint32_t>(start + 0x8, 0);
    rc::wr<uint32_t>(start + 0xc, 0);
}

// The packet part of a world pass (rac1's world_pass_packets; the shrubs' L1 0x350ba0, the tfrags' 0x35f388): the tag
// reserved at the pass's start (`chain`) made a NEXT to the packet cursor; `textures` (the tfrags' visible textures'
// flags, then the textures' upload packets: the first free GS word in a0, the next out in v0) and a REF of the fixed GS
// packet; the frame's highest offset kept at `tex_max` (the message `msg` past 0x400000); the pass's end tag, and the tag
// at the cursor of the start a NEXT to it. `ret`: the return addresses of the REF and of the message's call (the
// textures' own are textures'). As the original, with its frame (0x20 bytes: s0..s2, ra) and the registers it leaves.
template <class Textures>
void pass_packets(Ctx& c, const ImageTable& t, const Fn& f, uint32_t chain_at, uint32_t tex_max, uint32_t msg, uint32_t ret_ref,
                  uint32_t ret_msg, Textures textures) {
    using rc::rd;
    using rc::wr;
    const ImageTable::Globals& G = t.g;
    const uint64_t ra = c.gpr[31].lo, s0 = c.gpr[16].lo, s1 = c.gpr[17].lo, s2 = c.gpr[18].lo;
    const uint32_t sp = c.r32(29) - 0x20;
    c.set32(29, static_cast<int32_t>(sp));
    wr<uint64_t>(sp + 0x0, s0), wr<uint64_t>(sp + 0x8, s1), wr<uint64_t>(sp + 0x10, s2), wr<uint64_t>(sp + 0x18, ra);
    const uint32_t next = 0x20000000u;  // (a DMA tag: NEXT)
    const uint32_t start = rd<uint32_t>(G.packet_cursor);
    wr<uint32_t>(G.packet_cursor, start + 0x10);
    const uint32_t chain = rd<uint32_t>(chain_at);
    wr<uint32_t>(chain + 0x0, next);
    wr<uint32_t>(chain + 0x4, start + 0x10);
    wr<uint32_t>(chain + 0x8, 0);
    wr<uint32_t>(chain + 0xc, 0);
    c.set32(17, static_cast<int32_t>(start));
    c.set32(18, static_cast<int32_t>(next));
    f.set(1, hi(G.packet_cursor)), f.set(2, chain), f.set(3, chain), f.set(4, chain);
    textures();
    const int32_t used = static_cast<int32_t>(c.r32(2));
    c.set32(16, used);
    f.call(ret_ref, t.f.packet_ref_1c2f00);
    f.set(2, 0x400000 < used ? 1 : 0);
    f.set(4, hi(msg));
    if (0x400000 < used) {
        f.set(4, msg);
        f.call(ret_msg, t.f.debug_printf);
    }
    const int32_t max = static_cast<int32_t>(rd<uint32_t>(tex_max));
    f.set(2, max < used ? 1 : 0);
    if (max < used) wr<uint32_t>(tex_max, static_cast<uint32_t>(used));
    const uint32_t end = rd<uint32_t>(G.packet_cursor);
    wr<uint32_t>(end + 0x0, next);
    wr<uint32_t>(end + 0x4, rd<uint32_t>(chain_at) + 0x10);
    wr<uint32_t>(end + 0x8, 0);
    wr<uint32_t>(end + 0xc, 0);
    wr<uint32_t>(G.packet_cursor, end + 0x10);
    wr<uint32_t>(start + 0x0, next);
    wr<uint32_t>(start + 0xc, 0);
    wr<uint32_t>(start + 0x4, end + 0x10);
    wr<uint32_t>(start + 0x8, 0);
    // (the registers as the original leaves them)
    f.set(1, hi(G.packet_cursor)), f.set(2, end + 0x10), f.set(3, end), f.set(4, end);
    c.gpr[16].lo = s0, c.gpr[17].lo = s1, c.gpr[18].lo = s2, c.gpr[31].lo = ra;
    c.set32(29, static_cast<int32_t>(sp + 0x20));
}

}  // namespace rac2::game::world

#endif
