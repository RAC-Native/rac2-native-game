// The drawing's hand-written VU0 leaf routines the game thread spends most in outside the world's and the mobys' passes
// (docs/native-update.md, "Fifth round"), rewritten as C++ on four lanes:
//   sky_project    (L1 0x353a5c) a sky shell's vertices to the screen: the shell's rotation times the sky's projection, each
//                  vertex divided by w, scaled and offset, to 1/16 of a pixel; its clip code (x, y, -z) and colour byte
//   sky_cull       (L1 0x353f90) a sky shell's clusters: each one's bounding sphere against the view's sides (a flag a cluster)
//   shadow_project (L1 0x34fc90) the mobys' shadow volumes' vertices (pairs: a vertex and its far end) to the screen, clipped
//                  or not, then each pair's facing and the GS's fixed-point form (moby_shadows' strips, L1 0x34f7b8's loop)
//   shadow_clip    (L1 0x3507b0) the shadow volumes' edges clipped against two planes (the near ends to the first, the far
//                  ends to the second)
// Every image's copy (the same code at each one's own addresses; draw_vu0_sites.inc), its data's addresses read from its own
// LUI / ADDIU.
//
// They leave EE memory, the scratchpad, the GPRs they write (the upper halves too: a later QMTC2 carries them into VU0) and
// VU0's registers (vf, ACC, Q, the clip flag) as the generated functions do, bit for bit: the ops are the generated code's
// (vu_lanes.h: each operand and result clamped, a multiply-add's product rounded first), each register a local, its lanes
// written as the instruction's mask writes them. The MAC and status flags are their scratch (as the collision tests'): no EE
// code reads them but right after its own op. RAC2_DRAW_VU0_CHECK=1 runs the generated copy before each call, then the port
// from the same state, and compares GPRs, FPRs, VU0's registers, the scratchpad and the RAM the routine writes;
// RAC2_GENERATED=<name> (or draw_vu0) keeps a routine's generated copies.
#include "game/ports.h"
#include "game/vu_lanes.h"

#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_oracle.h>
#include <runtime/recomp/rc_runtime.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rac2::game {

namespace {

using namespace vl;
using rc::rd;
using rc::wr;

enum Routine { kSkyProject, kSkyCull, kShadowProject, kShadowClip, kRoutines };
const char* const kName[kRoutines] = {"sky_project", "sky_cull", "shadow_project", "shadow_clip"};

// each image's copies, in Routine's order (the generated bodies compared with level01's, their addresses masked)
struct Sites {
    const char* image;
    std::array<uint32_t, kRoutines> at;
};
const Sites kSites[] = {
#include "game/draw_vu0_sites.inc"
};

// the loaded image's copy of routine r
uint32_t site(int r) {
    static const char* last = nullptr;
    static const Sites* row = nullptr;
    const char* ov = rc::overlay_name();
    if (ov != last) {
        last = ov;
        row = nullptr;
        for (const Sites& s : kSites)
            if (ov != nullptr && std::strcmp(s.image, ov) == 0) row = &s;
    }
    if (row == nullptr) {
        std::fprintf(stderr, "[port] %s: no copy in the overlay %s\n", kName[r], ov != nullptr ? ov : "-");
        std::abort();
    }
    return row->at[static_cast<size_t>(r)];
}
// the address a LUI / ADDIU pair at `at` builds
uint32_t lui_addiu(uint32_t at) {
    const uint32_t hi = rd<uint32_t>(at) & 0xffffu, lo = rd<uint32_t>(at + 4) & 0xffffu;
    return (hi << 16) + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(lo)));
}
// the generated copy (a call the port does not take: a count of 0, which loops 2^32 times)
void generated(int r, Ctx& c) { rc::generated(rc::overlay_name(), site(r))(c); }

// VFTOI4 (x 16, then VFTOI0's saturation)
inline I4 ftoi4(I4 f) { return ftoi0(fmul(f, splat(0x41800000u))); }
inline I4 vq(const VUState& s) { return vun::vq(s.q); }
inline void clip(VUState& s, I4 v) { vun::clip(s, lane<0>(v), lane<1>(v), lane<2>(v), lane<3>(v)); }
inline u128 q128(I4 v) {
    alignas(16) uint64_t w[2];
    _mm_store_si128(reinterpret_cast<__m128i*>(w), v);
    return u128{w[0], w[1]};
}
// ACC = r0 * v.x, + r1 * v.y, + r2 * v.z; out = ACC + r3 * w (VMULAX, VMADDAY, VMADDAZ, VMADDW .xyzw)
inline I4 rows4(I4& acc, I4 r0, I4 r1, I4 r2, I4 r3, I4 v, I4 w) {
    acc = mul(r0, bc<0>(v));
    acc = madd(acc, r1, bc<1>(v));
    acc = madd(acc, r2, bc<2>(v));
    return madd(acc, r3, w);
}

