// The tie program's instance draw, by hand (docs/plan.md, rule 2): VU1, micro image 884397c4944830c3, start 0 (micro 0x000,
// on to 0x123..0x39c). Proved by RAC2_VU1_HAND_VERIFY=1 against the generated port of the original.
//
// A tie class packet is first unpacked by the same program (start 6 / 8, still the generated port): at 0x30 of VU memory
// its vertices as floats, in four lists; at the output buffer (vf21.x) the GIF packet's header, its strips' tags and
// ad-gifs. Each instance then runs start 0 on its record at vi03:
//
//   +0..3  the matrix rows (object to clip space)        +4  x: the morph factor; y (integer): alpha, 0x80 opaque
//   +5     w: the fog                                    +6  one colour per vertex, in the lists' order
//
// and fills the packet's vertex slots (STQ, RGBAQ, XYZF2: three quadwords at each slot address) before XGKICK. A vertex is
// two quadwords (the position, its w the slot address as a float; s t q, its w a second slot address in the dual lists),
// three for the morphing ones (the position, a delta xyz, s t q): position * factor + delta. The lists end with the
// vertex whose slot is the list's end marker (vi04 / vi06 / vi07 / vi08), plus the vertices the pipelined loop has already
// loaded then (3 singles, 2 duals, none for the morphs); vi05 != 0: no dual list; vi14 != 0: no morph lists.
//
// The VU's arithmetic exactly (vu_native_fast.h): operands clamped (denormals to zero, Inf / NaN to the largest float),
// IEEE single rounding, no fused multiply-add, results clamped. Instances with an alpha other than 0x80 (the program
// rewrites their colours' alpha first) are left to the generated port.
#include "game/ports.h"
#include "game/render/vu1_mrp.h"

#include <runtime/mrp/tie_mrp.h>
#include <runtime/mrp/world_direct.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native_fast.h>

#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace rac2::game {

