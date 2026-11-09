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
#include "game/moby_draw.h"

#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/moby_mrp.h>
#include <runtime/mrp/tie_mrp.h>
#include <runtime/vu/vu_native_fast.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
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
    const mrp::TieTemplate* mt = nullptr;  // (RAC2_MRP_MOBY_DRAW: its packets as the MRP draws them, mrp::moby_intern; null: none)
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
    mrp::moby_vertex({c.r0, c.r1, c.r2, c.r3c}, c.off, c.num, o.flags, q4(s, b + kPos + o.vert), q4(s, b + kStq + o.vert), out.st, out.xyz);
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

// the template's packets as the MRP draws them (mrp::moby_intern): run A's, the vertices' quadwords as slots (an occurrence and
// its ADC); null when a word the GS reads is not a constant (the plan then not made)
const mrp::TieTemplate* mrp_template(const Template& t, const Run& A) {
    mrp::TieTemplate m;
    for (size_t k = 0; k < t.kicks.size(); ++k) {
        const Kicked& kd = t.kicks[k];
        const auto& bytes = A.kicks[k].second;
        const size_t n = kd.quads.size();
        if (n * 16 != bytes.size()) return nullptr;
        const size_t q0 = m.slot.size();
        m.packets.push_back(static_cast<uint32_t>(n));
        m.skel.insert(m.skel.end(), bytes.begin(), bytes.end());
        m.slot.resize(q0 + n, -1);
        for (size_t q = 0; q < n; ++q) {
            const Quad& c = kd.quads[q];
            if (c.addr != ((kd.addr + q) & 0x3ff)) return nullptr;
            if (c.w[0].kind == kSt) {
                if (q + 2 >= n) return nullptr;
                const Quad &col = kd.quads[q + 1], &xyz = kd.quads[q + 2];
                const uint16_t o = c.w[0].occ;
                if (col.w[0].kind != kColour || col.w[0].occ != o || xyz.w[0].kind != kXyz || xyz.w[0].occ != o) return nullptr;
                const uint16_t gv = static_cast<uint16_t>(o | (xyz.w[3].kind == kFogAdc ? 0x8000u : 0u));
                const int32_t gi = static_cast<int32_t>(m.gv.size());
                m.gv.push_back(gv);
                for (int j = 0; j < 3; ++j) {
                    m.slot[q0 + q + j] = gi * 3 + j;
                    std::memset(&m.skel[(q0 + q + j) * 16], 0, 16);
                }
                q += 2;
                continue;
            }
            for (int l = 0; l < 3; ++l)
                if (c.w[l].kind != kConst) return nullptr;
            if (c.w[3].kind != kConst) {  // (a word the GS reads only in a tag: the plan's to say)
                m.slot[q0 + q] = -2;
                std::memset(&m.skel[(q0 + q) * 16 + 12], 0, 4);
            }
        }
    }
    m.nocc = static_cast<uint32_t>(t.occ.size());
    const mrp::TieTemplate* r = mrp::moby_intern(std::move(m));
    return r->plan.ok ? r : nullptr;
}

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
    if (mrp::moby_draw_mode() != 0) t.mt = mrp_template(t, A);
    return true;
}

// ---- the cache ----

using Cache = std::unordered_map<Key, std::unique_ptr<Template>, KeyHash>;
Cache& cache() {
    thread_local Cache c;  // (the VU1 stage's thread)
    return c;
}
std::atomic<uint64_t> g_built{0}, g_drawn{0}, g_refused{0};
std::atomic<uint64_t> g_records{0}, g_checked{0}, g_bad{0}, g_planned{0};
// (RAC2_MRP_MOBYS_CLIP_STATE=original, testing: a drawn clipping chunk of a skipped moby leaves VU1's state as the generated
// 0x00a does, run on the fixed pattern, not as 0x00e's template)
const bool g_write_buffers = std::getenv("RAC2_MRP_MOBY_BUFFERS") != nullptr && std::atoi(std::getenv("RAC2_MRP_MOBY_BUFFERS")) != 0;
const bool g_clip_original = [] {
    const char* e = std::getenv("RAC2_MRP_MOBYS_CLIP_STATE");
    return e != nullptr && std::string(e) == "original";
}();

