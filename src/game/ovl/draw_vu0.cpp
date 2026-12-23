// The drawing's hand-written VU0 leaf routines the game thread spends most in outside the world's and the mobys' passes
// (docs/native-update.md, "Fifth round", "Sixth round"), rewritten as C++ on four lanes:
//   sky_project    (L1 0x353a5c) a sky shell's vertices to the screen: the shell's rotation times the sky's projection, each
//                  vertex divided by w, scaled and offset, to 1/16 of a pixel; its clip code (x, y, -z) and colour byte
//   sky_cull       (L1 0x353f90) a sky shell's clusters: each one's bounding sphere against the view's sides (a flag a cluster)
//   shadow_project (L1 0x34fc90) the mobys' shadow volumes' vertices (pairs: a vertex and its far end) to the screen, clipped
//                  or not, then each pair's facing and the GS's fixed-point form (moby_shadows' strips, L1 0x34f7b8's loop)
//   shadow_clip    (L1 0x3507b0) the shadow volumes' edges clipped against two planes (the near ends to the first, the far
//                  ends to the second)
//   effect_quad    (L1 0x2e02d8, sixth round) an effect's quad to a GS packet (its integer and MMI ops the generated code's)
//   shadow_strip   (L1 0x350160, sixth round) a moby's capsule shadow's outline (VU0's micro routines and acos as they are)
//   wad_unpack     (L1 0x303f80, seventh round) the game's LZ unpacker ("WAD", the packed size, the stream): the packed bytes
//                  brought into the scratchpad's two 8 KiB halves by toSPR DMA (the same register writes), unpacked into RAM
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
// (effect_quad: the integer ops as the generated code's)
using rc::I_PCPYLD;
using rc::I_PCPYUD;
using rc::I_LUI;
using rc::I_ORI;
using rc::I_ANDI;
using rc::I_AND;
using rc::I_SRL;
using rc::I_ADDI;
using rc::I_PEXEW;
using rc::I_SRA;
using rc::I_PMINW;
using rc::I_PMAXW;
using rc::I_SLL;
using rc::I_LW;
using rc::I_OR;
using rc::I_SQ;
using rc::I_SW;
using rc::I_ADD;
using rc::I_DSLL32;
using rc::I_LD;
using rc::I_PPACH;
using rc::I_PSRAW;
using rc::I_DSRA32;
using rc::I_SB;
using rc::I_SD;
using rc::I_PEXTLW;
using rc::I_PEXTUW;
using rc::I_LQ;
using rc::I_LQC2;
using rc::I_SQC2;
using rc::B_GEZ;
using rc::B_NE;
using rc::B_EQ;
using rc::setw;
using rc::I_ADDIU;
using rc::I_MTC1;
using rc::I_MFC1;
using rc::I_CVT_S_W;
using rc::I_DIV_S;
using rc::I_DADDU;

enum Routine { kSkyProject, kSkyCull, kShadowProject, kShadowClip, kEffectQuad, kShadowStrip, kWadUnpack, kRoutines };
const char* const kName[kRoutines] = {"sky_project", "sky_cull", "shadow_project", "shadow_clip", "effect_quad",
                                         "shadow_strip", "wad_unpack"};

