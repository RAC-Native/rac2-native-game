// The engine's vector math (VU0 macro code), linked again into every level's overlay and the front end at other
// addresses: one port each (tools/recomp/overrides.txt `same`), on math/vecmath.h's (the engine's rac::math: one body per operation).
#include "game/math/vecmath.h"
#include "game/math/vu0_math.h"
#include "game/ports.h"

namespace rac2::game {

using namespace vu0m;

// orig: L22:0x002f3d60 (the same code in every level's overlay and the front end)
// vec3_set_length(Vec4* out a0, const Vec4* in a1, float length f12): math/vecmath.h's vec3_set_length on the quadwords
// at a1 and a0 (LQC2 / SQC2: the addresses' low 4 bits ignored). VU0's vf1..vf3, ACC, Q and flags are its scratch: none of
// its callers reads them after the call.
void vec3_set_length(Ctx& c) {
    const Quad in = load_quad(c.r32(5));
    const Vec4 a{f_of(in.w[0]), f_of(in.w[1]), f_of(in.w[2]), f_of(in.w[3])};
    Vec4 d;
    vec3_set_length(d, a, c.fpr[12]);
    store_quad(c.r32(4), Quad{{u_of(d.x), u_of(d.y), u_of(d.z), u_of(d.w)}});
}

}  // namespace rac2::game