// a chunk as its record (mrp::g_moby_sink): the template's, the constants, per occurrence its integers and its colour
const mrp::TieDraw& record(const VUState& s, uint32_t b, const Template& t, const Consts& cs) {
    thread_local mrp::TieDraw d;
    thread_local uint64_t serial = 0;
    d.t = t.mt;
    d.native.reset();
    d.m = {cs.r0, cs.r1, cs.r2, cs.r3c};
    d.off = cs.off;
    d.num = cs.num;
    d.fog = cs.fog;
    d.fog_adc = cs.fog_adc;
    d.factor = 0;
    d.serial = 1ull << 63 | ++serial;  // (apart from the ties')
    const size_t n = t.occ.size();
    d.mv.resize(n * 8);
    d.col.resize(n);
    d.lit = nullptr;
    // (the lighting left to the GPU) the light rows of the job the first normal names; per vertex an entry: its normal, or (a
    // colour, or another job's normal) its colour
    const float(*light)[4] = nullptr;
    uint32_t tag = 0;
    int16_t entry[kVerts];
    for (size_t i = 0; i < n && light == nullptr; ++i) {
        const uint32_t* c = qw(s, b + kCol + t.occ[i].vert);
        if (mrp::moby_lit(c) && (light = mrp::moby_lit_job(c[3])) != nullptr) tag = c[3];
    }
    uint8_t alpha = 0;
    if (light != nullptr && mrp::light_alpha(light, alpha)) {
        d.lit = std::make_shared<mrp::MobyLight>();
        std::memcpy(d.lit->light, light, sizeof d.lit->light);
        std::fill(entry, entry + kVerts, -1);
    } else {
        light = nullptr;
    }
    for (size_t i = 0; i < n; ++i) {
        const Occ& o = t.occ[i];
        uint32_t* v = &d.mv[i * 8];
        std::memcpy(v, qw(s, b + kPos + o.vert), 12);
        v[3] = o.flags;
        std::memcpy(v + 4, qw(s, b + kStq + o.vert), 12);
        v[7] = 0;
        uint32_t c[4];
        std::memcpy(c, qw(s, b + kCol + o.vert), 16);
        if (light == nullptr) {
            if (mrp::moby_lit(c)) mrp::moby_lit_resolve(c);
            d.col[i] = (c[0] & 0xff) | (c[1] & 0xff) << 8 | (c[2] & 0xff) << 16 | (c[3] & 0xff) << 24;
            continue;
        }
        std::vector<uint32_t>& nrm = d.lit->nrm;
        if (entry[o.vert] < 0) {
            entry[o.vert] = static_cast<int16_t>(nrm.size() / 4);
            if (mrp::moby_lit(c) && c[3] == tag) {
                nrm.insert(nrm.end(), {c[0], c[1], c[2], 0});
            } else {
                if (mrp::moby_lit(c)) mrp::moby_lit_resolve(c);
                nrm.insert(nrm.end(), {mrp::kMobyLitColour, (c[0] & 0xff) | (c[1] & 0xff) << 8 | (c[2] & 0xff) << 16 | (c[3] & 0xff) << 24, 0, 0});
            }
        }
        const uint32_t* e = &nrm[static_cast<size_t>(entry[o.vert]) * 4];
        const uint32_t a = e[0] == mrp::kMobyLitColour ? e[1] >> 24 : alpha;
        d.col[i] = a << 24 | static_cast<uint32_t>(entry[o.vert]);
    }
    return d;
}
// (the lighting left to the GPU) the chunk's colours that hold normals made the colours, where the program reads them
void resolve_lit(VUState& s, uint32_t b) {
    for (uint32_t i = 1; i < kVerts; ++i) {
        uint32_t* c = qw(s, b + kCol + i);
        if (mrp::moby_lit(c)) mrp::moby_lit_resolve(c);
    }
}
// (RAC2_MRP_MOBY_DRAW=2) a kicked packet against the one the record makes: the words the GS reads
void check(const VUState& s, const Kicked& kd, const mrp::TieTemplate& mt, const uint8_t* made, size_t q0) {
    bool same = true;
    for (size_t q = 0; q < kd.quads.size(); ++q) {
        const uint32_t* a = qw(s, kd.addr + static_cast<uint32_t>(q));
        uint32_t b[4];
        std::memcpy(b, made + (q0 + q) * 16, 16);
        const int32_t sl = mt.slot[q0 + q];
        if (sl == -2) same &= std::memcmp(a, b, 12) == 0;
        else if (sl < 0) same &= std::memcmp(a, b, 16) == 0;
        else if (sl % 3 == 0) same &= a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
        else if (sl % 3 == 1) same &= ((a[0] ^ b[0]) & 0xff) == 0 && ((a[1] ^ b[1]) & 0xff) == 0 && ((a[2] ^ b[2]) & 0xff) == 0 && ((a[3] ^ b[3]) & 0xff) == 0;
        else same &= std::memcmp(a, b, 16) == 0;
    }
    const uint64_t n = g_checked.fetch_add(1) + 1;
    if (!same && g_bad.fetch_add(1) < 10) std::fprintf(stderr, "[mrp-moby] a packet differs from its record's (at 0x%03x)\n", kd.addr);
    if ((n & (n - 1)) == 0 && n >= 1024)
        std::fprintf(stderr, "[mrp-moby] %llu packets checked against their records', %llu different\n", static_cast<unsigned long long>(n),
                     static_cast<unsigned long long>(g_bad.load()));
}

