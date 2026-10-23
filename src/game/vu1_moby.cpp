// The moby program's draw without clipping (docs/mrp.md): VU1, program 7cd6461a1108d0ef (micro images 06ed22432b54ec4b /
// 9292219a28496d1b), start 0x00e (B 0x25c .. 0x399, the end 0x0e5 .. 0x0ed). Proved by RAC2_VU1_HAND_VERIFY=1 against the
// generated port of the original.
//
// A moby is sent to VU1 as chunks. A chunk (at B = XTOP - 0x164 in the program's addressing) holds:
//
//   B+355 + i   vertex i's position (integers: ITOF0), i 1 .. 97      B+647       the A+D tag (x: the fog's least)
//   B+452 + i   vertex i's colour (RGBAQ as it is)                    B+648       the vertex tag (x: Q's numerator)
//   B+549 + i   vertex i's s t q (integers: ITOF12)                   B+649..652  constants (652: the screen offset, w the fog's)
//   B+657       x: (the clipping draw's) winding, y: the A+D list     B+653..656  the matrix rows (object to clip space)
//               (from B+657), z: the first index taken at a 0
//   B+658 ...   the indices, four to a quadword: v > 0 vertex v, v < 0 vertex v + 128 with ADC (a strip's start), 0 the next
//               taken from the A+D list's w words (one a 0) with that list's next four quadwords (A+D data) written before
//               it; a 0 when the list's word is 0 ends the chunk
//
// The program writes the strip into the output buffers (vf27's lanes, rotated at each kick): ST (s t q times Q -- the second
// vertex's twice when the fourth index is <= 0 --, w a stale register's), RGBAQ, XYZF2 (x y z times Q plus the offset, FTOI4;
// w: FTOI4 of the fog, row 3's w plus the offset's between B+647.x and 255, plus 3072 for ADC), kicking a buffer when it is
// full and going on in the other with the strip's last two vertices again.
//
// Its control flow does not depend on the vertices (no culling, no clipping): what it writes and where depends on the
// indices, the A+D list and the constants only. So the draw here is a template per such structure -- made once by
// running the original (the generated port) on two copies of the state whose colours are markers (a vertex's RGBAQ quadword
// says which vertex it is) and whose other words, but the chunk's, are markers (which word a buffer kept, or copied from where),
// the second with other vertices, matrix and fog -- and, per chunk, the vertices worked out as the program does and written
// where the template says. What the template leaves of the registers: every vi, those loaded from the chunk (vf17..vf24,
// vf28), vf27 and vf12.w; the others are the program's scratch (no start reads them first).
//
// The VU's arithmetic exactly (vu_native_fast.h): operands clamped, IEEE single rounding, no fused multiply-add, results clamped.
#include "game/vu1_moby.h"

#include <runtime/vu/vu_native_fast.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

