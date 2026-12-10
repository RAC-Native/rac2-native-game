// The collision tests rewritten as C++ on four lanes (docs/native-update.md, "Second round"): RC2's hand-written VU0 macro
// code (rac1-native's segment_collide_v 0x1efc70 in its ovl/ovl_1e_1f.cpp the map; RC2's moby fields, its vertical capsules
// and its hit records differ), every image's copy through the images' table.
//
// They leave EE memory, the scratchpad and the scratchpad's DMA (the level's chunks fetched double-buffered, the same
// registers written in the same order) as the original does, and VU0's registers it keeps across calls (vf24 .. vf31: the
// contact registers the next test may store from) as the original leaves them; the other VU0 registers and the flags are its
// scratch. The arithmetic is VU0's, lane by lane (vu_lanes.h): the numbers are the original's, bit for bit.
#include "game/image_table.h"
#include "game/ports.h"
#include "game/ovl/update.h"
#include "game/vu_lanes.h"

#include <runtime/recomp/rc_runtime.h>

#include <cstdint>

namespace rac2::game {

namespace {

using namespace vl;
using rc::rd;
using rc::wr;

constexpr uint32_t kTOSPR = 0x1000d400u;  // DMA channel 9 (toSPR): CHCR, MADR +0x10, QWC +0x20, SADR +0x80
constexpr uint32_t ONE = 0x3f800000u;

// (coll_tree_walk, L1 0x2d3be0) the level collision tree's cell: three levels of (u16 first, u16 count, entries); 0 outside
// or for an empty cell
uint32_t tree_cell(uint32_t tree, int32_t x, int32_t y, int32_t z) {
    int32_t i = z - static_cast<int32_t>(rd<uint16_t>(tree));
    if (i < 0 || static_cast<int32_t>(rd<uint16_t>(tree + 2)) - i <= 0) return 0;
    const uint32_t zl = static_cast<uint32_t>(rd<uint16_t>(tree + 4 + static_cast<uint32_t>(i) * 2)) << 2;
    if (zl == 0) return 0;
    const uint32_t yn = zl + tree;
    i = y - static_cast<int32_t>(rd<uint16_t>(yn));
    if (i < 0 || static_cast<int32_t>(rd<uint16_t>(yn + 2)) - i <= 0) return 0;
    const uint32_t yl = rd<uint32_t>(yn + 4 + static_cast<uint32_t>(i) * 4);
    if (yl == 0) return 0;
    const uint32_t xn = yl + tree;
    i = x - static_cast<int32_t>(rd<uint16_t>(xn));
    if (i < 0 || static_cast<int32_t>(rd<uint16_t>(xn + 2)) - i <= 0) return 0;
    return rd<uint32_t>(xn + 4 + static_cast<uint32_t>(i) * 4);
}
// a chunk (the tree cell's word: qwc in the low byte, the offset from the tree above) to the scratchpad at `to`
void spr_fetch(uint32_t chunk, uint32_t tree, uint32_t to) {
    wr<uint32_t>(kTOSPR + 0x20, chunk & 0xff);
    wr<uint32_t>(kTOSPR + 0x80, to);
    wr<uint32_t>(kTOSPR + 0x10, (chunk >> 8) + tree);
    wr<uint32_t>(kTOSPR, 0x100);
}
void spr_wait() {
    while ((rd<uint32_t>(kTOSPR) & 0x100u) != 0) {
    }
}
int16_t h16(int32_t v) { return static_cast<int16_t>(static_cast<uint16_t>(v)); }
uint8_t spr8(uint32_t a) { return *spr_ptr(a); }
// a word's float as the x lane
I4 xs(uint32_t u) { return splat(u); }
uint32_t x_of(I4 v) { return lane<0>(v); }
bool neg(I4 v) { return (lane<0>(v) & 0x80000000u) != 0; }
// a lane's word as the 64-bit test the code makes after DSLL32: > 0 (positive and not +0) / <= 0
bool pos(I4 v) { return static_cast<int32_t>(lane<0>(v)) > 0; }

// The registers the segment test keeps across its parts (VU0's, as locals)
struct Seg {
    uint32_t flags = 0;
    I4 seg{}, ps{}, pe{};  // vf13, vf30, vf31
    I4 best{};             // vf24 (x)
    I4 v25{}, v26{}, v27{}, v28{}, v29{};
    uint32_t s5 = 0, s6 = 0;
    uint32_t v3w = 0;      // vf3.w: the original leaves it (vec3_cross, L1 0x2e3460, stores vf3 whole after it)
};

// The triangles [tri, tend) (index triples and a flags byte, the vertices at SPR + 0x2000 with their outcodes) against the
// segment a -> b (relative to org): the nearest crossing (front faces unless flags & 0x10) kept
void tri_scan(Seg& g, uint32_t tri, uint32_t tend, I4 a, I4 b, I4 org, uint32_t obj) {
    const I4 zero = _mm_setzero_si128();
    const I4 one = splat(ONE);
    for (; tri != tend;) {
        const uint32_t w = rd<uint32_t>(tri);
        const uint32_t p0 = SPR + 0x2000 + (w & 0xff) * 16, p1 = SPR + 0x2000 + ((w >> 8) & 0xff) * 16,
                       p2 = SPR + 0x2000 + ((w >> 16) & 0xff) * 16;
        const uint32_t tf = w >> 24;
        tri += 4;
        if ((spr32(p0 + 0xc) & spr32(p1 + 0xc) & spr32(p2 + 0xc)) != 0) continue;
        g.v3w = spr32(p2 + 0xc);
        if ((g.flags & 0x80 & tf) != 0) continue;
        const I4 v1 = ldq(p0);
        const I4 e2 = sub(ldq(p1), v1), e3 = sub(ldq(p2), v1);
        if ((g.flags & 0x20) != 0 && (((g.flags >> 8) ^ tf) & 0x1f) == 0) continue;
        const I4 n = cross(e3, e2);
        const I4 sn = sum3_x(mul(g.seg, n));
        const I4 ds = sum3_x(mul(sub(v1, a), n)), de = sum3_x(mul(sub(v1, b), n));
        const I4 q = div_q(x_of(ds), x_of(sn));
        if ((g.flags & 0x10) == 0 && (!neg(ds) || !pos(de))) continue;
        if (((x_of(ds) ^ x_of(de)) & 0x80000000u) == 0) continue;
        const I4 hp = madd(mul(sub(a, v1), one), g.seg, q);
        const I4 wv1 = add(v1, org);
        const I4 s7 = sum3_x(mul(cross(hp, e2), n)), s8 = sum3_x(mul(cross(e3, hp), n));
        const I4 s9 = sum3_x(mul(cross(sub(hp, e2), sub(e3, e2)), n));
        const I4 gain = sub(g.best, q);
        if (neg(s7) || neg(s8) || neg(s9) || !pos(gain)) continue;
        g.s6 = tf + 0x1000;
        g.s5 = obj;
        g.best = lanes<1>(g.best, add(zero, q));
        g.v25 = lanes<7>(g.v25, add(hp, wv1));
        g.v26 = lanes<7>(g.v26, add(n, zero));
        g.v27 = lanes<7>(g.v27, add(zero, wv1));
        g.v28 = lanes<7>(g.v28, add(e2, wv1));
        g.v29 = lanes<7>(g.v29, add(e3, wv1));
    }
}

// the rotation rows times v (xyz): R0 * v.x + R1 * v.y + R2 * v.z
I4 rot(I4 R0, I4 R1, I4 R2, I4 v) { return madd(madd(mul(R0, bc<0>(v)), R1, bc<1>(v)), R2, bc<2>(v)); }
// x + y, then + 1 * z, as the x lane
I4 dot3(I4 a, I4 b) { return sum3_x(mul(a, b)); }
I4 clamp01(I4 t) { return vmin(vmax(t, _mm_setzero_si128()), splat(ONE)); }

}  // namespace

// The segment test (rac1's segment_collide_v): the segment from a0 to a1 (units, inside [0, 1024)) against the level's
// collision (its 4-unit cells along the segment, their chunks fetched double-buffered from coll_out's tree) and the mobys'
// (their grid cells along it: bounding sphere, triangles, primitives), flags a2, the moby a3 left out; the nearest hit to
// coll_out (+0x18 the moby or the tree, +0x1c 0x1000 | the triangle's flags or minus the primitive record, +0x20 the point,
// +0x40 the normal, +0x50.. the triangle) and 1, else 0. A moby hit flagged 0x4000 with a record t0 gets a hit record (coll_hits).
// orig: L1:0x002d3c80
void segment_collide_v(Ctx& c) {
    const ImageTable& t = image_row("segment_collide_v");
    const ImageTable::Globals& G = t.g;
    const uint32_t OUTB = G.coll_out, GRID = G.coll_grid;
    // (the saved registers come back with their upper halves 0: pcpyld / pcpyud)
    uint64_t saved[9];
    for (int k = 0; k < 8; ++k) saved[k] = c.gpr[16 + k].lo;
    saved[8] = c.gpr[31].lo;
    VUState& vu = rc::vu0_sync();
    const I4 zero = _mm_setzero_si128();
    const I4 one = splat(ONE);
    Seg g;
    g.flags = c.r32(6);
    const uint32_t ignore = c.r32(7), recp = c.r32(8);
    g.best = ldv(vu.vf[24]);
    g.v25 = ldv(vu.vf[25]);
    g.v26 = ldv(vu.vf[26]);
    g.v27 = ldv(vu.vf[27]);
    g.v28 = lanes<7>(zero, ldq(c.r32(4)));
    g.v29 = lanes<7>(zero, ldq(c.r32(5)));
    g.v3w = vu.vf[3].u[3];
    const I4 k1024 = splat(0x44800000u);
    const I4 mn = vmin(g.v28, g.v29), mx = vmax(g.v28, g.v29);
    g.ps = mul(g.v28, k1024);
    g.pe = mul(g.v29, k1024);
    auto finish = [&](int32_t ret) {
        stv(vu.vf[24], g.best);
        stv(vu.vf[25], g.v25);
        stv(vu.vf[26], g.v26);
        stv(vu.vf[27], g.v27);
        stv(vu.vf[28], g.v28);
        stv(vu.vf[29], g.v29);
        stv(vu.vf[30], g.ps);
        stv(vu.vf[31], g.pe);
        vu.vf[3].u[3] = g.v3w;
        for (int k = 0; k < 8; ++k) c.gpr[16 + k] = u128{saved[k], 0};
        c.gpr[31] = u128{saved[8], 0};
        c.set32(2, ret);
    };
    const int32_t q0 = rd<int32_t>(OUTB + 0x10);
    if (q0 < 0) return finish(0);
    const uint32_t query = static_cast<uint32_t>(q0 + 1);
    wr<uint32_t>(OUTB + 0x10, query);
    g.v28 = ftoi0(g.ps);
    if (signs3(sub(mn, zero)) != 0) return finish(0);
    const uint32_t tree = rd<uint32_t>(OUTB);
    g.v29 = ftoi0(g.pe);
    if (signs3(sub(mx, k1024)) != 7) return finish(0);
    g.seg = sub(g.pe, g.ps);
    alignas(16) int32_t is[4], ie[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(is), g.v28);
    _mm_store_si128(reinterpret_cast<__m128i*>(ie), g.v29);
    const uint32_t c0[3] = {static_cast<uint32_t>(is[0]) >> 12, static_cast<uint32_t>(is[1]) >> 12, static_cast<uint32_t>(is[2]) >> 12};
    const uint32_t c1[3] = {static_cast<uint32_t>(ie[0]) >> 12, static_cast<uint32_t>(ie[1]) >> 12, static_cast<uint32_t>(ie[2]) >> 12};
    uint32_t cellw = (c0[0] & 0xff) | (c0[1] & 0xff) << 8 | (c0[2] & 0xff) << 16;
    spr32(SPR + 0x3800, 0);
    spr32(SPR + 0x3804, cellw);
    if ((g.flags & 1) == 0) {
        const uint32_t chunk = tree_cell(tree, static_cast<int32_t>(c0[0] & 0xffff), static_cast<int32_t>(c0[1]), static_cast<int32_t>(c0[2]));
        spr32(SPR, 0);
        spr32(SPR + 4, 0);
        if (chunk != 0) spr_fetch(chunk, tree, 0);
    }
    uint32_t list = SPR + 0x3800;
    if ((c0[0] & 0xffff) != (c1[0] & 0xffff) || (c0[1] & 0xffff) != (c1[1] & 0xffff) || (c0[2] & 0xffff) != (c1[2] & 0xffff)) {
        // the cell boundaries passed on each axis: their t, clamped to [0, 1], at SPR + 0x3000 / 0x3200 / 0x3400
        int32_t total = 0;
        I4 sv = g.seg, st = g.ps;
        for (uint32_t ax = 0; ax < 3; ++ax) {
            const I4 q = div_q(ONE, x_of(sv));
            int32_t a = static_cast<int32_t>(c0[ax]), b = static_cast<int32_t>(c1[ax]), d = 1;
            if (b - a < 0) {
                ++a;
                ++b;
                d = -1;
            }
            uint32_t out = SPR + 0x3000 + ax * 0x200;
            while (a != b) {
                a += d;
                const I4 tt = mul(sub(itof0(splat(static_cast<uint32_t>(a) << 12)), st), q);
                ++total;
                int32_t tb = static_cast<int32_t>(x_of(tt));
                tb = tb < 0x3f800000 ? tb : 0x3f800000;
                tb = tb > 0 ? tb : 0;
                spr32(out, static_cast<uint32_t>(tb));
                out += 4;
            }
            spr32(out, 0x50000000u);
            *spr_ptr(SPR + 0x3ffc + ax) = static_cast<uint8_t>(d);
            sv = mr32(sv);
            st = mr32(st);
        }
        // (vf3 takes $a1 whole for each crossing (qmtc2), $a1 then back from it clamped by pminw $a2 / pmaxw 0: vf3.w is the upper
        // word of $a1's upper half as the call found it, clamped from the second crossing on)
        if (total != 0) {
            const int32_t a1w = static_cast<int32_t>(c.gpr[5].hi >> 32), a2w = static_cast<int32_t>(c.gpr[6].hi >> 32);
            const int32_t mn3 = a1w < a2w ? a1w : a2w;
            g.v3w = total == 1 ? static_cast<uint32_t>(a1w) : static_cast<uint32_t>(mn3 > 0 ? mn3 : 0);
        }
        // merged, nearest first: each step moves the packed cell along its axis
        const uint32_t dx = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(spr8(SPR + 0x3ffc))));
        const uint32_t dy = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(spr8(SPR + 0x3ffd)))) << 8;
        const uint32_t dz = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(spr8(SPR + 0x3ffe)))) << 16;
        uint32_t px = SPR + 0x3000, py = SPR + 0x3200, pz = SPR + 0x3400;
        for (; total > 0; --total) {
            const int32_t tx = static_cast<int32_t>(spr32(px)), ty = static_cast<int32_t>(spr32(py)), tz = static_cast<int32_t>(spr32(pz));
            list += 8;
            if (ty - tx < 0) {
                if (tz - ty < 0) {
                    spr32(list, static_cast<uint32_t>(tz));
                    cellw += dz;
                    pz += 4;
                } else {
                    spr32(list, static_cast<uint32_t>(ty));
                    cellw += dy;
                    py += 4;
                }
            } else if (tz - tx < 0) {
                spr32(list, static_cast<uint32_t>(tz));
                cellw += dz;
                pz += 4;
            } else {
                spr32(list, static_cast<uint32_t>(tx));
                cellw += dx;
                px += 4;
            }
            spr32(list + 4, cellw);
        }
    } else {
        // one cell: nothing to do when the end points coincide
        const uint32_t d0 = static_cast<uint32_t>(is[0] - ie[0]), d1 = static_cast<uint32_t>(is[1] - ie[1]),
                       d2 = static_cast<uint32_t>(is[2] - ie[2]);
        if ((d0 | d1) == 0 && (d1 | d2) == 0) {
            spr_wait();
            return finish(0);
        }
    }
    g.best = lanes<1>(g.best, one);
    spr32(list + 8, ONE);
    spr32(list + 12, 0);
    if ((g.flags & 1) == 0) {
        uint32_t buf = SPR + 0x1000;
        for (uint32_t e = SPR + 0x3800;; e += 8) {
            const uint32_t tq = spr32(e), tn = spr32(e + 8), cw = spr32(e + 4);
            if (tq == ONE) break;
            if (g.s6 != 0 &&
                !(static_cast<int64_t>(static_cast<uint64_t>(x_of(g.best)) << 32) - static_cast<int64_t>(static_cast<uint64_t>(tq) << 32) > 0)) {
                spr_wait();
                break;
            }
            const uint32_t ncw = spr32(e + 0xc);
            buf ^= 0x1000;
            spr_wait();
            if (tn != ONE) {
                const uint32_t chunk = tree_cell(tree, static_cast<int32_t>(ncw & 0xff), static_cast<int32_t>((ncw >> 8) & 0xff), static_cast<int32_t>(ncw >> 16));
                const uint32_t other = buf ^ 0x1000;
                spr32(other, 0);
                spr32(other + 4, 0);
                if (chunk != 0) spr_fetch(chunk, tree, other);
            }
            const uint32_t nv = spr8(buf + 2);
            const I4 pin = madd(mul(g.seg, xs(tq)), g.ps, one);
            if (nv == 0) continue;
            const I4 pout = madd(mul(g.seg, xs(tn)), g.ps, one);
            alignas(16) int32_t ri[4], ro[4];
            _mm_store_si128(reinterpret_cast<__m128i*>(ri), ftoi0(pin));
            _mm_store_si128(reinterpret_cast<__m128i*>(ro), ftoi0(pout));
            const int32_t ci[3] = {static_cast<int32_t>(((cw & 0xff) << 12) + 0x800), static_cast<int32_t>((((cw >> 8) & 0xff) << 12) + 0x800),
                                   static_cast<int32_t>((((cw >> 16) & 0xff) << 12) + 0x800)};
            const I4 org = itof0(quad(static_cast<uint32_t>(ci[0]), static_cast<uint32_t>(ci[1]), static_cast<uint32_t>(ci[2]), 0));
            int16_t blo[3], bhi[3];
            for (uint32_t k = 0; k < 3; ++k) {
                const int32_t r0 = ri[k] - ci[k], r1 = ro[k] - ci[k];
                blo[k] = h16((r0 < r1 ? r0 : r1) - 1);
                bhi[k] = h16((r0 > r1 ? r0 : r1) + 1);
            }
            const I4 a = sub(g.ps, org), b = sub(g.pe, org);
            // the vertices (10 / 10 / 12 bits) as floats with their outcodes (bit 0 below, bit 1 above, a byte per axis)
            uint32_t src = buf + 4, dst = SPR + 0x1fe0;
            for (int32_t left = static_cast<int32_t>(nv); left > 0; left -= 2) {
                dst += 0x20;
                for (uint32_t hh = 0; hh < 2; ++hh, src += 4) {
                    const uint32_t pv = spr32(src);
                    const int16_t v[3] = {h16(static_cast<int32_t>((pv & 0x3ff) << 6)), h16(static_cast<int32_t>(((pv >> 10) & 0x3ff) << 6)),
                                          h16(static_cast<int32_t>((pv >> 20) << 4))};
                    uint32_t oc = 0;
                    for (uint32_t k = 0; k < 3; ++k) {
                        if ((static_cast<uint16_t>(v[k] - blo[k]) & 0x8000u) != 0) oc |= 1u << (k * 8);
                        if ((static_cast<uint16_t>(bhi[k] - v[k]) & 0x8000u) != 0) oc |= 2u << (k * 8);
                    }
                    stq(dst + hh * 0x10, lanes<7>(splat(oc), itof0(quad(static_cast<uint32_t>(v[0]), static_cast<uint32_t>(v[1]), static_cast<uint32_t>(v[2]), 0))));
                }
            }
            const uint32_t t0 = buf + 4 + nv * 4;
            const uint32_t tend = t0 + static_cast<uint32_t>(spr8(buf)) * 4;
            tri_scan(g, t0, tend, a, b, org, tree);
            const uint32_t nq = spr8(buf + 3);
            if (nq == 0) continue;
            // the quads: their second triangles (the third index from the bytes after the triangles)
            for (uint32_t i = 0; i < nq; ++i) {
                const uint32_t tt = t0 + i * 4;
                const uint8_t c2 = spr8(tt + 2), x = spr8(tend + i);
                *spr_ptr(tt + 1) = c2;
                *spr_ptr(tt + 2) = x;
            }
            tri_scan(g, t0, t0 + nq * 4, a, b, org, tree);
        }
    }
    // the mobys: the grid cells (16 units) along the segment, from the cells' list
    g.s5 = 0;
    const uint32_t mobys = rd<uint32_t>(G.moby_list);
    const I4 len2 = dot3(g.seg, g.seg);
    {
        auto gcell = [](uint32_t cw) { return ((cw & 0xff) >> 2) | (((cw >> 8) & 0xff) >> 2) << 16; };
        uint32_t cur = gcell(rd<uint16_t>(SPR + 0x3804));
        spr32(SPR + 0x3800, cur);
        uint32_t out = SPR + 0x3804;
        for (uint32_t e = SPR + 0x3808; spr32(e) != ONE; e += 8) {
            const uint32_t gc = gcell(rd<uint16_t>(e + 4));
            if (gc == cur) continue;
            spr32(out, gc);
            cur = gc;
            out += 4;
        }
        spr32(out, 0xffffffffu);
    }
    const I4 sdir = mul(g.seg, div_q(ONE, x_of(len2)));  // vf21
    uint32_t s0 = SPR;  // the joints: the scratchpad or a cached buffer (kept from one moby to the next)
    for (uint32_t ce = SPR + 0x3800;; ce += 4) {
        const uint32_t gv = spr32(ce);
        if (static_cast<int32_t>(gv) < 0) break;
        const uint32_t cell = GRID + (gv >> 8) + ((gv & 0xffff) << 2);
        uint32_t id = (static_cast<uint32_t>(rd<uint16_t>(cell)) << 5) + GRID + 0x4000;
        const uint32_t cend = id + static_cast<uint32_t>(rd<uint8_t>(cell + 2)) * 2;
        spr32(ce, cend);
        for (; id != cend; id += 2) {
            const uint32_t m = (static_cast<uint32_t>(rd<uint16_t>(id)) << 8) + mobys;
            if (m == ignore) continue;
            // the bounding sphere near the segment (up to the best hit)
            const I4 cm = ldq(m);
            const I4 rr = mul(bc<3>(cm), bc<3>(cm));
            g.v3w = lane<0>(rr);
            const uint32_t col = rd<uint32_t>(m + 0x98);
            if ((g.flags & 9) != 0 && (rd<uint16_t>(m + 0x34) & 0x4000) == 0) continue;
            const I4 tt = vmin(vmax(dot3(sub(cm, g.ps), sdir), zero), g.best);
            const I4 np = sub(madd(add(g.ps, zero), g.seg, bc<0>(tt)), cm);
            const I4 nq = mul(np, np);
            const I4 ov = madd(madd(sub(nq, rr), one, bc<1>(nq)), one, bc<2>(nq));
            if (col == 0) continue;
            if (pos(ov)) continue;
            const int32_t prev = rd<int32_t>(m + 0xa0);
            wr<uint32_t>(m + 0xa0, query);
            if (static_cast<int64_t>(prev) == static_cast<int64_t>(static_cast<uint64_t>(query))) continue;
            const uint32_t nj = rd<uint16_t>(col + ((g.flags & 4) == 0 ? 2u : 0u));
            if (nj != 0) {
                const int32_t vb = rd<int32_t>(col + 0xc);
                if (static_cast<int32_t>((g.flags & 2) == 0 ? 1 : 0) == vb) continue;
                const uint32_t key = rd<uint32_t>(m + 0xac);
                const uint32_t ring = rd<uint32_t>(OUTB + 8);
                uint32_t buf = rd<uint32_t>(OUTB + 4);
                bool cached = false;
                for (uint32_t i = 0; i < 8; ++i, buf += 0x800) {
                    if (rd<uint32_t>(ring + i * 8) == key) {
                        cached = true;
                        break;
                    }
                }
                s0 = buf;
                if (!cached) {
                    // the joints posed into the ring's next buffer (coll_moby_test, L1 0x30b358: RC2's moby_pose_matrices)
                    const uint32_t slot = rd<uint32_t>(OUTB + 0xc);
                    const uint32_t bufs = rd<uint32_t>(OUTB + 4);
                    wr<uint32_t>(OUTB + 0xc, (slot + 1) & 7);
                    const uint32_t r = rd<uint32_t>(OUTB + 8) + slot * 8;
                    wr<uint32_t>(r, key);
                    wr<uint32_t>(r + 4, query);
                    c.set32(4, static_cast<int32_t>(m));
                    c.set64(5, nj);
                    c.set32(6, static_cast<int32_t>(bufs + (slot << 11)));
                    c.set64(7, query);
                    c.set32(24, static_cast<int32_t>(m));
                    c.set32(25, static_cast<int32_t>(ce));
                    c.set32(31, static_cast<int32_t>(t.f.segment_collide_v + 0x978));
                    rc::call(c, t.f.coll_moby_test);
                    s0 = SPR;
                }
            }
            const I4 mp = mul(ldq(m + 0x10), k1024);
            const I4 R0 = ldq(m + 0xc0), R1 = ldq(m + 0xd0), R2 = ldq(m + 0xe0);
            const I4 sc = splat(rd<uint32_t>(m + 0x2c));
            const uint32_t vbytes = rd<uint32_t>(col + 0xc);
            if (vbytes != 0 && rd<int32_t>(m + 0x9c) >= 0) {
                // the vertices posed (the scaled rows, relative to the moby), with their outcodes
                const I4 a = sub(g.ps, mp), b = sub(g.pe, mp);
                const I4 S0 = mul(R0, sc), S1 = mul(R1, sc), S2 = mul(R2, sc);
                const I4 vlo = vmin(a, b), vhi = vmax(a, b);
                const uint32_t vbase = col + rd<uint32_t>(col + 4) + 0x10;
                uint32_t dst = SPR + 0x1fe0;
                uint32_t va = vbase;
                for (int32_t left = static_cast<int32_t>(vbytes); left > 0; left -= 0x10) {
                    dst += 0x20;
                    for (uint32_t hh = 0; hh < 2; ++hh, va += 8) {
                        const I4 v = itof0(_mm_srai_epi32(_mm_unpacklo_epi16(zero, _mm_cvtsi64_si128(static_cast<long long>(rd<uint64_t>(va)))), 16));
                        const I4 w = rot(S0, S1, S2, v);
                        const uint32_t below = signs3(sub(w, vlo)), above = signs3(sub(vhi, w));
                        const uint32_t oc = (below & 1) | (above & 1) << 1 | ((below >> 1) & 1) << 8 | ((above >> 1) & 1) << 9 |
                                            ((below >> 2) & 1) << 16 | ((above >> 2) & 1) << 17;
                        stq(dst + hh * 0x10, lanes<7>(splat(oc), w));
                    }
                }
                const uint32_t t0 = vbase + vbytes;
                tri_scan(g, t0, t0 + rd<uint32_t>(col + 8), a, b, mp, m);
            }
            // the primitives
            if ((g.flags & 2) != 0 || rd<uint32_t>(col + 4) == 0) continue;
            const uint32_t want = (g.flags & 4) == 0 ? 2u : 1u;
            uint32_t mask = rd<uint32_t>(m + 0x9c);
            int32_t more = 0;
            for (uint32_t pr = col + 0x10; more >= 0; pr += 0x20) {
                const uint32_t off = mask & 1;
                mask >>= 1;
                more = rd<int16_t>(pr + 2);
                const int32_t type = rd<int8_t>(pr);
                if (off != 0 || (want & static_cast<uint32_t>(more)) == 0) continue;
                I4 pc;  // the centre (xyz) and the radius (w)
                if (type == 1) {  // a sphere
                    const I4 v = mul(ldq(pr + 0x10), sc);
                    pc = lanes<7>(v, add(rot(R0, R1, R2, v), mp));
                } else if (type == 2) {  // a sphere on a joint
                    const I4 rec = ldq(pr);
                    const I4 j = ldq(s0 + (rd<uint32_t>(pr + 4) << 4));
                    const I4 v = mul(lanes<7>(rec, add(j, ldq(pr + 0x10))), sc);
                    pc = lanes<7>(v, add(rot(R0, R1, R2, v), mp));
                } else {
                    // a capsule: base (wa), axis (ax), radius r; the nearest point of its axis to the segment's entry
                    I4 wa, ax, r;
                    if (type == 3) {  // along the moby's z, its height
                        const I4 v = mul(ldq(pr + 0x10), sc);
                        const I4 h = mul(bc<1>(ldq(pr)), sc);
                        wa = madd(rot(R0, R1, R2, v), mp, one);
                        ax = mul(R2, h);
                        r = add(zero, bc<3>(v));
                    } else {  // between two joints
                        const I4 j1 = mul(ldq(s0 + (static_cast<uint32_t>(static_cast<int32_t>(rd<int16_t>(pr + 4))) << 4)), sc);
                        const I4 j2 = mul(ldq(s0 + (static_cast<uint32_t>(static_cast<int32_t>(rd<int16_t>(pr + 6))) << 4)), sc);
                        r = add(zero, mul(bc<3>(ldq(pr)), sc));
                        const I4 w1 = rot(R0, R1, R2, j1);
                        ax = sub(rot(R0, R1, R2, j2), w1);
                        wa = add(w1, mp);
                    }
                    const I4 r2 = mul(r, r);
                    I4 ent = g.ps;
                    const I4 cr = cross(ax, g.seg);
                    const I4 crn = cross(g.seg, ax);
                    const I4 c2 = mul(cr, cr);
                    const I4 m7 = cross(g.seg, cr), m8 = cross(ax, crn);
                    if (signs3(sub(c2, one)) != 7) {
                        const I4 cc = sum3_x(c2);
                        const I4 k7 = dot3(m7, sub(g.ps, wa)), k8 = dot3(m8, sub(wa, g.ps));
                        const I4 on_ax = madd(add(wa, zero), ax, div_q(x_of(k7), x_of(cc)));
                        const I4 on_seg = madd(add(g.ps, zero), g.seg, div_q(x_of(k8), x_of(cc)));
                        const I4 al = dot3(ax, ax), sl = dot3(g.seg, g.seg);
                        const I4 dq = mul(sub(on_seg, on_ax), sub(on_seg, on_ax));
                        const I4 gap = madd(madd(add(sub(zero, r2), dq), one, bc<1>(dq)), one, bc<2>(dq));
                        if (!neg(gap)) continue;
                        const I4 ah = mul(ax, rsqrt_q(ONE, x_of(al)));
                        I4 sh = mul(g.seg, rsqrt_q(ONE, x_of(sl)));
                        I4 cs = dot3(ah, sh);
                        cs = sub(one, mul(cs, cs));
                        const I4 back = vmax(add(zero, div_q(x_of(sub(zero, gap)), x_of(cs))), zero);
                        sh = mul(sh, sqrt_q(x_of(back)));
                        ent = sub(on_seg, sh);
                        if (neg(dot3(sub(ent, g.ps), g.seg))) ent = g.ps;
                    }
                    const I4 tt = clamp01(add(zero, div_q(x_of(dot3(sub(ent, wa), ax)), x_of(dot3(ax, ax)))));
                    pc = lanes<7>(bc<0>(add(r, zero)), add(wa, mul(ax, bc<0>(tt))));
                }
                // the sphere (pc, pc.w) against the segment: its entry t
                const I4 d = sub(g.pe, g.ps), cs = sub(pc, g.ps);
                const I4 a2 = dot3(d, d), b2 = dot3(cs, d), c2 = dot3(cs, cs);
                const I4 rr2 = mul(bc<3>(pc), bc<3>(pc));
                const I4 t1 = clamp01(add(zero, div_q(x_of(b2), x_of(a2))));
                const I4 nn = sub(madd(add(g.ps, zero), d, bc<0>(t1)), pc);
                const I4 n2 = mul(nn, nn);
                const I4 ovs = madd(madd(sub(n2, rr2), one, bc<1>(n2)), one, bc<2>(n2));
                if (pos(ovs)) continue;
                const I4 bb = add(b2, b2), cc2 = sub(c2, rr2);
                const I4 disc = vmax(sub(mul(bb, bb), mul(mul(splat(0x40800000u), a2), cc2)), zero);
                const I4 nb = add(sub(zero, bb), sqrt_q(x_of(disc)));
                const I4 te = clamp01(sub(zero, div_q(x_of(nb), x_of(add(a2, a2)))));
                const I4 hit = madd(add(g.ps, zero), d, bc<0>(te));
                const I4 nrm = sub(hit, pc);
                if (!pos(sub(g.best, te))) continue;
                g.s5 = m;
                g.s6 = 0u - pr;
                g.best = lanes<1>(g.best, add(zero, te));
                g.v25 = lanes<7>(g.v25, add(zero, hit));
                g.v26 = lanes<7>(g.v26, add(zero, nrm));
            }
        }
    }
    if (g.s6 == 0) return finish(0);
    const I4 k = splat(0x3a800000u);
    g.v25 = lanes<7>(g.v25, mul(g.v25, k));
    g.v27 = lanes<7>(g.v27, mul(g.v27, k));
    g.v28 = lanes<7>(g.v28, mul(g.v28, k));
    g.v29 = lanes<7>(g.v29, mul(g.v29, k));
    stq(OUTB + 0x20, g.v25);
    stq(OUTB + 0x40, g.v26);
    stq(OUTB + 0x50, g.v27);
    stq(OUTB + 0x60, g.v28);
    stq(OUTB + 0x70, g.v29);
    wr<uint32_t>(OUTB + 0x18, g.s5);
    wr<uint32_t>(OUTB + 0x1c, g.s6);
    if (g.s5 == 0 || recp == 0 || (rd<uint16_t>(g.s5 + 0x34) & 0x4000) == 0) return finish(1);
    // the hit record (coll_hits, a ring of 64): the moby's last one kept when it is newer than the record's time
    const uint32_t HITS = G.coll_hits;
    const uint32_t next = rd<uint32_t>(OUTB + 0x14);
    const int32_t old = rd<int8_t>(g.s5 + 0xa8);
    uint32_t or_bits = 0;
    if (old >= 0) {
        const uint32_t o = HITS + static_cast<uint32_t>(old) * 64;
        if (rd<uint32_t>(o + 0x38) == g.s5) {
            const int32_t age = static_cast<int32_t>(rd<uint32_t>(o + 0x2c) - rd<uint32_t>(recp + 0x1c));
            or_bits = rd<uint32_t>(o + 0x24);
            if (age >= 0) {
                wr<uint32_t>(o + 0x24, rd<uint32_t>(recp + 0x14) | or_bits);
                return finish(1);
            }
        }
    }
    wr<uint32_t>(OUTB + 0x14, (next + 1) & 0x3f);
    wr<uint8_t>(g.s5 + 0xa8, static_cast<uint8_t>(next));
    const uint32_t r = HITS + (next << 6);
    const u128 w0 = rc::rd128(recp & ~15u), w1 = rc::rd128((recp + 0x10) & ~15u);
    const uint64_t w2 = rd<uint64_t>(recp + 0x20);
    const uint32_t w3 = rd<uint32_t>(recp + 0x14);
    stq(r, g.v25);
    rc::wr128(r + 0x10, w0);
    rc::wr128(r + 0x20, w1);
    wr<uint64_t>(r + 0x30, w2);
    wr<uint32_t>(r + 0x24, w3 | or_bits);
    wr<uint32_t>(r + 0x38, g.s5);
    const uint32_t col = rd<uint32_t>(g.s5 + 0x98);
    const int32_t at = static_cast<int32_t>(g.s6) >= 0 ? -0x20 : static_cast<int32_t>((0u - g.s6) - col);
    wr<uint32_t>(r + 0x3c, static_cast<uint32_t>(at >> 5));
    return finish(1);
}