namespace {

using namespace vun;
using mrp::tie_clampv;
using mrp::tie_lane;

inline I4 qload(const VUState& s, uint32_t a) { return _mm_load_si128(reinterpret_cast<const __m128i*>(&s.mem[(a & 0x3ff) * 16])); }
inline void qstore(VUState& s, uint32_t a, I4 v) { _mm_store_si128(reinterpret_cast<__m128i*>(&s.mem[(a & 0x3ff) * 16]), v); }
inline I4 with_w(I4 v, uint32_t w) {
    alignas(16) uint32_t u[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(u), v);
    u[3] = w;
    return _mm_load_si128(reinterpret_cast<const __m128i*>(u));
}
// ADDx.w: a float w plus the output buffer's offset (both clamped), the result clamped
inline uint32_t add_w(uint32_t w, float off) { return u_of(f_of(tie_lane(tie_clampv(_mm_set1_epi32(static_cast<int>(u_of(cop(w) + off)))), 0))); }

struct Instance {
    mrp::TieRows m;
    uint32_t fog;     // FTOI4 of +5.w
    float off;        // vf21.x, the output buffer's offset (clamped)
    uint32_t colour;  // the next colour's address
};

// One vertex, written at `slot` (and `slot2` >= 0): its ST quadword's w `stq_w`
inline void vertex(VUState& s, Instance& in, I4 pos, I4 stq, uint32_t stq_w, int32_t slot, int32_t slot2) {
    I4 st;
    alignas(16) uint32_t xyzf[4];
    mrp::tie_vertex(in.m, in.fog, pos, stq, st, xyzf);
    st = with_w(st, stq_w);
    const I4 xv = _mm_load_si128(reinterpret_cast<const __m128i*>(xyzf));
    const I4 col = qload(s, in.colour++);
    qstore(s, static_cast<uint32_t>(slot), st);
    qstore(s, static_cast<uint32_t>(slot) + 1, col);
    qstore(s, static_cast<uint32_t>(slot) + 2, xv);
    if (slot2 >= 0) {
        qstore(s, static_cast<uint32_t>(slot2), st);
        qstore(s, static_cast<uint32_t>(slot2) + 1, col);
        qstore(s, static_cast<uint32_t>(slot2) + 2, xv);
    }
}

inline int16_t mtir(uint32_t u) { return static_cast<int16_t>(u & 0xffff); }

// The MRP (runtime/mrp/tie_mrp.h): the class's template per output buffer, kept while VU1 memory holds the same class --
// until a program other than this instance draw starts or an UNPACK writes outside the double buffer (VUState::data_gen)
struct TemplateCache {
    uint32_t gen = 0;
    uint32_t out[4] = {};
    const mrp::TieTemplate* t[4] = {};
    int n = 0;
};
TemplateCache g_cache;

// the template of the class in VU memory, drawn into the output buffer at `out` (its vertices from `v0`, `count` of each
// list); nullptr when the packet is not one this draw can stand for (a quadword of a vertex tag no vertex writes, a slot
// outside the packet)
const mrp::TieTemplate* build_template(const VUState& s, uint32_t v0, const uint32_t count[4], float off, uint32_t out) {
    std::vector<mrp::TieVertex> verts;
    constexpr uint32_t kSize[4] = {2, 2, 3, 3};
    std::vector<std::pair<int32_t, int32_t>> slots;
    uint32_t v = v0;
    for (uint32_t l = 0; l < 4; ++l)
        for (uint32_t n = 0; n < count[l]; ++n, v += kSize[l]) {
            mrp::TieVertex x;
            std::memcpy(x.pos, &s.mem[(v & 0x3ff) * 16], 16);
            if (l >= 2) std::memcpy(x.delta, &s.mem[((v + 1) & 0x3ff) * 16], 16);
            else std::memset(x.delta, 0, 16);
            std::memcpy(x.stq, &s.mem[((v + kSize[l] - 1) & 0x3ff) * 16], 16);
            x.morph = l >= 2 ? 1 : 0;
            const int32_t a = static_cast<int32_t>(static_cast<uint16_t>(mtir(add_w(x.pos[3], off)) - static_cast<int32_t>(out)) & 0x3ff);
            const int32_t b = (l == 1 || l == 3) ? static_cast<int32_t>(static_cast<uint16_t>(mtir(add_w(x.stq[3], off)) - static_cast<int32_t>(out)) & 0x3ff) : -1;
            slots.emplace_back(a, b);
            verts.push_back(x);
        }
    return vu1mrp::template_from(s, std::move(verts), slots, out);
}

// (the VU1 stage's thread) the classes met, by key
vu1mrp::ClassTable g_classes;

// the lists' vertex counts for an instance drawn into the output buffer `out` (vf21.x after the swap) with the end markers `end`:
// singles, duals (none when vi05 != 0), morphing singles and duals (none when vi14 != 0), walked without writing; false for a list
// that does not end
bool list_counts(const VUState& s, float off, const int16_t end[4], uint32_t count[4]) {
    const bool has[4] = {true, s.vi[5] == 0, s.vi[14] == 0, s.vi[14] == 0};
    constexpr uint32_t kSize[4] = {2, 2, 3, 3}, kInFlight[4] = {3, 2, 0, 0};
    const uint32_t v0 = static_cast<uint16_t>(s.vi[2]);
    for (uint32_t l = 0, v = v0; l < 4; ++l) {
        count[l] = 0;
        if (!has[l]) continue;
        for (;;) {
            ++count[l];
            const int16_t slot = mtir(add_w(reinterpret_cast<const uint32_t*>(&s.mem[(v & 0x3ff) * 16])[3], off));
            v += kSize[l];
            if (slot == end[l]) break;
            if (v - v0 > 0x380) return false;
        }
        // (the loop is software-pipelined: the vertices already loaded when the marker's is written are drawn too)
        count[l] += kInFlight[l];
        v += kInFlight[l] * kSize[l];
    }
    return true;
}

// the class's template as the instance draw finds it (a known key: the one kept), into the output buffer the next instance would use
const mrp::TieTemplate* class_of(const VUState& s, uint32_t out, float off, const uint32_t count[4]) {
    const uint32_t v0 = static_cast<uint16_t>(s.vi[2]);
    const uint32_t oa = static_cast<uint16_t>(mtir(out)) & 0x3ff;
    const uint32_t nq = count[0] * 2 + count[1] * 2 + count[2] * 3 + count[3] * 3;
    const vu1mrp::ClassKey key = vu1mrp::class_key(s, v0, nq, oa);
    const mrp::TieTemplate* const* found = g_classes.find(key);
    return found != nullptr ? *found : g_classes.insert(key, build_template(s, v0, count, off, oa));
}

}  // namespace

