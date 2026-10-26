// The EE's FPU (COP1) for the hand ports: its loads and stores, and its arithmetic rounded and clamped as the generated
// code does it (runtime/recomp/rc_ops.h), so a port gives the same bits.
#ifndef RAC2_GAME_FPU_H
#define RAC2_GAME_FPU_H

#include <runtime/recomp/rc_ops.h>

#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rac2::game::fpu {

inline float lwc1(uint32_t a) {
    const uint32_t u = rc::rd<uint32_t>(a);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
inline void swc1(uint32_t a, float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    rc::wr<uint32_t>(a, u);
}
inline float add(float a, float b) { return rc::ps2d(rc::ps2in(a) + rc::ps2in(b)); }
inline float sub(float a, float b) { return rc::ps2d(rc::ps2in(a) - rc::ps2in(b)); }
inline float mul(float a, float b) { return rc::ps2d(rc::ps2in(a) * rc::ps2in(b)); }
inline float neg(float a) { return -a; }
// DIV.S: a zero divisor gives +-FLT_MAX by the signs
inline float div(float a, float b) {
    return rc::ps2in(b) == 0.0 ? ((std::signbit(a) != std::signbit(b)) ? -FLT_MAX : FLT_MAX) : rc::ps2d(ps2fpu::div_nearest(rc::ps2in(a), rc::ps2in(b)));
}
inline float u2f(uint32_t u) { return rc::u2f(u); }
// a quadword copied (lq / sq)
inline void lq_sq(uint32_t to, uint32_t from) { rc::wr128(to, rc::rd128(from)); }

}  // namespace rac2::game::fpu

#endif