namespace {

// The registers the sphere test keeps across its parts (VU0's, as locals; a3 and vf2.w: what the original stores of them)
struct Sph {
    uint32_t flags = 0;
    I4 p{};              // vf31: the centre (1/1024 units)
    I4 r2{};             // vf24 (x): the radius squared, shrunk to each hit's distance
    I4 v25{}, v26{}, v27{}, v28{}, v29{};
    uint32_t s5 = 0, s6 = 0;
    uint32_t a3 = 0;     // $a3's low word (the joints ring keeps it)
    uint32_t v2w = 0;    // vf2.w (stored with the pushed-out centre)
    uint32_t v3w = 0;    // vf3.w (left to vec3_cross, which stores vf3 whole)
};

// The triangles [tri, tend) (vertices at SPR + 0x2000) against the sphere: rel the centre relative to org; each hit inside the
// radius shrinks it (x 0.999). Any (mobys_in_sphere): true at the first hit, nothing kept.
template <bool Any>
bool sph_tri_scan(Sph& g, uint32_t tri, uint32_t tend, I4 rel, I4 org, uint32_t obj) {
    const I4 zero = _mm_setzero_si128();
    const I4 shrink = splat(0x3f7fdf3bu);
    for (; tri != tend;) {
        const uint32_t w = rd<uint32_t>(tri);
        const uint32_t p0 = SPR + 0x2000 + (w & 0xff) * 16, p1 = SPR + 0x2000 + ((w >> 8) & 0xff) * 16,
                       p2 = SPR + 0x2000 + ((w >> 16) & 0xff) * 16;
        const uint32_t tf = w >> 24;
        tri += 4;
        g.a3 = spr32(p1 + 0xc);
        if ((spr32(p0 + 0xc) & g.a3 & spr32(p2 + 0xc)) != 0) continue;
        g.v3w = spr32(p2 + 0xc);
        const I4 v1 = ldq(p0), w1 = ldq(p1);
        g.v2w = lane<3>(w1);
        if ((g.flags & 0x80 & tf) != 0) continue;
        const I4 e2 = sub(w1, v1), e3 = sub(ldq(p2), v1);
        const I4 rv = sub(rel, v1);
        g.a3 = ((g.flags >> 8) ^ tf) & 0x1f;
        const I4 n = cross(e3, e2);
        if ((g.flags & 0x20) != 0 && g.a3 == 0) continue;
        const I4 dn = dot3(rv, n);
        const I4 q = div_q(x_of(dn), x_of(dot3(n, n)));
        g.a3 = 0;
        if ((g.flags & 0x10) == 0 && neg(dn)) continue;
        I4 pr = madd(add(rv, zero), sub(zero, n), q);
        const I4 nq = mul(n, q);
        I4 d2 = sum3_x(mul(nq, nq));
        const I4 m7 = mul(cross(pr, e2), n), m8 = mul(cross(e3, pr), n), m9 = mul(cross(sub(pr, e2), sub(e3, e2)), n);
        const I4 s7 = sum3_y(m7);
        if (neg(sub(g.r2, d2))) continue;
        const I4 s8 = sum3_y(m8), s9 = sum3_y(m9);
        g.a3 = lane<0>(m7);
        if (neg(s7) || neg(s8) || neg(s9)) {
            // outside an edge: the nearest point of that edge (a -> b)
            I4 a, b;
            if (neg(s7)) {
                a = add(zero, zero);
                b = add(e2, zero);
            } else if (neg(s8)) {
                a = add(e3, zero);
                b = add(zero, zero);
            } else {
                a = add(e2, zero);
                b = add(e3, zero);
            }
            const I4 ab = sub(b, a);
            const I4 t = clamp01(add(zero, div_q(x_of(dot3(sub(pr, a), ab)), x_of(dot3(ab, ab)))));
            pr = madd(add(a, zero), ab, bc<0>(t));
            const I4 off = sub(pr, sub(rel, v1));
            d2 = sum3_x(mul(off, off));
            if (neg(sub(g.r2, d2))) continue;
        }
        if constexpr (Any) return true;
        const I4 wv1 = add(v1, org);
        g.s5 = obj;
        g.s6 = tf + 0x1000;
        g.r2 = lanes<1>(g.r2, mul(d2, shrink));
        g.v26 = lanes<7>(g.v26, add(n, zero));
        g.v27 = lanes<7>(g.v27, add(zero, wv1));
        g.v28 = lanes<7>(g.v28, add(e2, wv1));
        g.v29 = lanes<7>(g.v29, add(e3, wv1));
        g.v25 = lanes<7>(g.v25, add(pr, wv1));
    }
    return false;
}

// a chunk's packed vertices (10 / 10 / 12 bits) as floats at SPR + 0x2000 with their outcodes against the box [blo, bhi]
void unpack_vertices(uint32_t src, uint32_t nv, const int16_t blo[3], const int16_t bhi[3]) {
    uint32_t dst = SPR + 0x1fe0;
    for (int32_t left = static_cast<int32_t>(nv); left > 0; left -= 2) {
        dst += 0x20;
        for (uint32_t hh = 0; hh < 2; ++hh, src += 4) {
            const uint32_t pv = spr32(src);
            const int16_t v[3] = {h16(static_cast<int32_t>((pv & 0x3ff) << 6)), h16(static_cast<int32_t>(((pv >> 10) & 0x3ff) << 6)),
                                  h16(static_cast<int32_t>((pv >> 20) << 4))};
            uint32_t oc = 0;
            for (uint32_t k = 0; k < 3; ++k) {
                if ((static_cast<uint16_t>(v[k] - blo[k]) & 0x8000u) != 0) oc |= 1u << (k * 8);
                if ((static_cast<uint16_t>(bhi[k] - v[k]) & 0x8000u) != 0) oc |= 2u << (k * 8);
            }
            stq(dst + hh * 0x10, lanes<7>(splat(oc), itof0(quad(static_cast<uint32_t>(v[0]), static_cast<uint32_t>(v[1]), static_cast<uint32_t>(v[2]), 0))));
        }
    }
}

// The mobys under the sphere (sphere_collide_v's part, mobys_in_sphere's whole): the grid cells x0..x1, y0..y1 (16 units) listed
// at SPR + 0x3800; each moby once a query, its bounding sphere, its triangles (posed by its scaled rows), its primitives. Any:
// a moby touched is listed (mobys_in_sphere, at hits); else the nearest contact is kept in g (sphere_collide_v).
struct MobyWalk {
    const ImageTable* t = nullptr;
    uint32_t query = 0, ignore = 0;
    I4 r{};                    // vf30 (x): the radius, 1/1024 units
    uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    uint32_t ra = 0;           // the return address of the joints' call
    bool t8_hi = false;        // (sphere_collide_v: $t8's upper half holds coll_sphere_buf's cursor)
    uint32_t hits = 0;         // (Any) the list's cursor
};
template <bool Any>
void sph_mobys(Ctx& c, Sph& g, MobyWalk& w) {
    const ImageTable& t = *w.t;
    const uint32_t OUTB = t.g.coll_out, GRID = t.g.coll_grid;
    const I4 zero = _mm_setzero_si128();
    const I4 one = splat(ONE);
    const I4 k1024 = splat(0x44800000u);
    const I4 r = w.r;
    const uint32_t query = w.query;
    g.a3 = GRID;
    g.s5 = 0;
    const uint32_t mobys = rd<uint32_t>(t.g.moby_list);
    {
        uint32_t out = SPR + 0x3800;
        for (uint32_t y = w.y0;; ++y) {
            for (uint32_t x = w.x0;; ++x) {
                const uint32_t cell = (x << 2) + (y << 8) + GRID;
                const uint32_t start = (static_cast<uint32_t>(rd<uint16_t>(cell)) << 5) + GRID + 0x4000;
                spr32(out, start);
                spr32(out + 4, start + static_cast<uint32_t>(rd<uint8_t>(cell + 2)) * 2);
                out += 8;
                if (x == w.x1) break;
            }
            if (y == w.y1) break;
        }
        spr32(out, 0);
        spr32(out + 4, 0);
    }
    uint32_t s0 = SPR;
    for (uint32_t ce = SPR + 0x3800;; ce += 8) {
        uint32_t id = spr32(ce);
        if (id == 0) break;
        const uint32_t cend = spr32(ce + 4);
        for (; id != cend; id += 2) {
            const uint32_t m = (static_cast<uint32_t>(rd<uint16_t>(id)) << 8) + mobys;
            if (m == w.ignore) continue;
            const I4 cm = ldq(m);
            const I4 sr = add(r, bc<3>(cm));
            const I4 d = sub(cm, g.p);
            const uint32_t col = rd<uint32_t>(m + 0x98);
            const I4 d2 = mul(d, d);
            const I4 ov = madd(madd(sub(d2, mul(sr, sr)), one, bc<1>(d2)), one, bc<2>(d2));
            if (rd<uint32_t>(m + 0xa0) == query) continue;
            if (col == 0) continue;
            if (pos(ov)) continue;
            const uint32_t nj = rd<uint16_t>(col + ((g.flags & 4) == 0 ? 2u : 0u));
            const int32_t vb = rd<int32_t>(col + 0xc);
            wr<uint32_t>(m + 0xa0, query);
            if (nj != 0) {
                if (!Any && static_cast<int32_t>((g.flags & 2) == 0 ? 1 : 0) == vb) continue;
                const uint32_t key = rd<uint32_t>(m + 0xac);
                const uint32_t ring = rd<uint32_t>(OUTB + 8);
                uint32_t buf = rd<uint32_t>(OUTB + 4);
                bool cached = false;
                for (uint32_t i = 0; i < 8; ++i, buf += 0x800) {
                    if (rd<uint32_t>(ring + i * 8) == key) {
                        cached = true;
                        break;
                    }
                }
                s0 = buf;
                if (!cached) {
                    // the joints posed into the ring's next buffer (coll_moby_test, L1 0x30b358: RC2's moby_pose_matrices)
                    const uint32_t slot = rd<uint32_t>(OUTB + 0xc);
                    const uint32_t bufs = rd<uint32_t>(OUTB + 4);
                    wr<uint32_t>(OUTB + 0xc, (slot + 1) & 7);
                    const uint32_t rp = rd<uint32_t>(OUTB + 8) + slot * 8;
                    wr<uint32_t>(rp, key);
                    wr<uint32_t>(rp + 4, g.a3);
                    c.set32(4, static_cast<int32_t>(m));
                    c.set64(5, nj);
                    c.set32(6, static_cast<int32_t>(bufs + (slot << 11)));
                    c.set32(7, static_cast<int32_t>(g.a3));
                    c.set32(24, static_cast<int32_t>(m));
                    if (w.t8_hi) c.gpr[24].hi = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(t.g.coll_sphere_buf)));
                    c.set32(25, static_cast<int32_t>(ce));
                    c.set32(31, static_cast<int32_t>(w.ra));
                    rc::call(c, t.f.coll_moby_test);
                    g.a3 = c.r32(7);
                    s0 = SPR;
                }
            }
            const I4 mp = mul(ldq(m + 0x10), k1024);  // vf15
            const I4 R0 = ldq(m + 0xc0), R1 = ldq(m + 0xd0), R2 = ldq(m + 0xe0);
            const I4 sc = splat(rd<uint32_t>(m + 0x2c));
            const uint32_t vbytes = rd<uint32_t>(col + 0xc);
            if (vbytes != 0 && rd<int32_t>(m + 0x9c) >= 0) {
                const I4 rel = sub(g.p, mp);  // vf22
                const I4 S0 = mul(R0, sc), S1 = mul(R1, sc), S2 = mul(R2, sc);
                const I4 vlo = sub(rel, r), vhi = add(rel, r);
                const uint32_t vbase = col + rd<uint32_t>(col + 4) + 0x10;
                uint32_t dst = SPR + 0x1fe0;
                uint32_t va = vbase;
                for (int32_t left = static_cast<int32_t>(vbytes); left > 0; left -= 0x10) {
                    dst += 0x20;
                    for (uint32_t hh = 0; hh < 2; ++hh, va += 8) {
                        const I4 v = itof0(_mm_srai_epi32(_mm_unpacklo_epi16(zero, _mm_cvtsi64_si128(static_cast<long long>(rd<uint64_t>(va)))), 16));
                        const I4 wv = rot(S0, S1, S2, v);
                        const uint32_t below = signs3(sub(wv, vlo)), above = signs3(sub(vhi, wv));
                        const uint32_t oc = (below & 1) | (above & 1) << 1 | ((below >> 1) & 1) << 8 | ((above >> 1) & 1) << 9 |
                                            ((below >> 2) & 1) << 16 | ((above >> 2) & 1) << 17;
                        stq(dst + hh * 0x10, lanes<7>(splat(oc), wv));
                        if (hh == 0) g.a3 = (above & 1) << 1;
                    }
                }
                // (vf2: the pair after the last, read ahead)
                g.v2w = static_cast<uint32_t>(static_cast<int32_t>(rd<int16_t>(va + 8 + 6)));
                const uint32_t t0 = vbase + vbytes;
                if (sph_tri_scan<Any>(g, t0, t0 + rd<uint32_t>(col + 8), rel, mp, m)) {
                    wr<uint32_t>(w.hits, m);
                    w.hits += 4;
                    continue;
                }
            }
            // the primitives: each a sphere (posed), its nearest point to the centre
            if ((!Any && (g.flags & 2) != 0) || rd<uint32_t>(col + 4) == 0) continue;
            const uint32_t want = (g.flags & 4) == 0 ? 2u : 1u;
            uint32_t mask = rd<uint32_t>(m + 0x9c);
            int32_t more = 0;
            for (uint32_t pr = col + 0x10; more >= 0; pr += 0x20) {
                const uint32_t off = mask & 1;
                mask >>= 1;
                more = rd<int16_t>(pr + 2);
                const int32_t type = rd<int8_t>(pr);
                if (off != 0 || (want & static_cast<uint32_t>(more)) == 0) continue;
                I4 pc;  // the centre (xyz) and the radius (w)
                if (type == 1) {
                    const I4 v = mul(ldq(pr + 0x10), sc);
                    pc = lanes<7>(v, madd(rot(R0, R1, R2, v), mp, one));
                } else if (type == 2) {
                    const I4 rec = ldq(pr);
                    g.v2w = lane<3>(rec);
                    g.v3w = rd<uint32_t>(pr + 0x1c);
                    const I4 j = ldq(s0 + (rd<uint32_t>(pr + 4) << 4));
                    const I4 v = mul(lanes<7>(rec, add(j, ldq(pr + 0x10))), sc);
                    pc = lanes<7>(v, madd(rot(R0, R1, R2, v), mp, one));
                } else {
                    // a capsule (base wa, axis ax, radius in w): its axis point nearest to the centre
                    I4 wa, ax;
                    uint32_t rad;
                    if (type == 3) {  // along the moby's z, its height
                        const I4 rec = ldq(pr);
                        g.v2w = lane<3>(rec);
                        const I4 v = mul(ldq(pr + 0x10), sc);
                        wa = madd(rot(R0, R1, R2, v), mp, one);
                        ax = mul(R2, mul(bc<1>(rec), sc));
                        rad = lane<3>(v);
                    } else {  // between two joints
                        const I4 jb = ldq(s0 + (static_cast<uint32_t>(static_cast<int32_t>(rd<int16_t>(pr + 6))) << 4));
                        g.v2w = lane<3>(jb);
                        const I4 j1 = mul(ldq(s0 + (static_cast<uint32_t>(static_cast<int32_t>(rd<int16_t>(pr + 4))) << 4)), sc);
                        const I4 j2 = mul(jb, sc);
                        rad = lane<3>(mul(ldq(pr), sc));
                        wa = madd(rot(R0, R1, R2, j1), mp, one);
                        ax = sub(madd(rot(R0, R1, R2, j2), mp, one), wa);
                    }
                    g.v3w = rad;
                    const I4 tt = clamp01(add(zero, div_q(x_of(dot3(sub(g.p, wa), ax)), x_of(dot3(ax, ax)))));
                    pc = lanes<7>(splat(rad), add(wa, mul(ax, bc<0>(tt))));
                }
                // the sphere (pc, pc.w) against the query sphere: its surface point nearest to the centre
                const I4 srr = add(r, bc<3>(pc));
                const I4 dd = sub(pc, g.p);
                const I4 dsq = dot3(dd, dd);
                const I4 room = sub(mul(srr, srr), dsq);
                const I4 dist = add(zero, sqrt_q(x_of(dsq)));
                if (neg(room)) continue;
                const I4 inv = add(zero, div_q(ONE, x_of(dist)));
                const I4 reach = vmin(mul(dist, one), bc<3>(pc));
                const I4 push = mul(mul(sub(g.p, pc), bc<0>(inv)), bc<0>(reach));
                const I4 cp = add(pc, push);
                const I4 e = sub(cp, g.p);
                const I4 d2n = dot3(e, e);
                if (neg(sub(g.r2, d2n))) continue;
                if constexpr (Any) {
                    wr<uint32_t>(w.hits, m);
                    w.hits += 4;
                    break;
                }
                g.s5 = m;
                g.s6 = 0u - pr;
                g.r2 = lanes<1>(g.r2, mul(d2n, one));
                g.v25 = lanes<7>(g.v25, add(zero, cp));
                g.v26 = lanes<7>(g.v26, add(zero, push));
            }
        }
    }
}

}  // namespace