// each image's copies, in Routine's order (the generated bodies compared with level01's, their addresses masked)
struct Sites {
    const char* image;
    std::array<uint32_t, kRoutines> at;
};
const Sites kSites[] = {
#include "game/ovl/draw_vu0_sites.inc"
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

long g_effect_quad_clipped = 0;  // (RAC2_DRAW_VU0_CHECK's report: the calls through the clipper)

// orig: L1:0x002e02d8
// effect_quad(corners a0, matrix a1 or 0): an effect's quad (four corners at a0, then its texture words, colours and UVs at
// +0x40 .. +0x88) to a GS packet. The corners (turned by a1 when there is one) less the camera's position (0x1b9380's +0x140)
// times the view's scale (gp's quad, z), into the view (the block's +0x40 rows), times the screen's half extent (0x1bd9c0's
// +0x180, x and y by gp's quad's y): off the screen (an AND of the clip codes, w < 0 widening a vertex's x and y flags) or past
// the far plane, nothing; clipped by the screen's sides (any of the four corners' codes), the clipper 0x2e095c (its two
// triangles); else a packet at gp's +0x3cd8 pointer (0x2e091c's tag, 12 quadwords): the GS tags, each corner divided by w
// (VFTOI4), its UV times 1 / w, its fog byte (1 / w's ftoi), the depth's sort key into s3.
// The caller's s0 .. s3 and ra are kept in the registers' upper halves (PCPYLD / PCPYUD) as the original does: the integer
// ops are the generated code's own (rc_ops.h), only VU0's registers are locals.
void effect_quad(Ctx& c) {
    const uint32_t F = site(kEffectQuad);
    VUState& s = rc::vu0_sync();
    const uint32_t cam = lui_addiu(F + 0xc), scr = lui_addiu(F + 0x1c);
    auto imm = [](uint32_t at) { return static_cast<int32_t>(static_cast<int16_t>(rd<uint32_t>(at) & 0xffffu)); };
    const int32_t gp_view = imm(F + 0x2c), gp_div = imm(F + 0x298), gp_packet = imm(F + 0x644 + 0x8);
    const I4 vf0 = ldv(s.vf[0]), w1 = bc<3>(vf0);
    const uint32_t a0 = c.r32(4), gp = c.r32(28);
    I4 vf10 = ldq(a0), vf11 = ldq(a0 + 0x10), vf12 = ldq(a0 + 0x20), vf13 = ldq(a0 + 0x30);
    I_PCPYLD(c, 16, 16, 0);
    setw(c, 24, cam);
    setw(c, 16, scr);
    const I4 vf25 = ldq(cam + 0x140), vf30 = ldq(gp + static_cast<uint32_t>(gp_view));
    I4 acc = ldv(s.acc);
    if (c.gpr[5].lo != 0) {
        const uint32_t a1 = c.r32(5);
        const I4 m0 = ldq(a1), m1 = ldq(a1 + 0x10), m2 = ldq(a1 + 0x20), m3 = ldq(a1 + 0x30);
        vf10 = rows4(acc, m0, m1, m2, m3, vf10, bc<3>(vf10));
        vf11 = rows4(acc, m0, m1, m2, m3, vf11, bc<3>(vf11));
        vf12 = rows4(acc, m0, m1, m2, m3, vf12, bc<3>(vf12));
        vf13 = rows4(acc, m0, m1, m2, m3, vf13, bc<3>(vf13));
    }
    vf10 = lanes<7>(vf10, sub(vf10, vf25));
    vf11 = lanes<7>(vf11, sub(vf11, vf25));
    vf12 = lanes<7>(vf12, sub(vf12, vf25));
    vf13 = lanes<7>(vf13, sub(vf13, vf25));
    vf10 = lanes<7>(vf10, mul(vf10, bc<2>(vf30)));
    vf11 = lanes<7>(vf11, mul(vf11, bc<2>(vf30)));
    vf12 = lanes<7>(vf12, mul(vf12, bc<2>(vf30)));
    vf13 = lanes<7>(vf13, mul(vf13, bc<2>(vf30)));
    I4 vf1 = ldq(cam + 0x40);
    const I4 vf2 = ldq(cam + 0x50), vf3 = ldq(cam + 0x60), vf4 = ldq(cam + 0x70);
    I_PCPYLD(c, 17, 17, 0);
    I_PCPYLD(c, 18, 18, 4);
    I_PCPYLD(c, 19, 19, 0);
    I_PCPYLD(c, 23, 31, 23);
    const I4 vf26 = ldq(scr + 0x180);
    vf13 = rows4(acc, vf1, vf2, vf3, vf4, vf13, w1);
    const I4 vf19 = lanes<3>(vf26, mul(vf26, bc<1>(vf30)));
    vf12 = rows4(acc, vf1, vf2, vf3, vf4, vf12, w1);
    vf11 = rows4(acc, vf1, vf2, vf3, vf4, vf11, w1);
    vf10 = rows4(acc, vf1, vf2, vf3, vf4, vf10, w1);
    I4 vf14 = mul(vf10, vf19), vf15 = mul(vf11, vf19), vf16 = mul(vf12, vf19), vf17 = mul(vf13, vf19);
    clip(s, vf17);
    clip(s, vf16);
    clip(s, vf15);
    clip(s, vf14);
    I4 vf27 = ldv(s.vf[27]), vf28 = ldv(s.vf[28]), vf31 = ldv(s.vf[31]);
    auto flush = [&] {
        stv(s.vf[1], vf1);
        stv(s.vf[2], vf2);
        stv(s.vf[3], vf3);
        stv(s.vf[4], vf4);
        stv(s.vf[10], vf10);
        stv(s.vf[11], vf11);
        stv(s.vf[12], vf12);
        stv(s.vf[13], vf13);
        stv(s.vf[14], vf14);
        stv(s.vf[15], vf15);
        stv(s.vf[16], vf16);
        stv(s.vf[17], vf17);
        stv(s.vf[19], vf19);
        stv(s.vf[25], vf25);
        stv(s.vf[26], vf26);
        stv(s.vf[27], vf27);
        stv(s.vf[28], vf28);
        stv(s.vf[30], vf30);
        stv(s.vf[31], vf31);
        stv(s.acc, acc);
    };
    bool br = false;
    c.gpr[8] = q128(vf14);
    I_LUI(c, 14, 0x41u);
    c.gpr[9] = q128(vf15);
    I_ORI(c, 14, 14, 0x410u);
    c.gpr[10] = q128(vf16);
    I_PCPYUD(c, 8, 8, 0);
    c.gpr[11] = q128(vf17);
    I_PCPYUD(c, 9, 9, 0);
    c.gpr[25] = u128{s.clipflag, 0};  // (CFC2 t9, the clip flag)
    I_PCPYUD(c, 10, 10, 0);
    // the four corners' clip codes ANDed (w < 0: x's and y's flags both set where neither is)
    br = B_GEZ(c, 8);
    I_PCPYUD(c, 11, 11, 0);
    if (br) goto L_0460;
    I_ORI(c, 12, 25, 0x3u);
    I_ORI(c, 13, 25, 0xcu);
    br = B_NE(c, 12, 0);
    if (br) goto L_0450;
    I_ORI(c, 25, 25, 0x3u);
L_0450:
    br = B_NE(c, 13, 0);
    if (br) goto L_0460;
    I_ORI(c, 25, 25, 0xcu);
L_0460:
    I_AND(c, 14, 14, 25);
    I_ANDI(c, 15, 25, 0x3fu);
    br = B_NE(c, 14, 0);
    I_SRL(c, 25, 25, 6);
    if (br) goto L_reject;
    br = B_EQ(c, 15, 0);
    I_ANDI(c, 12, 25, 0x3u);
    if (br) goto L_draw;
    for (int k = 9; k <= 11; ++k) {  // the other three corners (t1, t2, t3)
        br = B_GEZ(c, k);
        if (!br) {
            br = B_NE(c, 12, 0);
            I_ANDI(c, 13, 25, 0xcu);
            if (!br) I_ORI(c, 25, 25, 0x3u);
            br = B_NE(c, 13, 0);
            if (!br) I_ORI(c, 25, 25, 0xcu);
        }
        I_AND(c, 15, 15, 25);
        if (k == 11) {
            if (B_EQ(c, 15, 0)) goto L_draw;
            break;
        }
        I_SRL(c, 25, 25, 6);
        br = B_EQ(c, 15, 0);
        I_ANDI(c, 12, 25, 0x3u);
        if (br) goto L_draw;
    }
L_reject:
    flush();
    I_PCPYUD(c, 16, 16, 0);
    I_PCPYUD(c, 31, 23, 0);
    I_PCPYUD(c, 17, 17, 0);
    I_PCPYUD(c, 18, 18, 0);
    I_PCPYUD(c, 19, 19, 0);
    return;
L_draw : {
    vf14 = mul(vf10, vf26);
    acc = lanes<4>(acc, add(vf14, bc<2>(vf15)));
    acc = lanes<4>(acc, madd(acc, vf16, w1));
    vf1 = lanes<4>(vf1, madd(acc, vf17, w1));
    vf15 = mul(vf11, vf26);
    vf16 = mul(vf12, vf26);
    vf17 = mul(vf13, vf26);
    vf1 = ftoi0(vf1);
    clip(s, vf14);
    clip(s, vf15);
    clip(s, vf16);
    clip(s, vf17);
    c.gpr[8] = q128(vf1);
    I_ORI(c, 9, 0, 0x3ffu);
    vf31 = ldq(gp + static_cast<uint32_t>(gp_div));
    I_ADDI(c, 4, 0, 12);
    I_PEXEW(c, 8, 0, 8);
    vf27 = ldq(scr + 0x190);
    I_SRA(c, 8, 8, 5);
    vun::vdiv(s, lane<0>(vf31), lane<3>(vf10));
    c.gpr[2] = u128{s.clipflag, 0};  // (CFC2 v0)
    I_PMINW(c, 8, 8, 9);
    vf28 = ldq(scr + 0x1a0);
    I_PMAXW(c, 8, 8, 0);
    br = B_NE(c, 2, 0);
    I_SLL(c, 19, 8, 1);
    if (br) goto L_clipped;
    setw(c, 31, F + 0x2d0);  // (JAL 0x2e091c: the packet's tag, inline)
    vf14 = ldq(c.r32(18) + 0x50);
    I_SLL(c, 25, 4, 4);
    I_LW(c, 1, 28, gp_packet);
    I_LUI(c, 8, 0x1000u);
    I_ADDI(c, 25, 25, 16);
    I_OR(c, 8, 8, 4);
    I_SQ(c, 0, 1, 0);
    I_LUI(c, 9, 0x4000u);
    I_SW(c, 8, 1, 0);
    I_OR(c, 8, 8, 9);
    I_SW(c, 8, 1, 12);
    I_ADD(c, 10, 1, 25);
    I_ADDI(c, 1, 1, 16);
    I_SW(c, 10, 28, gp_packet);
    I_LUI(c, 8, 0x2000u);
    I_ORI(c, 9, 0, 0xeeu);
    I_DSLL32(c, 8, 8, 0);
    I_LD(c, 10, 18, 128);
    I_ORI(c, 8, 8, 0x1u);
    I_ORI(c, 11, 0, 0x14u);
    acc = mul(vf28, w1);
    I4 q = vq(s);
    vf10 = madd(acc, vf10, q);
    vf14 = lanes<3>(vf14, mul(vf14, q));
    vf1 = lanes<8>(vf1, mul(vf0, q));
    I_PCPYUD(c, 16, 16, 0);
    vf10 = ftoi4(vf10);
    I_PCPYLD(c, 12, 9, 8);
    I_PCPYLD(c, 13, 11, 10);
    vun::vdiv(s, lane<0>(vf31), lane<3>(vf11));
    // a corner's XYZ (x, y as halfwords, then z) and its fog byte (w: 1 / w's ftoi, at most 0xff)
    auto corner = [&](I4 v, int at) {
        c.gpr[9] = q128(v);
        I_PPACH(c, 10, 9, 9);
        I_PCPYUD(c, 9, 9, 0);
        I_PSRAW(c, 9, 9, 4);
        I_SW(c, 10, 1, at);
        I_SW(c, 9, 1, at + 4);
        I_DSRA32(c, 9, 9, 0);
        I_ADDI(c, 11, 0, 255);
        I_PMINW(c, 9, 9, 11);
        I_PMAXW(c, 9, 9, 0);
        I_SB(c, 9, 1, at + 7);
    };
    c.gpr[8] = q128(vf14);
    I_SD(c, 8, 1, 88);
    {  // (the first corner's PPACH .. SB interleaved with the tags' stores, as the original orders them)
        c.gpr[9] = q128(vf10);
        I_PPACH(c, 10, 9, 9);
        I_SQ(c, 12, 1, 0);
        I_PCPYUD(c, 9, 9, 0);
        I_SQ(c, 13, 1, 16);
        I_PSRAW(c, 9, 9, 4);
        I_SW(c, 10, 1, 104);
        I_SW(c, 9, 1, 108);
        I_DSRA32(c, 9, 9, 0);
        I_ADDI(c, 11, 0, 255);
        I_PMINW(c, 9, 9, 11);
        I_PMAXW(c, 9, 9, 0);
        I_SB(c, 9, 1, 111);
    }
    I_LUI(c, 8, 0xf400u);
    I_LUI(c, 9, 0x412u);
    I_DSLL32(c, 8, 8, 0);
    I_ORI(c, 9, 9, 0x4124u);
    I_ORI(c, 8, 8, 0x8001u);
    I_LUI(c, 10, 0x1241u);
    I_ORI(c, 10, 10, 0x2068u);
    I_SD(c, 0, 1, 184);
    I_PEXTLW(c, 9, 9, 10);
    I_PCPYLD(c, 8, 9, 8);
    I_SQ(c, 8, 1, 48);
    vf1 = mr32(vf1);
    q = vq(s);
    vf11 = madd(acc, vf11, q);
    vf14 = lanes<12>(vf14, mul(vf14, q));
    vf1 = lanes<8>(vf1, mul(vf0, q));
    vun::vdiv(s, lane<0>(vf31), lane<3>(vf12));
    vf11 = ftoi4(vf11);
    c.gpr[8] = q128(vf14);
    I_SD(c, 8, 1, 112);
    corner(vf11, 128);
    c.gpr[9] = q128(vf14);
    I_SD(c, 9, 1, 88);
    I_PCPYUD(c, 9, 9, 9);
    I_SD(c, 9, 1, 112);
    vf15 = ldq(c.r32(18) + 0x60);
    vf1 = mr32(vf1);
    q = vq(s);
    vf12 = madd(acc, vf12, q);
    vf15 = lanes<3>(vf15, mul(vf15, q));
    vf1 = lanes<8>(vf1, mul(vf0, q));
    vun::vdiv(s, lane<0>(vf31), lane<3>(vf13));
    vf12 = ftoi4(vf12);
    c.gpr[8] = q128(vf14);
    I_SD(c, 8, 1, 136);
    corner(vf12, 152);
    I_LD(c, 8, 18, 136);
    I_ORI(c, 9, 0, 0x42u);
    I_LD(c, 10, 18, 112);
    I_ORI(c, 11, 0, 0x7cu);
    I_PCPYLD(c, 8, 9, 8);
    I_SD(c, 11, 1, 80);
    I_LD(c, 11, 18, 120);
    I_SQ(c, 8, 1, 32);
    I_PCPYLD(c, 10, 11, 10);
    I_SQ(c, 10, 1, 64);
    vf1 = mr32(vf1);
    q = vq(s);
    vf13 = madd(acc, vf13, q);
    vf15 = lanes<12>(vf15, mul(vf15, q));
    vf1 = lanes<8>(vf1, mul(vf0, q));
    vf13 = ftoi4(vf13);
    c.gpr[8] = q128(vf14);
    I_SD(c, 8, 1, 160);
    corner(vf13, 176);
    c.gpr[9] = q128(vf15);
    I_SD(c, 9, 1, 136);
    I_PCPYUD(c, 9, 9, 9);
    I_SD(c, 9, 1, 160);
    I_PCPYUD(c, 31, 23, 0);
    c.gpr[8] = q128(vf1);
    I_PCPYUD(c, 17, 17, 0);
    I_LQ(c, 9, 18, 64);
    I_PEXTLW(c, 10, 8, 9);
    I_SD(c, 10, 1, 96);
    I_PCPYUD(c, 10, 10, 10);
    I_SD(c, 10, 1, 120);
    I_PEXTUW(c, 10, 8, 9);
    I_SD(c, 10, 1, 144);
    I_PCPYUD(c, 10, 10, 10);
    I_SD(c, 10, 1, 168);
    I_PCPYUD(c, 18, 18, 0);
    I_PCPYUD(c, 19, 19, 0);
    flush();
    return;
}
L_clipped:
    // the clipper's two triangles (rare): VU0's registers back, the rest as the generated code (its calls the image's copies)
    ++g_effect_quad_clipped;
    flush();
    {
        const rc::Fn tag = rc::generated(rc::overlay_name(), F + 0x5c4), tri = rc::generated(rc::overlay_name(), F + 0x684);
        br = B_NE(c, 17, 0);
        I_LQC2(c, 29, 16, 432);
        if (!br) {
            setw(c, 31, F + 0x4f0);
            tag(c);
        }
        I_LQ(c, 11, 18, 64);
        I_LUI(c, 24, 0x7000u);
        I_LQ(c, 8, 18, 80);
        I_ORI(c, 24, 24, 0x1c40u);
        I_LD(c, 9, 18, 96);
        I_PEXTLW(c, 10, 0, 11);
        I_SQC2(c, 14, 24, 0);
        I_PEXTUW(c, 11, 0, 11);
        I_SQC2(c, 14, 24, 96);
        I_PCPYLD(c, 12, 10, 8);
        I_SQ(c, 12, 24, 16);
        I_ADDI(c, 25, 24, 288);
        I_SQ(c, 12, 24, 112);
        I_PCPYLD(c, 24, 25, 24);
        I_SQC2(c, 15, 24, 32);
        I_PCPYUD(c, 12, 8, 10);
        I_SQ(c, 12, 24, 48);
        stv(s.vf[23], mul(ldv(s.vf[14]), ldv(s.vf[29])));
        I_SQC2(c, 16, 24, 64);
        I_PCPYLD(c, 12, 11, 9);
        setw(c, 31, F + 0x548);
        I_SQ(c, 12, 24, 80);
        tri(c);
        I_LQ(c, 11, 18, 64);
        I_LQ(c, 8, 18, 80);
        I_LQ(c, 9, 18, 96);
        I_PEXTLW(c, 10, 0, 11);
        I_SQC2(c, 15, 24, 0);
        I_PEXTUW(c, 11, 0, 11);
        I_SQC2(c, 15, 24, 96);
        I_PCPYUD(c, 12, 8, 10);
        I_SQ(c, 12, 24, 16);
        I_SQ(c, 12, 24, 112);
        I_SQC2(c, 16, 24, 32);
        I_PCPYLD(c, 12, 11, 9);
        I_SQ(c, 12, 24, 48);
        stv(s.vf[23], mul(ldv(s.vf[15]), ldv(s.vf[29])));
        I_SQC2(c, 17, 24, 64);
        I_PCPYUD(c, 12, 9, 11);
        setw(c, 31, F + 0x590);
        I_SQ(c, 12, 24, 80);
        tri(c);
        br = B_EQ(c, 17, 0);
        I_PCPYUD(c, 16, 16, 0);
        if (!br) {
            setw(c, 31, F + 0x5a0);
            tag(c);
        }
        I_PCPYUD(c, 31, 23, 0);
        I_PCPYUD(c, 17, 17, 0);
        I_PCPYUD(c, 18, 18, 0);
        I_PCPYUD(c, 19, 19, 0);
    }
}

// QMTC2: a GPR's 128 bits as a VU0 register
inline I4 g128(const u128& g) { return _mm_set_epi64x(static_cast<long long>(g.hi), static_cast<long long>(g.lo)); }

// orig: L1:0x00350160
// shadow_strip(record a0): a moby's capsule shadow (its two ends at +0x10, +0x20, their radii in w; the half-circle steps at +4,
// +8) as a closed outline into the scratchpad from 0x70000000: each point and its far end (0x1b2a90's offset added), pairs of
// quadwords; the count to 0x1b2aa0. The axis (the ends' difference) crossed with the light (0x1b2a70) gives the side; each end's
// half circle turned about the light by its angle steps: sine and cosine by VU0's micro routines 0x192 / 0x190, the angle from
// the ends' radii by acos (0x2e3a78) unless the ends are the same size; an end inside the other (the axis shorter than their
// difference: the MAC flag's sign of x) gives one circle from the far one (0x350694). The integer and FPU ops are the generated
// code's; the micro routines and acos run on VU0's registers as the original leaves them (the locals written back first).
void shadow_strip(Ctx& c) {
    const uint32_t F = site(kShadowStrip);
    VUState& s = rc::vu0_sync();
    const uint32_t far_add = lui_addiu(F + 0x10), light = lui_addiu(F + 0x24), unit = lui_addiu(F + 0x5ec), count = lui_addiu(F + 0x640);
    const rc::Fn acos = rc::lookup((rd<uint32_t>(F + 0xe0) & 0x3ffffffu) << 2);
    const I4 vf0 = ldv(s.vf[0]), w1 = bc<3>(vf0);
    I4 vf1 = ldv(s.vf[1]), vf2 = ldv(s.vf[2]), vf3 = ldv(s.vf[3]), vf5 = ldv(s.vf[5]);
    I4 vf16 = ldv(s.vf[16]), vf17 = ldv(s.vf[17]), vf18 = ldv(s.vf[18]), vf19 = ldv(s.vf[19]), vf20 = ldv(s.vf[20]),
       vf21 = ldv(s.vf[21]), vf22 = ldv(s.vf[22]), vf23 = ldv(s.vf[23]), vf24 = ldv(s.vf[24]), vf26 = ldv(s.vf[26]),
       vf29 = ldv(s.vf[29]), vf31 = ldv(s.vf[31]), acc = ldv(s.acc);
    auto out = [&](I4 vf25, I4 vf27, I4 vf28, I4 vf30) {
        stv(s.vf[1], vf1);
        stv(s.vf[2], vf2);
        stv(s.vf[3], vf3);
        stv(s.vf[5], vf5);
        stv(s.vf[16], vf16);
        stv(s.vf[17], vf17);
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
    };
    auto in = [&](I4& vf25, I4& vf27, I4& vf28, I4& vf30) {
        vf1 = ldv(s.vf[1]);
        vf2 = ldv(s.vf[2]);
        vf3 = ldv(s.vf[3]);
        vf5 = ldv(s.vf[5]);
        vf16 = ldv(s.vf[16]);
        vf17 = ldv(s.vf[17]);
        vf18 = ldv(s.vf[18]);
        vf19 = ldv(s.vf[19]);
        vf20 = ldv(s.vf[20]);
        vf21 = ldv(s.vf[21]);
        vf22 = ldv(s.vf[22]);
        vf23 = ldv(s.vf[23]);
        vf24 = ldv(s.vf[24]);
        vf25 = ldv(s.vf[25]);
        vf26 = ldv(s.vf[26]);
        vf27 = ldv(s.vf[27]);
        vf28 = ldv(s.vf[28]);
        vf29 = ldv(s.vf[29]);
        vf30 = ldv(s.vf[30]);
        vf31 = ldv(s.vf[31]);
        acc = ldv(s.acc);
    };
    I_LW(c, 12, 4, 4);
    I_LW(c, 13, 4, 8);
    const uint32_t a0 = c.r32(4);
    I4 vf27 = ldq(a0 + 0x10), vf25 = ldq(a0 + 0x20);
    setw(c, 1, far_add);
    I4 vf28 = ldq(far_add);
    I_LUI(c, 10, 0x7000u);
    I_ADDIU(c, 11, 0, 0);
    setw(c, 1, light);
    I4 vf30 = ldq(light);
    vf1 = lanes<7>(vf1, sub(vf25, vf27));
    acc = lanes<7>(acc, mul(_mm_shuffle_epi32(vf1, 0xc9), _mm_shuffle_epi32(vf30, 0xd2)));
    vf24 = lanes<7>(vf24, msub(acc, _mm_shuffle_epi32(vf30, 0xc9), _mm_shuffle_epi32(vf1, 0xd2)));
    vf30 = lanes<7>(vf30, sub(vf0, vf30));
    vf20 = lanes<7>(vf20, add(vf0, w1));
    vf1 = lanes<7>(vf1, mul(vf24, vf24));
    acc = lanes<1>(acc, add(vf1, bc<1>(vf1)));
    vf21 = lanes<1>(vf21, madd(acc, vf20, bc<2>(vf1)));
    vun::vsqrt(s, lane<0>(vf21));
    vf21 = lanes<1>(vf21, add(vf0, vq(s)));
    vf1 = lanes<1>(vf1, add(vf21, bc<3>(vf25)));
    // (the two tests read the MAC flag of the op before them: those two ops keep it)
    {
        using namespace vun;
        vf1 = lanes<1>(vf1, fin_flags<1>(s, vsub(cop4(vf1), cop4(bc<3>(vf27)))));
    }
    c.gpr[1] = u128{s.macflag, 0};  // (CFC2 at, vc1)
    I_ANDI(c, 1, 1, 0x80u);
    // a circle and its steps' rotation about the light (vf30): sine and cosine of v0's angle by the micro routines
    auto turn = [&] {
        out(vf25, vf27, vf28, vf30);
        rc::vcallms(c, 0x192u);
        rc::vu0_xfer(true);  // (QMFC2.I: the routine run to its end)
        in(vf25, vf27, vf28, vf30);
        c.gpr[1] = q128(vf1);
        vf31 = lanes<1>(vf31, add(vf0, vf1));
        vf1 = g128(c.gpr[2]);
        out(vf25, vf27, vf28, vf30);
        rc::vcallms(c, 0x190u);
        rc::vu0_xfer(true);
        in(vf25, vf27, vf28, vf30);
        c.gpr[1] = q128(vf1);
        vf31 = lanes<2>(vf31, add(vf0, bc<0>(vf1)));
        vf31 = lanes<8>(vf31, sub(vf0, bc<1>(vf31)));
        // the axis-angle matrix: rows vf1, vf2, vf3 (each lane's ops as the original's, lane by lane)
        vf29 = lanes<7>(vf29, mul(vf30, bc<0>(vf31)));
        const I4 cos_y = bc<1>(vf31), omc = bc<3>(vf31);
        I4 r = mul(mul(vf30, bc<0>(vf30)), omc);
        vf1 = lanes<1>(vf1, add(r, cos_y));
        vf1 = lanes<2>(vf1, sub(r, bc<2>(vf29)));
        vf1 = lanes<4>(vf1, add(r, bc<1>(vf29)));
        r = mul(mul(vf30, bc<1>(vf30)), omc);
        vf2 = lanes<1>(vf2, add(r, bc<2>(vf29)));
        vf2 = lanes<2>(vf2, add(r, cos_y));
        vf2 = lanes<4>(vf2, sub(r, bc<0>(vf29)));
        r = mul(mul(vf30, bc<2>(vf30)), omc);
        vf3 = lanes<1>(vf3, sub(r, bc<1>(vf29)));
        vf3 = lanes<2>(vf3, add(r, bc<0>(vf29)));
        vf3 = lanes<4>(vf3, add(r, cos_y));
    };
    // v0 = f1 / steps (FPU), then its turn
    auto per_step = [&](int steps) {
        I_MTC1(c, steps, 2);
        I_CVT_S_W(c, 2, 2, 0);
    };
    auto rotate = [&](I4 v) {  // ACC = rows * v (x, y), then + row 3 * v.z: vf26's xyz
        acc = lanes<7>(acc, mul(vf1, bc<0>(v)));
        acc = lanes<7>(acc, madd(acc, vf2, bc<1>(v)));
        vf26 = lanes<7>(vf26, madd(acc, vf3, bc<2>(v)));
    };
    auto close = [&] {  // the outline's first pair again, the count
        setw(c, 1, 0x70000000u);
        vf5 = ldq(0x70000000u);
        stq(c.r32(10), vf5);
        vf5 = ldq(0x70000010u);
        stq(c.r32(10) + 0x10, vf5);
        I_ADDIU(c, 11, 11, 1);
        out(vf25, vf27, vf28, vf30);
        setw(c, 1, count);
        I_SW(c, 11, 1, 0);
    };
    if (B_NE(c, 1, 0)) {
        // (0x350694) one end inside the other: the far end's circle
        if (!B_EQ(c, 12, 0)) {
            per_step(12);
            I_LUI(c, 1, 0x40c8u);
            I_ORI(c, 1, 1, 0xf5c3u);
            I_MTC1(c, 1, 1);
            I_DIV_S(c, 0, 1, 2);
            I_MFC1(c, 2, 0);
            vf1 = g128(c.gpr[2]);
            turn();
            setw(c, 1, unit);
            vf26 = ldq(unit);
            vf26 = lanes<7>(vf26, mul(vf26, bc<3>(vf27)));
            do {
                rotate(vf26);
                vf5 = lanes<7>(vf5, add(vf26, vf27));
                stq(c.r32(10), vf5);
                vf5 = lanes<7>(vf5, add(vf5, vf28));
                stq(c.r32(10) + 0x10, vf5);
                I_ADDIU(c, 10, 10, 0x20);
                I_ADDI(c, 12, 12, -1);
                I_ADDIU(c, 11, 11, 1);
            } while (!B_EQ(c, 12, 0));
        }
        return close();
    }
    {
        using namespace vun;
        vf1 = lanes<8>(vf1, fin_flags<8>(s, vsub(cop4(vf27), cop4(vf25))));
    }
    c.gpr[1] = u128{s.macflag, 0};
    I_ANDI(c, 1, 1, 0x1u);
    bool acos_path = false;
    if (B_NE(c, 1, 0)) {
        // the ends the same size: the half circles' angle a right one
        I_LUI(c, 1, 0x3fc8u);
        I_ORI(c, 1, 1, 0xf5c3u);
        vf16 = g128(c.gpr[1]);
    } else {
        vf1 = lanes<1>(vf1, mul(vf21, bc<3>(vf25)));
        vf1 = lanes<8>(vf1, sub(vf27, vf25));
        vun::vdiv(s, lane<0>(vf1), lane<3>(vf1));
        vf1 = lanes<8>(vf1, mul(vf0, vq(s)));
        vun::vdiv(s, lane<3>(vf25), lane<3>(vf1));
        vf1 = lanes<1>(vf1, add(vf0, vq(s)));
        c.gpr[1] = q128(vf1);
        I_MTC1(c, 1, 12);
        I_DADDU(c, 24, 31, 0);
        setw(c, 31, F + 0xe8);
        out(vf25, vf27, vf28, vf30);
        acos(c);
        in(vf25, vf27, vf28, vf30);
        I_DADDU(c, 31, 24, 0);
        I_MFC1(c, 1, 0);
        vf1 = g128(c.gpr[1]);
        I_LUI(c, 1, 0x3fc8u);
        I_ORI(c, 1, 1, 0xf5c3u);
        vf2 = g128(c.gpr[1]);
        vf16 = lanes<1>(vf16, sub(vf2, vf1));
        acos_path = true;
    }
    I_LUI(c, 1, 0x4048u);
    I_ORI(c, 1, 1, 0xf5c3u);
    vf2 = g128(c.gpr[1]);
    vf1 = lanes<1>(vf1, sub(vf2, vf16));
    vf17 = lanes<1>(vf17, add(vf1, vf1));
    vf18 = lanes<1>(vf18, add(vf16, vf17));
    vf19 = lanes<1>(vf19, add(vf16, vf16));
    if (acos_path) I_LUI(c, 1, 0x3fc8u);  // (B 0x3502ac's delay slot; the other way in has none)
    // (0x3502ac) the side, unit length, at each end's radius
    vf2 = lanes<7>(vf2, mul(vf24, vf24));
    acc = lanes<1>(acc, add(vf2, bc<1>(vf2)));
    vf2 = lanes<1>(vf2, madd(acc, vf20, bc<2>(vf2)));
    vun::vrsqrt(s, lane<3>(vf0), lane<0>(vf2));
    vf24 = lanes<7>(vf24, mul(vf24, vq(s)));
    vf22 = lanes<7>(vf22, mul(vf24, bc<3>(vf27)));
    vf23 = lanes<7>(vf23, mul(vf24, bc<3>(vf25)));
    // an end's half circle: its first point turned by `start`, then `steps` steps of `arc` / steps (an end of 0 steps: the
    // side's two points)
    auto half = [&](int steps, I4 end, I4 side, bool near) {
        if (B_EQ(c, steps, 0)) {
            I4 p = near ? sub(end, side) : add(end, side);
            vf1 = lanes<7>(vf1, p);
            stq(c.r32(10), vf1);
            vf1 = lanes<7>(vf1, add(vf1, vf28));
            stq(c.r32(10) + 0x10, vf1);
            p = near ? add(end, side) : sub(end, side);
            vf1 = lanes<7>(vf1, p);
            stq(c.r32(10) + 0x20, vf1);
            vf1 = lanes<7>(vf1, add(vf1, vf28));
            stq(c.r32(10) + 0x30, vf1);
            I_ADDIU(c, 10, 10, 0x40);
            I_ADDIU(c, 11, 11, 2);
            return;
        }
        I_LUI(c, 1, 0x3fc8u);
        I_ORI(c, 1, 1, 0xf5c3u);
        vf1 = g128(c.gpr[1]);
        if (near) {
            vf1 = lanes<1>(vf1, add(vf1, vf16));
        } else {
            vf1 = lanes<1>(vf1, add(vf1, vf18));
            I_LUI(c, 1, 0x40c8u);
            I_ORI(c, 1, 1, 0xf5c3u);
            vf2 = g128(c.gpr[1]);
            vf1 = lanes<1>(vf1, sub(vf1, vf2));
        }
        c.gpr[2] = q128(vf1);
        turn();
        rotate(side);
        per_step(steps);
        c.gpr[1] = q128(near ? vf17 : vf19);
        I_MTC1(c, 1, 1);
        I_DIV_S(c, 0, 1, 2);
        I_MFC1(c, 2, 0);
        vf1 = g128(c.gpr[2]);
        turn();
        do {
            vf5 = lanes<7>(vf5, add(vf26, end));
            rotate(vf26);
            stq(c.r32(10), vf5);
            vf5 = lanes<7>(vf5, add(vf5, vf28));
            if (near) {
                I_ADDI(c, 12, 12, -1);
                I_ADDIU(c, 11, 11, 1);
            } else {
                I_ADDIU(c, 11, 11, 1);
                I_ADDI(c, 13, 13, -1);
            }
            stq(c.r32(10) + 0x10, vf5);
            I_ADDIU(c, 10, 10, 0x20);
        } while (!B_EQ(c, steps, 0));
    };
    half(12, vf27, vf22, true);
    half(13, vf25, vf23, false);
    close();
}

// wad_unpack: a0 the packed data ("WAD", then its packed size at +3, the stream from +0x10), a1 where it is unpacked; v0 the
// unpacked size. Its registers are locals (a GPR's low 64 bits: each op's result as the generated code's setw / setd make it,
// the upper halves untouched but ra's, which it keeps in its own upper half); the stream's bytes read from the scratchpad, the
// next 8 KiB brought in (0x304250: SADR, QWC, MADR, CHCR; 0x304270: CHCR polled) as the copy it reads is used up.
void wad_unpack(Ctx& c) {
    if (((rd<uint16_t>(c.r32(4)) ^ 0x4157u) & 0xffffu) != (rd<uint8_t>(c.r32(4) + 2) ^ 0x44u)) {  // (not one: the generated copy's error path)
        generated(kWadUnpack, c);
        return;
    }
    auto sx = [](uint32_t v) { return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(v))); };
    auto w = [](uint64_t v) { return static_cast<uint32_t>(v); };
    auto lbu = [&](uint64_t r, int32_t o) { return static_cast<uint64_t>(rd<uint8_t>(w(r) + static_cast<uint32_t>(o))); };
    auto sb = [&](uint64_t r, int32_t o, uint64_t v) { wr<uint8_t>(w(r) + static_cast<uint32_t>(o), static_cast<uint8_t>(v)); };
    I_PCPYLD(c, 31, 31, 0);
    (void)rc::vu0_xfer(false);
    const uint64_t a1 = c.gpr[5].lo;
    uint64_t v0, a2 = c.gpr[6].lo, a3, t0, t1, t2, t3, t4 = c.gpr[12].lo, t5, t6, t7;
    const uint64_t v1 = sx(0x10000000u) | 0xd400u;
    c.gpr[7].lo = rd<uint16_t>(c.r32(4)) ^ 0x4157u;
    rc::I_LDL(c, 7, 4, 3);
    rc::I_LDR(c, 7, 4, 3);
    a3 = c.gpr[7].lo;
    t5 = a1;
    t3 = sx(c.r32(4) + 16);
    t1 = sx(w(a3));
    t6 = 0;
    auto dma_start = [&] {  // (0x304250)
        wr<uint32_t>(w(v1) + 0x80, w(t6));
        a2 = 0x200;
        wr<uint32_t>(w(v1) + 0x20, w(a2));
        t6 ^= 0x2000u;
        wr<uint32_t>(w(v1) + 0x10, w(t3));
        a2 = 0x100;
        wr<uint32_t>(w(v1), w(a2));
    };
    auto dma_wait = [&] {  // (0x304270)
        do a2 = sx(rd<uint32_t>(w(v1))) & 0x100u;
        while (a2 != 0);
    };
    t7 = sx(0x70000000u);
    dma_start();
    t3 = sx(w(t3) + 0x2000u);
    dma_wait();
    t2 = sx(0x80000000u);
    dma_start();
    t3 = sx(w(t3) + 0x2000u);
    t1 = sx(w(t1) - 16u);
    a3 = 0x1fff;
    t0 = a3 < t1 ? 1 : 0;
    if (t0 == 0) t2 = sx(w(t7) + w(t1));
    v0 = sx(w(lbu(t7, 0)) - 17u);
    if (static_cast<int64_t>(v0) <= 0) goto L_4038;
    t7 = sx(w(t7) + 1);
    do {
        t0 = lbu(t7, 0);
        t7 = sx(w(t7) + 1);
        v0 = sx(w(v0) - 1);
        sb(t5, 0, t0);
        t5 = sx(w(t5) + 1);
    } while (static_cast<int64_t>(v0) > 0);
    goto L_40a8;
