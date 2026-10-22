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

#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native_fast.h>

namespace rac2::game {

namespace {

using namespace vun;

// a result clamped as the MAC flag update does (fin, without the flags)
inline I4 clampv(I4 v) {
    const I4 expm = _mm_set1_epi32(0x7f800000);
    const I4 e = _mm_and_si128(v, expm);
    const I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
    const I4 isi = _mm_cmpeq_epi32(e, expm);
    const I4 sgn = _mm_and_si128(v, _mm_set1_epi32(static_cast<int>(0x80000000u)));
    I4 r = _mm_andnot_si128(_mm_and_si128(isz, _mm_set1_epi32(0x7fffffff)), v);
    return _mm_or_si128(_mm_andnot_si128(isi, r), _mm_and_si128(isi, _mm_or_si128(sgn, _mm_set1_epi32(0x7f7fffff))));
}
inline I4 qload(const VUState& s, uint32_t a) { return _mm_load_si128(reinterpret_cast<const __m128i*>(&s.mem[(a & 0x3ff) * 16])); }
inline void qstore(VUState& s, uint32_t a, I4 v) { _mm_store_si128(reinterpret_cast<__m128i*>(&s.mem[(a & 0x3ff) * 16]), v); }
inline uint32_t lane(I4 v, int l) {
    alignas(16) uint32_t u[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(u), v);
    return u[l];
}
inline I4 with_w(I4 v, uint32_t w) {
    alignas(16) uint32_t u[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(u), v);
    u[3] = w;
    return _mm_load_si128(reinterpret_cast<const __m128i*>(u));
}
// ADDx.w: a float w plus the output buffer's offset (both clamped), the result clamped
inline uint32_t add_w(uint32_t w, float off) { return u_of(f_of(lane(clampv(_mm_set1_epi32(static_cast<int>(u_of(cop(w) + off)))), 0))); }

struct Instance {
    I4 r0, r1, r2, r3c;  // r3c: row 3 clamped (MULAw by vf00.w = 1)
    uint32_t fog;        // FTOI4 of +5.w
    float off;           // vf21.x, the output buffer's offset (clamped)
    uint32_t colour;     // the next colour's address
};

// One vertex: the position (xyz) through the matrix, the divide, s t q scaled by 1/w; written at `slot` (and `slot2` >= 0)
inline void vertex(VUState& s, Instance& in, I4 pos, I4 stq, uint32_t stq_w, int32_t slot, int32_t slot2) {
    const I4 p = cop4(pos);
    I4 acc = in.r3c;
    acc = clampv(vadd(acc, vmul(in.r0, VUN_BC(p, 0))));
    acc = clampv(vadd(acc, vmul(in.r1, VUN_BC(p, 1))));
    const I4 clip = clampv(vadd(acc, vmul(in.r2, VUN_BC(p, 2))));
    // DIV Q, vf00w, clip.w
    const uint32_t wu = lane(clip, 3);
    float q;
    if (cop(wu) == 0.0f) q = f_of((wu & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
    else q = copf(1.0f / cop(wu));
    const I4 qv = vq(q);
    const I4 xyz = clampv(vmul(cop4(clip), qv));
    const I4 st = with_w(clampv(vmul(cop4(stq), qv)), stq_w);
    alignas(16) uint32_t x[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(x), xyz);
    alignas(16) const uint32_t xyzf[4] = {ftoi(x[0], 16.0f), ftoi(x[1], 16.0f), ftoi(x[2], 16.0f), in.fog};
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
    in.r0 = cop4(qload(s, b));
    in.r1 = cop4(qload(s, b + 1));
    in.r2 = cop4(qload(s, b + 2));
    in.r3c = clampv(cop4(qload(s, b + 3)));
    in.fog = ftoi(reinterpret_cast<const uint32_t*>(&s.mem[((b + 5) & 0x3ff) * 16])[3], 16.0f);
    const uint32_t out = o.u[1];  // vf21.x after the swap: the output buffer (2^23 + its address, as a float)
    in.off = cop(out);
    in.colour = b + 6;
    const I4 f = _mm_set1_epi32(static_cast<int>(u_of(cop(rec4[0]))));
    // the end markers moved to this output buffer
    const int16_t d = static_cast<int16_t>(mtir(out) - s.vi[15]);
    const int16_t end[4] = {static_cast<int16_t>(s.vi[4] + d), static_cast<int16_t>(s.vi[6] + d), static_cast<int16_t>(s.vi[7] + d),
                            static_cast<int16_t>(s.vi[8] + d)};
    // the lists: singles, duals (none when vi05 != 0), morphing singles and duals (none when vi14 != 0); the vertices each holds,
    // walked first without writing (a list that does not end: the generated port)
    const bool has[4] = {true, s.vi[5] == 0, s.vi[14] == 0, s.vi[14] == 0};
    constexpr uint32_t kSize[4] = {2, 2, 3, 3}, kInFlight[4] = {3, 2, 0, 0};
    uint32_t count[4] = {};
    const uint32_t v0 = static_cast<uint16_t>(s.vi[2]);
    for (uint32_t l = 0, v = v0; l < 4; ++l) {
        if (!has[l]) continue;
        for (;;) {
            ++count[l];
            const int16_t slot = mtir(add_w(reinterpret_cast<const uint32_t*>(&s.mem[(v & 0x3ff) * 16])[3], in.off));
            v += kSize[l];
            if (slot == end[l]) break;
            if (v - v0 > 0x380) return false;
        }
        // (the loop is software-pipelined: the vertices already loaded when the marker's is written are drawn too)
        count[l] += kInFlight[l];
        v += kInFlight[l] * kSize[l];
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
    uint32_t v = v0;
    for (uint32_t n = 0; n < count[0]; ++n, v += 2) {
        const I4 pos = qload(s, v), stq = qload(s, v + 1);
        vertex(s, in, pos, stq, lane(stq, 3), mtir(add_w(lane(pos, 3), in.off)), -1);
    }
    for (uint32_t n = 0; n < count[1]; ++n, v += 2) {
        const I4 pos = qload(s, v), stq = qload(s, v + 1);
        const uint32_t w2 = add_w(lane(stq, 3), in.off);
        vertex(s, in, pos, stq, w2, mtir(add_w(lane(pos, 3), in.off)), mtir(w2));
    }
    for (uint32_t l = 2; l < 4; ++l)
        for (uint32_t n = 0; n < count[l]; ++n, v += 3) {
            const I4 pos = qload(s, v), delta = qload(s, v + 1), stq = qload(s, v + 2);
            const I4 m = clampv(vadd(cop4(clampv(vmul(cop4(pos), f))), cop4(delta)));
            const uint32_t w2 = add_w(lane(stq, 3), in.off);
            vertex(s, in, m, stq, w2, mtir(add_w(lane(pos, 3), in.off)), l == 3 ? mtir(w2) : -1);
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
    kick(static_cast<uint16_t>(s.vi[1]));
    return true;
}

}  // namespace rac2::game