// The sphere test (rac1's sphere_collide_v): the sphere at a0, radius f12 (at most 10 units; inside [0, 1024)), against the
// level's collision (the chunks of its 4-unit cells the sphere touches, fetched double-buffered) and the mobys' (their grid
// cells under it: bounding sphere, triangles, primitives), flags a1, the moby a2 left out. The nearest contact to coll_out
// (+0x18 the moby or the tree, +0x1c 0x1000 | the triangle's flags or minus the primitive record, +0x20 the point, +0x30 the
// centre pushed out to the radius, +0x40 the normal / push, +0x50.. the triangle) and 1, else 0. With flags & 0x40 (every
// triangle touched listed in coll_sphere_buf: its stores keep registers this port does not) the instruction-for-instruction port.
// orig: L1:0x002d4ce0
void sphere_collide_v(Ctx& c) {
    if ((c.r32(5) & 0x40) != 0) return sphere_collide_v_kept(c);
    const ImageTable& t = image_row("sphere_collide_v");
    const ImageTable::Globals& G = t.g;
    const uint32_t OUTB = G.coll_out;
    uint64_t saved[9];
    for (int k = 0; k < 8; ++k) saved[k] = c.gpr[16 + k].lo;
    saved[8] = c.gpr[31].lo;
    VUState& vu = rc::vu0_sync();
    const I4 zero = _mm_setzero_si128();
    const I4 one = splat(ONE);
    const I4 k1024 = splat(0x44800000u);
    Sph g;
    g.flags = c.r32(5);
    const uint32_t ignore = c.r32(6);
    g.r2 = ldv(vu.vf[24]);
    g.v25 = ldv(vu.vf[25]);
    g.v26 = ldv(vu.vf[26]);
    g.v27 = ldv(vu.vf[27]);
    g.v28 = ldv(vu.vf[28]);
    g.v29 = ldv(vu.vf[29]);
    g.v2w = vu.vf[2].u[3];
    g.v3w = vu.vf[3].u[3];
    auto finish = [&](int32_t ret) {
        stv(vu.vf[24], g.r2);
        stv(vu.vf[25], g.v25);
        stv(vu.vf[26], g.v26);
        stv(vu.vf[27], g.v27);
        stv(vu.vf[28], g.v28);
        stv(vu.vf[29], g.v29);
        vu.vf[3].u[3] = g.v3w;
        for (int k = 0; k < 8; ++k) c.gpr[16 + k] = u128{saved[k], 0};
        c.gpr[31] = u128{saved[8], 0};
        c.set32(2, ret);
    };
    // the radius at most 10 (as integers: pminw)
    uint32_t rb;
    std::memcpy(&rb, &c.fpr[12], 4);
    const int32_t rbs = static_cast<int32_t>(rb) < 0x41200000 ? static_cast<int32_t>(rb) : 0x41200000;
    const I4 p0 = ldq(c.r32(4));
    const I4 r0 = splat(static_cast<uint32_t>(rbs));
    const I4 lo0 = sub(p0, r0), hi0 = add(p0, r0);  // vf19 / vf20 (units)
    g.p = mul(p0, k1024);
    const I4 r = mul(r0, k1024);  // vf30.x
    const int32_t q0 = rd<int32_t>(OUTB + 0x10);
    if (q0 < 0) return finish(0);
    const uint32_t query = static_cast<uint32_t>(q0 + 1);
    const I4 rr = mul(r, r);
    g.r2 = lanes<1>(g.r2, rr);
    wr<uint32_t>(OUTB + 0x10, query);
    g.v3w = 0;  // (vftoi0.xyzw vf3, vf19: its w 0)
    if (signs3(sub(lo0, zero)) != 0) return finish(0);
    const uint32_t tree = rd<uint32_t>(OUTB);
    if (rbs <= 0) return finish(0);
    if (signs3(sub(hi0, k1024)) != 7) return finish(0);
    alignas(16) int32_t ilo[4], ihi[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(ilo), ftoi0(lo0));
    _mm_store_si128(reinterpret_cast<__m128i*>(ihi), ftoi0(hi0));
    const I4 lo = mul(lo0, k1024), hi = mul(hi0, k1024);  // vf19 / vf20 (1/1024 units)
    const I4 negr2 = sub(zero, rr);                        // vf14.y
    g.r2 = lanes<1>(g.r2, mul(g.r2, splat(0x3f7fdf3bu)));
    if ((g.flags & 1) == 0) {
        // the 4-unit cells of the sphere's box: those it touches with a chunk listed at SPR + 0x3800 (centre, chunk), the
        // first fetched to SPR + 0
        const uint32_t x0 = static_cast<uint32_t>(ilo[0]) >> 2, y0 = static_cast<uint32_t>(ilo[1]) >> 2, z0 = static_cast<uint32_t>(ilo[2]) >> 2;
        const uint32_t x1 = static_cast<uint32_t>(ihi[0]) >> 2, y1 = static_cast<uint32_t>(ihi[1]) >> 2, z1 = static_cast<uint32_t>(ihi[2]) >> 2;
        spr32(SPR, 0);
        spr32(SPR + 4, 0);
        const I4 c0 = itof0(quad(x0 << 12, y0 << 12, z0 << 12, 0));
        const I4 k4096 = splat(0x45800000u), k2048 = splat(0x45000000u);
        uint32_t out = SPR + 0x3800;
        bool kicked = false;
        I4 cz = c0;
        for (uint32_t z = z0;; ++z) {
            I4 cy = lanes<2>(cz, c0);
            for (uint32_t y = y0;; ++y) {
                I4 cx = lanes<1>(cy, c0);
                for (uint32_t x = x0;; ++x) {
                    const I4 cmax = add(cx, k4096);
                    const I4 d = sub(vmin(vmax(cx, g.p), cmax), g.p);
                    const I4 d2 = mul(d, d);
                    const I4 ov = madd(madd(add(negr2, d2), one, bc<1>(d2)), one, bc<2>(d2));
                    if (neg(ov)) {
                        const uint32_t chunk = tree_cell(tree, static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(z));
                        stq(out, lanes<7>(zero, add(cx, k2048)));
                        spr32(out + 0xc, chunk);
                        if (chunk != 0) {
                            out += 0x10;
                            if (!kicked) {
                                spr_fetch(chunk, tree, 0);
                                kicked = true;
                            }
                        }
                    }
                    cx = lanes<1>(cx, add(cx, k4096));
                    if (x == x1) break;
                }
                cy = lanes<2>(cx, add(cx, bc<0>(k4096)));
                if (y == y1) break;
            }
            cz = lanes<4>(cy, add(cy, k4096));
            if (z == z1) break;
        }
        spr32(out + 0xc, 0);
        // the chunks, double-buffered
        uint32_t buf = SPR + 0x1000;
        for (uint32_t e = SPR + 0x3800;; e += 0x10) {
            const uint32_t chunk = spr32(e + 0xc), nxt = spr32(e + 0x1c);
            const I4 org = ldq(e);  // vf23: the cell's centre
            if (chunk == 0) break;
            buf ^= 0x1000;
            spr_wait();
            if (nxt != 0) {
                const uint32_t other = buf ^ 0x1000;
                spr32(other, 0);
                spr32(other + 4, 0);
                spr_fetch(nxt, tree, other);
            }
            const uint32_t nv = spr8(buf + 2);
            const I4 rel = sub(g.p, org);  // vf22
            if (nv == 0) continue;
            alignas(16) int32_t bl[4], bh[4];
            _mm_store_si128(reinterpret_cast<__m128i*>(bl), ftoi0(sub(lo, org)));
            _mm_store_si128(reinterpret_cast<__m128i*>(bh), ftoi0(sub(hi, org)));
            const int16_t blo[3] = {h16(bl[0]), h16(bl[1]), h16(bl[2])}, bhi[3] = {h16(bh[0]), h16(bh[1]), h16(bh[2])};
            unpack_vertices(buf + 4, nv, blo, bhi);
            g.v2w = 0;
            const uint32_t t0 = buf + 4 + nv * 4;
            const uint32_t tend = t0 + static_cast<uint32_t>(spr8(buf)) * 4;
            sph_tri_scan<false>(g, t0, tend, rel, org, tree);
            const uint32_t nq = spr8(buf + 3);
            if (nq == 0) continue;
            for (uint32_t i = 0; i < nq; ++i) {
                const uint32_t tt = t0 + i * 4;
                const uint8_t c2 = spr8(tt + 2), xx = spr8(tend + i);
                *spr_ptr(tt + 1) = c2;
                *spr_ptr(tt + 2) = xx;
            }
            sph_tri_scan<false>(g, t0, t0 + nq * 4, rel, org, tree);
        }
    }
    // the mobys: their grid cells (16 units) under the box
    alignas(16) int32_t ml[4], mh[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(ml), ftoi0(lo));
    _mm_store_si128(reinterpret_cast<__m128i*>(mh), ftoi0(hi));
    MobyWalk w;
    w.t = &t;
    w.query = query;
    w.ignore = ignore;
    w.r = r;
    w.x0 = static_cast<uint32_t>(ml[0]) >> 14;
    w.y0 = static_cast<uint32_t>(ml[1]) >> 14;
    w.x1 = static_cast<uint32_t>(mh[0]) >> 14;
    w.y1 = static_cast<uint32_t>(mh[1]) >> 14;
    w.ra = t.f.sphere_collide_v + 0x828;
    w.t8_hi = true;
    sph_mobys<false>(c, g, w);
    if (g.s6 == 0) return finish(0);
    const I4 q = rsqrt_q(x_of(r), x_of(g.r2));
    I4 v2 = lanes<7>(splat(g.v2w), sub(g.p, g.v25));
    const I4 k = splat(0x3a800000u);
    g.v25 = lanes<7>(g.v25, mul(g.v25, k));
    g.v27 = lanes<7>(g.v27, mul(g.v27, k));
    g.v28 = lanes<7>(g.v28, mul(g.v28, k));
    g.v29 = lanes<7>(g.v29, mul(g.v29, k));
    stq(OUTB + 0x20, g.v25);
    stq(OUTB + 0x40, g.v26);
    stq(OUTB + 0x50, g.v27);
    stq(OUTB + 0x60, g.v28);
    stq(OUTB + 0x70, g.v29);
    wr<uint32_t>(OUTB + 0x18, g.s5);
    wr<uint32_t>(OUTB + 0x1c, g.s6);
    v2 = lanes<7>(v2, add(mul(mul(v2, q), k), g.v25));
    stq(OUTB + 0x30, v2);
    return finish(1);
}