L_4038:
    a3 = t7 < t2 ? 1 : 0;
    v0 = lbu(t7, 0);
    t7 = sx(w(t7) + 1);
    if (a3 == 0) goto L_end;
    a3 = v0 < 16 ? 1 : 0;
    if (a3 == 0) goto L_40b8;
    {
        const bool br = v0 != 0;
        a3 = lbu(t7, 0);
        if (!br) {
            t7 = sx(w(t7) + 1);
            v0 = sx(w(a3) + 15);
        }
    }
    a2 = lbu(t7, 0);
    a3 = lbu(t7, 1);
    t0 = lbu(t7, 2);
    t7 = sx(w(t7) + 3);
    sb(t5, 0, a2);
    sb(t5, 1, a3);
    sb(t5, 2, t0);
    t5 = sx(w(t5) + 3);
    do {
        t0 = lbu(t7, 0);
        t7 = sx(w(t7) + 1);
        v0 = sx(w(v0) - 1);
        sb(t5, 0, t0);
        t5 = sx(w(t5) + 1);
    } while (static_cast<int64_t>(v0) > 0);
L_40a8:
    a3 = t7 < t2 ? 1 : 0;
    v0 = lbu(t7, 0);
    t7 = sx(w(t7) + 1);
    if (a3 == 0) goto L_end;
