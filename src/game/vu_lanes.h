// VU0's macro arithmetic on four lanes for the native ports of the game's hand-written VU0 code (update_joints.cpp,
// collision.cpp): the values of runtime/vu/vu_native_fast.h's forms, the generated code's (each operand clamped: a denormal a
// signed zero, Inf / NaN the signed largest float; each result the same; a multiply-add's product rounded before the add, no
// fused multiply-add), without the MAC / status flags: the ports read the signs they branch on from the lanes themselves.
// The EE thread's rounding mode (toward zero, runtime/ee/ps2_fpu.h) is the one these host ops run in, as the generated code's.
#ifndef RAC2_GAME_VU_LANES_H
#define RAC2_GAME_VU_LANES_H

#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

#include <cstdint>

namespace rac2::game::vl {

using vun::I4;

constexpr uint32_t SPR = 0x70000000u;

// LQC2 / SQC2 (the address's low 4 bits ignored)
inline I4 ldq(uint32_t a) {
    a &= ~15u;
    if (a - SPR < 0x4000u) return _mm_loadu_si128(reinterpret_cast<const __m128i*>(ee_detail::g_spr + (a - SPR)));
    if (a < 0x02000000u) return _mm_loadu_si128(reinterpret_cast<const __m128i*>(ee_detail::g_ram + a));
    const u128 q = rc::rd128(a);
    return _mm_set_epi64x(static_cast<long long>(q.hi), static_cast<long long>(q.lo));
}
inline void stq(uint32_t a, I4 v) {
    a &= ~15u;
    if (a - SPR < 0x4000u) {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(ee_detail::g_spr + (a - SPR)), v);
        return;
    }
    alignas(16) uint64_t w[2];
    _mm_store_si128(reinterpret_cast<__m128i*>(w), v);
    rc::wr128(a, u128{w[0], w[1]});
}
// VU0's register as the generated code keeps it, and back
inline I4 ldv(const VUVector& v) { return vun::ld4(v); }
inline void stv(VUVector& v, I4 x) { vun::st4(v, x); }