// orig: (vu1) micro image 884397c4944830c3, start 0x000 (0x123..0x39c)
bool vu1_tie_instance(VUState& s, const std::function<void(uint32_t)>& kick) {
    const uint32_t b = static_cast<uint16_t>(s.vi[3]);
    const uint32_t* rec4 = reinterpret_cast<const uint32_t*>(&s.mem[((b + 4) & 0x3ff) * 16]);
    if ((rec4[1] & 0xffff) != 0x80) return false;  // (the alpha rewrite: the generated port)
    // (0x001, the branch's delay slot) the output buffers swapped: MR32 vf21
    const VUVector o = s.vf[21];
    VUVector& vf21 = s.vf[21];
    Instance in;
    in.m.r0 = cop4(qload(s, b));
    in.m.r1 = cop4(qload(s, b + 1));
    in.m.r2 = cop4(qload(s, b + 2));
    in.m.r3c = tie_clampv(cop4(qload(s, b + 3)));
    in.fog = ftoi(reinterpret_cast<const uint32_t*>(&s.mem[((b + 5) & 0x3ff) * 16])[3], 16.0f);
    const uint32_t out = o.u[1];  // vf21.x after the swap: the output buffer (2^23 + its address, as a float)
    in.off = cop(out);
    in.colour = b + 6;
    const I4 f = _mm_set1_epi32(static_cast<int>(u_of(cop(rec4[0]))));
    // the end markers moved to this output buffer
    const int16_t d = static_cast<int16_t>(mtir(out) - s.vi[15]);
    const int16_t end[4] = {static_cast<int16_t>(s.vi[4] + d), static_cast<int16_t>(s.vi[6] + d), static_cast<int16_t>(s.vi[7] + d),
                            static_cast<int16_t>(s.vi[8] + d)};
    // the lists' vertices (a list that does not end: the generated port)
    uint32_t count[4] = {};
    if (!list_counts(s, in.off, end, count)) return false;
    const uint32_t v0 = static_cast<uint16_t>(s.vi[2]);
    // (the MRP) the class's template and this instance's record
    const int mrp_mode = mrp::tie_mode();
    thread_local mrp::TieInstance rec;
    rec.t = nullptr;
    if (mrp_mode != 0) {
        if (s.data_gen != g_cache.gen + 1) g_cache = TemplateCache{};
        g_cache.gen = s.data_gen;
        const uint32_t oa = static_cast<uint16_t>(mtir(out)) & 0x3ff;
        int k = 0;
        while (k < g_cache.n && g_cache.out[k] != oa) ++k;
        if (k == g_cache.n && k < 4) {
            g_cache.out[k] = oa;
            g_cache.t[k] = class_of(s, out, in.off, count);
            g_cache.n = k + 1;
        }
        rec.t = k < 4 ? g_cache.t[k] : nullptr;
        rec.m = in.m;
        rec.factor = u_of(cop(rec4[0]));
        rec.fog = in.fog;
        const uint32_t nv = count[0] + count[1] + count[2] + count[3];
        rec.col.resize(static_cast<size_t>(nv) * 4);
        for (uint32_t i = 0; i < nv; ++i) std::memcpy(&rec.col[i * 4], &s.mem[((b + 6 + i) & 0x3ff) * 16], 16);
    }
    vf21.u[0] = o.u[1];
    vf21.u[1] = o.u[2];
    vf21.u[2] = o.u[3];
    vf21.u[3] = o.u[0];
    s.vi[15] = static_cast<int16_t>(s.vi[15] + d);
    s.vi[4] = end[0];
    s.vi[6] = end[1];
    s.vi[7] = end[2];
    s.vi[8] = end[3];
    // handed on as a record: the vertices are worked out where they are drawn
    const bool sink = mrp_mode == 1 && rec.t != nullptr && mrp::g_tie_sink != nullptr;
    uint32_t v = v0;
    if (!sink) {
    for (uint32_t n = 0; n < count[0]; ++n, v += 2) {
        const I4 pos = qload(s, v), stq = qload(s, v + 1);
        vertex(s, in, pos, stq, tie_lane(stq, 3), mtir(add_w(tie_lane(pos, 3), in.off)), -1);
    }
    for (uint32_t n = 0; n < count[1]; ++n, v += 2) {
        const I4 pos = qload(s, v), stq = qload(s, v + 1);
        const uint32_t w2 = add_w(tie_lane(stq, 3), in.off);
        vertex(s, in, pos, stq, w2, mtir(add_w(tie_lane(pos, 3), in.off)), mtir(w2));
    }
    for (uint32_t l = 2; l < 4; ++l)
        for (uint32_t n = 0; n < count[l]; ++n, v += 3) {
            const I4 pos = qload(s, v), delta = qload(s, v + 1), stq = qload(s, v + 2);
            const I4 m = mrp::tie_morph(pos, delta, f);
            const uint32_t w2 = add_w(tie_lane(stq, 3), in.off);
            vertex(s, in, m, stq, w2, mtir(add_w(tie_lane(pos, 3), in.off)), l == 3 ? mtir(w2) : -1);
        }
    }
    // the end: the buffers rotated, the packet kicked
    s.vi[9] = 0x80;
    s.vi[1] = mtir(s.vf[21].u[0]);
    s.vi[12] = mtir(s.vf[23].u[3]);
    const VUVector g = s.vf[22];
    s.vf[22].u[0] = g.u[1];
    s.vf[22].u[1] = g.u[2];
    s.vf[22].u[2] = g.u[3];
    s.vf[22].u[3] = g.u[0];
    s.vi[2] = 0x30;
    s.vf[23].u[1] = 0;
    s.vi[3] = mtir(s.vf[22].u[0]);
    if (mrp_mode == 2) vu1mrp::check_packet(s, static_cast<uint16_t>(s.vi[1]) & 0x3ff, rec, "mrp-tie");
    if (sink) mrp::g_tie_sink(rec);
    else kick(static_cast<uint16_t>(s.vi[1]));
    return true;
}

