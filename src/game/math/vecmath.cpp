// The engine's vector math (VU0 macro code), linked again into every level's overlay and the front end at other
// addresses: one port each (tools/recomp/overrides.txt `same`).
#include "game/ports.h"
#include "game/math/vu0_math.h"

namespace rac2::game {

using namespace vu0m;

// orig: L22:0x002f3d60 (the same code in every level's overlay and the front end)
// vec3_set_length(Vec4* out a0, const Vec4* in a1, float length f12): `in`'s x, y and z scaled by length / |in|, w
// copied. A vector whose length squared comes out +0 (zero, or so small it underflows) gives (0, 0, 0, w).
// VU0's vf1..vf3, ACC, Q and flags are its scratch: none of its callers reads them after the call.
void vec3_set_length(Ctx& c) {
    const Quad in = load_quad(c.r32(5));
    const float x = cop(in.w[0]), y = cop(in.w[1]), z = cop(in.w[2]);
    // (x * x + y * y) + z * z, each step rounded and clamped as VU0 does
    const float len2 = res(res(res(x * x) + res(y * y)) + res(z * z));
    Quad out = {{0, 0, 0, in.w[3]}};
    if (u_of(len2) != 0) {
        const float q = res(cop(u_of(c.fpr[12])) / std::sqrt(len2));  // (VRSQRT: length / sqrt(len2) in Q)
        out.w[0] = u_of(res(x * q));
        out.w[1] = u_of(res(y * q));
        out.w[2] = u_of(res(z * q));
    }
    store_quad(c.r32(4), out);
}

}  // namespace rac2::game