// (the MRP's native mobys, runtime/mrp/moby_native.h) the chunk of part `part` of moby `m` drawn natively: its record's native data
// (the moby's pose, per occurrence its slot's geometry). Otherwise (counted): kNotMoby, a start no moby's part (the effects the draw
// lists send through the moby program after the last moby), drawn as before; kNotDrawn, a moby's part this cannot draw (not
// resolved, no pose), drawn from the record -- or, with the skinning skipped (RAC2_MOBY_SKIP), not at all: its vertices were
// never written
enum NativeResult { kDrawn, kNotMoby, kNotDrawn };
// Which of moby `m`'s parts the chunk at `b` is, the program's start being its part `part`'s turn: that part when its index block is
// the part's (or not known); else the earlier part whose index block it is -- a part sent again after the parts, a second pass of
// the same vertices (level 17's 5-part platform sends its 5 parts twice; with the skinning skipped the second pass was drawn from
// records never skinned: spikes over the screen) --; -1 for none (a shadow mesh's chunk, an effect's after the last moby).
// `repeat`: an earlier part's (the turn does not move on).
int part_of_chunk(const VUState& s, uint32_t b, const mrp::MobyNativeMoby* m, uint32_t part, bool& repeat) {
    repeat = false;
    const mrp::MobyNativePart* p = part < m->part_count() ? m->part(part) : nullptr;
    if (part < m->part_count() && p == nullptr) return static_cast<int>(part);
    uint32_t hw[12];
    for (uint32_t q = 0; q < 3; ++q) std::memcpy(&hw[4 * q], qw(s, b + kHead + q), 16);
    const uint64_t h = mrp::MobyNativePart::head_hash(hw);
    if (part < m->part_count() && p->head == 0) {  // (a part decoded from EE memory: its index block as its chunk has it, for a repeat)
        if (m->heads_seen.size() < m->part_count()) m->heads_seen.resize(m->part_count());
        m->heads_seen[part] = h;
        return static_cast<int>(part);
    }
    if (p != nullptr && p->head == h) return static_cast<int>(part);
    // (level 22: a 1-part moby decoded from EE memory sends its part twice; its second pass, not told, was drawn from a record never
    // skinned: stretched triangles on the road)
    for (size_t k = 0; k < m->part_count() && k < part; ++k)
        if (m->part(k) != nullptr && (m->part(k)->head != 0 ? m->part(k)->head == h : k < m->heads_seen.size() && m->heads_seen[k] == h)) {
            repeat = true;
            return static_cast<int>(k);
        }
    return -1;
}