// orig: L1:0x00353a5c
// sky_project(vertices a0, out a1, count a2) -> v0: the AND of the vertices' clip codes (from 0x3f). Each vertex (x, y, z
// halfwords, a colour byte at +6; 8 bytes) times the shell's rotation (0x1b2b10's rows) times the sky's projection (the camera
// block's +0x100 rows), divided by w, times the screen's scale (+0x190, x and y a quarter) plus its offset (+0x1a0), to
// 1/16 (VFTOI4) as a GS vertex: x, y, z words, the colour byte at +0xc, the clip code (x, y, -z against w; 0x2f) at +0xf.
// The next vertex is read ahead (one past the last too).
void sky_project(Ctx& c) {
    const uint32_t F = site(kSkyProject);
    uint32_t n = c.r32(6);
    if (n == 0) return generated(kSkyProject, c);
    VUState& s = rc::vu0_sync();
    const uint32_t cam = lui_addiu(F), proj = lui_addiu(F + 0x8), rot = lui_addiu(F + 0x20);
    const I4 vf0 = ldv(s.vf[0]), w1 = bc<3>(vf0);
    const I4 c11 = ldq(cam + 0x100), c12 = ldq(cam + 0x110), c13 = ldq(cam + 0x120), c14 = ldq(cam + 0x130);
    I4 acc, m[4];
    for (uint32_t k = 0; k < 4; ++k) {
        const I4 r = ldq(rot + k * 16);
        m[k] = rows4(acc, c11, c12, c13, c14, r, bc<3>(r));
    }
    // (QMTC2 of a LUI'd at: its upper half as it was)
    const uint64_t at_hi = c.gpr[1].hi, v0_hi = c.gpr[2].hi;
    const I4 vf5 = quad(0x3e800000u, 0, static_cast<uint32_t>(at_hi), static_cast<uint32_t>(at_hi >> 32));
    I4 vf26 = ldq(proj + 0x190);
    const I4 vf27 = ldq(proj + 0x1a0);
    vf26 = lanes<3>(vf26, mul(vf26, bc<0>(vf5)));
    I4 vf15 = mul(vf0, bc<0>(vf0));
    // a vertex's halfwords as two PPACWs pack them (into at, then QMTC2 vf11: x, y, z, v0's upper word)
    auto vertex = [&](uint32_t p) {
        const uint32_t x = static_cast<uint32_t>(rd<int16_t>(p)), y = static_cast<uint32_t>(rd<int16_t>(p + 2));
        const uint32_t z = static_cast<uint32_t>(rd<int16_t>(p + 4));
        const I4 v = quad(x, y, z, static_cast<uint32_t>(v0_hi));
        return lanes<7>(v, itof0(v));
    };
    uint32_t a0 = c.r32(4), a1 = c.r32(5), t6 = 0x3f, v1 = 0, code = 0;
    I4 vf11 = vertex(a0);
    I4 vf10 = rows4(acc, m[0], m[1], m[2], m[3], vf11, w1);
    I4 vf14 = c14;
    do {
        clip(s, vf10);
        a0 += 8;
        vun::vdiv(s, lane<3>(vf0), lane<3>(vf10));
        --n;
        v1 = rd<uint8_t>(a0 - 2);
        vf11 = vertex(a0);
        vf10 = lanes<7>(vf10, mul(vf10, vq(s)));
        acc = mul(vf10, vf26);
        vf14 = madd(acc, vf27, w1);
        code = s.clipflag & 0x2fu;
        vf15 = lanes<7>(vf15, ftoi4(vf14));
        vf10 = rows4(acc, m[0], m[1], m[2], m[3], vf11, w1);
        stq(a1, vf15);
        wr<uint8_t>(a1 + 0xc, static_cast<uint8_t>(v1));
        t6 &= code;
        wr<uint8_t>(a1 + 0xf, static_cast<uint8_t>(code));
        a1 += 0x10;
    } while (n != 0);
    for (int k = 0; k < 4; ++k) stv(s.vf[1 + k], m[k]);
    stv(s.vf[5], vf5);
    stv(s.vf[10], vf10);
    stv(s.vf[11], vf11);
    stv(s.vf[12], c12);
    stv(s.vf[13], c13);
    stv(s.vf[14], vf14);
    stv(s.vf[15], vf15);
    stv(s.vf[26], vf26);
    stv(s.vf[27], vf27);
    stv(s.acc, acc);
    c.gpr[1] = u128{code, 0};  // (CFC2 at, the clip flag: the whole register; then ANDI)
    c.set32(2, static_cast<int32_t>(t6));
    c.set32(3, static_cast<int32_t>(v1));
    c.set32(4, static_cast<int32_t>(a0));
    c.set32(5, static_cast<int32_t>(a1));
    c.set32(6, 0);
    c.set32(14, static_cast<int32_t>(t6));
}

