// VU0's arithmetic for the ports of the game's VU0 macro code (runtime/vu/vu_native.h, the generated code's): the
// same results, bit for bit, without the flags. The EE thread rounds toward zero (runtime/ee/ps2_fpu.h), as VU0 does.
#ifndef RAC2_GAME_VU0_MATH_H
#define RAC2_GAME_VU0_MATH_H

#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu_native.h>

#include <cmath>
#include <cstdint>

namespace rac2::game::vu0m {

using vun::cop;  // an operand: a denormal is a signed zero, Inf / NaN the signed largest float
using vun::f_of;
using vun::u_of;

// a result: a denormal is a signed zero, an overflow the signed largest float
inline float res(float f) {
    const uint32_t u = u_of(f);
    switch ((u >> 23) & 0xff) {
    case 0: return f_of(u & 0x80000000u);
    case 255: return f_of((u & 0x80000000u) | 0x7f7fffffu);
    default: return f;
    }
}

// a quadword as LQC2 / SQC2 move it (the address's low 4 bits ignored)
struct Quad {
    uint32_t w[4];
};
inline Quad load_quad(uint32_t addr) {
    addr &= ~15u;
    return {{rc::rd<uint32_t>(addr), rc::rd<uint32_t>(addr + 4), rc::rd<uint32_t>(addr + 8), rc::rd<uint32_t>(addr + 12)}};
}
inline void store_quad(uint32_t addr, const Quad& q) {
    addr &= ~15u;
    for (int k = 0; k < 4; ++k) rc::wr<uint32_t>(addr + 4u * k, q.w[k]);
}

}  // namespace rac2::game::vu0m

#endif