NativeResult native(const VUState& vs, uint32_t vb, mrp::TieDraw& d, const Template& t, const mrp::MobyNativeMoby* m, uint32_t part, bool clip) {
    mrp::MobyNativeCounts& n = mrp::moby_native_counts();
    if (m == nullptr) {
        ++n.no_moby;
        return kNotMoby;
    }
    if (m->skin == nullptr) {
        ++n.no_pose;
        return kNotDrawn;
    }
    bool repeat = false;
    const int pk = part_of_chunk(vs, vb, m, part, repeat);
    if (pk < 0) {
        ++n.no_part;
        if (m->skipped) ++(part >= m->part_count() ? n.past_skipped : n.other_skipped);
        return kNotMoby;
    }
    if (repeat) {
        ++n.repeats;
    } else {
        mrp::moby_native_matched();
    }
    part = static_cast<uint32_t>(pk);
    const mrp::MobyNativePart* p = m->part(part);
    if (p == nullptr || !p->ok) {
        ++n.unresolved;
        return kNotDrawn;
    }
    auto c = std::make_shared<mrp::MobyNativeChunk>();
    c->skin = m->skin;
    c->skin_serial = m->serial;
    c->part = part;
    c->skipped = m->skipped;
    c->parts = static_cast<uint32_t>(m->part_count());
    c->clip = clip;
    c->geom.resize(t.occ.size() * 8);
    for (size_t i = 0; i < t.occ.size(); ++i) {
        const uint32_t s = t.occ[i].vert - 1u;
        if (s >= p->slots.size()) {  // (not this part's chunk)
            ++n.unresolved;
            return kNotDrawn;
        }
        p->slots[s].geom(&c->geom[i * 8]);
        if (part >= m->sent.size() || s >= m->sent[part]) {  // (not sent: VU1's memory as it was, the record's)
            c->geom[i * 8 + 3] |= mrp::MobyNativeSlot::kFromMemory;
            ++n.from_memory;
        }
    }
    d.native = std::move(c);
    if (m->skipped) mrp::moby_native_fill(d);  // (the GS stage reads the record's vertices: the mip levels, the alpha test's bounds)
    static const bool fill_check = std::getenv("RAC2_MRP_MOBYS_FILL_CHECK") != nullptr;
    if (fill_check) mrp::moby_native_fill_check(d);
    ++n.native;
    if (clip) ++n.clip;
    return kDrawn;
}

}  // namespace

Counts counts() { return {g_built.load(), g_drawn.load(), g_refused.load()}; }

// (the skinning skipped) a marked moby's part: its vertices in VU1's memory were never written (stale, often degenerate: the
// templates' marked runs then refused them), and nothing drawn reads them -- the GPU skins the part. A fixed pattern in their
// place (positions, colours), so that the chunk's template is made as with written ones
static void fill_unwritten(VUState& s, uint32_t b, const mrp::MobyNativeMoby* m, uint32_t part) {
    if (m == nullptr || !m->skipped) return;
    // (only a part's chunk: a shadow mesh's chunk between the parts carries the vertices the reference wrote into the chain)
    bool repeat = false;
    if (part_of_chunk(s, b, m, part, repeat) < 0) return;
    for (uint32_t i = 1; i < kVerts; ++i) {
        uint32_t* p = qw(s, b + kPos + i);
        p[0] = i * 16, p[1] = i * 48, p[2] = 1000 + i * 8, p[3] = 0;
        uint32_t* c = qw(s, b + kCol + i);
        c[0] = c[1] = c[2] = c[3] = 0x80;
    }
}

// (the skinning skipped) a chunk's VU1 state as start 0x00e's template leaves it, without its kicks: what draw_e does for a chunk
// handed on as its record. For a clipping chunk in place of the generated 0x00a, whose clipping follows the vertices: with
// the skinning skipped they were never written, and its leftovers (vf27's buffers, their words) made later templates refused
// and their kicked packets garbage (render targets out of nowhere, the process past 4 GB)
static void apply_state(VUState& s, uint32_t b, const Template& t, const Consts& cs) {
    thread_local std::vector<uint32_t> ent;
    ent.resize(t.entry.size());
    for (size_t i = 0; i < t.entry.size(); ++i) ent[i] = qw(s, t.entry[i].first)[t.entry[i].second];
    const uint32_t vf12w = s.vf[12].u[3];
    auto value = [&](const Word& w, uint32_t keep) -> uint32_t {
        switch (w.kind) {
        case kConst: return w.value;
        case kEntry: return ent[w.occ];
        case kVf12w: return vf12w;
        case kColour: return qw(s, b + kCol + t.occ[w.occ].vert)[w.lane];
        case kFog: return cs.fog;
        case kFogAdc: return cs.fog_adc;
        default: return keep;  // (kSt, kXyz: the vertices' words left as they were, as for a record)
        }
    };
    auto put = [&](const std::vector<Quad>& qs) {
        for (const Quad& q : qs) {
            uint32_t* m = qw(s, q.addr);
            for (int l = 0; l < 4; ++l) m[l] = value(q.w[l], m[l]);
        }
    };
    if (g_write_buffers)  // (the buffers never kicked: no start reads them, as in draw_e)
        for (const Kicked& kd : t.kicks) put(kd.quads);
    put(t.rest);
    for (int r = 0; r < 16; ++r) s.vi[r] = t.vi[r];
    VUVector vf[32];
    for (int r = 0; r < 32; ++r)
        for (int l = 0; l < 4; ++l) vf[r].u[l] = value(t.vf[r][l], s.vf[r].u[l]);
    for (int r = 0; r < 32; ++r) s.vf[r] = vf[r];
}