// The mobys a sphere touches (rac1's mobys_in_sphere, its moby part sphere_collide_v's): the sphere at a0, radius f12 (inside
// [0, 1024)), flags a1, the moby a2 left out: the mobys touched listed at grid_query_out (0-terminated), their count returned;
// coll_out's +0x18 the first, +0x1c 0x3f, +0x20 (0, 0, 0, 1). With a record a3, each one flagged 0x4000 gets a hit record
// (coll_hits) unless its last one is newer.
// orig: L1:0x002d68b8
void mobys_in_sphere(Ctx& c) {
    const ImageTable& t = image_row("mobys_in_sphere");
    const ImageTable::Globals& G = t.g;
    const uint32_t OUTB = G.coll_out;
    uint64_t saved[9];
    for (int k = 0; k < 8; ++k) saved[k] = c.gpr[16 + k].lo;
    saved[8] = c.gpr[31].lo;
    VUState& vu = rc::vu0_sync();
    const I4 zero = _mm_setzero_si128();
    const I4 k1024 = splat(0x44800000u);
    Sph g;
    g.flags = c.r32(5);
    const uint32_t ignore = c.r32(6), recp = c.r32(7);
    g.r2 = ldv(vu.vf[24]);
    g.v3w = vu.vf[3].u[3];
    auto finish = [&](int32_t ret) {
        stv(vu.vf[24], g.r2);
        vu.vf[3].u[3] = g.v3w;
        for (int k = 0; k < 8; ++k) c.gpr[16 + k] = u128{saved[k], 0};
        c.gpr[31] = u128{saved[8], 0};
        c.set32(2, ret);
    };
    uint32_t rb;
    std::memcpy(&rb, &c.fpr[12], 4);
    const I4 p0 = ldq(c.r32(4));
    const I4 r0 = splat(rb);
    const I4 lo0 = sub(p0, r0), hi0 = add(p0, r0);  // vf19 / vf20 (units)
    g.p = mul(p0, k1024);
    const I4 r = mul(r0, k1024);
    const int32_t q0 = rd<int32_t>(OUTB + 0x10);
    if (q0 < 0) return finish(0);
    const uint32_t query = static_cast<uint32_t>(q0 + 1);
    wr<uint32_t>(OUTB + 0x10, query);
    if (signs3(sub(lo0, zero)) != 0) return finish(0);
    if (static_cast<int32_t>(rb) <= 0) return finish(0);
    g.r2 = lanes<1>(g.r2, mul(r, r));
    if (signs3(sub(hi0, k1024)) != 7) return finish(0);
    alignas(16) int32_t ml[4], mh[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(ml), ftoi0(lo0));
    _mm_store_si128(reinterpret_cast<__m128i*>(mh), ftoi0(hi0));
    MobyWalk w;
    w.t = &t;
    w.query = query;
    w.ignore = ignore;
    w.r = r;
    w.x0 = static_cast<uint32_t>(ml[0]) >> 4;
    w.y0 = static_cast<uint32_t>(ml[1]) >> 4;
    w.x1 = static_cast<uint32_t>(mh[0]) >> 4;
    w.y1 = static_cast<uint32_t>(mh[1]) >> 4;
    w.ra = t.f.mobys_in_sphere + 0x260;
    const uint32_t HITS0 = G.grid_query_out;
    w.hits = HITS0;
    sph_mobys<true>(c, g, w);
    wr<uint32_t>(w.hits, 0);
    stq(OUTB + 0x20, quad(0, 0, 0, ONE));
    wr<uint32_t>(OUTB + 0x1c, 0x3f);
    wr<uint32_t>(OUTB + 0x18, rd<uint32_t>(HITS0));
    if (recp != 0 && w.hits != HITS0) {
        // the hit records (coll_hits, a ring of 64)
        const uint32_t HITS = G.coll_hits;
        uint32_t next = rd<uint32_t>(OUTB + 0x14);
        const u128 w0 = rc::rd128(recp & ~15u), w1 = rc::rd128((recp + 0x10) & ~15u);
        const uint64_t w2 = rd<uint64_t>(recp + 0x20);
        for (uint32_t h = HITS0; h != w.hits; h += 4) {
            const uint32_t m = rd<uint32_t>(h);
            if ((rd<uint16_t>(m + 0x34) & 0x4000) == 0) continue;
            const uint32_t bits = rd<uint32_t>(recp + 0x14);
            uint32_t or_bits = 0;
            const int32_t old = rd<int8_t>(m + 0xa8);
            if (old >= 0) {
                const uint32_t o = HITS + (static_cast<uint32_t>(old) << 6);
                if (rd<uint32_t>(o + 0x38) == m) {
                    const int32_t age = static_cast<int32_t>(rd<uint32_t>(o + 0x2c) - rd<uint32_t>(recp + 0x1c));
                    or_bits = rd<uint32_t>(o + 0x24);
                    if (age >= 0) {
                        wr<uint32_t>(o + 0x24, or_bits | rd<uint32_t>(recp + 0x14));
                        continue;
                    }
                }
            }
            const uint32_t rp = HITS + (next << 6);
            stq(rp, quad(0, 0, 0, ONE));
            wr<uint32_t>(rp + 0x3c, 0);
            rc::wr128(rp + 0x10, w0);
            rc::wr128(rp + 0x20, w1);
            wr<uint64_t>(rp + 0x30, w2);
            wr<uint32_t>(rp + 0x24, bits | or_bits);
            wr<uint32_t>(rp + 0x38, m);
            wr<uint8_t>(m + 0xa8, static_cast<uint8_t>(next));
            next = (next + 1) & 0x3f;
        }
        wr<uint32_t>(OUTB + 0x14, next);
    }
    return finish(static_cast<int32_t>((w.hits - HITS0) >> 2));
}

