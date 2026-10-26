// The view's set-up for a frame (rac1-native's render_view_setup 0x1f6e48, its src/game/ovl/overlay_entry.cpp): every
// image's copy replaced by one port through the images' table (image_table.h). docs/image-table.md.
//
// The camera block (L1 0x1b9380): +0x0 the world-to-view rotation (the camera's rows -right, -up, forward as its
// columns, no translation), +0x40 / +0x80 / +0xc0 that rotation times the projection's matrices (L1 0x1bda80 ..; +0x80
// with the offset at projection +0x1a0 times its w column), +0x100 / +0x110 the projection's rows +0x140 / +0x150 scaled
// by projection +0x1c0, +0x120 / +0x130 copied, then +0x100 .. times the rotation. Then the projection's view block
// (L1 0x1bdc40): the rotation's three rows and the camera's position (+0x140) times 1024.
//
// RC2's difference from rac1's: no debug view (rac1's 0x16c06c test); the rows are always the camera's.
// As render_frame.cpp: the original's stack frame, the saved registers it leaves for its callees and their return
// addresses are kept, so that EE memory is the generated function's byte for byte.
#include "game/fpu.h"
#include "game/image_table.h"
#include "game/ports.h"

#include <runtime/recomp/rc_oracle.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace rac2::game {

using namespace fpu;

namespace {
// the high half a `lui` builds for an address its `addiu` / load completes (the low half sign-extended)
uint32_t hi(uint32_t a) { return (a + 0x8000u) & 0xffff0000u; }
}  // namespace