namespace rac2::game::moby {

namespace {

using namespace vun;

constexpr uint32_t kPos = 355, kCol = 452, kStq = 549, kVerts = 98;  // (vertices 1 .. 97)
constexpr uint32_t kAdTag = 647, kVtxTag = 648, kOffset = 652, kRows = 653, kHead = 657;
constexpr uint32_t kAdc = 0x45400000u;  // (vf09.w: 3071 + 1, added to an ADC vertex's fog)

inline uint32_t* qw(VUState& s, uint32_t a) { return reinterpret_cast<uint32_t*>(&s.mem[(a & 0x3ff) * 16]); }
inline const uint32_t* qw(const VUState& s, uint32_t a) { return reinterpret_cast<const uint32_t*>(&s.mem[(a & 0x3ff) * 16]); }
inline I4 q4(const VUState& s, uint32_t a) { return _mm_load_si128(reinterpret_cast<const __m128i*>(qw(s, a))); }
inline uint32_t lane(I4 v, int l) {
    alignas(16) uint32_t u[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(u), v);
    return u[l];
}
// a result clamped (the MAC flag update, without the flags)
inline I4 clampv(I4 v) {
    const I4 expm = _mm_set1_epi32(0x7f800000);
    const I4 e = _mm_and_si128(v, expm);
    const I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
    const I4 isi = _mm_cmpeq_epi32(e, expm);
    const I4 sgn = _mm_and_si128(v, _mm_set1_epi32(static_cast<int>(0x80000000u)));
    I4 r = _mm_andnot_si128(_mm_and_si128(isz, _mm_set1_epi32(0x7fffffff)), v);
    return _mm_or_si128(_mm_andnot_si128(isi, r), _mm_and_si128(isi, _mm_or_si128(sgn, _mm_set1_epi32(0x7f7fffff))));
}
inline uint32_t clamp1(float f) { return lane(clampv(_mm_set1_epi32(static_cast<int>(u_of(f)))), 0); }

// ---- the structure ----

// The chunk's indices and A+D list as the program walks them: index quadwords [B+658, B+658 + nidx) (with the one the
// program reads ahead), the A+D list's quadwords [ad0, ad0 + nad)
struct Walk {
    uint32_t nidx = 0, ad0 = 0, nad = 0;
};
bool walk(const VUState& s, uint32_t b, Walk& w) {
    const uint32_t* h0 = qw(s, b + kHead);
    int16_t pend = static_cast<int16_t>(h0[2]);
    w.ad0 = (b + kHead + static_cast<uint32_t>(static_cast<int16_t>(h0[1]))) & 0x3ff;
    uint32_t nz = 0;
    if (static_cast<int16_t>(qw(s, b + kHead + 1)[0]) == 0 && pend == 0) return false;
    for (uint32_t k = 0; k < 160; ++k) {
        const uint32_t* q = qw(s, b + kHead + 1 + k);
        for (int l = 0; l < 4; ++l) {
            const int16_t v = static_cast<int16_t>(q[l]);
            int vert;
            if (v == 0) {
                if (pend == 0) {
                    w.nidx = k + 2;  // (and the quadword read ahead)
                    w.nad = std::max(4 * nz, nz + 1);
                    return true;
                }
                vert = pend;
                pend = static_cast<int16_t>(qw(s, w.ad0 + nz)[3]);
                if (++nz > 48) return false;
            } else {
                vert = v > 0 ? v : v + 128;
            }
            if (vert < 1 || vert >= static_cast<int>(kVerts)) return false;
        }
    }
    return false;
}

struct Key {
    uint64_t a, b;
    bool operator==(const Key& o) const { return a == o.a && b == o.b; }
};
struct KeyHash {
    size_t operator()(const Key& k) const { return static_cast<size_t>(k.a ^ (k.b * 0x9e3779b97f4a7c15ull)); }
};
inline void mix(Key& k, uint32_t w) {
    k.a = (k.a ^ w) * 0x100000001b3ull;
    k.b = (k.b + w) * 0x9e3779b97f4a7c15ull;
    k.b ^= k.b >> 29;
}
Key key_of(const VUState& s, uint32_t b, const Walk& w) {
    Key k{0xcbf29ce484222325ull, 0x84222325cbf29ce4ull};
    mix(k, s.xtop);
    for (int l = 0; l < 4; ++l) mix(k, s.vf[27].u[l]);
    auto range = [&](uint32_t a, uint32_t n) {
        for (uint32_t i = 0; i < n; ++i)
            for (int l = 0; l < 4; ++l) mix(k, qw(s, a + i)[l]);
    };
    range(b + kAdTag, 6);                // the tags and the constants
    range(b + kHead, w.nidx + 1);        // the header and the indices
    range(w.ad0, w.nad);                 // the A+D list
    mix(k, w.nidx);
    mix(k, w.nad);
    return k;
}

// ---- the template ----

// a word's source: as the template's run made it (a constant), kept, from the chunk's vertex `occ` (a lane of its ST, RGBAQ or
// XYZF2), the fog (with ADC's 3072 or without), the state on entry (a memory word, vf12.w)
enum : uint8_t { kConst, kKeep, kEntry, kVf12w, kSt, kColour, kXyz, kFog, kFogAdc };
struct Word {
    uint8_t kind = kConst, lane = 0;
    uint16_t occ = 0;  // (kSt / kColour / kXyz: the occurrence; kEntry: the index into Template::entry)
    uint32_t value = 0;
};
struct Quad {
    uint16_t addr = 0;
    Word w[4];
};
struct Kicked {
    uint16_t addr = 0;
    std::vector<Quad> quads;  // written before the kick
};
// a vertex as the program works it: its array index; bit 0: the matrix products in the order x y z (the first two; else z y x),
// bit 1: s t q times Q twice (the second vertex, on the paths for a fourth index <= 0: 0x38e / 0x395 multiply vf10 again)
struct Occ {
    uint16_t vert = 0;
    uint8_t flags = 0;
};
struct Template {
    bool ok = false;
    std::vector<Occ> occ;
    std::vector<std::pair<uint16_t, uint8_t>> entry;  // the words read on entry: (address, lane)
    std::vector<Kicked> kicks;
    std::vector<Quad> rest;                            // the rest written (after the last kick)
    int16_t vi[16] = {};
    Word vf[32][4];  // the registers left (kKeep: as on entry)
};

// ---- a vertex, as the program works it out ----

struct Consts {
    I4 r0, r1, r2, r3c, off;
    uint32_t num = 0;      // Q's numerator (vf23.x)
    uint32_t fog = 0, fog_adc = 0;  // XYZF2's w: FTOI4 of the fog (vf30.w), with ADC's 3072 added
};
Consts consts(const VUState& s, uint32_t b) {
    Consts c;
    c.r0 = cop4(q4(s, b + kRows));
    c.r1 = cop4(q4(s, b + kRows + 1));
    c.r2 = cop4(q4(s, b + kRows + 2));
    c.r3c = clampv(cop4(q4(s, b + kRows + 3)));  // MULAw by vf00.w
    c.off = cop4(q4(s, b + kOffset));
    c.num = qw(s, b + kVtxTag)[0];
    // the fog: vf20.w + vf22.w, MAXx with vf24.x, MINI with 255
    uint32_t f = clamp1(cop(qw(s, b + kRows + 3)[3]) + cop(qw(s, b + kOffset)[3]));
    f = fmax_u(f, qw(s, b + kAdTag)[0]);
    f = fmin_u(f, 0x437f0000u);  // (MINI.w with 255: vf11.w, vf00.w + I 254)
    f = clamp1(cop(f) * 1.0f);   // (MUL.w by vf00.w)
    c.fog = ftoi(f, 16.0f);
    c.fog_adc = ftoi(clamp1(cop(f) + cop(kAdc)), 16.0f);
    return c;
}
struct Out {
    uint32_t st[3];
    uint32_t xyz[3];
};
void vertex(const VUState& s, uint32_t b, const Consts& c, const Occ& o, Out& out) {
    const I4 pi = q4(s, b + kPos + o.vert);
    const I4 p = cop4(clampv(_mm_castps_si128(_mm_cvtepi32_ps(pi))));  // ITOF0
    const I4 sti = q4(s, b + kStq + o.vert);
    const I4 st = cop4(clampv(vmul(_mm_castps_si128(_mm_cvtepi32_ps(sti)), _mm_set1_epi32(0x39800000))));  // ITOF12
    I4 acc = c.r3c, pp;
    if ((o.flags & 1) != 0) {
        acc = clampv(vadd(acc, vmul(c.r0, VUN_BC(p, 0))));
        acc = clampv(vadd(acc, vmul(c.r1, VUN_BC(p, 1))));
        pp = clampv(vadd(acc, vmul(c.r2, VUN_BC(p, 2))));
    } else {
        acc = clampv(vadd(acc, vmul(c.r2, VUN_BC(p, 2))));
        acc = clampv(vadd(acc, vmul(c.r1, VUN_BC(p, 1))));
        pp = clampv(vadd(acc, vmul(c.r0, VUN_BC(p, 0))));
    }
    // DIV Q, vf23x, w
    const uint32_t wu = lane(pp, 3);
    float q;
    if (cop(wu) == 0.0f) q = f_of(((wu ^ c.num) & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
    else q = copf(cop(c.num) / cop(wu));
    const I4 qv = vq(q);
    const I4 x = clampv(vadd(cop4(clampv(vmul(cop4(pp), qv))), c.off));
    I4 t = clampv(vmul(st, qv));
    if ((o.flags & 2) != 0) t = clampv(vmul(cop4(t), qv));
    for (int l = 0; l < 3; ++l) {
        out.xyz[l] = ftoi(lane(x, l), 16.0f);
        out.st[l] = lane(t, l);
    }
}

// ---- making a template ----

// (RAC2_MOBY_DEBUG=1: why a structure is left to the original)
bool refuse(int line) {
    static const bool dbg = std::getenv("RAC2_MOBY_DEBUG") != nullptr;
    if (dbg) std::fprintf(stderr, "moby: refused at vu1_moby.cpp:%d\n", line);
    return false;
}
#define REFUSE return refuse(__LINE__)

constexpr uint32_t kColMark = 0x7f7a0000u;  // lane l of vertex i's colour: (0x7f7a + l) << 16 | i
constexpr uint32_t kBufMark = 0x7f600000u;  // lane l of quadword a (outside the chunk): | l << 12 | a
constexpr uint32_t kVf12Mark = 0x7f6f0000u;  // vf12.w on entry

struct Run {
    std::unique_ptr<VUState> in, out;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> kicks;
};
uint32_t packet_qwc(const VUState& s, uint32_t a) {
    uint32_t q = 0;
    for (int g = 0; g < 64; ++g) {
        const uint32_t* t = qw(s, a + q);
        const uint64_t lo = t[0] | static_cast<uint64_t>(t[1]) << 32;
        const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg = ((lo >> 60) & 15) != 0 ? (lo >> 60) & 15 : 16;
        q += 1 + (flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop);
        if (((lo >> 15) & 1) != 0) break;
    }
    return q;
}
// the original on a copy, marked (`alt`: the vertices and the matrix changed a little, the fog another)
Run run_marked(const VUState& s, uint32_t b, const Walk& w, bool alt, const Original& original) {
    Run r;
    r.in = std::make_unique<VUState>(s);
    VUState& m = *r.in;
    // every quadword but the chunk's and its A+D list's marked (the buffers, and what else the program writes: each word written
    // differs from its marker)
    bool read[0x400] = {};
    for (uint32_t a = b + kPos; a <= b + kHead + w.nidx; ++a) read[a & 0x3ff] = true;
    for (uint32_t i = 0; i < w.nad; ++i) read[(w.ad0 + i) & 0x3ff] = true;
    for (uint32_t a = 0; a < 0x400; ++a)
        if (!read[a])
            for (uint32_t l = 0; l < 4; ++l) qw(m, a)[l] = kBufMark | l << 12 | a;
    for (uint32_t i = 1; i < kVerts; ++i)
        for (uint32_t l = 0; l < 4; ++l) qw(m, b + kCol + i)[l] = ((kColMark >> 16) + l) << 16 | i;
    m.vf[12].u[3] = kVf12Mark;
    if (alt) {
        for (uint32_t i = 1; i < kVerts; ++i)
            for (int l = 0; l < 3; ++l) {
                qw(m, b + kPos + i)[l] += 1;
                qw(m, b + kStq + i)[l] += 3;
            }
        for (uint32_t i = 0; i < 4; ++i)
            for (int l = 0; l < 4; ++l)
                if ((qw(m, b + kRows + i)[l] & 0x7f800000u) != 0) qw(m, b + kRows + i)[l] += 1;
        // (the fog: row 3's w such that it is another, between its MAX and its MINI -- what is the fog then differs)
        const float lo = cop(qw(m, b + kAdTag)[0]), off = cop(qw(m, b + kOffset)[3]);
        if (lo < 250.0f) {
            const float was = f_of(consts(s, b).fog) / 16.0f;
            float target = lo + (255.0f - lo) * 0.375f + 0.125f;
            if (std::fabs(target - was) < 2.0f) target = lo + (255.0f - lo) * 0.625f + 0.125f;
            qw(m, b + kRows + 3)[3] = u_of(target - off);
        }
    }
    r.out = std::make_unique<VUState>(m);
    VUState& o = *r.out;
    original(o, [&](uint32_t a) {
        const uint32_t n = packet_qwc(o, a);
        std::vector<uint8_t> p(static_cast<size_t>(n) * 16);
        for (uint32_t q = 0; q < n; ++q) std::memcpy(&p[q * 16], qw(o, a + q), 16);
        r.kicks.emplace_back(a & 0x3ff, std::move(p));
    });
    return r;
}

struct Builder {
    Template& t;
    const Run& A;
    const Run& B;
    uint32_t b;
    Consts ca, cb;  // (runs A and B's)
    std::unordered_map<uint32_t, uint16_t> entries;
    std::unordered_map<uint32_t, uint16_t> occs;  // vert | flags << 8 -> occurrence

    uint16_t entry(uint32_t a, uint32_t l) {
        const uint32_t k = a << 2 | l;
        auto it = entries.find(k);
        if (it != entries.end()) return it->second;
        const uint16_t i = static_cast<uint16_t>(t.entry.size());
        t.entry.emplace_back(static_cast<uint16_t>(a), static_cast<uint8_t>(l));
        entries.emplace(k, i);
        return i;
    }
    uint16_t occ(uint32_t vert, uint8_t flags) {
        const uint32_t k = vert | static_cast<uint32_t>(flags) << 8;
        auto it = occs.find(k);
        if (it != occs.end()) return it->second;
        const uint16_t i = static_cast<uint16_t>(t.occ.size());
        t.occ.push_back({static_cast<uint16_t>(vert), flags});
        occs.emplace(k, i);
        return i;
    }
    // a word as run A has it (`va`; run B: `vb`), at quadword `a` lane `l` (a >= 0x400: a register)
    bool word(uint32_t va, uint32_t vb, uint32_t a, uint32_t l, Word& w) {
        w.lane = static_cast<uint8_t>(l);
        if ((va & 0xffffc000u) == kBufMark) {
            if (vb != va) REFUSE;
            const uint32_t src = va & 0x3ff, sl = (va >> 12) & 3;
            if (src == a && sl == l) w.kind = kKeep;
            else {
                w.kind = kEntry;
                w.occ = entry(src, sl);
            }
            return true;
        }
        if ((va >> 16) >= 0x7f7a && (va >> 16) <= 0x7f7d) {
            const uint32_t vert = va & 0xffff, cl = (va >> 16) - 0x7f7a;
            if (vb != va || vert < 1 || vert >= kVerts || cl > 3) REFUSE;
            w.kind = kEntry;
            w.occ = entry(b + kCol + vert, cl);
            return true;
        }
        if (va == kVf12Mark) {
            if (vb != va) REFUSE;
            w.kind = kVf12w;
            return true;
        }
        // (the fog, as XYZF2's w has it: run B's another)
        if (va == ca.fog && vb == cb.fog) {
            w.kind = kFog;
            return true;
        }
        if (va == ca.fog_adc && vb == cb.fog_adc) {
            w.kind = kFogAdc;
            return true;
        }
        if (va != vb) REFUSE;
        w.kind = kConst;
        w.value = va;
        return true;
    }
    // a vertex's three quadwords at `qa` (its RGBAQ, a colour marker in all four lanes): ST before, XYZF2 after
    bool vertex3(const uint32_t* pa, const uint32_t* pb, uint32_t addr, bool first_two, std::vector<Quad>& out) {
        const uint32_t vert = pa[4] & 0xffff;
        for (int l = 0; l < 4; ++l)
            if (pa[4 + l] != (((kColMark >> 16) + static_cast<uint32_t>(l)) << 16 | vert) || pb[4 + l] != pa[4 + l]) REFUSE;
        // how the program works it out (the order of the matrix products, s t q times Q once or twice): as the runs' values say
        // (the first two: x y z first)
        int pick = -1;
        for (int o = 0; o < 4 && pick < 0; ++o) {
            const uint8_t flags = static_cast<uint8_t>((first_two ? (o & 1) ^ 1 : o & 1) | (o & 2));
            const Occ oc{static_cast<uint16_t>(vert), flags};
            Out oa, ob;
            vertex(*A.in, b, ca, oc, oa);
            vertex(*B.in, b, cb, oc, ob);
            bool same = true;
            for (int l = 0; l < 3; ++l) same &= oa.st[l] == pa[l] && ob.st[l] == pb[l] && oa.xyz[l] == pa[8 + l] && ob.xyz[l] == pb[8 + l];
            if (same) pick = flags;
        }
        if (pick < 0) REFUSE;
        const uint16_t oc = occ(vert, static_cast<uint8_t>(pick));
        Quad st, col, xyz;
        st.addr = static_cast<uint16_t>((addr - 1) & 0x3ff);
        col.addr = static_cast<uint16_t>(addr & 0x3ff);
        xyz.addr = static_cast<uint16_t>((addr + 1) & 0x3ff);
        for (int l = 0; l < 3; ++l) {
            st.w[l] = {kSt, static_cast<uint8_t>(l), oc, 0};
            xyz.w[l] = {kXyz, static_cast<uint8_t>(l), oc, 0};
        }
        if (!word(pa[3], pb[3], st.addr, 3, st.w[3])) REFUSE;
        for (int l = 0; l < 4; ++l) col.w[l] = {kColour, static_cast<uint8_t>(l), oc, 0};
        if (pa[11] == ca.fog && pb[11] == cb.fog) xyz.w[3] = {kFog, 3, oc, 0};
        else if (pa[11] == ca.fog_adc && pb[11] == cb.fog_adc) xyz.w[3] = {kFogAdc, 3, oc, 0};
        else REFUSE;
        out.push_back(st);
        out.push_back(col);
        out.push_back(xyz);
        return true;
    }
    // the quadwords [a0, a0 + n) of run A / B's packet or memory (pa / pb), into `out`
    bool quads(const uint32_t* pa, const uint32_t* pb, uint32_t a0, uint32_t n, int& vertices, std::vector<Quad>& out) {
        for (uint32_t q = 0; q < n;) {
            const uint32_t* x = pa + q * 4;
            if (q + 2 < n && (x[4] >> 16) == 0x7f7a && (x[5] >> 16) == 0x7f7b) {
                // (a vertex: its ST, RGBAQ, XYZF2)
                if (!vertex3(x, pb + q * 4, a0 + q + 1, vertices < 2, out)) REFUSE;
                ++vertices;
                q += 3;
                continue;
            }
            Quad c;
            c.addr = static_cast<uint16_t>((a0 + q) & 0x3ff);
            for (uint32_t l = 0; l < 4; ++l)
                if (!word(x[l], pb[q * 4 + l], c.addr, l, c.w[l])) REFUSE;
            out.push_back(c);
            ++q;
        }
        return true;
    }
};

bool build(const VUState& s, uint32_t b, const Walk& w, const Original& original, Template& t) {
    const Run A = run_marked(s, b, w, false, original), B = run_marked(s, b, w, true, original);
    if (A.kicks.empty() || A.kicks.size() != B.kicks.size()) REFUSE;
    Builder bl{t, A, B, b, consts(*A.in, b), consts(*B.in, b), {}, {}};
    int vertices = 0;
    // memory as the kicks' packets leave it (run A's start), for what is written after
    auto mem = std::make_unique<VUState>(*A.in);
    for (size_t k = 0; k < A.kicks.size(); ++k) {
        const auto& ka = A.kicks[k].second;
        const auto& kb = B.kicks[k].second;
        if (A.kicks[k].first != B.kicks[k].first || ka.size() != kb.size()) REFUSE;
        Kicked kd;
        kd.addr = static_cast<uint16_t>(A.kicks[k].first);
        if (!bl.quads(reinterpret_cast<const uint32_t*>(ka.data()), reinterpret_cast<const uint32_t*>(kb.data()), kd.addr,
                      static_cast<uint32_t>(ka.size() / 16), vertices, kd.quads))
            REFUSE;
        for (size_t q = 0; q < ka.size() / 16; ++q) std::memcpy(qw(*mem, kd.addr + static_cast<uint32_t>(q)), &ka[q * 16], 16);
        t.kicks.push_back(std::move(kd));
    }
    // the rest of memory: the quadwords whose words differ from those the kicks left
    for (uint32_t a = 0; a < 0x400; ++a) {
        const uint32_t* fa = qw(*A.out, a);
        if (std::memcmp(fa, qw(*mem, a), 16) == 0) continue;
        const uint32_t* fb = qw(*B.out, a);
        // (a run of quadwords: a vertex's three need theirs around them)
        uint32_t n = 1;
        while (a + n < 0x400 && std::memcmp(qw(*A.out, a + n), qw(*mem, a + n), 16) != 0) ++n;
        int v = 2;
        if (!bl.quads(fa, fb, a, n, v, t.rest)) REFUSE;
        a += n - 1;
    }
    // the registers
    for (int r = 0; r < 16; ++r) {
        if (A.out->vi[r] != B.out->vi[r]) REFUSE;
        t.vi[r] = A.out->vi[r];
    }
    for (int r = 0; r < 32; ++r)
        for (uint32_t l = 0; l < 4; ++l) {
            Word& w = t.vf[r][l];
            const uint32_t va = A.out->vf[r].u[l], vb = B.out->vf[r].u[l];
            w.lane = static_cast<uint8_t>(l);
            // (the registers the program loads from the chunk: from there, whatever the values)
            const int loaded = r >= 17 && r <= 20 ? static_cast<int>(kRows) + r - 17
                               : r == 21 ? 650 : r == 22 ? static_cast<int>(kOffset) : r == 23 ? static_cast<int>(kVtxTag)
                               : r == 24 ? static_cast<int>(kAdTag) : r == 28 ? 649 : -1;
            if (loaded >= 0 && qw(*A.in, b + static_cast<uint32_t>(loaded))[l] == va && qw(*B.in, b + static_cast<uint32_t>(loaded))[l] == vb) {
                w.kind = kEntry;
                w.occ = bl.entry((b + static_cast<uint32_t>(loaded)) & 0x3ff, l);
            } else if (loaded >= 0) REFUSE;
            else if (va == A.in->vf[r].u[l] && vb == B.in->vf[r].u[l]) w.kind = kKeep;
            else if ((r == 12 && l == 3) || r == 27) {
                if (!bl.word(va, vb, 0x400 + r, l, w)) REFUSE;
            } else {
                w.kind = kKeep;  // (scratch: not restored)
            }
        }
    t.ok = true;
    return true;
}

// ---- the cache ----

using Cache = std::unordered_map<Key, std::unique_ptr<Template>, KeyHash>;
Cache& cache() {
    thread_local Cache c;  // (the VU1 stage's thread)
    return c;
}
std::atomic<uint64_t> g_built{0}, g_drawn{0}, g_refused{0};

}  // namespace

Counts counts() { return {g_built.load(), g_drawn.load(), g_refused.load()}; }

// orig: (vu1) program 7cd6461a1108d0ef / 3da36d8b839afe72, start 0x00e (0x25c .. 0x399, 0x0e5 .. 0x0ed)
bool draw_e(VUState& s, const Kick& kick, const Original& original) {
    static const bool off = std::getenv("RAC2_VU1_MOBY") != nullptr && std::atoi(std::getenv("RAC2_VU1_MOBY")) == 0;
    if (off) return false;
    const uint32_t b = (s.xtop - 0x164) & 0xffff;
    Walk w;
    if (!walk(s, b, w)) return false;
    const Key k = key_of(s, b, w);
    Cache& c = cache();
    auto it = c.find(k);
    if (it == c.end()) {
        if (c.size() > 16384) c.clear();
        auto t = std::make_unique<Template>();
        if (!build(s, b, w, original, *t)) t->ok = false;
        ++(t->ok ? g_built : g_refused);
        it = c.emplace(k, std::move(t)).first;
    }
    const Template& t = *it->second;
    if (!t.ok) return false;
    g_drawn.fetch_add(1, std::memory_order_relaxed);
    // the vertices
    const Consts cs = consts(s, b);
    thread_local std::vector<Out> outs;
    outs.resize(t.occ.size());
    for (size_t i = 0; i < t.occ.size(); ++i) vertex(s, b, cs, t.occ[i], outs[i]);
    thread_local std::vector<uint32_t> ent;
    ent.resize(t.entry.size());
    for (size_t i = 0; i < t.entry.size(); ++i) ent[i] = qw(s, t.entry[i].first)[t.entry[i].second];
    const uint32_t vf12w = s.vf[12].u[3];
    auto value = [&](const Word& w, uint32_t keep) -> uint32_t {
        switch (w.kind) {
        case kConst: return w.value;
        case kEntry: return ent[w.occ];
        case kVf12w: return vf12w;
        case kSt: return outs[w.occ].st[w.lane];
        case kColour: return qw(s, b + kCol + t.occ[w.occ].vert)[w.lane];
        case kXyz: return outs[w.occ].xyz[w.lane];
        case kFog: return cs.fog;
        case kFogAdc: return cs.fog_adc;
        default: return keep;
        }
    };
    auto put = [&](const std::vector<Quad>& qs) {
        for (const Quad& q : qs) {
            uint32_t* m = qw(s, q.addr);
            for (int l = 0; l < 4; ++l) m[l] = value(q.w[l], m[l]);
        }
    };
    for (const Kicked& kd : t.kicks) {
        put(kd.quads);
        kick(kd.addr);
    }
    put(t.rest);
    for (int r = 0; r < 16; ++r) s.vi[r] = t.vi[r];
    VUVector vf[32];
    for (int r = 0; r < 32; ++r)
        for (int l = 0; l < 4; ++l) vf[r].u[l] = value(t.vf[r][l], s.vf[r].u[l]);
    for (int r = 0; r < 32; ++r) s.vf[r] = vf[r];
    return true;
}

}  // namespace rac2::game::moby
