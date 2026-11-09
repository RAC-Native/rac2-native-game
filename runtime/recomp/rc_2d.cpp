// The game's 2D calls handing their primitives to the MRP (runtime/mrp/d2_native.h; hooked by tools/recomp/fixes.py _d2_rect): each
// call's primitive made from its own arguments, as its code makes its packet -- the same EE arithmetic (rc_ops.h's) --, noted with
// the packet's place. The call still writes its packet: the game's memory is as before.
#include <runtime/mrp/d2_native.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_runtime.h>

#include <cstdint>

namespace rac2::rc {

namespace {

// (the textured rectangle, level 1's 0x2dd870) its arguments at its start: a0 / a1 the first texel (U, V), a2 / a3 the texels across
// and down, t0 the four colours' address, t1 TEX0, f12 .. f15 the place and size in the 640 x 448 frame's pixels; the packet cursor
struct RectCall {
    bool on = false;
    uint32_t cursor = 0;
    int64_t u0 = 0, v0 = 0, du = 0, dv = 0;
    uint32_t colours = 0;
    uint64_t tex0 = 0;
    float x = 0, y = 0, w = 0, h = 0;
} g_rect;

int64_t sx(uint32_t v) { return static_cast<int32_t>(v); }  // (a 32-bit result as the EE's 64-bit register holds it)
float mul_s(float a, float b) { return ps2d(ps2in(a) * ps2in(b)); }
float add_s(float a, float b) { return ps2d(ps2in(a) + ps2in(b)); }
int32_t cvt_w(float v) {  // (cvt.w.s, I_CVT_W_S's)
    if (v >= 2147483648.0f) return INT32_MAX;
    if (v <= -2147483648.0f) return INT32_MIN;
    return static_cast<int32_t>(v);
}

}  // namespace

void d2_rect_in(Ctx& c, uint32_t cursor) {
    if (mrp::d2_mode() == 0) return;
    RectCall& r = g_rect;
    r.on = true;
    r.cursor = rd<uint32_t>(cursor);
    r.u0 = sx(W(c, 4)), r.v0 = sx(W(c, 5)), r.du = sx(W(c, 6)), r.dv = sx(W(c, 7));
    r.colours = W(c, 8);
    r.tex0 = c.gpr[9].lo;
    r.x = c.fpr[12], r.y = c.fpr[13], r.w = c.fpr[14], r.h = c.fpr[15];
}

void d2_rect_out(Ctx&, uint32_t cursor) {
    RectCall& r = g_rect;
    if (!r.on) return;
    r.on = false;
    const uint32_t lo = r.cursor, hi = rd<uint32_t>(cursor);
    if (hi - lo != 0xa0) return;  // (off the screen: no packet)
    // the corners in sixteenths, the frame's offset in (two words of the core's: 0x1a7350, 0x1a7354), as its code works them out
    const int32_t ox = static_cast<int32_t>(rd<uint32_t>(0x1a7350u)) - 8, oy = static_cast<int32_t>(rd<uint32_t>(0x1a7354u)) - 8;
    const int64_t x0 = sx(static_cast<uint32_t>(cvt_w(mul_s(r.x, 16.0f)) + ox));
    const int64_t x1 = sx(static_cast<uint32_t>(cvt_w(mul_s(add_s(r.x, r.w), 16.0f)) + ox));
    const int64_t y0 = sx(static_cast<uint32_t>(cvt_w(mul_s(r.y, 16.0f)) + oy));
    const int64_t y1 = sx(static_cast<uint32_t>(cvt_w(mul_s(add_s(r.y, r.h), 16.0f)) + oy));
    const uint64_t z = 0x00fffff000000000ull;
    mrp::D2Quad q;
    const int64_t u1 = sx(static_cast<uint32_t>(r.u0 + r.du)), v1 = sx(static_cast<uint32_t>(r.v0 + r.dv));
    // CLAMP_1: REGION_CLAMP both ways, the rectangle's texels
    q.clamp = static_cast<uint64_t>(r.u0 << 4) | static_cast<uint64_t>(u1 << 14) | 0xaull | static_cast<uint64_t>(r.v0 << 24) |
              static_cast<uint64_t>(v1 << 34);
    q.tex0 = r.tex0;
    q.prim = 0x15c;  // (a strip: Gouraud, textured, blended, UV)
    const uint64_t xs[2] = {static_cast<uint64_t>(x0), static_cast<uint64_t>(x1)}, ys[2] = {static_cast<uint64_t>(y0 << 16), static_cast<uint64_t>(y1 << 16)};
    const uint32_t us[2] = {static_cast<uint32_t>(r.u0) << 4, static_cast<uint32_t>(u1) << 4};
    const uint32_t vs[2] = {static_cast<uint32_t>(r.v0) << 20, static_cast<uint32_t>(v1) << 20};
    for (int i = 0; i < 4; ++i) {  // (top left, top right, bottom left, bottom right)
        const int a = i & 1, b = i >> 1;
        q.xyz[i] = xs[a] | ys[b] | z;
        q.uv[i] = static_cast<uint64_t>(sx(vs[b] + us[a]));
        q.rgba[i] = rd<uint32_t>(r.colours + 4u * static_cast<uint32_t>(i));
    }
    q.clamp_after = 5;  // (CLAMP both ways)
    mrp::d2_note(lo, hi, q);
}

}  // namespace rac2::rc