// orig: L1:0x00353f90
// sky_cull(clusters a0, count a1, flags a2): each cluster's sphere (+0, 0x20 apart; its radius w) scaled by the sky's (the
// view block 0x1bdc40's +0x30 w), turned by the shell's rotation (0x1b2b10) into the view (the block's rows), its |x|, |y| against
// the view's sides at its depth (+0x40, +0x60): a flag byte a cluster, 1 when it reaches the view.
void sky_cull(Ctx& c) {
    const uint32_t F = site(kSkyCull);
    uint32_t n = c.r32(5);
    if (n == 0) return generated(kSkyCull, c);
    VUState& s = rc::vu0_sync();
    const uint32_t blk = lui_addiu(F), rot = lui_addiu(F + 0x28);
    const I4 vf0 = ldv(s.vf[0]), w1 = bc<3>(vf0);
    const I4 vf24 = ldq(blk + 0x30), vf20 = ldq(blk + 0x40), vf21 = ldq(blk + 0x50), vf22 = ldq(blk + 0x60),
             vf23 = ldq(blk + 0x70);
    I4 vf6 = ldq(blk), vf7 = ldq(blk + 0x10), vf8 = ldq(blk + 0x20);
    const I4 vf11 = ldq(rot), vf12 = ldq(rot + 0x10), vf13 = ldq(rot + 0x20), vf14 = ldq(rot + 0x30);
    I4 acc = ldv(s.acc);
    I4 r[4] = {ldv(s.vf[25]), ldv(s.vf[26]), ldv(s.vf[27]), ldv(s.vf[28])};
    const I4 rows[4] = {vf11, vf12, vf13, vf14};
    for (int k = 0; k < 4; ++k) {
        acc = lanes<7>(acc, mul(vf6, bc<0>(rows[k])));
        acc = lanes<7>(acc, madd(acc, vf7, bc<1>(rows[k])));
        r[k] = lanes<7>(r[k], madd(acc, vf8, bc<2>(rows[k])));
    }
    I4 vf1 = ldv(s.vf[1]), vf2 = ldv(s.vf[2]), vf3 = ldv(s.vf[3]), vf5 = ldv(s.vf[5]);
    const I4 abs_xy = quad(0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0xffffffffu);
    uint32_t a0 = c.r32(4), a2 = c.r32(6);
    do {
        vf1 = mul(ldq(a0), bc<3>(vf24));
        vf2 = lanes<7>(vf2, vf1);
        --n;
        vf3 = lanes<1>(vf3, add(vf0, bc<3>(vf1)));
        a0 += 0x20;
        vf3 = lanes<2>(vf3, sub(vf0, bc<3>(vf1)));
        ++a2;
        acc = lanes<7>(acc, mul(r[0], bc<0>(vf2)));
        acc = lanes<7>(acc, madd(acc, r[1], bc<1>(vf2)));
        acc = lanes<7>(acc, madd(acc, r[2], bc<2>(vf2)));
        vf2 = lanes<7>(vf2, madd(acc, r[3], w1));
        vf8 = lanes<3>(vf8, mul(vf22, bc<3>(vf1)));
        vf5 = lanes<3>(vf5, mul(vf20, bc<2>(vf2)));
        vf2 = _mm_and_si128(vf2, abs_xy);
        vf6 = lanes<3>(vf6, sub(vf2, vf8));
        vf7 = lanes<3>(vf7, sub(vf5, vf6));
        wr<uint8_t>(a2 - 1, ((lane<0>(vf7) | lane<1>(vf7)) >> 31) == 0 ? 1 : 0);
    } while (n != 0);
    stv(s.vf[1], vf1);
    stv(s.vf[2], vf2);
    stv(s.vf[3], vf3);
    stv(s.vf[5], vf5);
    stv(s.vf[6], vf6);
    stv(s.vf[7], vf7);
    stv(s.vf[8], vf8);
    stv(s.vf[11], vf11);
    stv(s.vf[12], vf12);
    stv(s.vf[13], vf13);
    stv(s.vf[14], vf14);
    stv(s.vf[20], vf20);
    stv(s.vf[21], vf21);
    stv(s.vf[22], vf22);
    stv(s.vf[23], vf23);
    stv(s.vf[24], vf24);
    for (int k = 0; k < 4; ++k) stv(s.vf[25 + k], r[k]);
    stv(s.acc, acc);
    // (QMFC2 v0, vf7, then DSLL32 v0: the upper half vf7's z, w)
    const u128 v0 = q128(vf7);
    c.gpr[2] = u128{v0.lo << 32, v0.hi};
    c.set32(1, static_cast<int32_t>(rot));
    c.set32(3, 1);
    c.set32(4, static_cast<int32_t>(a0));
    c.set32(5, 0);
    c.set32(6, static_cast<int32_t>(a2));
}

