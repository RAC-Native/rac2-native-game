// See vu1_mrp.h.
#include "game/render/vu1_mrp.h"

#include <runtime/vu/vu1.h>

#include <cstdio>
#include <cstring>

namespace rac2::game::vu1mrp {

namespace {
// a GIF tag's quadwords after it (PACKED: nloop * nreg, REGLIST: half that, IMAGE: nloop) and whether it is a vertex tag (PACKED,
// ST RGBAQ XYZF2)
inline void tag_of(const uint8_t* q, uint64_t& lo, uint32_t& body, bool& vtx) {
    uint64_t hi;
    std::memcpy(&lo, q, 8);
    std::memcpy(&hi, q + 8, 8);
    const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg = ((lo >> 60) & 15) != 0 ? (lo >> 60) & 15 : 16;
    body = flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop;
    vtx = flg == 0 && nreg == 3 && (hi & 0xfff) == 0x412;
}
}  // namespace

ClassKey class_key(const VUState& s, uint32_t v0, uint32_t nq, uint32_t out) {
    // (four mixes side by side, a quadword's low and high words each in two: the one mix word after word was a chain of
    // dependent multiplies, a tenth of the VU1 stage with the ties' classes changing every few instances)
    uint64_t a0 = 0x243f6a8885a308d3ull ^ out, a1 = 0xa4093822299f31d0ull, b0 = 0x13198a2e03707344ull + nq, b1 = 0x082efa98ec4e6c89ull;
    auto mix = [&](const uint8_t* q) {
        uint64_t w[2];
        std::memcpy(w, q, 16);
        a0 = (a0 ^ w[0]) * 0x9e3779b97f4a7c15ull;
        a1 = (a1 ^ w[1]) * 0x9e3779b97f4a7c15ull;
        b0 = (b0 + w[0]) * 0xc2b2ae3d27d4eb4full;
        b1 = (b1 + w[1]) * 0xc2b2ae3d27d4eb4full;
        a0 ^= a0 >> 29;
        a1 ^= a1 >> 29;
        b0 = (b0 << 27) | (b0 >> 37);
        b1 = (b1 << 27) | (b1 >> 37);
    };
    for (uint32_t q = 0; q < nq; ++q) mix(&s.mem[((v0 + q) & 0x3ff) * 16]);
    for (uint32_t q = 0, guard = 0; q < 0x400 && guard < 256; ++guard) {
        const uint8_t* t = &s.mem[((out + q) & 0x3ff) * 16];
        mix(t);
        uint64_t lo;
        uint32_t body;
        bool vtx;
        tag_of(t, lo, body, vtx);
        if (!vtx)
            for (uint32_t k = 1; k <= body; ++k) mix(&s.mem[((out + q + k) & 0x3ff) * 16]);
        q += 1 + body;
        if (((lo >> 15) & 1) != 0) break;
    }
    uint64_t a = (a0 ^ ((a1 << 31) | (a1 >> 33))) * 0x9e3779b97f4a7c15ull, b = (b0 + ((b1 << 17) | (b1 >> 47))) * 0xc2b2ae3d27d4eb4full;
    a ^= a >> 29;
    b ^= b >> 31;
    return {a | 1, b};  // (never all zeros: ClassTable's empty entry)
}

const mrp::TieTemplate* template_from(const VUState& s, std::vector<mrp::TieVertex>&& verts, const std::vector<std::pair<int32_t, int32_t>>& slots,
                                      uint32_t out) {
    mrp::TieTemplate t;
    t.verts = std::move(verts);
    const uint32_t qwc = vu1::gif_packet_qwc(s, out);
    t.skel.resize(static_cast<size_t>(qwc) * 16);
    for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&t.skel[q * 16], &s.mem[((out + q) & 0x3ff) * 16], 16);
    t.slot.assign(qwc, -1);
    for (size_t i = 0; i < slots.size(); ++i)
        for (const int32_t a : {slots[i].first, slots[i].second}) {
            if (a < 0) continue;
            if (static_cast<uint32_t>(a) + 3 > qwc) return nullptr;
            for (int k = 0; k < 3; ++k) t.slot[static_cast<size_t>(a + k)] = static_cast<int32_t>(i * 3 + static_cast<size_t>(k));
        }
    // the packet's tags: the vertex tags' data all slots, nothing else a slot
    for (uint32_t q = 0; q < qwc;) {
        if (t.slot[q] >= 0) return nullptr;
        uint64_t lo;
        uint32_t body;
        bool vtx;
        tag_of(&t.skel[q * 16], lo, body, vtx);
        for (uint32_t k = q + 1; k < q + 1 + body && k < qwc; ++k)
            if ((t.slot[k] >= 0) != vtx) return nullptr;
        q += 1 + body;
    }
    for (uint32_t q = 0; q < qwc; ++q)
        if (t.slot[q] >= 0) std::memset(&t.skel[q * 16], 0, 16);
    return mrp::tie_intern(std::move(t));
}

void check_packet(const VUState& s, uint32_t addr, const mrp::TieInstance& in, const char* what) {
    static long checks = 0, bad = 0, none = 0;  // (one VU1 thread)
    ++checks;
    if (in.t == nullptr) {
        ++none;
    } else {
        const size_t n = in.t->skel.size();
        thread_local std::vector<uint8_t> x;
        x.resize(n);
        mrp::tie_expand(in, x.data());
        bool same = true;
        for (size_t q = 0; q < n / 16 && same; ++q) {
            const uint8_t* m = &s.mem[((addr + q) & 0x3ff) * 16];
            const size_t len = in.t->slot[q] >= 0 && in.t->slot[q] % 3 == 0 ? 12 : 16;  // (ST's w: the GS does not read it)
            same = std::memcmp(m, &x[q * 16], len) == 0;
            if (!same && bad < 10) {
                const uint32_t* a = reinterpret_cast<const uint32_t*>(m);
                const uint32_t* b = reinterpret_cast<const uint32_t*>(&x[q * 16]);
                std::fprintf(stderr, "[%s] packet differs at qw %zu (slot %d): vu %08x %08x %08x %08x template %08x %08x %08x %08x\n", what, q, in.t->slot[q],
                             a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
            }
        }
        if (!same) ++bad;
    }
    if ((checks & (checks - 1)) == 0)
        std::fprintf(stderr, "[%s] %ld instances checked, %ld different, %ld without a template\n", what, checks, bad, none);
}

}  // namespace rac2::game::vu1mrp
