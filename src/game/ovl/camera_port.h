// What the camera's ports share (camera.cpp, camera_types.cpp): the innermost port's context, calls into the generated code
// (or its ports) through the dispatch, a frame on the EE stack, host references into EE memory.
#ifndef RAC2_GAME_OVL_CAMERA_PORT_H
#define RAC2_GAME_OVL_CAMERA_PORT_H

#include "game/math/vecmath.h"

#include <runtime/recomp/rc_oracle.h>
#include <runtime/recomp/rc_runtime.h>

#include <cassert>
#include <cstdint>

namespace rac2::game::camport {

// the generated code's context the ports run on (the innermost port's: a type function may reach a camera port again)
inline thread_local rc::Ctx* t_ctx = nullptr;
struct CtxScope {
    rc::Ctx* prev;
    explicit CtxScope(rc::Ctx& c) : prev(t_ctx) { t_ctx = &c; }
    ~CtxScope() { t_ctx = prev; }
    CtxScope(const CtxScope&) = delete;
    CtxScope& operator=(const CtxScope&) = delete;
};

// a call into the generated code (or its port) through the dispatch, $a0..$a2 given, from a frame 0x10 bytes below the
// caller's (RAC2's callers here: one frame of 0x10); $v0 back
inline uint32_t ee_call(uint32_t fn, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0, int nargs = 1) {
    assert(t_ctx != nullptr && "the camera's ports: a call into the game's code with no port's context");
    rc::Ctx& c = *t_ctx;
    const uint32_t sp = c.r32(29);
    c.set32(29, static_cast<int32_t>(sp - 0x10u));
    c.set32(4, static_cast<int32_t>(a0));
    if (nargs > 1) c.set32(5, static_cast<int32_t>(a1));
    if (nargs > 2) c.set32(6, static_cast<int32_t>(a2));
    rc::call(c, fn);
    c.set32(29, static_cast<int32_t>(sp));
    return c.r32(2);
}
// a call into the generated code with one float argument ($f12), $v0 back (float_to_int)
inline uint32_t ee_call_f(uint32_t fn, float f12) {
    assert(t_ctx != nullptr && "the camera's ports: a call into the game's code with no port's context");
    rc::Ctx& c = *t_ctx;
    const uint32_t sp = c.r32(29);
    c.set32(29, static_cast<int32_t>(sp - 0x10u));
    c.fpr[12] = f12;
    rc::call(c, fn);
    c.set32(29, static_cast<int32_t>(sp));
    return c.r32(2);
}

// the port's own frame on the EE stack (`n` bytes, quadword aligned): the vectors an original keeps on its stack and passes
// by address (camera_ground_check's segment), so the callees read them where the original's read them
struct EeFrame {
    explicit EeFrame(uint32_t n) : c(*t_ctx), sp(c.r32(29)) { c.set32(29, static_cast<int32_t>(sp - n)); }
    ~EeFrame() { c.set32(29, static_cast<int32_t>(sp)); }
    EeFrame(const EeFrame&) = delete;
    EeFrame& operator=(const EeFrame&) = delete;
    uint32_t at(uint32_t off) const { return c.r32(29) + off; }
    rc::Ctx& c;
    uint32_t sp;
};

// orig: (helper) the host reference of a vector / matrix / word in EE memory at EE address a (rac1's V() / M())
inline Vec4& V(uint32_t a) { return *reinterpret_cast<Vec4*>(ee_detail::g_ram + a); }
inline Mat4& M(uint32_t a) { return *reinterpret_cast<Mat4*>(ee_detail::g_ram + a); }
inline int32_t& I(uint32_t a) { return *reinterpret_cast<int32_t*>(ee_detail::g_ram + a); }

}  // namespace rac2::game::camport

#endif