// orig: L1:0x0034fc90
// shadow_project(vertices a0, pairs a1, clipped a2): each pair (a vertex and its far end, 16 bytes each) times the view
// (the camera block's +0xc0 rows, scaled by 1024, the camera at the origin), divided by w, times the screen's scale (0x1bd9c0
// +0x190) plus its offset (+0x1a0), w 0; with a2 the pair's x, y, z clipped against w (either end outside: a 1 byte in both
// w words). Then the first two pairs' facings (the near ends', the far ends': 0x1b2aa8, +4), and per pair its two clip bytes
// to the scratchpad's 0x3800 list, its facing (none clipped: 1 or 2 by the sign of the triangle with the next near end, else
// 0) to the 0x3000 list, and the pair in the GS's fixed point: x, y relative to the offset (+0x1a0), plus +0x200, / 512 as
// floats; x, y less 0.5, x 16 as integers (XYZ: x | y << 16, z).
void shadow_project(Ctx& c) {
    const uint32_t F = site(kShadowProject);
    const uint32_t n = c.r32(5);
    if (n == 0) return generated(kShadowProject, c);
    VUState& s = rc::vu0_sync();
    const uint32_t cam = lui_addiu(F), scr = lui_addiu(F + 0x1c), facing = lui_addiu(F + 0x234);
    const I4 vf0 = ldv(s.vf[0]), w1 = bc<3>(vf0);
    const I4 vf20 = ldq(cam + 0xc0), vf21 = ldq(cam + 0xd0), vf22 = ldq(cam + 0xe0), vf23 = ldq(cam + 0xf0),
             vf31 = ldq(cam + 0x140);
    const I4 vf28 = ldq(scr + 0x190), vf29 = ldq(scr + 0x1a0), vf18 = ldq(scr + 0x200);
    // (QMTC2 of a LUI'd at: its upper half as it was)
    const uint64_t at_hi = c.gpr[1].hi;
    const uint32_t h0 = static_cast<uint32_t>(at_hi), h1 = static_cast<uint32_t>(at_hi >> 32);
    const I4 vf19 = quad(0x3b000000u, 0, h0, h1);
    I4 vf30 = quad(0x44800000u, 0, h0, h1);
    vf30 = lanes<2>(vf30, sub(vf0, bc<0>(vf30)));
    vf30 = lanes<8>(vf30, mul(vf0, bc<0>(quad(0x41800000u, 0, h0, h1))));
    vf30 = lanes<4>(vf30, add(vf0, bc<0>(quad(0x3f000000u, 0, h0, h1))));
    const I4 zero = mul(vf0, bc<0>(vf0));
    I4 vf1 = lanes<1>(zero, add(zero, bc<0>(vf30)));
    I4 vf2 = lanes<2>(zero, add(zero, bc<0>(vf30)));
    I4 vf3 = lanes<4>(zero, add(zero, bc<0>(vf30)));
    const I4 vf4 = lanes<8>(lanes<7>(vf0, mul(vf31, bc<1>(vf30))), vf0);
    I4 acc;
    const I4 vf24 = rows4(acc, vf20, vf21, vf22, vf23, vf1, bc<3>(vf1));
    const I4 vf25 = rows4(acc, vf20, vf21, vf22, vf23, vf2, bc<3>(vf2));
    const I4 vf26 = rows4(acc, vf20, vf21, vf22, vf23, vf3, bc<3>(vf3));
    const I4 vf27 = rows4(acc, vf20, vf21, vf22, vf23, vf4, bc<3>(vf4));
    I4 vf5, vf6, vf7 = ldv(s.vf[7]), vf8 = ldv(s.vf[8]), vf9 = ldv(s.vf[9]);
    const I4 w0 = sub(vf0, vf0);
    const uint32_t a0 = c.r32(4);
    if (c.r32(6) == 0) {
        // (ACC = w, + z, + y, then + x: the view's rows from the last)
        auto view = [&](I4 v) {
            acc = mul(vf27, w1);
            acc = madd(acc, vf26, bc<2>(v));
            acc = madd(acc, vf25, bc<1>(v));
            return madd(acc, vf24, bc<0>(v));
        };
        uint32_t t2 = a0, t3 = n;
        vf5 = ldq(t2);
        vf7 = view(vf5);
        do {
            vun::vdiv(s, lane<3>(vf0), lane<3>(vf7));
            vf6 = ldq(t2 + 0x10);
            vf5 = ldq(t2 + 0x20);
            --t3;
            vf8 = view(vf6);
            vf9 = lanes<7>(vf9, mul(vf7, vq(s)));
            vf7 = view(vf5);
            vun::vdiv(s, lane<3>(vf0), lane<3>(vf8));
            acc = mul(vf9, vf28);
            vf9 = lanes<8>(madd(acc, vf29, w1), w0);
            vf8 = lanes<7>(vf8, mul(vf8, vq(s)));
            acc = mul(vf8, vf28);
            vf8 = lanes<8>(madd(acc, vf29, w1), w0);
            stq(t2, vf9);
            stq(t2 + 0x10, vf8);
            t2 += 0x20;
        } while (t3 != 0);
    } else {
        uint32_t t2 = a0, t3 = n;
        do {
            vf5 = rows4(acc, vf24, vf25, vf26, vf27, ldq(t2), w1);
            vf6 = ldq(t2 + 0x10);
            clip(s, vf5);
            const uint32_t first = s.clipflag;
            vun::vdiv(s, lane<3>(vf0), lane<3>(vf5));
            --t3;
            vf6 = rows4(acc, vf24, vf25, vf26, vf27, vf6, w1);
            clip(s, vf6);
            vf5 = lanes<7>(vf5, mul(vf5, vq(s)));
            const uint32_t out = (s.clipflag | first) & 0x3fu;
            vun::vdiv(s, lane<3>(vf0), lane<3>(vf6));
            acc = mul(vf5, vf28);
            vf5 = madd(acc, vf29, w1);
            vf6 = lanes<7>(vf6, mul(vf6, vq(s)));
            acc = mul(vf6, vf28);
            vf6 = madd(acc, vf29, w1);
            vf5 = lanes<8>(vf5, w0);
            vf6 = lanes<8>(vf6, w0);
            stq(t2, vf5);
            stq(t2 + 0x10, vf6);
            if (out != 0) {
                wr<uint8_t>(t2 + 0xc, 1);
                wr<uint8_t>(t2 + 0x1c, 1);
            }
            t2 += 0x20;
        } while (t3 != 0);
    }
    // a triangle's facing: vf1.x = (c - a).x * (b - a).y - (b - a).x * (c - a).y
    auto facing_of = [&](I4 a, I4 b, I4 cc) {
        vf1 = lanes<3>(vf1, sub(cc, a));
        vf2 = lanes<3>(vf2, sub(b, a));
        vf3 = lanes<1>(vf3, mul(vf2, bc<1>(vf1)));
        vf2 = lanes<1>(vf2, mul(vf1, bc<1>(vf2)));
        vf1 = lanes<1>(vf1, sub(vf2, vf3));
        return lane<0>(vf1);
    };
    uint32_t t2 = a0, t3 = n, t4 = SPR + 0x3000, t5 = SPR + 0x3800;
    vf5 = ldq(t2);
    vf6 = ldq(t2 + 0x20);
    vf7 = ldq(t2 + 0x40);
    wr<uint32_t>(facing, facing_of(vf5, vf6, vf7));
    vf5 = ldq(t2 + 0x10);
    vf6 = ldq(t2 + 0x30);
    vf7 = ldq(t2 + 0x50);
    wr<uint32_t>(facing + 4, facing_of(vf5, vf6, vf7));
    const I4 half = bc<2>(vf30), x16 = bc<3>(vf30), by512 = bc<0>(vf19);
    int32_t v1 = 0;
    do {
        vf5 = ldq(t2);
        vf6 = ldq(t2 + 0x10);
        --t3;
        const int32_t b0 = static_cast<int8_t>(rd<uint8_t>(t2 + 0xc)), b1 = static_cast<int8_t>(rd<uint8_t>(t2 + 0x1c));
        v1 = static_cast<int8_t>(rd<uint8_t>(t2 + 0x2c)) | b0;
        wr<uint8_t>(t5, static_cast<uint8_t>(b0));
        wr<uint8_t>(t5 + 1, static_cast<uint8_t>(b1));
        t5 += 2;
        uint8_t face = 0;
        if (v1 == 0) {
            vf7 = ldq(t2 + 0x20);
            face = (facing_of(vf5, vf6, vf7) >> 31) != 0 ? 2 : 1;
        }
        vf7 = lanes<3>(vf7, sub(vf5, vf29));
        wr<uint8_t>(t4, face);
        vf8 = lanes<3>(vf8, sub(vf6, vf29));
        vf5 = lanes<3>(vf5, sub(vf5, half));
        ++t4;
        vf6 = lanes<3>(vf6, sub(vf6, half));
        vf7 = lanes<3>(vf7, add(vf7, vf18));
        vf8 = lanes<3>(vf8, add(vf8, vf18));
        vf5 = lanes<3>(vf5, mul(vf5, x16));
        vf6 = lanes<3>(vf6, mul(vf6, x16));
        vf7 = lanes<3>(vf7, mul(vf7, by512));
        vf8 = lanes<3>(vf8, mul(vf8, by512));
        vf5 = lanes<7>(vf5, ftoi0(vf5));
        vf6 = lanes<7>(vf6, ftoi0(vf6));
        wr<uint64_t>(t2, q128(vf7).lo);
        wr<uint64_t>(t2 + 0x10, q128(vf8).lo);
        wr<uint32_t>(t2 + 0x8, (lane<0>(vf5) & 0xffffu) | lane<1>(vf5) << 16);
        wr<uint32_t>(t2 + 0x18, (lane<0>(vf6) & 0xffffu) | lane<1>(vf6) << 16);
        wr<uint32_t>(t2 + 0xc, lane<2>(vf5));
        wr<uint32_t>(t2 + 0x1c, lane<2>(vf6));
        t2 += 0x20;
    } while (t3 != 0);
    stv(s.vf[1], vf1);
    stv(s.vf[2], vf2);
    stv(s.vf[3], vf3);
    stv(s.vf[4], vf4);
    stv(s.vf[5], vf5);
    stv(s.vf[6], vf6);
    stv(s.vf[7], vf7);
    stv(s.vf[8], vf8);
    stv(s.vf[9], vf9);
    stv(s.vf[18], vf18);
    stv(s.vf[19], vf19);
    stv(s.vf[20], vf20);
    stv(s.vf[21], vf21);
    stv(s.vf[22], vf22);
    stv(s.vf[23], vf23);
    stv(s.vf[24], vf24);
    stv(s.vf[25], vf25);
    stv(s.vf[26], vf26);
    stv(s.vf[27], vf27);
    stv(s.vf[28], vf28);
    stv(s.vf[29], vf29);
    stv(s.vf[30], vf30);
    stv(s.vf[31], vf31);
    stv(s.acc, acc);
    // (the last pair's: QMFC2 at, vf5 and t8, vf6; PEXCH, then PEXTUW into v0 and t9)
    c.gpr[1] = q128(vf5);
    c.gpr[24] = q128(vf6);
    rc::I_PEXTUW(c, 2, 0, 1);
    rc::I_PEXTUW(c, 25, 0, 24);
    c.set32(3, v1);
    c.set32(10, static_cast<int32_t>(t2));
    c.set32(11, 0);
    c.set32(12, static_cast<int32_t>(t4));
    c.set32(13, static_cast<int32_t>(t5));
}