// (the MRP's world straight from the chain, runtime/mrp/world_direct.h) `n` instances of the class block in VU1's memory whose
// records were made from the chain, left out: what their three tags and their start would leave besides memory -- the VIF's
// double buffer (STMOD 0, the start's TOPS swap), the start's count of the data memory's writes, the instance draw's registers
// (vu1_tie_instance's, the output buffers' and the records' rotation, the end markers). Their memory (the record's unpacks into the
// double buffer) is written over by the block's last two instances, which run.
//
// With bit 31 (the world off VU1, world_direct.h world_resident_mode: the block's class part left out too) its class part's starts
// first (bits 24..30: its MSCALs, 4 then 6 or 8): their VIF part, and what the class start leaves that the next class reads -- the
// output buffers vf21 turned, (x, y, x, y) to (y, t, y, t) with t = vf23.x - x - y (three buffers: 0x162, 0x22e, 0x2fa); the rest
// it sets from the class's header (RAC2_DBG_TIESTART's measure, level 7).
void vu1_tie_skip(vu1::Vu1& vu, uint32_t n) {
    VUState& s = vu.st;
    if ((n >> 31) != 0) {
        const uint32_t starts = (n >> 24) & 0x7f;
        n &= 0xffffffu;
        for (uint32_t k = 0; k < starts; ++k) {
            vu.top = vu.tops;  // (vu1.cpp start_program)
            vu.itop = vu.itops;
            vu.dbf = !vu.dbf;
            vu.tops = (vu.base + (vu.dbf ? vu.ofst : 0)) & 0x3ff;
            s.xtop = vu.top;
            s.data_gen += 2;  // (the class's unpacks, the start)
        }
        vu.mode = 0;
        const uint32_t x = s.vf[21].u[0], y = s.vf[21].u[1];
        const uint32_t t = vun::u_of(vun::cop(tie_lane(tie_clampv(_mm_set1_epi32(static_cast<int>(vun::u_of(vun::cop(s.vf[23].u[0]) - vun::cop(x))))), 0)) -
                                     vun::cop(y));
        const uint32_t tc = tie_lane(tie_clampv(_mm_set1_epi32(static_cast<int>(t))), 0);
        s.vf[21].u[0] = y, s.vf[21].u[1] = tc, s.vf[21].u[2] = y, s.vf[21].u[3] = tc;
    }
    for (uint32_t k = 0; k < n; ++k) {
        vu.mode = 0;
        vu.top = vu.tops;  // (vu1.cpp start_program)
        vu.itop = vu.itops;
        vu.dbf = !vu.dbf;
        vu.tops = (vu.base + (vu.dbf ? vu.ofst : 0)) & 0x3ff;
        s.xtop = vu.top;
        ++s.data_gen;
        const VUVector o = s.vf[21];
        const uint32_t out = o.u[1];
        const int16_t d = static_cast<int16_t>(mtir(out) - s.vi[15]);
        s.vf[21].u[0] = o.u[1];
        s.vf[21].u[1] = o.u[2];
        s.vf[21].u[2] = o.u[3];
        s.vf[21].u[3] = o.u[0];
        s.vi[15] = static_cast<int16_t>(s.vi[15] + d);
        s.vi[4] = static_cast<int16_t>(s.vi[4] + d);
        s.vi[6] = static_cast<int16_t>(s.vi[6] + d);
        s.vi[7] = static_cast<int16_t>(s.vi[7] + d);
        s.vi[8] = static_cast<int16_t>(s.vi[8] + d);
        s.vi[9] = 0x80;
        s.vi[1] = mtir(s.vf[21].u[0]);
        s.vi[12] = mtir(s.vf[23].u[3]);
        const VUVector g = s.vf[22];
        s.vf[22].u[0] = g.u[1];
        s.vf[22].u[1] = g.u[2];
        s.vf[22].u[2] = g.u[3];
        s.vf[22].u[3] = g.u[0];
        s.vi[2] = 0x30;
        s.vf[23].u[1] = 0;
        s.vi[3] = mtir(s.vf[22].u[0]);
    }
}
// (mrp/world_direct.h world_tie_b_learn) the template of the class the tie program's class start left in `s`, as the instance draw
// would learn it at its first instance (start 0: the output buffers swapped, the end markers moved to the new one), nothing written
const mrp::TieTemplate* vu1_tie_learn(const VUState& s) {
    const uint32_t out = s.vf[21].u[1];  // (vf21.x after MR32)
    const float off = cop(out);
    const int16_t d = static_cast<int16_t>(mtir(out) - s.vi[15]);
    const int16_t end[4] = {static_cast<int16_t>(s.vi[4] + d), static_cast<int16_t>(s.vi[6] + d), static_cast<int16_t>(s.vi[7] + d),
                            static_cast<int16_t>(s.vi[8] + d)};
    uint32_t count[4] = {};
    if (!list_counts(s, off, end, count)) return nullptr;
    return class_of(s, out, off, count);
}

namespace {
const bool g_tie_skip_set = [] {
    mrp::g_tie_skip = vu1_tie_skip;
    mrp::g_tie_learn = vu1_tie_learn;
    mrp::g_tie_forget = [](const mrp::TieDead& dead) {  // (template_life.h: and what VU1's memory holds found anew)
        g_classes.forget(dead);
        g_cache = TemplateCache{};
    };
    return true;
}();
}  // namespace

}  // namespace rac2::game