L_40b8:
    a3 = static_cast<int64_t>(v0) < 64 ? 1 : 0;
    if (a3 != 0) {
        a3 = static_cast<int64_t>(v0) < 32 ? 1 : 0;
        if (a3 == 0) goto L_4110;
        a3 = static_cast<int64_t>(v0) < 16 ? 1 : 0;
        if (a3 == 0) goto L_4150;
        // (below 0x10: a TEQ, nothing in the generated code; on as for 0x40 ..)
    } else {
        a3 = static_cast<int64_t>(v0) < 32 ? 1 : 0;
    }
    t0 = sx(w(v0) >> 2);
    t4 = sx(w(t5) - 1);
    t0 &= 7u;
    a2 = lbu(t7, 0);
    t4 = sx(w(t4) - w(t0));
    t7 = sx(w(t7) + 1);
    a2 = sx(w(a2) << 3);
    v0 = sx(w(v0) >> 5);
    t4 = sx(w(t4) - w(a2));
    v0 = sx(w(v0) - 1);
    goto L_41d8;
L_4110: {
    v0 &= 0x1fu;
    const bool br = v0 != 0;
    a3 = lbu(t7, 0);
    if (!br) {
        t7 = sx(w(t7) + 1);
        v0 = sx(w(a3) + 31);
    }
    a3 = lbu(t7, 0);
    t0 = lbu(t7, 1);
    t7 = sx(w(t7) + 2);
    t4 = sx(w(t5) - 1);
    a3 = sx(w(a3) >> 2);
    t0 = sx(w(t0) << 6);
    a3 = sx(w(a3) + w(t0));
    t4 = sx(w(t4) - w(a3));
    goto L_41d8;
}
L_4150: {
    a3 = v0 & 8u;
    t4 = t5;
    v0 &= 7u;
    a3 = sx(w(a3) << 11);
    const bool br = v0 != 0;
    t4 = sx(w(t4) - w(a3));
    if (!br) {
        v0 = lbu(t7, 0);
        t7 = sx(w(t7) + 1);
        v0 = sx(w(v0) + 7);
    }
    a3 = lbu(t7, 0);
    t0 = lbu(t7, 1);
    t7 = sx(w(t7) + 2);
    a3 = sx(w(a3) >> 2);
    t0 = sx(w(t0) << 6);
    a2 = 1;
    a3 = sx(w(a3) + w(t0));
    t4 = sx(w(t4) - w(a3));
    {
        const bool ne = t4 != t5;
        t4 = sx(w(t4) - 0x4000u);
        if (ne) goto L_41d8;
    }
    {
        const bool eq = v0 == a2;
        t4 = t5;
        if (eq) goto L_4210;
    }
    // (the end of the scratchpad's copy: the next 8 KiB)
    t7 = sx(0x70000000u);
    dma_wait();
    t1 = sx(w(t1) - 0x2000u);
    dma_start();
    t3 = sx(w(t3) + 0x2000u);
    t7 = sx(w(t7) + w(t6));
    a3 = 0x1fff;
    t0 = a3 < t1 ? 1 : 0;
    t2 = sx(0x80000000u);
    if (t0 == 0) t2 = sx(w(t7) + w(t1));
    goto L_4038;
}
L_41d8:
    a3 = lbu(t4, 0);
    t4 = sx(w(t4) + 2);
    sb(t5, 0, a3);
    a3 = lbu(t4, -1);
    sb(t5, 1, a3);
    t5 = sx(w(t5) + 2);
    do {
        t0 = lbu(t4, 0);
        t4 = sx(w(t4) + 1);
        v0 = sx(w(v0) - 1);
        sb(t5, 0, t0);
        t5 = sx(w(t5) + 1);
    } while (static_cast<int64_t>(v0) > 0);
