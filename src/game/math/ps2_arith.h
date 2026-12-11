// The PS2's float arithmetic for the host math (math/vecmath.cpp): the EE's FPU (COP1) and VU0's macro mode, bit for bit
// as the generated code does them (runtime/recomp/rc_ops.h's I_*_S, runtime/vu/vu_native.h), on a thread that rounds toward
// zero with no denormals (runtime/ee/ps2_fpu.h's enter_ee_rounding: the game's thread). Self-contained (the standard library
// only): a copy of those rules, so vecmath lifts into a shared engine unchanged (docs/native.md: a lift candidate).
#ifndef RAC2_GAME_MATH_PS2_ARITH_H
#define RAC2_GAME_MATH_PS2_ARITH_H

#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdint>

namespace rac2::game::ps2 {

inline uint32_t u_of(float f) { return std::bit_cast<uint32_t>(f); }
inline float f_of(uint32_t u) { return std::bit_cast<float>(u); }

// ---- the EE's FPU

// a result: NaN / Inf the signed largest float, a denormal a signed zero (rc_ops.h's ps2f)
inline float ee_f(float x) {
    if (std::isnan(x) || std::isinf(x)) return std::signbit(x) ? -FLT_MAX : FLT_MAX;
    if (x != 0.0f && std::fabs(x) < FLT_MIN) return std::signbit(x) ? -0.0f : 0.0f;
    return x;
}
// an operand: exponent 255 an ordinary number (up to 2^129), a denormal zero (ps2in)
inline double ee_in(float f) {
    const uint32_t u = u_of(f), e = u & 0x7f800000u;
    if (e == 0x7f800000u) {
        const double v = std::ldexp(1.0 + static_cast<double>(u & 0x7fffffu) / 8388608.0, 128);
        return (u >> 31) != 0 ? -v : v;
    }
    if (e == 0) return (u >> 31) != 0 ? -0.0 : 0.0;
    return static_cast<double>(f);
}
// a result held as a double (ps2d)
inline float ee_d(double r) {
    if (std::fabs(r) > static_cast<double>(FLT_MAX)) return std::signbit(r) ? -FLT_MAX : FLT_MAX;
    return ee_f(static_cast<float>(r));
}
inline float add(float a, float b) { return ee_d(ee_in(a) + ee_in(b)); }  // ADD.S
inline float sub(float a, float b) { return ee_d(ee_in(a) - ee_in(b)); }  // SUB.S
inline float mul(float a, float b) { return ee_d(ee_in(a) * ee_in(b)); }  // MUL.S
// ADDA.S / MADDA.S / MADD.S: the accumulator's sums in floats, each product rounded first
inline float adda(float a, float b) { return ee_f(a + b); }
inline float madd(float acc, float a, float b) { return ee_f(acc + ee_f(a * b)); }

namespace detail {
// q, a quotient or root rounded toward zero, rounded to nearest instead (ps2_fpu.h's nearest_from_chop): the next float away
// from zero when the exact value is past their midpoint (`past(m)`), the even one on a tie
template <typename Past>
inline float nearest_from_chop(float q, Past past) {
    if (q == 0.0f || !std::isfinite(q) || std::fabs(q) == FLT_MAX) return q;
    const float next = std::nextafter(q, q > 0.0f ? HUGE_VALF : -HUGE_VALF);
    const double m = (static_cast<double>(q) + static_cast<double>(next)) * 0.5;
    const int side = past(std::fabs(m));
    if (side > 0) return next;
    if (side < 0) return q;
    return (u_of(q) & 1u) == 0 ? q : next;
}
inline float div_nearest(double a, double b) {
    const float q = static_cast<float>(a / b);
    const double aa = std::fabs(a), ab = std::fabs(b);
    return nearest_from_chop(q, [&](double m) { const double mb = m * ab; return aa > mb ? 1 : (aa == mb ? 0 : -1); });
}
inline float sqrt_nearest(float a) {
    const float r = std::sqrt(a);
    const double da = static_cast<double>(a);
    return nearest_from_chop(r, [&](double m) { const double mm = m * m; return da > mm ? 1 : (da == mm ? 0 : -1); });
}
}  // namespace detail

// DIV.S: rounded to nearest; a zero divisor gives +-FLT_MAX by the signs (rac1's fpu_div)
inline float div(float a, float b) {
    return ee_in(b) == 0.0 ? ((std::signbit(a) != std::signbit(b)) ? -FLT_MAX : FLT_MAX) : ee_d(detail::div_nearest(ee_in(a), ee_in(b)));
}
// SQRT.S: of |a|, rounded to nearest
inline float sqrt(float a) { return ee_f(detail::sqrt_nearest(std::fabs(a))); }

// ---- VU0 (macro mode)

// an operand: a denormal a signed zero, exponent 255 the signed largest float (vun::cop)
inline float vin(float f) {
    uint32_t u = u_of(f);
    if ((u & 0x7f800000u) == 0) u &= 0x80000000u;
    else if ((u & 0x7f800000u) == 0x7f800000u) u = (u & 0x80000000u) | 0x7f7fffffu;
    return f_of(u);
}
// a result: the same rule (vun::copf; an overflow the signed largest float)
inline float vout(float f) { return vin(f); }
inline float vadd(float a, float b) { return vout(vin(a) + vin(b)); }
inline float vsub(float a, float b) { return vout(vin(a) - vin(b)); }
inline float vmul(float a, float b) { return vout(vin(a) * vin(b)); }
// VMADD: acc + a * b, the product rounded and clamped first
inline float vmadd(float acc, float a, float b) { return vout(vin(acc) + vmul(a, b)); }
inline float vmsub(float acc, float a, float b) { return vout(vin(acc) - vmul(a, b)); }
// VSQRT: Q = sqrt(|a|)
inline float vsqrt(float a) { return vout(std::sqrt(std::fabs(vin(a)))); }
// VDIV: Q = a / b; b zero: the signed largest float by the signs
inline float vdiv(float a, float b) {
    const float fs = vin(a), ft = vin(b);
    if (ft == 0.0f) return f_of(((u_of(a) ^ u_of(b)) & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
    return vout(fs / ft);
}
// VRSQRT: Q = a / sqrt(|b|); b zero: a zero a signed zero, else the signed largest float
inline float vrsqrt(float a, float b) {
    const float fs = vin(a), ft = vin(b);
    if (ft == 0.0f) {
        const bool n = ((u_of(a) ^ u_of(b)) & 0x80000000u) != 0;
        if (fs != 0.0f) return f_of(n ? 0xff7fffffu : 0x7f7fffffu);
        return f_of(n ? 0x80000000u : 0u);
    }
    return vout(fs / std::sqrt(std::fabs(ft)));
}
// VMAX / VMINI: the float bit patterns compared as signed-magnitude integers
inline float vmax(float a, float b) {
    const int32_t x = std::bit_cast<int32_t>(a), y = std::bit_cast<int32_t>(b);
    return std::bit_cast<float>((x < 0 && y < 0) ? (x < y ? x : y) : (x > y ? x : y));
}
inline float vmini(float a, float b) {
    const int32_t x = std::bit_cast<int32_t>(a), y = std::bit_cast<int32_t>(b);
    return std::bit_cast<float>((x < 0 && y < 0) ? (x > y ? x : y) : (x < y ? x : y));
}

}  // namespace rac2::game::ps2

#endif