// The sphere against the collision mesh coll_mesh (rac1's sphere_mesh_collide 0x1f3170, in 1/64 units): the sphere at a0,
// radius f12; the chunks whose bounding spheres it reaches listed at SPR, their vertices (four halfwords) with outcodes, their
// front-facing triangles as sphere_collide_v's. The nearest contact to coll_out (+0x18 0, +0x1c 0x1000 | the triangle's flags,
// +0x20 the point, +0x30 the centre pushed out, +0x40 the normal, +0x50.. the triangle) and 1, else 0.
// orig: L1:0x002d71e0
void sphere_mesh_collide(Ctx& c) {
    const ImageTable& t = image_row("sphere_mesh_collide");
    const ImageTable::Globals& G = t.g;
    const uint32_t OUTB = G.coll_out;
    uint64_t saved[3] = {c.gpr[16].lo, c.gpr[22].lo, c.gpr[23].lo};
    VUState& vu = rc::vu0_sync();
    const I4 zero = _mm_setzero_si128();
    const I4 one = splat(ONE);
    Sph g;
    g.r2 = ldv(vu.vf[24]);
    g.v25 = ldv(vu.vf[25]);
    g.v26 = ldv(vu.vf[26]);
    g.v27 = ldv(vu.vf[27]);
    g.v28 = ldv(vu.vf[28]);
    g.v29 = ldv(vu.vf[29]);
    g.v2w = vu.vf[2].u[3];
    g.v3w = vu.vf[3].u[3];
    auto finish = [&](int32_t ret) {
        stv(vu.vf[24], g.r2);
        stv(vu.vf[25], g.v25);
        stv(vu.vf[26], g.v26);
        stv(vu.vf[27], g.v27);
        stv(vu.vf[28], g.v28);
        stv(vu.vf[29], g.v29);
        vu.vf[3].u[3] = g.v3w;
        c.gpr[16] = u128{saved[0], 0};
        c.gpr[22] = u128{saved[1], 0};
        c.gpr[23] = u128{saved[2], 0};
        c.set32(2, ret);
    };
    uint32_t mesh = rd<uint32_t>(G.coll_mesh);
    if (mesh == 0) return finish(0);
    int32_t left = rd<int32_t>(mesh);
    mesh += 0x10;
    uint32_t rb;
    std::memcpy(&rb, &c.fpr[12], 4);
    const I4 k64 = splat(0x42800000u);
    const I4 r = mul(splat(rb), k64);
    g.p = mul(ldq(c.r32(4)), k64);
    const I4 lo = sub(g.p, r), hi = add(g.p, r);
    g.r2 = lanes<1>(g.r2, mul(r, r));
    // the chunks whose bounding spheres (four halfwords: the centre, the radius) the sphere reaches
    auto chunk_sphere = [](uint32_t a) { return itof0(_mm_unpacklo_epi16(_mm_cvtsi64_si128(static_cast<long long>(rd<uint64_t>(a))), _mm_setzero_si128())); };
    uint32_t list = SPR;
    for (; left > 0; --left, mesh += 0x10) {
        const I4 cs = chunk_sphere(mesh);
        I4 sr = add(r, bc<3>(cs));
        const I4 d = sub(cs, g.p);
        sr = mul(sr, sr);
        const I4 d2 = mul(d, d);
        const I4 ov = madd(madd(sub(bc<1>(d2), sr), one, d2), one, bc<2>(d2));
        const int64_t v = static_cast<int64_t>((static_cast<uint64_t>(lane<0>(ov)) << 32) | lane<0>(d2));
        if (v > 0) continue;
        spr32(list, mesh);
        list += 4;
    }
    const uint32_t end = SPR + (list & 0xfff);
    alignas(16) int32_t bl[4], bh[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(bl), ftoi0(lo));
    _mm_store_si128(reinterpret_cast<__m128i*>(bh), ftoi0(hi));
    const uint16_t blo[3] = {static_cast<uint16_t>(bl[0]), static_cast<uint16_t>(bl[1]), static_cast<uint16_t>(bl[2])};
    const uint16_t bhi[3] = {static_cast<uint16_t>(bh[0]), static_cast<uint16_t>(bh[1]), static_cast<uint16_t>(bh[2])};
    for (uint32_t e = SPR; e != end; e += 4) {
        const uint32_t ch = spr32(e);
        // the vertices (four halfwords, two a step) with their outcodes
        uint32_t va = rd<uint32_t>(ch + 0xc);
        uint32_t dst = SPR + 0x1fe0;
        int32_t nv = rd<uint16_t>(ch + 0xa);
        do {
            dst += 0x20;
            for (uint32_t hh = 0; hh < 2; ++hh, va += 8) {
                const uint64_t q = rd<uint64_t>(va);
                const uint16_t v[3] = {static_cast<uint16_t>(q), static_cast<uint16_t>(q >> 16), static_cast<uint16_t>(q >> 32)};
                uint32_t oc = 0;
                for (uint32_t k = 0; k < 3; ++k) {
                    if ((static_cast<uint16_t>(v[k] - blo[k]) & 0x8000u) != 0) oc |= 1u << (k * 8);
                    if ((static_cast<uint16_t>(bhi[k] - v[k]) & 0x8000u) != 0) oc |= 2u << (k * 8);
                }
                stq(dst + hh * 0x10, lanes<7>(splat(oc), itof0(quad(v[0], v[1], v[2], 0))));
                if (hh == 1) g.v2w = static_cast<uint32_t>(q >> 48);
            }
            nv -= 2;
        } while (nv > 0);
        const uint32_t t0 = rd<uint32_t>(ch + 0xc) + static_cast<uint32_t>(rd<uint16_t>(ch + 0xa)) * 8;
        sph_tri_scan<false>(g, t0, t0 + static_cast<uint32_t>(rd<uint8_t>(ch + 8)) * 4, g.p, zero, 0);
    }
    if (g.s6 == 0) return finish(0);
    const I4 q = rsqrt_q(x_of(r), x_of(g.r2));
    I4 v2 = lanes<7>(splat(g.v2w), sub(g.p, g.v25));
    const I4 k = splat(0x3c800000u);
    g.v25 = lanes<7>(g.v25, mul(g.v25, k));
    g.v27 = lanes<7>(g.v27, mul(g.v27, k));
    g.v28 = lanes<7>(g.v28, mul(g.v28, k));
    g.v29 = lanes<7>(g.v29, mul(g.v29, k));
    stq(OUTB + 0x20, g.v25);
    stq(OUTB + 0x40, g.v26);
    stq(OUTB + 0x50, g.v27);
    stq(OUTB + 0x60, g.v28);
    stq(OUTB + 0x70, g.v29);
    wr<uint32_t>(OUTB + 0x18, 0);
    wr<uint32_t>(OUTB + 0x1c, g.s6);
    v2 = lanes<7>(v2, add(mul(mul(v2, q), k), g.v25));
    stq(OUTB + 0x30, v2);
    return finish(1);
}