L_4210:
    v0 = lbu(t7, -2) & 3u;
    a2 = lbu(t7, 0);
    a3 = lbu(t7, 1);
    t0 = lbu(t7, 2);
    if (v0 == 0) goto L_4038;
    sb(t5, 0, a2);
    sb(t5, 1, a3);
    sb(t5, 2, t0);
    t5 = sx(w(t5) + w(v0));
    t7 = sx(w(t7) + w(v0));
    goto L_40a8;
L_end:
    I_PCPYUD(c, 31, 31, 0);
    (void)rc::vu0_xfer(false);
    v0 = sx(w(t5) - w(a1));
    const uint64_t out[] = {v0, v1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7};
    const int reg[] = {2, 3, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    for (int k = 0; k < 12; ++k) c.gpr[reg[k]].lo = out[k];
}

const rc::Fn kPort[kRoutines] = {sky_project, sky_cull, shadow_project, shadow_clip, effect_quad, shadow_strip, wad_unpack};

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
    uint32_t lo = 0, len = 0, lo2 = 0, len2 = 0;
    if (r == kSkyProject) lo = c.r32(5), len = c.r32(6) * 16;
    if (r == kSkyCull) lo = c.r32(6), len = c.r32(5);
    if (r == kShadowProject) lo = lui_addiu(site(r) + 0x234), len = 8;
    if (r == kEffectQuad) {  // the packet at gp's pointer (the clipper's triangles too), and the pointer
        lo2 = c.r32(28) + static_cast<uint32_t>(static_cast<int16_t>(rd<uint32_t>(site(r) + 0x64c) & 0xffffu));
        len2 = 4;
        lo = rd<uint32_t>(lo2), len = 0x400;
    }
    if (r == kShadowStrip) lo = lui_addiu(site(r) + 0x640), len = 4;  // (the outline's count; its points the scratchpad's)
    if (r == kWadUnpack) lo = 0, len = 0x02000000u;  // (the whole RAM: where it unpacks to, its size only known after)
    std::vector<uint8_t> ram0(len + len2), ram1(len + len2), spr0(ee_detail::g_spr, ee_detail::g_spr + 0x4000), spr1;
    auto at = [&](uint32_t b) { return b < len ? lo + b : lo2 + (b - len); };
    const bool whole = r == kWadUnpack;
    if (whole) std::memcpy(ram0.data(), ee_detail::g_ram, len);
    else
        for (uint32_t b = 0; b < len + len2; ++b) ram0[b] = rd<uint8_t>(at(b));
    generated(r, c);
    const Ctx want = c;
    const VUState vwant = s;
    spr1.assign(ee_detail::g_spr, ee_detail::g_spr + 0x4000);
    if (whole) {
        std::memcpy(ram1.data(), ee_detail::g_ram, len);
        std::memcpy(ee_detail::g_ram, ram0.data(), len);
    } else {
        for (uint32_t b = 0; b < len + len2; ++b) ram1[b] = rd<uint8_t>(at(b)), wr<uint8_t>(at(b), ram0[b]);
    }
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
    for (uint32_t k = whole && std::memcmp(ram1.data(), ee_detail::g_ram, len) == 0 ? len : 0; k < len + len2; ++k)
        if (ram1[k] != rd<uint8_t>(at(k))) {
            std::snprintf(b, sizeof b, " ram %08x", at(k));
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
    if ((calls[r] & (calls[r] - 1)) == 0 && calls[r] >= (r == kWadUnpack ? 8 : 256))  // (wad_unpack: a few calls a vsync)
        std::fprintf(stderr, "[draw-vu0] %s: %ld calls, %ld different (flags apart: mac %x/%x status %x/%x)%s\n", kName[r], calls[r],
                     bad[r], vwant.macflag, s.macflag, vwant.statusflag, s.statusflag,
                     r == kEffectQuad ? (" clipped " + std::to_string(g_effect_quad_clipped)).c_str() : "");
    // (the generated copy's flags: the next code sees what the original leaves)
    s.macflag = vwant.macflag;
    s.statusflag = vwant.statusflag;
}

template <int R>
void entry(Ctx& c) {
    if (check_wanted()) check(R, c);
    else kPort[R](c);
}
const rc::Fn kEntry[kRoutines] = {entry<kSkyProject>, entry<kSkyCull>, entry<kShadowProject>, entry<kShadowClip>,
                                  entry<kEffectQuad>, entry<kShadowStrip>, entry<kWadUnpack>};
const rc::Ret kRet[kRoutines] = {rc::Ret::Int, rc::Ret::None, rc::Ret::None, rc::Ret::None, rc::Ret::None, rc::Ret::None, rc::Ret::Int};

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