// orig: (vu1) program 7cd6461a1108d0ef / 3da36d8b839afe72, start 0x00e (0x25c .. 0x399, 0x0e5 .. 0x0ed)
bool draw_e(VUState& s, const Kick& kick, const Original& original) {
    static const bool off = std::getenv("RAC2_VU1_MOBY") != nullptr && std::atoi(std::getenv("RAC2_VU1_MOBY")) == 0;
    // (the MRP's native mobys: each start is the marked moby's next part)
    uint32_t part = 0;
    const mrp::MobyNativeMoby* nm = mrp::moby_native_on() ? mrp::moby_native_start(part) : nullptr;
    if (mrp::moby_native_on()) ++mrp::moby_native_counts().chunks;
    const uint32_t b = (s.xtop - 0x164) & 0xffff;
    const bool lit = mrp::moby_light_deferred();
    if (off) {
        if (lit) resolve_lit(s, b);
        return false;
    }
    fill_unwritten(s, b, nm, part);
    Walk w;
    if (!walk(s, b, w)) {
        if (lit) resolve_lit(s, b);
        return false;
    }
    if (mrp::g_moby_chunk_hook != nullptr) mrp::g_moby_chunk_hook(s.mem.data(), b);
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
    if (!t.ok) {
        if (lit) resolve_lit(s, b);
        return false;
    }
    g_drawn.fetch_add(1, std::memory_order_relaxed);
    const Consts cs = consts(s, b);
    // (the MRP: the chunk handed on as its record; the vertices' words left as they were in VU memory -- the GS reads them from
    // the record, and no start reads them)
    const int mrp_mode = t.mt != nullptr ? mrp::moby_draw_mode() : 0;
    if (mrp::moby_draw_mode() != 0) {
        const uint64_t n = g_drawn.load(std::memory_order_relaxed);
        if (t.mt != nullptr) g_planned.fetch_add(1, std::memory_order_relaxed);
        if ((n & (n - 1)) == 0 && n >= 4096)
            std::fprintf(stderr, "[mrp-moby] %llu chunks drawn, %llu from records (%llu templates, %llu refused)\n", static_cast<unsigned long long>(n),
                         static_cast<unsigned long long>(g_planned.load()), static_cast<unsigned long long>(g_built.load()),
                         static_cast<unsigned long long>(g_refused.load()));
    }
    const bool sink = (mrp_mode == 1 || mrp_mode == 3) && mrp::g_moby_sink != nullptr;
    if (lit && !sink) resolve_lit(s, b);
    if (sink) {
        mrp::TieDraw& d = const_cast<mrp::TieDraw&>(record(s, b, t, cs));
        const NativeResult r = mrp::moby_native_on() ? native(s, b, d, t, nm, part, false) : kNotMoby;
        if (r == kNotDrawn && nm != nullptr && nm->skipped) {
            ++mrp::moby_native_counts().dropped;
        } else {
            mrp::g_moby_sink(d);
            g_records.fetch_add(1, std::memory_order_relaxed);
        }
    }
    // the vertices
    thread_local std::vector<Out> outs;
    outs.resize(sink ? 0 : t.occ.size());
    if (!sink)
        for (size_t i = 0; i < t.occ.size(); ++i) vertex(s, b, cs, t.occ[i], outs[i]);
    thread_local std::vector<uint32_t> ent;
    ent.resize(t.entry.size());
    for (size_t i = 0; i < t.entry.size(); ++i) ent[i] = qw(s, t.entry[i].first)[t.entry[i].second];
    const uint32_t vf12w = s.vf[12].u[3];
    bool exact = true;  // (false: the kicked packets' words, which the record replaces)
    auto value = [&](const Word& w, uint32_t keep) -> uint32_t {
        switch (w.kind) {
        case kConst: return w.value;
        case kEntry: return ent[w.occ];
        case kVf12w: return vf12w;
        case kSt: return sink ? keep : outs[w.occ].st[w.lane];
        case kColour: {
            // (the record's: the packets' words left as they are, as the positions'; a register's or the rest's the colour)
            const uint32_t* c = qw(s, b + kCol + t.occ[w.occ].vert);
            if (!mrp::moby_lit(c)) return c[w.lane];
            if (!exact) return keep;
            uint32_t r[4];
            std::memcpy(r, c, 16);
            mrp::moby_lit_resolve(r);
            return r[w.lane];
        }
        case kXyz: return sink ? keep : outs[w.occ].xyz[w.lane];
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
    thread_local std::vector<uint8_t> made;
    if (mrp_mode == 2) {
        made.resize(t.mt->skel.size());
        mrp::tie_expand(record(s, b, t, cs), made.data());
    }
    size_t q0 = 0;
    for (const Kicked& kd : t.kicks) {
        // (the record handed on: its buffers are never kicked, and no start reads them -- writing them word by word was about half
        // of this; RAC2_MRP_MOBY_BUFFERS=1, testing: written as before)
        if (sink && !g_write_buffers && mrp_mode != 2) continue;
        exact = !sink;
        put(kd.quads);
        exact = true;
        if (mrp_mode == 2) check(s, kd, *t.mt, made.data(), q0);
        q0 += kd.quads.size();
        if (!sink) kick(kd.addr);
    }
    put(t.rest);
    for (int r = 0; r < 16; ++r) s.vi[r] = t.vi[r];
    VUVector vf[32];
    for (int r = 0; r < 32; ++r)
        for (int l = 0; l < 4; ++l) vf[r].u[l] = value(t.vf[r][l], s.vf[r].u[l]);
    for (int r = 0; r < 32; ++r) s.vf[r] = vf[r];
    return true;
}

// orig: (vu1) program 7cd6461a1108d0ef / 3da36d8b839afe72, start 0x00a (the chunk with back-face culling and the clipper): with the
// MRP's native mobys, a marked moby's chunk handed on as its native record (start 0x00e's template: the same chunk, its strips
// clipped by the GPU) and the generated port run for VU1's state, its kicks dropped; otherwise left to the generated port
bool draw_a(VUState& s, const Kick& kick, const Original& original, const OriginalAt& original_at) {
    (void)kick;
    if (!mrp::moby_native_on()) return false;
    // (RAC2_MRP_MOBYS_CLIP=0, testing: the clipping starts left to the generated port; the parts still counted)
    static const bool clip_off = std::getenv("RAC2_MRP_MOBYS_CLIP") != nullptr && std::atoi(std::getenv("RAC2_MRP_MOBYS_CLIP")) == 0;
    uint32_t part = 0;
    const mrp::MobyNativeMoby* nm = mrp::moby_native_start(part);
    mrp::MobyNativeCounts& n = mrp::moby_native_counts();
    ++n.chunks;
    if (clip_off) return false;
    if (mrp::g_moby_sink == nullptr || nm == nullptr) {
        ++n.no_moby;
        return false;
    }
    const uint32_t b = (s.xtop - 0x164) & 0xffff;
    fill_unwritten(s, b, nm, part);
    Walk w;
    if (!walk(s, b, w)) {
        ++n.no_template;
        return false;
    }
    const Key k = key_of(s, b, w);
    Cache& c = cache();
    auto it = c.find(k);
    if (it == c.end()) {
        if (c.size() > 16384) c.clear();
        auto t = std::make_unique<Template>();
        const Original e = [&](VUState& st, const Kick& kk) { original_at(st, 0x00e, kk); };
        if (!build(s, b, w, e, *t)) t->ok = false;
        ++(t->ok ? g_built : g_refused);
        it = c.emplace(k, std::move(t)).first;
    }
    const Template& t = *it->second;
    if (!t.ok || t.mt == nullptr) {
        ++n.no_template;
        return false;
    }
    mrp::TieDraw& d = const_cast<mrp::TieDraw&>(record(s, b, t, consts(s, b)));
    const NativeResult r = native(s, b, d, t, nm, part, true);
    if (r == kNotDrawn && nm->skipped) {  // (its vertices never written: not drawn)
        ++n.dropped;
        apply_state(s, b, t, consts(s, b));
        return true;
    }
    if (r != kDrawn) return false;
    std::memcpy(const_cast<uint32_t*>(d.native->clip_scale), qw(s, b + 650), 16);
    mrp::g_moby_sink(d);
    g_records.fetch_add(1, std::memory_order_relaxed);
    // (VU1's state: with the skinning skipped, 0x00e's template's -- the generated 0x00a would clip the fixed pattern of
    // fill_unwritten, about a tenth of the VU1 stage for nothing; otherwise the generated 0x00a's, its kicks dropped)
    if (nm->skipped && !g_clip_original) apply_state(s, b, t, consts(s, b));
    else original(s, [](uint32_t) {});
    return true;
}

}  // namespace rac2::game::moby
