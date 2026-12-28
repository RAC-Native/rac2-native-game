// The shrub program's instance draw, by hand (docs/plan.md, rule 2): VU1, program 617e427100e072d3 (micro image 0a0a7b2a73fe6325),
// start 0x063 (0x063..0x16a). Proved by RAC2_VU1_HAND_VERIFY=1 against the generated port of the original.
//
// A shrub class is first unpacked by the same program (start 0x011 / 0x015, still the generated port) into the class buffer
// at vi11 (0x002 or 0x078, swapped each class): its header (x: texture groups, y: vertex tags, z: the vertex count n, also
// left in vi12; w: where its vertices start, from vi11), its vertices as floats in two arrays of n quadwords -- A (x y z, w: the
// vertex's slot in the packet) and B (s t q, w: an integer, its colour's index; bit 15 marks the vertex four before the last) --
// and its packet into both output buffers (vf17's lanes, 2^23 + their addresses as floats): GIF tags, ad-gifs, empty vertex slots.
// Each start 0x063 then draws the instances whose records follow at 0x269 - (the last start's base, kept at mem[1].y):
//
//   +0     x: the instance count (the first record only)      +1..+4  the matrix rows (object to clip space)
//   +5     w: the colours' alpha                               +5 + i  colour i (x y z: R G B)
//
// records 28 quadwords apart. For each instance, every vertex of the class: the position through the matrix, the divide,
// s t q scaled by 1/w (as the tie program: mrp::tie_vertex), written at its slot in the output buffer vf17.w -- ST (its w the
// program's stale vf06.w / vf13.w, alternately), RGBAQ (the colour, the alpha), XYZF2 (the fog its w: FTOI4 of
// clamp(+4.w * vf30.z + vf30.w, vf29.x, vf29.y)) -- then vf17 rotated (MR32) and the buffer kicked from vf17.x + (vf28.x for the
// first instance, vf28.y after).
//
// The VU's arithmetic exactly (vu_native_fast.h): operands clamped, IEEE single rounding, no fused multiply-add, results clamped.
#include "game/ports.h"
#include "game/render/vu1_mrp.h"