// an operand clamped (vun::cop4)
inline I4 op(I4 x) { return vun::cop4(x); }
// a result clamped (vun::fin without the flags)
inline I4 res(I4 v) {
    const I4 expm = _mm_set1_epi32(0x7f800000);
    const I4 e = _mm_and_si128(v, expm);
    const I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
    const I4 isi = _mm_cmpeq_epi32(e, expm);
    const I4 sgn = _mm_and_si128(v, _mm_set1_epi32(static_cast<int>(0x80000000u)));
    const I4 r = _mm_andnot_si128(_mm_and_si128(isz, _mm_set1_epi32(0x7fffffff)), v);
    return _mm_or_si128(_mm_andnot_si128(isi, r), _mm_and_si128(isi, _mm_or_si128(sgn, _mm_set1_epi32(0x7f7fffff))));
}
inline I4 fadd(I4 a, I4 b) { return vun::vadd(a, b); }
inline I4 fsub(I4 a, I4 b) { return vun::vsub(a, b); }
inline I4 fmul(I4 a, I4 b) { return vun::vmul(a, b); }
// the FMAC ops (operands and result clamped)
inline I4 mul(I4 a, I4 b) { return res(fmul(op(a), op(b))); }
inline I4 add(I4 a, I4 b) { return res(fadd(op(a), op(b))); }
inline I4 sub(I4 a, I4 b) { return res(fsub(op(a), op(b))); }
inline I4 madd(I4 acc, I4 a, I4 b) { return res(fadd(op(acc), fmul(op(a), op(b)))); }
inline I4 msub(I4 acc, I4 a, I4 b) { return res(fsub(op(acc), fmul(op(a), op(b)))); }
// OPMULA ACC, a, b then OPMSUB d, b, a: a x b (a.yzx * b.zxy - b.yzx * a.zxy); w as the lanes left it (the caller masks it)
inline I4 cross(I4 a, I4 b) {
    const I4 acc = mul(_mm_shuffle_epi32(a, 0xc9), _mm_shuffle_epi32(b, 0xd2));
    return msub(acc, _mm_shuffle_epi32(b, 0xc9), _mm_shuffle_epi32(a, 0xd2));
}
// one lane broadcast
template <int L>
inline I4 bc(I4 v) {
    return _mm_shuffle_epi32(v, L * 0x55);
}
// the lanes of mask M (bit l: lane l) from `nw`, the others `old`'s
template <int M>
inline I4 lanes(I4 old, I4 nw) {
    if constexpr (M == 15) {
        return nw;
    } else {
        const I4 m = _mm_set_epi32((M & 8) != 0 ? -1 : 0, (M & 4) != 0 ? -1 : 0, (M & 2) != 0 ? -1 : 0, (M & 1) != 0 ? -1 : 0);
        return _mm_or_si128(_mm_and_si128(m, nw), _mm_andnot_si128(m, old));
    }
}
template <int L>
inline uint32_t lane(I4 v) {
    if constexpr (L == 0) return static_cast<uint32_t>(_mm_cvtsi128_si32(v));
    else return static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_shuffle_epi32(v, L * 0x55)));
}
inline I4 splat(uint32_t u) { return _mm_set1_epi32(static_cast<int>(u)); }
inline I4 quad(uint32_t x, uint32_t y, uint32_t z, uint32_t w) {
    return _mm_set_epi32(static_cast<int>(w), static_cast<int>(z), static_cast<int>(y), static_cast<int>(x));
}
// the sign bits of lanes x, y, z as bits 0, 1, 2
inline uint32_t signs3(I4 v) { return static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(v))) & 7u; }
// VITOF0
inline I4 itof0(I4 i) { return _mm_castps_si128(_mm_cvtepi32_ps(i)); }
// VFTOI0 (the operand not clamped; out of range: the signed largest integer)
inline I4 ftoi0(I4 f) {
    const I4 big = _mm_cmpgt_epi32(_mm_and_si128(f, _mm_set1_epi32(0x7fffffff)), _mm_set1_epi32(0x4effffff));
    const I4 r = _mm_cvttps_epi32(_mm_castsi128_ps(f));
    const I4 sat = _mm_xor_si128(_mm_set1_epi32(0x7fffffff), _mm_srai_epi32(f, 31));
    return _mm_or_si128(_mm_andnot_si128(big, r), _mm_and_si128(big, sat));
}
// VMAX / VMINI on the words (vun::fmax_u / fmin_u on four lanes: two negatives compare the other way round)
inline I4 vmax(I4 a, I4 b) {
    const I4 gt = _mm_cmpgt_epi32(a, b);
    const I4 bothneg = _mm_and_si128(a, _mm_and_si128(b, _mm_set1_epi32(static_cast<int>(0x80000000u))));
    const I4 pick_a = _mm_xor_si128(gt, _mm_srai_epi32(bothneg, 31));
    return _mm_or_si128(_mm_and_si128(pick_a, a), _mm_andnot_si128(pick_a, b));
}
inline I4 vmin(I4 a, I4 b) {
    const I4 lt = _mm_cmpgt_epi32(b, a);
    const I4 bothneg = _mm_and_si128(a, _mm_and_si128(b, _mm_set1_epi32(static_cast<int>(0x80000000u))));
    const I4 pick_a = _mm_xor_si128(lt, _mm_srai_epi32(bothneg, 31));
    return _mm_or_si128(_mm_and_si128(pick_a, a), _mm_andnot_si128(pick_a, b));
}
// VMR32: (x, y, z, w) -> (y, z, w, x)
inline I4 mr32(I4 v) { return _mm_shuffle_epi32(v, 0x39); }

// x-lane forms (lane 0 of the four; the others as the ops leave them, unused)
// x + y, then + 1 * z (VADDAY.x ACC, v, v; VMADDZ.x d, (1, 1, 1), v)
inline I4 sum3_x(I4 v) {
    const I4 one = splat(0x3f800000u);
    return madd(add(v, bc<1>(v)), one, bc<2>(v));
}
// y + x, then + 1 * z (VADDAX.y ACC, v, v; VMADDZ.y d, (1, 1, 1), v), as lane 0
inline I4 sum3_y(I4 v) {
    const I4 one = splat(0x3f800000u);
    return madd(add(bc<1>(v), v), one, bc<2>(v));
}

// the EFU: Q of VDIV / VSQRT / VRSQRT (vun's), as the four lanes VMULQ / VADDQ read (vun::vq)
struct Efu {
    float q = 0.0f;
    uint32_t statusflag = 0;
};
inline I4 div_q(uint32_t fs, uint32_t ft) {
    Efu e;
    vun::vdiv(e, fs, ft);
    return vun::vq(e.q);
}
inline I4 sqrt_q(uint32_t ft) {
    Efu e;
    vun::vsqrt(e, ft);
    return vun::vq(e.q);
}
inline I4 rsqrt_q(uint32_t fs, uint32_t ft) {
    Efu e;
    vun::vrsqrt(e, fs, ft);
    return vun::vq(e.q);
}

// the scratchpad's words
inline uint8_t* spr_ptr(uint32_t a) { return ee_detail::g_spr + ((a - SPR) & 0x3fffu); }
inline uint32_t spr32(uint32_t a) {
    uint32_t v;
    std::memcpy(&v, spr_ptr(a), 4);
    return v;
}
inline void spr32(uint32_t a, uint32_t v) { std::memcpy(spr_ptr(a), &v, 4); }

}  // namespace rac2::game::vl

#endif