// orig: L1:0x002d96d0 (L22 0x2ea158, front 0x279d18: every image's copy, image_table.h)
void render_view_setup(Ctx& c) {
    const ImageTable* tp = image_table();
    if (tp == nullptr) {
        std::fprintf(stderr, "[port] render_view_setup: no images' table row for the overlay %s\n", rc::overlay_name() ? rc::overlay_name() : "-");
        std::abort();
    }
    const ImageTable& t = *tp;
    const uint32_t start = t.f.render_view_setup;
    auto call = [&](uint32_t ret, uint32_t fn) {
        c.set32(31, static_cast<int32_t>(start + ret));
        rc::call(c, fn);
    };
    auto set = [&](int r, uint32_t v) { c.set32(r, static_cast<int32_t>(v)); };

    const uint32_t m = t.g.camera, rows = t.g.camera_rows, p = t.g.projection, pm = t.g.proj_mats;
    // the frame: s0..s5, ra, f20..f23 saved as the original saves them
    const uint32_t sp = c.r32(29) - 0xa0u;
    set(29, sp);
    const uint64_t s_saved[6] = {c.gpr[16].lo, c.gpr[17].lo, c.gpr[18].lo, c.gpr[19].lo, c.gpr[20].lo, c.gpr[21].lo};
    const uint64_t ra = c.gpr[31].lo;
    for (int i = 0; i < 6; ++i) rc::wr<uint64_t>(sp + 0x40u + 8u * static_cast<uint32_t>(i), s_saved[i]);
    rc::wr<uint64_t>(sp + 0x70u, ra);
    for (int i = 0; i < 4; ++i) swc1(sp + 0x80u + 8u * static_cast<uint32_t>(i), c.fpr[20 + i]);

    // the camera's rows (right, up, forward), through the stack as the original copies them
    for (uint32_t i = 0; i < 3; ++i) lq_sq(sp + 0x10u * i, rows + 0x10u * i);
    const float r0x = lwc1(sp + 0x0), r0y = lwc1(sp + 0x4), r0z = lwc1(sp + 0x8);
    const float r1x = lwc1(sp + 0x10), r1y = lwc1(sp + 0x14), r1z = lwc1(sp + 0x18);
    const float r2x = lwc1(sp + 0x20), r2y = lwc1(sp + 0x24), r2z = lwc1(sp + 0x28);
    swc1(m + 0x00, neg(r1x));
    swc1(m + 0x10, neg(r1y));
    swc1(m + 0x20, neg(r1z));
    swc1(m + 0x04, neg(r2x));
    swc1(m + 0x14, neg(r2y));
    swc1(m + 0x24, neg(r2z));
    swc1(m + 0x08, r0x);
    swc1(m + 0x18, r0y);
    swc1(m + 0x28, r0z);
    swc1(m + 0x3c, 1.0f);
    for (const uint32_t o : {0x30u, 0x34u, 0x38u, 0x0cu, 0x1cu, 0x2cu}) rc::wr<uint32_t>(m + o, 0);

    // (the saved registers as the original holds them across its calls)
    set(16, m);
    set(17, pm);
    set(18, rows);
    set(19, p);
    set(20, pm + 0x80);
    set(21, m + 0x100);
    set(4, m + 0x40), set(5, pm), set(6, m);
    call(0x10c, t.f.mat4_mul);
    set(4, m + 0x80), set(5, pm + 0x40), set(6, m);
    call(0x11c, t.f.mat4_mul);

    // +0x80's rows: x, y, z plus their w times the offset
    const float ox = lwc1(p + 0x1a0), oy = lwc1(p + 0x1a4), oz = lwc1(p + 0x1a8);
    float w[4];
    for (uint32_t r = 0; r < 4; ++r) {
        const uint32_t row = m + 0x80 + 0x10u * r;
        w[r] = lwc1(row + 0xc);
        const float x = add(lwc1(row), mul(w[r], ox)), y = add(lwc1(row + 4), mul(w[r], oy)), z = add(lwc1(row + 8), mul(w[r], oz));
        swc1(row, x);
        swc1(row + 4, y);
        swc1(row + 8, z);
    }
    // (f0 .. f19 as the original leaves them: its products and the rows, which a later function's frame may keep)
    const float exit_f[20] = {mul(w[0], oy), mul(w[1], oy), lwc1(m + 0xb8), lwc1(m + 0xb0), lwc1(m + 0xb4), mul(w[2], ox), mul(w[2], oy),
                              lwc1(m + 0x80), lwc1(m + 0x84), lwc1(m + 0x88), lwc1(m + 0x90), lwc1(m + 0x94), 0.0f, lwc1(m + 0xa0),
                              lwc1(m + 0xa4), lwc1(m + 0xa8), mul(w[3], oy), mul(w[3], oz), mul(w[0], ox), mul(w[1], ox)};
    set(4, m + 0xc0), set(5, pm + 0x80), set(6, m);
    call(0x208, t.f.mat4_mul);

    c.fpr[12] = lwc1(p + 0x1c0);
    set(4, m + 0x100), set(5, pm + 0x80);
    call(0x218, t.f.vec4_scale);
    c.fpr[12] = lwc1(p + 0x1c0);
    set(4, m + 0x110), set(5, pm + 0x90);
    call(0x228, t.f.vec4_scale);
    lq_sq(m + 0x120, pm + 0xa0);
    lq_sq(m + 0x130, pm + 0xb0);
    set(17, pm + 0xb0);
    set(4, m + 0x100), set(5, m + 0x100), set(6, m);
    call(0x258, t.f.mat4_mul);

    const uint32_t v = t.g.proj_view;
    set(17, v);
    for (uint32_t i = 0; i < 3; ++i) lq_sq(v + 0x10u * i, m + 0x10u * i);
    c.gpr[2] = rc::rd128(m + 0x20);  // (v0 / v1 as the original's copy leaves them: the last row, its address)
    set(3, m + 0x20);
    c.fpr[20] = 1024.0f;
    c.fpr[12] = 1024.0f;
    set(4, v + 0x30), set(5, m + 0x140);
    call(0x2a0, t.f.vec3_scale);
    swc1(v + 0x3c, 1024.0f);

    for (int i = 0; i < 20; ++i)
        if (i != 12) c.fpr[i] = exit_f[i];  // (f12: 1024, the last call's argument)
    for (int i = 0; i < 6; ++i) c.gpr[16 + i].lo = s_saved[i];
    c.gpr[31].lo = ra;
    for (int i = 0; i < 4; ++i) c.fpr[20 + i] = lwc1(sp + 0x80u + 8u * static_cast<uint32_t>(i));
    set(29, sp + 0xa0u);
}