// orig: L1:0x003507b0
// shadow_clip(plane a0, plane a1): the shadow volumes' edges in the scratchpad (0x1b2aa0's count of pairs: a near end and a far
// end) moved along the edge onto the planes (a0's the near ends, a1's the far ends: n . p + d = 0; the edge's own direction
// divides both).
void shadow_clip(Ctx& c) {
    const uint32_t F = site(kShadowClip);
    const uint32_t cnt = lui_addiu(F);
    uint32_t t3 = rd<uint32_t>(cnt);
    if (t3 == 0) return generated(kShadowClip, c);
    VUState& s = rc::vu0_sync();
    const I4 vf0 = ldv(s.vf[0]);
    const I4 vf20 = lanes<7>(ldv(s.vf[20]), add(vf0, bc<3>(vf0)));
    const I4 vf10 = ldq(c.r32(4)), vf11 = ldq(c.r32(5));
    I4 vf1, vf2, vf3 = ldv(s.vf[3]), vf4 = ldv(s.vf[4]), vf5 = ldv(s.vf[5]), vf7, acc = ldv(s.acc);
    // (ACC.x = x + y; then + 1 * z)
    auto dot_x = [&](I4 v) {
        acc = lanes<1>(acc, add(v, bc<1>(v)));
        return madd(acc, vf20, bc<2>(v));
    };
    uint32_t t2 = SPR;
    do {
        vf1 = ldq(t2);
        --t3;
        vf2 = ldq(t2 + 0x10);
        vf3 = lanes<7>(vf3, sub(vf2, vf1));
        vf7 = mul(vf3, vf10);
        vf7 = lanes<1>(vf7, dot_x(vf7));
        vun::vdiv(s, lane<3>(vf0), lane<0>(vf7));
        vf7 = mul(vf1, vf10);
        acc = lanes<1>(acc, dot_x(vf7));
        vf4 = lanes<1>(vf4, madd(acc, vf20, bc<3>(vf10)));
        vf4 = lanes<1>(vf4, sub(vf0, vf4));
        vf7 = mul(vf2, vf11);
        acc = lanes<1>(acc, dot_x(vf7));
        vf5 = lanes<1>(vf5, madd(acc, vf20, bc<3>(vf11)));
        vf5 = lanes<1>(vf5, sub(vf0, vf5));
        vf4 = lanes<7>(vf4, mul(vf3, bc<0>(vf4)));
        vf5 = lanes<7>(vf5, mul(vf3, bc<0>(vf5)));
        const I4 q = vq(s);
        vf4 = lanes<7>(vf4, mul(vf4, q));
        vf5 = lanes<7>(vf5, mul(vf5, q));
        vf1 = lanes<7>(vf1, add(vf1, vf4));
        vf2 = lanes<7>(vf2, add(vf2, vf5));
        stq(t2, vf1);
        stq(t2 + 0x10, vf2);
        t2 += 0x20;
    } while (t3 != 0);
    stv(s.vf[1], vf1);
    stv(s.vf[2], vf2);
    stv(s.vf[3], vf3);
    stv(s.vf[4], vf4);
    stv(s.vf[5], vf5);
    stv(s.vf[7], vf7);
    stv(s.vf[10], vf10);
    stv(s.vf[11], vf11);
    stv(s.vf[20], vf20);
    stv(s.acc, acc);
    c.set32(1, static_cast<int32_t>(cnt));
    c.set32(10, static_cast<int32_t>(t2));
    c.set32(11, 0);
}