namespace {

// The registers the capsule test keeps across its parts (VU0's, as locals; a3, vf2.w, vf3.w, vf5 and $at's top word: what
// the original stores of them or branches on)
struct Cap {
    uint32_t flags = 0;
    I4 p{};              // vf31: the capsule's bottom (1/1024 units)
    I4 v30{};            // vf30: (radius, -, height, -), 1/1024 units
    I4 r2{};             // vf24 (x): the radius squared, shrunk to each hit's distance
    I4 v25{}, v26{}, v27{}, v28{}, v29{};
    I4 v5{};             // vf5 (its y read by the mobys' test when its z is +0; its w by $at)
    uint32_t s5 = 0, s6 = 0;
    uint32_t a3 = 0;     // $a3's low word (the joints ring keeps it)
    uint32_t v2w = 0;    // vf2.w (stored with the pushed-out point)
    uint32_t v3w = 0;    // vf3.w (left to vec3_cross, which stores vf3 whole)
    uint32_t at3 = 0;    // $at's top word (vf3.w after a hit: the scale's qmtc2)
};

// (the triangle list's loop leaves $at = pextlh of 0x0700 and the word at its end, pextlb'd with 0x020202)
uint32_t at3_after(uint32_t tend) { return 0x07000000u | (tend - SPR < 0x4000u ? *spr_ptr(tend + 3) : rd<uint8_t>(tend + 3)); }

// The triangles [tri, tend) (vertices at SPR + 0x2000) against the upright capsule: rel its bottom relative to org; the
// axis point nearest the triangle's plane (where the axis crosses it, else the nearer end), its distance to the triangle
// (the plane, else the nearest edge); each hit inside the radius shrinks it (x 0.999).
void cap_tri_scan(Cap& g, uint32_t tri, uint32_t tend, I4 rel, I4 org, uint32_t obj) {
    const I4 zero = _mm_setzero_si128();
    const I4 shrink = splat(0x3f7fdf3bu);
    for (; tri != tend;) {
        const uint32_t w = rd<uint32_t>(tri);
        const uint32_t p0 = SPR + 0x2000 + (w & 0xff) * 16, p1 = SPR + 0x2000 + ((w >> 8) & 0xff) * 16,
                       p2 = SPR + 0x2000 + ((w >> 16) & 0xff) * 16;
        const uint32_t tf = w >> 24;
        tri += 4;
        g.a3 = spr32(p1 + 0xc);
        if ((spr32(p0 + 0xc) & g.a3 & spr32(p2 + 0xc)) != 0) continue;
        const I4 v1 = ldq(p0), w1 = ldq(p1), w2 = ldq(p2);
        g.v2w = lane<3>(w1);
        g.v3w = lane<3>(w2);
        if ((g.flags & 0x80 & tf) != 0) continue;
        const I4 e2 = sub(w1, v1), e3 = sub(w2, v1);
        const I4 b = sub(rel, v1);                     // vf4: the bottom
        const I4 tp = lanes<4>(b, add(b, g.v30));      // vf5: the top
        g.v5 = lanes<7>(g.v5, tp);
        g.a3 = ((g.flags >> 8) ^ tf) & 0x1f;
        const I4 n = cross(e3, e2);
        if ((g.flags & 0x20) != 0 && g.a3 == 0) continue;
        const I4 db = dot3(b, n), dt = dot3(tp, n);    // vf8.x, vf9.x
        if ((g.flags & 0x10) == 0) {
            g.a3 = x_of(dt);
            if (((x_of(db) & x_of(dt)) & 0x80000000u) != 0) continue;  // both ends behind the face
        }
        I4 ax;  // vf13: the axis point nearest the plane
        I4 nq;  // vf8: n times its distance
        uint32_t z7 = 0;  // vf7.z: a point of the plane's height
        bool towards = true;
        if ((lane<2>(n) & 0x7fffffffu) >= ONE) {
            // a face more level than not: where the axis crosses the plane, unless both ends lie on one side of the triangle's
            // heights
            const I4 q1 = div_q(x_of(db), lane<2>(mul(g.v30, n)));
            const uint32_t zb = lane<2>(b) | lane<2>(sub(b, e2)) | lane<2>(sub(b, e3));
            const uint32_t zt = lane<2>(tp) & lane<2>(sub(tp, e2)) & lane<2>(sub(tp, e3));
            if ((zb & 0x80000000u) == 0 || (zt & 0x80000000u) != 0) {
                const bool above = (zb & 0x80000000u) == 0;
                ax = above ? b : tp;
                nq = mul(n, div_q(x_of(above ? db : dt), x_of(dot3(n, n))));
                towards = false;
            } else {
                const I4 pr = lanes<4>(b, sub(b, mul(g.v30, q1)));  // (x, y the bottom's; z less the height times Q)
                g.v5 = lanes<7>(g.v5, pr);
                const I4 m7 = mul(cross(pr, e2), n), m8 = mul(cross(e3, pr), n), m9 = mul(cross(sub(pr, e2), sub(e3, e2)), n);
                const I4 s7 = sum3_y(m7), s8 = sum3_y(m8), s9 = sum3_y(m9);
                g.a3 = lane<0>(m7);
                I4 p7 = pr;
                if (neg(s7) || neg(s8) || neg(s9)) {
                    I4 a, bb;
                    if (neg(s7)) {
                        a = add(zero, zero);
                        bb = add(e2, zero);
                    } else if (neg(s8)) {
                        a = add(e3, zero);
                        bb = add(zero, zero);
                    } else {
                        a = add(e2, zero);
                        bb = add(e3, zero);
                    }
                    const I4 ab = sub(bb, a);
                    const I4 t = clamp01(add(zero, div_q(x_of(dot3(sub(pr, a), ab)), x_of(dot3(ab, ab)))));
                    p7 = madd(add(a, zero), ab, bc<0>(t));
                }
                z7 = lane<2>(p7);
            }
        }
        if (towards) {
            // the axis point of that height (clamped to the capsule's), then its distance to the plane
            I4 zc = sub(splat(z7), b);
            zc = vmax(vmin(zc, g.v30), zero);
            ax = lanes<4>(b, add(zc, b));
            nq = mul(n, div_q(x_of(dot3(ax, n)), x_of(dot3(n, n))));
        }
        I4 d2 = sum3_x(mul(nq, nq));
        g.v5 = lanes<1>(g.v5, d2);
        I4 pt = sub(ax, nq);  // vf4: its foot on the plane
        if (neg(sub(g.r2, d2))) {
            g.a3 = 0;
            continue;
        }
        const I4 m7 = mul(cross(pt, e2), n), m8 = mul(cross(e3, pt), n), m9 = mul(cross(sub(pt, e2), sub(e3, e2)), n);
        const I4 s7 = sum3_y(m7), s8 = sum3_y(m8), s9 = sum3_y(m9);
        g.a3 = lane<0>(m7);
        if (neg(s7) || neg(s8) || neg(s9)) {
            // outside an edge: the nearest point of that edge
            I4 a, bb;
            if (neg(s7)) {
                a = add(zero, zero);
                bb = add(e2, zero);
            } else if (neg(s8)) {
                a = add(e3, zero);
                bb = add(zero, zero);
            } else {
                a = add(e2, zero);
                bb = add(e3, zero);
            }
            const I4 ab = sub(bb, a);
            const I4 t = clamp01(add(zero, div_q(x_of(dot3(sub(pt, a), ab)), x_of(dot3(ab, ab)))));
            pt = madd(add(a, zero), ab, bc<0>(t));
            const I4 e = sub(pt, ax);
            d2 = sum3_x(mul(e, e));
            g.v5 = lanes<1>(g.v5, d2);
            if (neg(sub(g.r2, d2))) continue;
        }
        const I4 wv1 = add(v1, org);
        g.s5 = obj;
        g.s6 = tf + 0x1000;
        g.r2 = lanes<1>(g.r2, mul(d2, shrink));
        g.v26 = lanes<7>(g.v26, add(n, zero));
        g.v25 = lanes<7>(g.v25, add(pt, wv1));
        g.v27 = lanes<7>(g.v27, add(zero, wv1));
        g.v28 = lanes<7>(g.v28, add(e2, wv1));
        g.v29 = lanes<7>(g.v29, add(e3, wv1));
    }
    g.at3 = at3_after(tend);
}

// The capsule's mobys (sphere_collide_v's walk, sph_mobys, with the capsule's tests): the grid cells x0..x1, y0..y1 listed
// at SPR + 0x3800, each moby once a query: its bounding sphere against the capsule's height and its circle, its triangles
// (posed by its scaled rows), its primitives (each a sphere, its centre the nearest of its axis for the capsules)
void cap_mobys(Ctx& c, Cap& g, MobyWalk& w) {
    const ImageTable& t = *w.t;
    const uint32_t OUTB = t.g.coll_out, GRID = t.g.coll_grid;
    const I4 zero = _mm_setzero_si128();
    const I4 one = splat(ONE);
    const I4 k1024 = splat(0x44800000u);
    const I4 r = g.v30;
    const uint32_t query = w.query;
    g.a3 = GRID;
    g.s5 = 0;
    const uint32_t mobys = rd<uint32_t>(t.g.moby_list);
    {
        uint32_t out = SPR + 0x3800;
        for (uint32_t y = w.y0;; ++y) {
            for (uint32_t x = w.x0;; ++x) {
                const uint32_t cell = (x << 2) + (y << 8) + GRID;
                const uint32_t start = (static_cast<uint32_t>(rd<uint16_t>(cell)) << 5) + GRID + 0x4000;
                spr32(out, start);
                spr32(out + 4, start + static_cast<uint32_t>(rd<uint8_t>(cell + 2)) * 2);
                out += 8;
                if (x == w.x1) break;
            }
            if (y == w.y1) break;
        }
        spr32(out, 0);
        spr32(out + 4, 0);
    }
    uint32_t s0 = SPR;
    for (uint32_t ce = SPR + 0x3800;; ce += 8) {
        uint32_t id = spr32(ce);
        if (id == 0) break;
        const uint32_t cend = spr32(ce + 4);
        for (; id != cend; id += 2) {
            const uint32_t m = (static_cast<uint32_t>(rd<uint16_t>(id)) << 8) + mobys;
            if (m == w.ignore) continue;
            const I4 cm = ldq(m);
            const I4 sr = add(r, bc<3>(cm));  // (x)
            const I4 d = sub(cm, g.p);
            const uint32_t col = rd<uint32_t>(m + 0x98);
            const I4 lo = sub(sub(sub(cm, bc<0>(sr)), g.p), g.v30);  // (z) the sphere's bottom above the top
            const I4 hi = sub(add(cm, bc<0>(sr)), g.p);              // (z) its top above the bottom
            g.v5 = lanes<4>(g.v5, hi);
            const I4 d2 = mul(d, d);
            const I4 ov = madd(sub(d2, mul(sr, sr)), one, bc<1>(d2));
            g.at3 = g.v2w;
            if (rd<uint32_t>(m + 0xa0) == query) continue;
            if (col == 0) continue;
            if (pos(ov)) continue;
            // (blez on the 64 bits of vf5's z and y)
            const int64_t top = static_cast<int64_t>((static_cast<uint64_t>(lane<2>(g.v5)) << 32) | lane<1>(g.v5));
            if (top <= 0) continue;
            if ((lane<2>(lo) & 0x80000000u) == 0) continue;
            const uint32_t nj = rd<uint16_t>(col + ((g.flags & 4) == 0 ? 2u : 0u));
            const int32_t vb = rd<int32_t>(col + 0xc);
            wr<uint32_t>(m + 0xa0, query);
            if (nj != 0) {
                if (static_cast<int32_t>((g.flags & 2) == 0 ? 1 : 0) == vb) continue;
                const uint32_t key = rd<uint32_t>(m + 0xac);
                const uint32_t ring = rd<uint32_t>(OUTB + 8);
                uint32_t buf = rd<uint32_t>(OUTB + 4);
                bool cached = false;
                for (uint32_t i = 0; i < 8; ++i, buf += 0x800) {
                    if (rd<uint32_t>(ring + i * 8) == key) {
                        cached = true;
                        break;
                    }
                }
                s0 = buf;
                if (!cached) {
                    // the joints posed into the ring's next buffer (coll_moby_test)
                    const uint32_t slot = rd<uint32_t>(OUTB + 0xc);
                    const uint32_t bufs = rd<uint32_t>(OUTB + 4);
                    wr<uint32_t>(OUTB + 0xc, (slot + 1) & 7);
                    const uint32_t rp = rd<uint32_t>(OUTB + 8) + slot * 8;
                    wr<uint32_t>(rp, key);
                    wr<uint32_t>(rp + 4, g.a3);
                    c.set32(4, static_cast<int32_t>(m));
                    c.set64(5, nj);
                    c.set32(6, static_cast<int32_t>(bufs + (slot << 11)));
                    c.set32(7, static_cast<int32_t>(g.a3));
                    c.set32(24, static_cast<int32_t>(m));
                    c.set32(25, static_cast<int32_t>(ce));
                    c.set32(31, static_cast<int32_t>(w.ra));
                    rc::call(c, t.f.coll_moby_test);
                    g.a3 = c.r32(7);
                    s0 = SPR;
                }
            }
            const I4 mp = mul(ldq(m + 0x10), k1024);  // vf15
            const I4 R0 = ldq(m + 0xc0), R1 = ldq(m + 0xd0), R2 = ldq(m + 0xe0);
            const I4 sc = splat(rd<uint32_t>(m + 0x2c));
            const uint32_t vbytes = rd<uint32_t>(col + 0xc);
            if (vbytes != 0 && rd<int32_t>(m + 0x9c) >= 0) {
                const I4 rel = sub(g.p, mp);  // vf22
                const I4 S0 = mul(R0, sc), S1 = mul(R1, sc), S2 = mul(R2, sc);
                g.v5 = lanes<7>(g.v5, S2);
                const I4 vlo = sub(rel, bc<0>(r));
                const I4 vhi = lanes<4>(add(rel, bc<0>(r)), add(add(rel, bc<0>(r)), r));
                const uint32_t vbase = col + rd<uint32_t>(col + 4) + 0x10;
                uint32_t dst = SPR + 0x1fe0;
                uint32_t va = vbase;
                for (int32_t left = static_cast<int32_t>(vbytes); left > 0; left -= 0x10) {
                    dst += 0x20;
                    for (uint32_t hh = 0; hh < 2; ++hh, va += 8) {
                        const I4 v = itof0(_mm_srai_epi32(_mm_unpacklo_epi16(zero, _mm_cvtsi64_si128(static_cast<long long>(rd<uint64_t>(va)))), 16));
                        const I4 wv = rot(S0, S1, S2, v);
                        const uint32_t below = signs3(sub(wv, vlo)), above = signs3(sub(vhi, wv));
                        const uint32_t oc = (below & 1) | (above & 1) << 1 | ((below >> 1) & 1) << 8 | ((above >> 1) & 1) << 9 |
                                            ((below >> 2) & 1) << 16 | ((above >> 2) & 1) << 17;
                        stq(dst + hh * 0x10, lanes<7>(splat(oc), wv));
                        if (hh == 0) g.a3 = (above & 1) << 1;
                    }
                }
                // (vf2: the pair after the last, read ahead)
                g.v2w = static_cast<uint32_t>(static_cast<int32_t>(rd<int16_t>(va + 8 + 6)));
                const uint32_t t0 = vbase + vbytes;
                cap_tri_scan(g, t0, t0 + rd<uint32_t>(col + 8), rel, mp, m);
            }
            // the primitives: each a sphere (posed), its nearest point to the capsule's axis
            if ((g.flags & 2) != 0 || rd<uint32_t>(col + 4) == 0) continue;
            const uint32_t want = (g.flags & 4) == 0 ? 2u : 1u;
            uint32_t mask = rd<uint32_t>(m + 0x9c);
            int32_t more = 0;
            for (uint32_t pr = col + 0x10; more >= 0; pr += 0x20) {
                const uint32_t off = mask & 1;
                mask >>= 1;
                more = rd<int16_t>(pr + 2);
                const int32_t type = rd<int8_t>(pr);
                if (off != 0 || (want & static_cast<uint32_t>(more)) == 0) continue;
                I4 pc;  // the centre (xyz) and the radius (w)
                if (type == 1) {
                    const I4 v = mul(ldq(pr + 0x10), sc);
                    pc = lanes<7>(v, madd(rot(R0, R1, R2, v), mp, one));
                } else if (type == 2) {
                    const I4 rec = ldq(pr);
                    g.v2w = lane<3>(rec);
                    g.v3w = rd<uint32_t>(pr + 0x1c);
                    const I4 j = ldq(s0 + (rd<uint32_t>(pr + 4) << 4));
                    const I4 v = mul(lanes<7>(rec, add(j, ldq(pr + 0x10))), sc);
                    pc = lanes<7>(v, madd(rot(R0, R1, R2, v), mp, one));
                } else {
                    // a capsule (base wa, axis ax, radius rad): its axis point nearest to the capsule's axis
                    I4 wa, ax;
                    uint32_t rad;
                    if (type == 3) {  // along the moby's z, its height
                        const I4 rec = ldq(pr);
                        g.v2w = lane<3>(rec);
                        const I4 v = mul(ldq(pr + 0x10), sc);
                        wa = madd(rot(R0, R1, R2, v), mp, one);
                        ax = mul(R2, mul(bc<1>(rec), sc));
                        rad = lane<3>(v);
                    } else {  // between two joints
                        const I4 jb = ldq(s0 + (static_cast<uint32_t>(static_cast<int32_t>(rd<int16_t>(pr + 6))) << 4));
                        g.v2w = lane<3>(jb);
                        const I4 j1 = mul(ldq(s0 + (static_cast<uint32_t>(static_cast<int32_t>(rd<int16_t>(pr + 4))) << 4)), sc);
                        const I4 j2 = mul(jb, sc);
                        rad = lane<3>(mul(ldq(pr), sc));
                        wa = madd(rot(R0, R1, R2, j1), mp, one);
                        ax = sub(madd(rot(R0, R1, R2, j2), mp, one), wa);
                    }
                    g.v3w = rad;
                    g.a3 = 0;
                    const I4 pw = sub(g.p, wa);
                    const I4 h6 = mul(pw, ax), h7 = mul(ax, ax);
                    const I4 lxy = add(h7, bc<1>(h7));
                    const I4 q = div_q(x_of(add(h6, bc<1>(h6))), x_of(lxy));
                    I4 cp;
                    if (!neg(sub(one, splat(x_of(lxy) & 0x7fffffffu)))) {
                        // (nearly upright: the capsule's height clamped into the axis's)
                        const I4 end = add(ax, wa);
                        cp = lanes<4>(wa, vmin(end, vmax(wa, g.p)));
                    } else {
                        const I4 tt = clamp01(add(zero, q));
                        cp = madd(add(wa, zero), ax, bc<0>(tt));
                    }
                    pc = lanes<7>(splat(rad), cp);
                }
                // the sphere (pc, pc.w) against the capsule: the axis point of its height, its surface point nearest that
                const I4 sr = add(r, bc<3>(pc));
                const I4 zc = vmax(vmin(sub(pc, g.p), g.v30), zero);
                const I4 A = lanes<4>(g.p, add(g.p, zc));
                const I4 dd = sub(pc, A);
                const I4 dsq = dot3(dd, dd);
                const I4 room = sub(mul(sr, sr), dsq);
                g.v5 = lanes<1>(g.v5, room);
                const I4 dist = add(zero, sqrt_q(x_of(dsq)));
                g.at3 = lane<3>(g.v5);
                if (neg(room)) continue;
                const I4 inv = add(zero, div_q(ONE, x_of(dist)));
                const I4 reach = vmin(mul(dist, one), bc<3>(pc));
                const I4 push = mul(mul(sub(A, pc), bc<0>(inv)), bc<0>(reach));
                g.v5 = lanes<7>(g.v5, push);
                const I4 cp = add(pc, push);
                const I4 e = sub(cp, A);
                const I4 d2n = dot3(e, e);
                if (neg(sub(g.r2, d2n))) continue;
                g.s5 = m;
                g.s6 = 0u - pr;
                g.r2 = lanes<1>(g.r2, mul(d2n, one));
                g.v25 = lanes<7>(g.v25, add(zero, cp));
                g.v26 = lanes<7>(g.v26, add(zero, push));
            }
        }
    }
}

}  // namespace