// The projection (rac1-native's projection_setup 0x1f7980, its src/game/ovl/render_setup.cpp): from the field of view
// (+0xb0, the horizontal scale; +0xb4 derived from it by the video mode's pixel aspect, then narrowed by the game's own
// 16:9 option) and the screen's size (+0x200 .. +0x20c), the side planes' scales (+0xa8 .. +0xbc, through libvu0's
// atan2 and tan), the near / far depth range (+0x218 .. +0x22c) and their copies for VU0 / VU1 and the tfrag pass, the
// projection matrices (+0xc0, +0x100, +0x140) and the VU rows (+0x0 .. +0x9c, +0x180 .. +0x1cc).
// The host's widened view (fixes.py _wide_view, rc_game.cpp) hooks it as it hooks the generated copies: wide_view_in
// before the field of view is read, wide_view_out after +0xb4 is derived (it may widen both), wide_view_end at its
// return (the widened copy of this function runs then, through the dispatch: this port again).
// orig: L1:0x002da4f8 (L22 0x2eaf80, front 0x27ab40: every image's copy, image_table.h)
void projection_setup(Ctx& c) {
    const ImageTable* tp = image_table();
    if (tp == nullptr) {
        std::fprintf(stderr, "[port] projection_setup: no images' table row for the overlay %s\n", rc::overlay_name() ? rc::overlay_name() : "-");
        std::abort();
    }
    const ImageTable& t = *tp;
    const ImageTable::Globals& g = t.g;
    const uint32_t start = t.f.projection_setup;
    auto call = [&](uint32_t ret, uint32_t fn) {
        c.set32(31, static_cast<int32_t>(start + ret));
        rc::call(c, fn);
    };
    auto set = [&](int r, uint32_t v) { c.set32(r, static_cast<int32_t>(v)); };
    const uint32_t P = g.projection;

    // the frame: s0..s2, ra, f20..f22
    const uint32_t sp = c.r32(29) - 0x40u;
    set(29, sp);
    const uint64_t s_saved[3] = {c.gpr[16].lo, c.gpr[17].lo, c.gpr[18].lo};
    const uint64_t ra = c.gpr[31].lo;
    const float f_saved[3] = {c.fpr[20], c.fpr[21], c.fpr[22]};
    swc1(sp + 0x30, f_saved[2]);
    rc::wr<uint64_t>(sp + 0x00, s_saved[0]);
    rc::wr<uint64_t>(sp + 0x08, s_saved[1]);
    rc::wr<uint64_t>(sp + 0x10, s_saved[2]);
    rc::wr<uint64_t>(sp + 0x18, ra);
    swc1(sp + 0x28, f_saved[1]);
    swc1(sp + 0x20, f_saved[0]);
    const float f22 = u2f(0xcafffbe0u);  // (-8388592: the depth's sign and scale)
    c.fpr[22] = f22;

    // the vertical scale from the horizontal one: the pixels' aspect, NTSC or PAL
    const float aspect = u2f(rc::rd<uint32_t>(g.pal) != 0 ? 0x3f418937u : 0x3f466666u);
    set(18, hi(P));  // (s2: the lui the original keeps the block's address in)
    set(2, hi(P)), set(3, P);  // (and the registers the hooks' copies of the context see, as the original's)
    c.fpr[1] = aspect;
    rc::wide_view_in(c);
    c.fpr[0] = mul(lwc1(P + 0xb0), aspect);
    swc1(P + 0xb4, c.fpr[0]);
    rc::wide_view_out(c, start, t.f.vu0_atan2, t.f.vu0_tan);
    if (rc::rd<uint8_t>(g.game_wide) != 0) swc1(P + 0xb4, mul(lwc1(P + 0xb4), u2f(0x3f400001u)));

    // the side planes: 1 / tan(atan2(1, scale)) for the horizontal and vertical scales, and for them over the screen's
    set(16, P);
    const float one = 1.0f;
    c.fpr[20] = one;
    const float sx = div(lwc1(P + 0x208), lwc1(P + 0x200)), sy = div(lwc1(P + 0x20c), lwc1(P + 0x204));
    swc1(P + 0xa8, sx);
    swc1(P + 0xac, sy);
    auto side = [&](uint32_t ret, float scale) {  // tan(atan2(1, scale)) (its two calls; f12 / f13 as the original sets them)
        c.fpr[12] = one;
        c.fpr[13] = scale;
        call(ret, t.f.vu0_atan2);
        c.fpr[12] = c.fpr[0];
        call(ret + 8, t.f.vu0_tan);
        return c.fpr[0];
    };
    swc1(P + 0xb8, div(one, side(0xe0, lwc1(P + 0xb0))));
    swc1(P + 0xbc, div(one, side(0xfc, lwc1(P + 0xb4))));
    const float h = div(one, side(0x120, mul(lwc1(P + 0xb0), lwc1(P + 0xa8))));
    const float v = div(one, side(0x148, mul(lwc1(P + 0xb4), lwc1(P + 0xac))));
    c.fpr[21] = h;
    c.fpr[20] = v;
    // the moby pass's culling radius scale: the mean of the two over the side scales (mode 2, a narrow view: wider)
    float r = mul(add(div(h, lwc1(P + 0xb8)), div(v, lwc1(P + 0xbc))), 0.5f);
    if (rc::rd<int32_t>(g.game_mode) == 2 && lwc1(P + 0xb0) < u2f(0x3f1eb852u)) r = mul(r, u2f(0x3f933333u));
    c.fpr[21] = r;
    c.fpr[2] = lwc1(P + 0xbc);  // (f2 / f1 as the branch leaves them)
    set(17, P);

    // the VU rows
    c.fpr[20] = one;
    const float ax = lwc1(P + 0xa8), ay = lwc1(P + 0xac);
    const float ix = div(one, ax), iy = div(one, ay);
    const float side_x = lwc1(P + 0xb8), side_y = lwc1(P + 0xbc), a4 = lwc1(P + 0xa4), a0 = lwc1(P + 0xa0);
    swc1(P + 0x1e0, side_x);
    swc1(P + 0x1e4, side_y);
    swc1(P + 0x1d8, ix);
    swc1(P + 0x1dc, iy);
    swc1(P + 0x1e8, r);
    swc1(P + 0x1f0, a4);
    swc1(P + 0x1f4, a0);
    swc1(P + 0x1d0, ax);
    swc1(P + 0x1d4, ay);
    const uint32_t vu = g.proj_vu;
    lq_sq(vu + 0x00, P + 0xb0);
    lq_sq(vu + 0x10, P + 0x1d0);
    lq_sq(vu + 0x20, P + 0x1e0);
    lq_sq(vu + 0x30, P + 0x1f0);

    // the depth range: the far plane at least 1024 past the near one, then its scales
    {
        const float far_min = add(lwc1(P + 0x218), 1024.0f);
        if (lwc1(P + 0x21c) < far_min) swc1(P + 0x21c, far_min);
    }
    const float nr = lwc1(P + 0x218), fr = lwc1(P + 0x21c), n8 = lwc1(P + 0x228), f2c = lwc1(P + 0x22c);
    const float k1024 = u2f(0x3a800000u);  // 1 / 1024
    const float range = sub(fr, nr), zrange = sub(f2c, n8);
    const float rs = mul(range, k1024);
    const uint32_t t1 = rc::rd<uint32_t>(P + 0x22c), t0 = rc::rd<uint32_t>(P + 0x228);
    const float zs = div(zrange, rs);
    const float zf = div(sub(mul(n8, fr), mul(f2c, nr)), range);
    const float depth = div(mul(zrange, lwc1(P + 0xa0)), range);
    const float zk = mul(zs, k1024);
    const float zn = sub(n8, mul(nr, zk));
    const uint32_t a0w = 0x437effffu, d1 = g.depth_range1, d2 = g.depth_range2, d3 = g.depth_range3;
    rc::wr<uint32_t>(d1 + 0x2c, a0w);
    rc::wr<uint32_t>(d3 + 0x18, t0);
    rc::wr<uint32_t>(d1 + 0x30, t1);
    swc1(P + 0x210, depth);
    swc1(g.proj_depth2, depth);
    swc1(P + 0x214, zf);
    const uint32_t dw = rc::rd<uint32_t>(P + 0x210);
    swc1(g.proj_depth3, depth);
    rc::wr<uint32_t>(d1 + 0x34, t0);
    rc::wr<uint32_t>(d1 + 0x28, dw);
    swc1(P + 0x224, zn);
    rc::wr<uint32_t>(d2 + 0x2c, a0w);
    swc1(P + 0x220, zs);
    swc1(g.proj_depth, depth);
    rc::wr<uint32_t>(d3 + 0x14, t1);
    rc::wr<uint32_t>(d3 + 0x10, dw);
    rc::wr<uint32_t>(d2 + 0x30, t1);
    rc::wr<uint32_t>(d2 + 0x34, t0);
    rc::wr<uint32_t>(d2 + 0x28, dw);
    // (the registers as the original leaves them for the call)
    set(4, a0w), set(5, d2), set(6, d3), set(7, hi(g.proj_depth2)), set(8, t0), set(9, t1), set(10, hi(g.proj_depth3));
    set(2, dw), set(3, d1), set(1, hi(g.proj_depth));
    set(16, P + 0x100);
    c.fpr[0] = depth, c.fpr[1] = zf, c.fpr[2] = mul(f2c, nr), c.fpr[3] = range, c.fpr[4] = zk, c.fpr[5] = zs, c.fpr[6] = rs;
    c.fpr[7] = mul(nr, zk), c.fpr[8] = zn;
    call(0x384, t.f.tfrag_view_update);

    // the projection matrices
    const float pa0 = lwc1(P + 0xa0), pa4 = lwc1(P + 0xa4);
    const float q12 = div(one, pa0);
    const float d3_ = mul(pa0, sub(pa4, pa0));
    const float e2 = div(mul(pa0, mul(pa4, -2.0f)), d3_);
    const float e1 = div(add(pa4, pa0), d3_);
    const float b0 = lwc1(P + 0xb0), b4 = lwc1(P + 0xb4), s200 = lwc1(P + 0x200), s204 = lwc1(P + 0x204);
    const float m00 = div(s200, mul(b0, pa0));
    const float m11 = div(s204, mul(b4, pa0));
    const float eps3 = div(s200, mul(b0, u2f(0x484d1400u)));
    const uint32_t eps = g.proj_eps;
    rc::wr<uint32_t>(eps + 0x0, 0x361fc873u);
    rc::wr<uint32_t>(eps + 0x4, 0xb61fc873u);
    swc1(eps + 0x8, 0.5f);
    rc::wr<uint32_t>(P + 0xc4, 0);
    rc::wr<uint32_t>(P + 0xc8, 0);
    swc1(P + 0xc0, m00);
    swc1(P + 0xd4, m11);
    swc1(eps + 0xc, eps3);
    swc1(P + 0xe8, mul(e1, f22));
    swc1(P + 0xec, mul(q12, lwc1(P + 0x210)));
    swc1(P + 0xf8, mul(e2, f22));
    for (const uint32_t o : {0xccu, 0xd0u, 0xd8u, 0xdcu, 0xe0u, 0xe4u, 0xf0u, 0xf4u}) rc::wr<uint32_t>(P + o, 0);
    rc::wr<uint32_t>(P + 0xfc, 0);
    set(4, P + 0x100), set(5, P + 0xc0), set(6, 0x40);
    call(0x4b0, t.f.memcpy);
    swc1(P + 0x12c, div(one, lwc1(P + 0xa0)));
    set(4, P + 0x140), set(5, P + 0x100), set(6, 0x40);
    call(0x4d4, t.f.memcpy);

    // the VU rows from the matrices and the screen
    const float w208 = lwc1(P + 0x208), w20c = lwc1(P + 0x20c), w210 = lwc1(P + 0x210);
    const float f17 = div(one, f22), f16 = div(one, w208), f14 = div(one, w20c), f15 = div(one, w210);
    const float n140 = div(lwc1(P + 0x140), w208), n154 = div(lwc1(P + 0x154), w20c), n168 = div(lwc1(P + 0x168), f22),
                n178 = div(lwc1(P + 0x178), f22);
    const float f6 = div(w208, lwc1(P + 0xc0)), f5 = div(w20c, lwc1(P + 0xd4)), f4 = div(f22, lwc1(P + 0xe8));
    const float f7 = div(w208, lwc1(P + 0x200)), f8 = div(w20c, lwc1(P + 0x204));
    const float w214 = lwc1(P + 0x214);
    const float k2048 = 2048.0f, kz = u2f(0x4afffc20u);
    swc1(P + 0x140, n140);
    swc1(P + 0x154, n154);
    swc1(P + 0x168, n168);
    swc1(P + 0x178, n178);
    swc1(P + 0x180, f16);
    swc1(P + 0x184, f14);
    swc1(P + 0x188, f17);
    swc1(P + 0x18c, f15);
    swc1(P + 0x1b0, f6);
    swc1(P + 0x1b4, f5);
    swc1(P + 0x1b8, f4);
    swc1(P + 0x1bc, w210);
    swc1(P + 0x1a4, k2048);
    swc1(P + 0x1a8, kz);
    swc1(P + 0x1ac, w214);
    swc1(P + 0x1c0, f7);
    swc1(P + 0x190, w208);
    swc1(P + 0x194, w20c);
    swc1(P + 0x198, f22);
    swc1(P + 0x19c, w210);
    swc1(P + 0x1a0, k2048);
    swc1(P + 0x1c4, f8);
    const uint32_t far_w = rc::rd<uint32_t>(P + 0x22c);
    swc1(P + 0x1cc, one);
    rc::wr<uint32_t>(P + 0x0, far_w);
    rc::wr<uint32_t>(P + 0x4, 0x103e4000u);
    rc::wr<uint32_t>(P + 0x8, 0xe);
    swc1(P + 0x1c8, one);
    rc::wr<uint32_t>(P + 0xc, 0);
    rc::wr128(P + 0x10, u128{});
    // the GIF registers' block (+0x60 .. +0x9c) and the rows copied out
    const uint32_t w210u = rc::rd<uint32_t>(P + 0x210);
    rc::wr<uint32_t>(P + 0x64, 0x303e4000u);
    rc::wr<uint32_t>(P + 0x6c, 0x303ec000u);
    rc::wr<uint32_t>(P + 0x74, 0x302e4000u);
    rc::wr<uint32_t>(P + 0x78, 0x412);
    rc::wr<uint32_t>(P + 0x7c, 0x302ec000u);
    rc::wr<uint32_t>(P + 0x84, 0x20364000u);
    rc::wr<uint32_t>(P + 0x90, w210u);
    rc::wr<uint32_t>(P + 0x94, 0x20264000u);
    rc::wr<uint32_t>(P + 0x98, 0x41);
    rc::wr<uint32_t>(P + 0x60, w210u);
    rc::wr<uint32_t>(P + 0x68, 0x412);
    rc::wr<uint32_t>(P + 0x70, w210u);
    rc::wr<uint32_t>(P + 0x80, w210u);
    rc::wr<uint32_t>(P + 0x88, 0x41);
    rc::wr<uint32_t>(P + 0x8c, 0);
    rc::wr<uint32_t>(P + 0x9c, 0);
    lq_sq(P + 0x10, P + 0x60);
    lq_sq(P + 0x20, P + 0x1c0);
    lq_sq(P + 0x30, P + 0x180);
    lq_sq(P + 0x40, P + 0x190);
    lq_sq(P + 0x50, P + 0x1a0);
    const uint32_t r1 = g.proj_rows1, r2 = g.proj_rows2, r3 = g.proj_rows3;
    lq_sq(r1 + 0x00, P + 0x1a0);
    lq_sq(r1 + 0x10, P + 0x190);
    lq_sq(r1 + 0x20, P + 0x1c0);
    lq_sq(r2 + 0x00, P + 0x1a0);
    lq_sq(r2 + 0x10, P + 0x180);
    lq_sq(r2 + 0x20, P + 0x190);
    const uint32_t w1c4 = rc::rd<uint32_t>(P + 0x1c4), w1c0 = rc::rd<uint32_t>(P + 0x1c0);
    rc::wr<uint32_t>(d3 + 0xa4, w1c4);
    rc::wr<uint32_t>(d3 + 0xa0, w1c0);
    lq_sq(r3 + 0x00, P + 0x190);
    lq_sq(r3 + 0x10, P + 0x1a0);

    // the registers as the original leaves them (a later function's frame may keep a temporary)
    c.gpr[2] = rc::rd128(P + 0x1a0);
    set(3, r3 + 0x10), set(4, d3), set(5, w1c0), set(6, P), set(7, w1c4), set(8, P + 0x1a0), set(9, P + 0x190), set(10, 0x412),
        set(11, 0x41), set(12, P + 0x60), set(13, P + 0x10), set(1, 0x4afffc20u);
    const float exit_f[18] = {kz, n154, n168, n178, f4, f5, f6, f7, f8, w20c, w208, w210, k2048, w214, f14, f15, f16, f17};
    for (int i = 0; i < 18; ++i) c.fpr[i] = exit_f[i];
    c.gpr[16].lo = s_saved[0], c.gpr[17].lo = s_saved[1], c.gpr[18].lo = s_saved[2];
    c.gpr[31].lo = ra;
    c.fpr[20] = f_saved[0], c.fpr[21] = f_saved[1], c.fpr[22] = f_saved[2];
    rc::wide_view_end(c);
    set(29, sp + 0x40u);
}

void render_view_register() {
    const char* gen = std::getenv("RAC2_GENERATED");
    int n = 0;
    const ImageTable* rows = image_tables(&n);
    std::vector<rc::Site> sites;
    if (gen != nullptr && std::strstr(gen, "render_view_setup") != nullptr) {
        std::fprintf(stderr, "[port] render_view_setup: the generated copies (RAC2_GENERATED)\n");
    } else {
        for (int i = 0; i < n; ++i) sites.push_back({rows[i].image, rows[i].f.render_view_setup});
        rc::register_port_copies(sites, render_view_setup, "render_view_setup", rc::Ret::None);
    }
    if (gen != nullptr && std::strstr(gen, "projection_setup") != nullptr) {
        std::fprintf(stderr, "[port] projection_setup: the generated copies (RAC2_GENERATED)\n");
        return;
    }
    sites.clear();
    for (int i = 0; i < n; ++i) sites.push_back({rows[i].image, rows[i].f.projection_setup});
    rc::register_port_copies(sites, projection_setup, "projection_setup", rc::Ret::None);
}

}  // namespace rac2::game