const rc::Fn kPort[kRoutines] = {sky_project, sky_cull, shadow_project, shadow_clip};

// RAC2_DRAW_VU0_CHECK=1: each call checked against the generated copy (see the file's comment). The RAM a routine writes:
// sky_project's vertices (a1, 16 bytes each), sky_cull's flags (a2, a byte each), shadow_project's facings; the rest is the
// scratchpad's.
bool check_wanted() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_DRAW_VU0_CHECK");
        return e != nullptr && std::atoi(e) != 0;
    }();
    return on;
}

void check(int r, Ctx& c) {
    static long calls[kRoutines] = {}, bad[kRoutines] = {};
    VUState& s = rc::vu0_sync();
    const Ctx in = c;
    const VUState vin = s;
    uint32_t lo = 0, len = 0;
    if (r == kSkyProject) lo = c.r32(5), len = c.r32(6) * 16;
    if (r == kSkyCull) lo = c.r32(6), len = c.r32(5);
    if (r == kShadowProject) lo = lui_addiu(site(r) + 0x234), len = 8;
    std::vector<uint8_t> ram0(len), ram1(len), spr0(ee_detail::g_spr, ee_detail::g_spr + 0x4000), spr1;
    for (uint32_t b = 0; b < len; ++b) ram0[b] = rd<uint8_t>(lo + b);
    generated(r, c);
    const Ctx want = c;
    const VUState vwant = s;
    spr1.assign(ee_detail::g_spr, ee_detail::g_spr + 0x4000);
    for (uint32_t b = 0; b < len; ++b) ram1[b] = rd<uint8_t>(lo + b), wr<uint8_t>(lo + b, ram0[b]);
    std::memcpy(ee_detail::g_spr, spr0.data(), 0x4000);
    c = in;
    s = vin;
    kPort[r](c);
    ++calls[r];
    std::string d;
    char b[200];
    for (int g = 0; g < 32; ++g)
        if (want.gpr[g].lo != c.gpr[g].lo || want.gpr[g].hi != c.gpr[g].hi) {
            std::snprintf(b, sizeof b, " r%d %016llx%016llx/%016llx%016llx", g, static_cast<unsigned long long>(want.gpr[g].hi),
                          static_cast<unsigned long long>(want.gpr[g].lo), static_cast<unsigned long long>(c.gpr[g].hi),
                          static_cast<unsigned long long>(c.gpr[g].lo));
            d += b;
        }
    if (std::memcmp(want.fpr, c.fpr, sizeof c.fpr) != 0) d += " fpr";
    for (int v = 0; v < 32; ++v)
        for (int l = 0; l < 4; ++l)
            if (vwant.vf[v].u[l] != s.vf[v].u[l]) {
                std::snprintf(b, sizeof b, " vf%d.%d %08x/%08x", v, l, vwant.vf[v].u[l], s.vf[v].u[l]);
                d += b;
            }
    for (int l = 0; l < 4; ++l)
        if (vwant.acc.u[l] != s.acc.u[l]) {
            std::snprintf(b, sizeof b, " acc.%d %08x/%08x", l, vwant.acc.u[l], s.acc.u[l]);
            d += b;
        }
    if (std::memcmp(vwant.vi.data(), s.vi.data(), sizeof s.vi) != 0) d += " vi";
    if (std::memcmp(&vwant.q, &s.q, sizeof s.q) != 0) d += " q";
    if (vwant.clipflag != s.clipflag) d += " clip";
    for (uint32_t k = 0; k < len; ++k)
        if (ram1[k] != rd<uint8_t>(lo + k)) {
            std::snprintf(b, sizeof b, " ram %08x", lo + k);
            d += b;
            break;
        }
    for (uint32_t k = 0; k < 0x4000; ++k)
        if (spr1[k] != ee_detail::g_spr[k]) {
            std::snprintf(b, sizeof b, " spr +%04x %02x/%02x", k, spr1[k], ee_detail::g_spr[k]);
            d += b;
            break;
        }
    if (!d.empty() && bad[r]++ < 20) std::fprintf(stderr, "[draw-vu0] %s (%s) differs:%s\n", kName[r], rc::overlay_name(), d.c_str());
    if ((calls[r] & (calls[r] - 1)) == 0 && calls[r] >= 256)
        std::fprintf(stderr, "[draw-vu0] %s: %ld calls, %ld different (flags apart: mac %x/%x status %x/%x)\n", kName[r], calls[r],
                     bad[r], vwant.macflag, s.macflag, vwant.statusflag, s.statusflag);
    // (the generated copy's flags: the next code sees what the original leaves)
    s.macflag = vwant.macflag;
    s.statusflag = vwant.statusflag;
}

template <int R>
void entry(Ctx& c) {
    if (check_wanted()) check(R, c);
    else kPort[R](c);
}
const rc::Fn kEntry[kRoutines] = {entry<kSkyProject>, entry<kSkyCull>, entry<kShadowProject>, entry<kShadowClip>};
const rc::Ret kRet[kRoutines] = {rc::Ret::Int, rc::Ret::None, rc::Ret::None, rc::Ret::None};

}  // namespace

void draw_vu0_register() {
    const std::string gen = std::string(",") + (std::getenv("RAC2_GENERATED") != nullptr ? std::getenv("RAC2_GENERATED") : "") + ",";
    for (int r = 0; r < kRoutines; ++r) {
        if (gen.find(std::string(",") + kName[r] + ",") != std::string::npos || gen.find(",draw_vu0,") != std::string::npos) {
            std::fprintf(stderr, "[port] %s: the generated copies (RAC2_GENERATED)\n", kName[r]);
            continue;
        }
        std::vector<rc::Site> sites;
        for (const Sites& s : kSites) sites.push_back({s.image, s.at[static_cast<size_t>(r)]});
        rc::register_port_copies(sites, kEntry[r], kName[r], kRet[r]);
    }
}

}  // namespace rac2::game