// The capsule test (rac1's capsule_collide_v): the upright capsule with its bottom at a0, radius f12, height f13 (inside
// [0, 1024)), against the level's collision (the chunks of the 4-unit cells its bottom's sphere touches, fetched
// double-buffered) and the mobys' (their grid cells under it), flags a1, the moby a2 left out. The nearest contact to coll_out
// as sphere_collide_v's (+0x30 the axis point pushed out to the radius) and 1, else 0.
// orig: L1:0x002d59d0
void capsule_collide_v(Ctx& c) {
    const ImageTable& t = image_row("capsule_collide_v");
    const ImageTable::Globals& G = t.g;
    const uint32_t OUTB = G.coll_out;
    uint64_t saved[9];
    for (int k = 0; k < 8; ++k) saved[k] = c.gpr[16 + k].lo;
    saved[8] = c.gpr[31].lo;
    VUState& vu = rc::vu0_sync();
    const I4 zero = _mm_setzero_si128();
    const I4 one = splat(ONE);
    const I4 k1024 = splat(0x44800000u);
    Cap g;
    g.flags = c.r32(5);
    const uint32_t ignore = c.r32(6);
    g.r2 = ldv(vu.vf[24]);
    g.v25 = ldv(vu.vf[25]);
    g.v26 = ldv(vu.vf[26]);
    g.v27 = ldv(vu.vf[27]);
    g.v28 = ldv(vu.vf[28]);
    g.v29 = ldv(vu.vf[29]);
    g.v5 = ldv(vu.vf[5]);
    g.v2w = vu.vf[2].u[3];
    g.v3w = vu.vf[3].u[3];
    uint32_t rb, hb;
    std::memcpy(&rb, &c.fpr[12], 4);
    std::memcpy(&hb, &c.fpr[13], 4);
    const I4 p0 = ldq(c.r32(4));
    // (vf30: f12 and f13 as mfc1 leaves them, sign-extended, pcpyld'd)
    const I4 v30u = quad(rb, static_cast<int32_t>(rb) < 0 ? ~0u : 0u, hb, static_cast<int32_t>(hb) < 0 ? ~0u : 0u);
    const I4 r0 = bc<0>(v30u);
    const I4 lo0 = sub(p0, r0);                                    // vf19 (units)
    const I4 hi0 = lanes<4>(add(p0, r0), add(add(p0, r0), v30u));  // vf20: the top's z
    g.p = lanes<7>(p0, mul(p0, k1024));
    g.v30 = lanes<5>(v30u, mul(v30u, k1024));
    auto finish = [&](int32_t ret) {
        stv(vu.vf[24], g.r2);
        stv(vu.vf[25], g.v25);
        stv(vu.vf[26], g.v26);
        stv(vu.vf[27], g.v27);
        stv(vu.vf[28], g.v28);
        stv(vu.vf[29], g.v29);
        stv(vu.vf[30], g.v30);
        stv(vu.vf[31], g.p);
        vu.vf[2].u[3] = g.v2w;
        vu.vf[3].u[3] = g.v3w;
        vu.vf[5].u[3] = lane<3>(g.v5);
        for (int k = 0; k < 8; ++k) c.gpr[16 + k] = u128{saved[k], 0};
        c.gpr[31] = u128{saved[8], 0};
        c.set32(2, ret);
    };
    const int32_t q0 = rd<int32_t>(OUTB + 0x10);
    if (q0 < 0) return finish(0);
    const uint32_t query = static_cast<uint32_t>(q0 + 1);
    const I4 rr = mul(g.v30, g.v30);
    g.r2 = lanes<1>(g.r2, rr);
    wr<uint32_t>(OUTB + 0x10, query);
    g.v3w = 0;  // (vftoi0.xyzw vf3, vf19: its w 0)
    if (signs3(sub(lo0, zero)) != 0) return finish(0);
    const uint32_t tree = rd<uint32_t>(OUTB);
    if (static_cast<int32_t>(rb) <= 0) return finish(0);
    if (signs3(sub(hi0, k1024)) != 7) return finish(0);
    if (static_cast<int32_t>(hb) <= 0) return finish(0);
    alignas(16) int32_t ilo[4], ihi[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(ilo), ftoi0(lo0));
    _mm_store_si128(reinterpret_cast<__m128i*>(ihi), ftoi0(hi0));
    const I4 lo = mul(lo0, k1024), hi = mul(hi0, k1024);  // vf19 / vf20 (1/1024 units)
    const I4 negr2 = sub(zero, bc<0>(rr));                 // vf14.y
    g.r2 = lanes<1>(g.r2, mul(g.r2, splat(0x3f7fdf3bu)));
    if ((g.flags & 1) == 0) {
        // the 4-unit cells of the capsule's box: those its bottom's sphere touches with a chunk listed at SPR + 0x3800
        // (centre, chunk), the first fetched to SPR + 0
        const uint32_t x0 = static_cast<uint32_t>(ilo[0]) >> 2, y0 = static_cast<uint32_t>(ilo[1]) >> 2, z0 = static_cast<uint32_t>(ilo[2]) >> 2;
        const uint32_t x1 = static_cast<uint32_t>(ihi[0]) >> 2, y1 = static_cast<uint32_t>(ihi[1]) >> 2, z1 = static_cast<uint32_t>(ihi[2]) >> 2;
        spr32(SPR, 0);
        spr32(SPR + 4, 0);
        const I4 c0 = itof0(quad(x0 << 12, y0 << 12, z0 << 12, 0));
        const I4 k4096 = splat(0x45800000u), k2048 = splat(0x45000000u);
        uint32_t out = SPR + 0x3800;
        bool kicked = false;
        I4 cz = c0;
        for (uint32_t z = z0;; ++z) {
            I4 cy = lanes<2>(cz, c0);
            for (uint32_t y = y0;; ++y) {
                I4 cx = lanes<1>(cy, c0);
                for (uint32_t x = x0;; ++x) {
                    const I4 cmax = add(cx, k4096);
                    const I4 d = sub(vmin(vmax(cx, g.p), cmax), g.p);
                    const I4 d2 = mul(d, d);
                    const I4 ov = madd(madd(add(negr2, d2), one, bc<1>(d2)), one, bc<2>(d2));
                    if (neg(ov)) {
                        const uint32_t chunk = tree_cell(tree, static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(z));
                        stq(out, lanes<7>(zero, add(cx, k2048)));
                        spr32(out + 0xc, chunk);
                        if (chunk != 0) {
                            out += 0x10;
                            if (!kicked) {
                                spr_fetch(chunk, tree, 0);
                                kicked = true;
                            }
                        }
                    }
                    cx = lanes<1>(cx, add(cx, k4096));
                    if (x == x1) break;
                }
                cy = lanes<2>(cx, add(cx, bc<0>(k4096)));
                if (y == y1) break;
            }
            cz = lanes<4>(cy, add(cy, k4096));
            if (z == z1) break;
        }
        spr32(out + 0xc, 0);
        // the chunks, double-buffered
        uint32_t buf = SPR + 0x1000;
        for (uint32_t e = SPR + 0x3800;; e += 0x10) {
            const uint32_t chunk = spr32(e + 0xc), nxt = spr32(e + 0x1c);
            const I4 org = ldq(e);  // vf23: the cell's centre
            if (chunk == 0) break;
            buf ^= 0x1000;
            spr_wait();
            if (nxt != 0) {
                const uint32_t other = buf ^ 0x1000;
                spr32(other, 0);
                spr32(other + 4, 0);
                spr_fetch(nxt, tree, other);
            }
            const uint32_t nv = spr8(buf + 2);
            const I4 rel = sub(g.p, org);  // vf22
            if (nv == 0) continue;
            alignas(16) int32_t bl[4], bh[4];
            _mm_store_si128(reinterpret_cast<__m128i*>(bl), ftoi0(sub(lo, org)));
            _mm_store_si128(reinterpret_cast<__m128i*>(bh), ftoi0(sub(hi, org)));
            const int16_t blo[3] = {h16(bl[0]), h16(bl[1]), h16(bl[2])}, bhi[3] = {h16(bh[0]), h16(bh[1]), h16(bh[2])};
            unpack_vertices(buf + 4, nv, blo, bhi);
            g.v2w = 0;
            const uint32_t t0 = buf + 4 + nv * 4;
            const uint32_t tend = t0 + static_cast<uint32_t>(spr8(buf)) * 4;
            cap_tri_scan(g, t0, tend, rel, org, tree);
            const uint32_t nq = spr8(buf + 3);
            if (nq == 0) continue;
            for (uint32_t i = 0; i < nq; ++i) {
                const uint32_t tt = t0 + i * 4;
                const uint8_t c2 = spr8(tt + 2), xx = spr8(tend + i);
                *spr_ptr(tt + 1) = c2;
                *spr_ptr(tt + 2) = xx;
            }
            cap_tri_scan(g, t0, t0 + nq * 4, rel, org, tree);
        }
    }
    // the mobys: their grid cells (16 units) under the box
    alignas(16) int32_t ml[4], mh[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(ml), ftoi0(lo));
    _mm_store_si128(reinterpret_cast<__m128i*>(mh), ftoi0(hi));
    MobyWalk w;
    w.t = &t;
    w.query = query;
    w.ignore = ignore;
    w.x0 = static_cast<uint32_t>(ml[0]) >> 14;
    w.y0 = static_cast<uint32_t>(ml[1]) >> 14;
    w.x1 = static_cast<uint32_t>(mh[0]) >> 14;
    w.y1 = static_cast<uint32_t>(mh[1]) >> 14;
    w.ra = t.f.capsule_collide_v + 0xa38;
    cap_mobys(c, g, w);
    if (g.s6 == 0) return finish(0);
    const I4 q = rsqrt_q(x_of(g.v30), x_of(g.r2));
    I4 v2 = lanes<7>(splat(g.v2w), sub(g.p, g.v25));
    const I4 v1 = sub(g.v25, g.p);
    const I4 k = splat(0x3a800000u);
    g.v25 = lanes<7>(g.v25, mul(g.v25, k));
    g.v27 = lanes<7>(g.v27, mul(g.v27, k));
    g.v28 = lanes<7>(g.v28, mul(g.v28, k));
    g.v29 = lanes<7>(g.v29, mul(g.v29, k));
    stq(OUTB + 0x20, g.v25);
    stq(OUTB + 0x40, g.v26);
    stq(OUTB + 0x50, g.v27);
    stq(OUTB + 0x60, g.v28);
    stq(OUTB + 0x70, g.v29);
    wr<uint32_t>(OUTB + 0x18, g.s5);
    wr<uint32_t>(OUTB + 0x1c, g.s6);
    const I4 zc = vmax(vmin(v1, g.v30), zero);  // (z) the contact's height on the axis
    v2 = lanes<4>(v2, add(v2, zc));
    v2 = lanes<7>(v2, mul(v2, q));
    v2 = lanes<4>(v2, sub(v2, zc));
    v2 = lanes<7>(v2, mul(v2, k));
    v2 = lanes<7>(v2, add(v2, g.v25));
    stq(OUTB + 0x30, v2);
    g.v3w = g.at3;  // (vf3 = $at whole, the scale in x)
    return finish(1);
}

}  // namespace rac2::game