#include <runtime/mrp/tie_mrp.h>
#include <runtime/mrp/world_direct.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native_fast.h>

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace rac2::game {

namespace {

using namespace vun;
using mrp::tie_clampv;
using mrp::tie_lane;

inline I4 qload(const VUState& s, uint32_t a) { return _mm_load_si128(reinterpret_cast<const __m128i*>(&s.mem[(a & 0x3ff) * 16])); }
inline void qstore(VUState& s, uint32_t a, I4 v) { _mm_store_si128(reinterpret_cast<__m128i*>(&s.mem[(a & 0x3ff) * 16]), v); }
inline const uint32_t* words(const VUState& s, uint32_t a) { return reinterpret_cast<const uint32_t*>(&s.mem[(a & 0x3ff) * 16]); }
inline int16_t mtir(uint32_t u) { return static_cast<int16_t>(u & 0xffff); }
// a lane's VU result: the float `f` through the MAC flag update (clamped)
inline uint32_t fin1(float f) { return tie_lane(tie_clampv(_mm_set1_epi32(static_cast<int>(u_of(f)))), 0); }
// ADD of two lanes (operands clamped, the result clamped)
inline uint32_t add1(uint32_t a, uint32_t b) { return fin1(cop(a) + cop(b)); }

// The MRP: the class's template per kick address, kept while VU1 memory holds the same class (the tie draw's cache, vu1_tie.cpp)
struct TemplateCache {
    uint32_t gen = 0;
    uint32_t out[4] = {};
    const mrp::TieTemplate* t[4] = {};
    int n = 0;
};
TemplateCache g_cache;
vu1mrp::ClassTable g_classes;  // (the VU1 stage's thread)

// the template of the class (arrays from `a0`, n vertices each) as the buffer at `kick` holds it, its slots in buffer `slot_base`
const mrp::TieTemplate* class_template(const VUState& s, uint32_t a0, uint32_t n, uint32_t slot_base, uint32_t kick) {
    if (s.data_gen != g_cache.gen + 1) g_cache = TemplateCache{};
    g_cache.gen = s.data_gen;
    int k = 0;
    while (k < g_cache.n && g_cache.out[k] != kick) ++k;
    if (k < g_cache.n) return g_cache.t[k];
    if (k == 4) return nullptr;
    const vu1mrp::ClassKey key = vu1mrp::class_key(s, a0, 2 * n, kick);
    const mrp::TieTemplate* const* found = g_classes.find(key);
    const mrp::TieTemplate* t = found != nullptr ? *found : nullptr;
    if (found == nullptr) {
        std::vector<mrp::TieVertex> verts(n);
        std::vector<std::pair<int32_t, int32_t>> slots(n);
        for (uint32_t j = 0; j < n; ++j) {
            mrp::TieVertex& v = verts[j];
            std::memcpy(v.pos, words(s, a0 + j), 16);
            std::memset(v.delta, 0, 16);
            std::memcpy(v.stq, words(s, a0 + n + j), 16);
            v.morph = 0;
            const uint32_t slot = static_cast<uint16_t>(mtir(add1(v.pos[3], slot_base)));
            slots[j] = {static_cast<int32_t>((slot - kick) & 0x3ff), -1};
        }
        t = g_classes.insert(key, vu1mrp::template_from(s, std::move(verts), slots, kick));
    }
    g_cache.out[k] = kick;
    g_cache.t[k] = t;
    g_cache.n = k + 1;
    return t;
}

}  // namespace

// orig: (vu1) program 617e427100e072d3, start 0x063 (0x063..0x16a)
bool vu1_shrub_instances(VUState& s, const std::function<void(uint32_t)>& kick) {
    // the records' base: 0x269 less the last start's, kept at mem[1].y
    const int16_t base = static_cast<int16_t>(0x269 - static_cast<int16_t>(words(s, 1)[1] & 0xffff));
    const int16_t count = mtir(words(s, static_cast<uint16_t>(base))[0]);
    const uint32_t n = static_cast<uint16_t>(s.vi[12]);
    const uint32_t a0 = static_cast<uint16_t>(s.vi[11] + mtir(words(s, static_cast<uint16_t>(s.vi[11]))[3]));
    // (the loop's end: the vertex four before the last, the first with bit 15 in B's w; anything else to the generated port)
    if (count <= 0 || n < 6 || n > 0x180) return false;
    for (uint32_t j = 0; j + 4 < n; ++j)
        if (mtir(words(s, a0 + n + j)[3]) < 0) return false;
    if (mtir(words(s, a0 + n + n - 4)[3]) >= 0) return false;
    reinterpret_cast<uint32_t*>(&s.mem[1 * 16])[1] = static_cast<uint16_t>(base);  // ISW.y
    const int mode = mrp::shrub_mode();
    const bool sink = mode == 1 && mrp::g_tie_sink != nullptr;
    const uint32_t stq_w[2] = {s.vf[6].u[3], s.vf[13].u[3]};  // (never written by the program: ST's w as it finds them)
    const I4 c30 = cop4(ld4(s.vf[30]));
    const float lo = cop(s.vf[29].u[0]), hi = cop(s.vf[29].u[1]);
    thread_local mrp::TieInstance rec;
    for (int k = 0; k < count; ++k) {
        const uint32_t r = static_cast<uint16_t>(base + 28 * k);
        mrp::TieRows m;
        m.r0 = cop4(qload(s, r + 1));
        m.r1 = cop4(qload(s, r + 2));
        m.r2 = cop4(qload(s, r + 3));
        m.r3c = tie_clampv(cop4(qload(s, r + 4)));
        // the fog: r3.w * vf30.z + vf30.w, clamped to [vf29.x, vf29.y], FTOI4
        float f = cop(fin1(cop(words(s, r + 4)[3]) * f_of(tie_lane(c30, 2))));
        f = cop(fin1(f + f_of(tie_lane(c30, 3))));
        f = std::min(std::max(f, lo), hi);
        const uint32_t fog = ftoi(u_of(f), 16.0f);
        const uint32_t alpha = words(s, r + 5)[3];
        const uint32_t slot_base = s.vf[17].u[3];
        // vf17 rotated (MR32), the kick's offset (vf28.x, then y)
        const VUVector o = s.vf[17];
        s.vf[17].u[0] = o.u[1];
        s.vf[17].u[1] = o.u[2];
        s.vf[17].u[2] = o.u[3];
        s.vf[17].u[3] = o.u[0];
        const int16_t off = mtir(s.vf[28].u[0]);
        s.vf[28].u[0] = add1(0, s.vf[28].u[1]);
        const uint32_t kick_at = static_cast<uint16_t>(mtir(s.vf[17].u[0]) + off) & 0x3ff;
        const mrp::TieTemplate* t = mode != 0 ? class_template(s, a0, n, slot_base, kick_at) : nullptr;
        // (n = 6: the loop's first test ends it, on a path that adds the record's base to vertex 3's colour index twice -- the
        // program reads that colour from there)
        const auto colour_at = [&](uint32_t j) {
            const uint32_t i = words(s, a0 + n + j)[3] & 0x7fff;
            return words(s, r + 5 + i + (n == 6 && j == 3 ? r + 5 : 0));
        };
        if (mode != 0) {
            rec.t = t;
            rec.m = m;
            rec.factor = 0;
            rec.fog = fog;
            rec.col.resize(static_cast<size_t>(n) * 4);
            for (uint32_t j = 0; j < n; ++j) {
                const uint32_t* c = colour_at(j);
                rec.col[j * 4] = c[0], rec.col[j * 4 + 1] = c[1], rec.col[j * 4 + 2] = c[2], rec.col[j * 4 + 3] = alpha;
            }
        }
        if (!(sink && t != nullptr)) {
            for (uint32_t j = 0; j < n; ++j) {
                const I4 pos = qload(s, a0 + j), stq = qload(s, a0 + n + j);
                I4 st;
                alignas(16) uint32_t xyzf[4];
                mrp::tie_vertex(m, fog, pos, stq, st, xyzf);
                alignas(16) uint32_t stw[4];
                _mm_store_si128(reinterpret_cast<__m128i*>(stw), st);
                stw[3] = stq_w[(static_cast<uint32_t>(k) * n + j) & 1];
                const uint32_t* c = colour_at(j);
                alignas(16) const uint32_t col[4] = {c[0], c[1], c[2], alpha};
                const uint32_t slot = static_cast<uint16_t>(mtir(add1(tie_lane(pos, 3), slot_base)));
                qstore(s, slot, _mm_load_si128(reinterpret_cast<const __m128i*>(stw)));
                qstore(s, slot + 1, _mm_load_si128(reinterpret_cast<const __m128i*>(col)));
                qstore(s, slot + 2, _mm_load_si128(reinterpret_cast<const __m128i*>(xyzf)));
            }
        }
        if (mode == 2) vu1mrp::check_packet(s, kick_at, rec, "mrp-shrub");
        if (sink && t != nullptr) mrp::g_tie_sink(rec);
        else kick(kick_at);
    }
    // (the pipeline's loads of the record after the last)
    const uint32_t r = static_cast<uint16_t>(base + 28 * count);
    for (int i = 0; i < 4; ++i) st4(s.vf[18 + i], qload(s, r + 1 + static_cast<uint32_t>(i)));
    s.vf[22].u[3] = words(s, r + 5)[3];
    return true;
}

// (the MRP's world straight from the chain, runtime/mrp/world_direct.h) `n` batches of the class in VU1's memory, of `counts[i]`
// instances each, whose records were made from the chain, left out: what their tags and starts would leave besides the records'
// memory (which a later batch of the same half writes over, world_direct.cpp) -- the unpacks' and the start's count of the data
// memory's writes, the VIF's double buffer, vu1_shrub_instances's registers and its record base at mem[1].y.
//
// An entry with bit 31 is a class left out whole (the world off VU1, world_direct.h world_resident_mode): its start (0x011 / 0x015,
// bits 0..11) and the BASE its tag sets (bits 12..21). What the class start leaves that the next class VU1 draws reads: the VIF's
// BASE, OFFSET 0 (TOPS = BASE, DBF 0) and the start; vi11, the class buffer, swapped (0x002 / 0x078: the chain's BASEs alternate with
// it); vf17's x and z, the output buffers (vf0 - vf17.x, less vf17.y, plus vf30.x); the record base at mem[1].y (0x17b / 0x0ee). The
// rest it sets the next class start sets anew.
static void vu1_shrub_class_skip(vu1::Vu1& vu, uint32_t start, uint32_t base) {
    VUState& s = vu.st;
    vu.base = base & 0x3ff;
    vu.ofst = 0;
    vu.dbf = false;
    vu.tops = vu.base;
    vu.top = vu.tops;  // (vu1.cpp start_program)
    vu.itop = vu.itops;
    vu.dbf = !vu.dbf;
    vu.tops = (vu.base + (vu.dbf ? vu.ofst : 0)) & 0x3ff;
    s.xtop = vu.top;
    s.data_gen += 2;  // (the class's unpack, the start)
    vu.next_pc = start;
    s.vi[11] = static_cast<int16_t>(122 - s.vi[11]);
    const uint32_t x0 = s.vf[17].u[0];
    uint32_t x = fin1(cop(s.vf[0].u[0]) - cop(x0)), z = fin1(cop(s.vf[0].u[2]) - cop(x0));
    x = fin1(cop(x) - cop(s.vf[17].u[1]));
    z = fin1(cop(z) - cop(s.vf[17].u[1]));
    s.vf[17].u[0] = add1(x, s.vf[30].u[0]);
    s.vf[17].u[2] = add1(z, s.vf[30].u[0]);
    s.vi[13] = static_cast<int16_t>(start == 0x011 ? 379 : 238);
    reinterpret_cast<uint32_t*>(&s.mem[1 * 16])[1] = static_cast<uint16_t>(s.vi[13]);  // ISW.y
}
void vu1_shrub_skip(vu1::Vu1& vu, const uint32_t* counts, uint32_t n) {
    VUState& s = vu.st;
    for (uint32_t b = 0; b < n; ++b) {
        if ((counts[b] >> 31) != 0) {
            vu1_shrub_class_skip(vu, counts[b] & 0xfff, (counts[b] >> 12) & 0x3ff);
            continue;
        }
        const uint32_t count = counts[b];
        s.data_gen += 1 + 2 * count;  // (the count's and the instances' unpacks: absolute addresses)
        vu.top = vu.tops;             // (vu1.cpp start_program)
        vu.itop = vu.itops;
        vu.dbf = !vu.dbf;
        vu.tops = (vu.base + (vu.dbf ? vu.ofst : 0)) & 0x3ff;
        s.xtop = vu.top;
        ++s.data_gen;
        const int16_t base = static_cast<int16_t>(0x269 - static_cast<int16_t>(words(s, 1)[1] & 0xffff));
        reinterpret_cast<uint32_t*>(&s.mem[1 * 16])[1] = static_cast<uint16_t>(base);  // ISW.y
        for (uint32_t k = 0; k < count; ++k) {
            const VUVector o = s.vf[17];
            s.vf[17].u[0] = o.u[1];
            s.vf[17].u[1] = o.u[2];
            s.vf[17].u[2] = o.u[3];
            s.vf[17].u[3] = o.u[0];
            s.vf[28].u[0] = add1(0, s.vf[28].u[1]);
        }
        const uint32_t r = static_cast<uint16_t>(base + 28 * static_cast<int32_t>(count));
        for (int i = 0; i < 4; ++i) st4(s.vf[18 + i], qload(s, r + 1 + static_cast<uint32_t>(i)));
        s.vf[22].u[3] = words(s, r + 5)[3];
    }
}
namespace {
const bool g_shrub_skip_set = [] {
    mrp::g_shrub_skip = vu1_shrub_skip;
    mrp::g_shrub_forget = [](const mrp::TieDead& dead) {  // (runtime/mrp/template_life.h: and what VU1's memory holds found anew)
        g_classes.forget(dead);
        g_cache = TemplateCache{};
    };
    return true;
}();
}  // namespace

}  // namespace rac2::game
