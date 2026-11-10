// The engine's small VU0 helpers (libvu0-style vector and matrix math: add, scale, length, dot, cross, matrix times vector or
// matrix, atan2), linked again into every level's overlay and the front end at other addresses: one port each
// (tools/recomp/overrides.txt `same`, level 1's copy named), as straight C++ on four lanes.
//
// Each leaves what the generated code leaves, bit for bit: the memory it stores, the GPRs and FPRs it writes (the 128-bit
// QMFC2 / QMTC2 transfers whole), and VU0's state: the registers it loads and writes (a loaded register's lanes the op does not
// write kept as loaded, ACC, Q) and the MAC and status flags. The ops are the generated code's (vun's operand clamp, the ops,
// the result clamp); their registers are kept in locals instead of VU0's state between ops, and a run of FMAC ops flags its
// lanes as one (vun::FinAcc: the MAC flag the last op's, the status flag's sticky bits all of theirs, the EFU's bits as Q's op
// left them -- the same flags as one fin per op). RAC2_VU0_MATH_CHECK=1 runs the generated function (level 1's copy, the same
// words) before each call, then the port from the same state, and compares the two: every GPR, FPR, the FPU condition, VU0's
// registers and flags, and the memory the helper stores. RAC2_GENERATED=<name> keeps a helper's generated copies.
#include "game/image_table.h"
#include "game/ports.h"
#include "game/vu_lanes.h"

#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_oracle.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

namespace rac2::game {

namespace {

using namespace rac2::rc;
using vl::ldq;
using vl::lanes;
using vl::stq;
using vun::cop4;
using vun::I4;
using vun::ld4;
using vun::st4;

// VU0 for one helper: the FMAC ops' flags as one run (the first op starts it, `last` ends it; a helper with one op flags it
// alone), Q and the EFU's status bits in f; VU0's flags and Q written back by done()
struct Vm {
    VUState& s;
    vun::FlagRegs f;
    vun::FinAcc a{};
    bool first = true;
    Vm() : s(rc::vu0_sync()) {
        f.macflag = s.macflag;
        f.statusflag = s.statusflag;
        f.q = s.q;
    }
    template <int M>
    VUN_INLINE I4 op(I4 v) {
        if (first) {
            first = false;
            return vun::fin_acc0<M>(a, v);
        }
        return vun::fin_acc<M>(a, v);
    }
    template <int M>
    VUN_INLINE I4 last(I4 v) {
        if (first) return vun::fin<M>(f, v);
        return vun::fin_end<M>(f, a, v);
    }
    I4 vf(int r) const { return ld4(s.vf[r]); }
    void done() {
        s.macflag = f.macflag;
        s.statusflag = f.statusflag;
        s.q = f.q;
    }
};
template <int L>
VUN_INLINE I4 bc(I4 v) {
    return _mm_shuffle_epi32(v, L * 0x55);
}
// QMTC2 / QMFC2: a GPR's 128 bits as a VU0 register's four words
I4 from_gpr(const u128& g) { return _mm_set_epi64x(static_cast<long long>(g.hi), static_cast<long long>(g.lo)); }
u128 to_gpr(I4 v) {
    alignas(16) uint64_t w[2];
    _mm_store_si128(reinterpret_cast<__m128i*>(w), v);
    return {w[0], w[1]};
}
VUN_INLINE I4 add(I4 a, I4 b) { return vun::vadd(cop4(a), cop4(b)); }
VUN_INLINE I4 sub(I4 a, I4 b) { return vun::vsub(cop4(a), cop4(b)); }
VUN_INLINE I4 mul(I4 a, I4 b) { return vun::vmul(cop4(a), cop4(b)); }
// ACC + a * b (VMADD / VMADDA: the product rounded, then the sum)
VUN_INLINE I4 madd(I4 acc, I4 a, I4 b) { return vun::vadd(cop4(acc), vun::vmul(cop4(a), cop4(b))); }

// a0 / a1 = a1 + a2 or a1 - a2 (x, y, z; w a1's)
template <bool Sub, int Out>
void vec3_add_sub(Ctx& c) {
    Vm v;
    const I4 v1 = ldq(c.r32(5)), v2 = ldq(c.r32(6));
    const I4 r = lanes<7>(v1, v.last<7>(Sub ? sub(v1, v2) : add(v1, v2)));
    st4(v.s.vf[1], r);
    st4(v.s.vf[2], v2);
    v.done();
    stq(c.r32(Out), r);
}
// a0 = a1 + (a2 - a1) * f12 (x, y, z)
void vec3_lerp(Ctx& c) {
    I_MFC1(c, 1, 12);
    Vm v;
    I4 v1 = ldq(c.r32(5));
    const I4 v3 = from_gpr(c.gpr[1]);
    I4 v2 = ldq(c.r32(6));
    v2 = lanes<7>(v2, v.op<7>(sub(v2, v1)));
    v2 = lanes<7>(v2, v.op<7>(mul(v2, bc<0>(v3))));
    v1 = lanes<7>(v1, v.last<7>(add(v1, v2)));
    st4(v.s.vf[1], v1);
    st4(v.s.vf[2], v2);
    st4(v.s.vf[3], v3);
    v.done();
    stq(c.r32(4), v1);
}
// a0 / a1 = a1 * f12 (x, y, z; or all four lanes)
template <int M, int Out>
void vec_scale(Ctx& c) {
    I_MFC1(c, 1, 12);
    Vm v;
    I4 v1 = ldq(c.r32(5));
    const I4 v2 = from_gpr(c.gpr[1]);
    v1 = lanes<M>(v1, v.last<M>(mul(v1, bc<0>(v2))));
    st4(v.s.vf[1], v1);
    st4(v.s.vf[2], v2);
    v.done();
    stq(c.r32(Out), v1);
}
// a0 = a1 * a2 (four lanes)
void vec4_mul(Ctx& c) {
    Vm v;
    I4 v1 = ldq(c.r32(5));
    const I4 v2 = ldq(c.r32(6));
    v1 = v.last<15>(mul(v1, v2));
    st4(v.s.vf[1], v1);
    st4(v.s.vf[2], v2);
    v.done();
    stq(c.r32(4), v1);
}
// a0 = a1 * (1 / f12) (x, y, z: VDIV, then VMULQ)
void vec3_div(Ctx& c) {
    I_MFC1(c, 1, 12);
    Vm v;
    I4 v1 = ldq(c.r32(5));
    const I4 v2 = from_gpr(c.gpr[1]);
    vun::vdiv(v.f, v.s.vf[0].u[3], vl::lane<0>(v2));
    v1 = lanes<7>(v1, v.last<7>(vun::vmul(cop4(v1), vun::vq(v.f.q))));
    st4(v.s.vf[1], v1);
    st4(v.s.vf[2], v2);
    v.done();
    stq(c.r32(4), v1);
}
// f0 = a0 . a1 (x, y, z); a0 = VU0's vf1 whole
void vec3_dot(Ctx& c) {
    Vm v;
    I4 v1 = ldq(c.r32(4));
    const I4 v2 = ldq(c.r32(5));
    const I4 v0 = v.vf(0);
    const I4 v3 = lanes<7>(v.vf(3), v.op<7>(add(v0, bc<3>(v0))));
    v1 = lanes<7>(v1, v.op<7>(mul(v1, v2)));
    const I4 acc = lanes<1>(ld4(v.s.acc), v.op<1>(add(v1, bc<1>(v1))));
    v1 = lanes<1>(v1, v.last<1>(madd(acc, v3, bc<2>(v1))));
    st4(v.s.vf[1], v1);
    st4(v.s.vf[2], v2);
    st4(v.s.vf[3], v3);
    st4(v.s.acc, acc);
    v.done();
    c.gpr[4] = to_gpr(v1);
    I_MTC1(c, 4, 0);
}
// a0 = a1 x a2 (OPMULA, OPMSUB: their flags one op at a time, OPMULA's w kept); vf3 stored whole
void vec3_cross(Ctx& c) {
    Vm v;
    const I4 v1 = ldq(c.r32(5)), v2 = ldq(c.r32(6));
    const I4 acc = lanes<7>(ld4(v.s.acc), vun::fin_flags_keepw(v.f, mul(_mm_shuffle_epi32(v2, 0xc9), _mm_shuffle_epi32(v1, 0xd2))));
    const I4 v3 = lanes<7>(v.vf(3), vun::fin<7>(v.f, vun::vsub(cop4(acc), mul(_mm_shuffle_epi32(v1, 0xc9), _mm_shuffle_epi32(v2, 0xd2)))));
    st4(v.s.vf[1], v1);
    st4(v.s.vf[2], v2);
    st4(v.s.vf[3], v3);
    st4(v.s.acc, acc);
    v.done();
    stq(c.r32(4), v3);
}
// the length's tail: VSQRT of vf1.x, vf1.x = 0 + Q; a0 = vf1 whole, f0 = its x
void length_out(Ctx& c, Vm& v, I4 v1) {
    vun::vsqrt(v.f, vl::lane<0>(v1));
    v1 = lanes<1>(v1, v.last<1>(vun::vadd(cop4(v.vf(0)), vun::vq(v.f.q))));
    st4(v.s.vf[1], v1);
    v.done();
    c.gpr[4] = to_gpr(v1);
    I_MTC1(c, 4, 0);
}
// f0 = |a0| (x, y, z)
void vec3_length(Ctx& c) {
    Vm v;
    I4 v1 = ldq(c.r32(4));
    const I4 v0 = v.vf(0);
    const I4 v2 = lanes<7>(v.vf(2), v.op<7>(add(v0, bc<3>(v0))));
    v1 = lanes<7>(v1, v.op<7>(mul(v1, v1)));
    const I4 acc = lanes<1>(ld4(v.s.acc), v.op<1>(add(v1, bc<1>(v1))));
    v1 = lanes<1>(v1, v.op<1>(madd(acc, v2, bc<2>(v1))));
    st4(v.s.vf[2], v2);
    st4(v.s.acc, acc);
    length_out(c, v, v1);
}
// f0 = |a0| (x, y)
void vec2_length(Ctx& c) {
    Vm v;
    I4 v1 = ldq(c.r32(4));
    v1 = lanes<7>(v1, v.op<7>(mul(v1, v1)));
    v1 = lanes<1>(v1, v.op<1>(add(v1, bc<1>(v1))));
    length_out(c, v, v1);
}
// f0 = |a0|^2 (x, y, z); a0 = vf1 whole
void vec3_length_sq(Ctx& c) {
    Vm v;
    I4 v1 = ldq(c.r32(4));
    const I4 v0 = v.vf(0);
    const I4 v2 = lanes<7>(v.vf(2), v.op<7>(add(v0, bc<3>(v0))));
    v1 = lanes<7>(v1, v.op<7>(mul(v1, v1)));
    const I4 acc = lanes<1>(ld4(v.s.acc), v.op<1>(add(v1, bc<1>(v1))));
    v1 = lanes<1>(v1, v.last<1>(madd(acc, v2, bc<2>(v1))));
    st4(v.s.vf[1], v1);
    st4(v.s.vf[2], v2);
    st4(v.s.acc, acc);
    v.done();
    c.gpr[4] = to_gpr(v1);
    I_MTC1(c, 4, 0);
}
// f0 = |a0 - a1| (x, y, z)
void vec3_dist(Ctx& c) {
    Vm v;
    I4 v1 = ldq(c.r32(4));
    const I4 v2 = ldq(c.r32(5));
    const I4 v0 = v.vf(0);
    const I4 v3 = lanes<7>(v.vf(3), v.op<7>(add(v0, bc<3>(v0))));
    v1 = lanes<7>(v1, v.op<7>(sub(v1, v2)));
    v1 = lanes<7>(v1, v.op<7>(mul(v1, v1)));
    const I4 acc = lanes<1>(ld4(v.s.acc), v.op<1>(add(v1, bc<1>(v1))));
    v1 = lanes<1>(v1, v.op<1>(madd(acc, v3, bc<2>(v1))));
    st4(v.s.vf[2], v2);
    st4(v.s.vf[3], v3);
    st4(v.s.acc, acc);
    length_out(c, v, v1);
}
// f0 = |a0 - a1| (x, y)
void vec2_dist(Ctx& c) {
    Vm v;
    I4 v1 = ldq(c.r32(4));
    const I4 v2 = ldq(c.r32(5));
    v1 = lanes<3>(v1, v.op<3>(sub(v1, v2)));
    v1 = lanes<3>(v1, v.op<3>(mul(v1, v1)));
    v1 = lanes<1>(v1, v.op<1>(add(v1, bc<1>(v1))));
    st4(v.s.vf[2], v2);
    length_out(c, v, v1);
}
// a0 = the matrix a2 (rows 0..2, row 3 vf0 or a2's fourth) times the vector a1
template <bool Four>
void mat4_apply(Ctx& c) {
    Vm v;
    const uint32_t m = c.r32(6);
    const I4 v5 = ldq(c.r32(5));
    const I4 v1 = ldq(m), v2 = ldq(m + 0x10), v3 = ldq(m + 0x20);
    const I4 v4 = Four ? ldq(m + 0x30) : v.vf(0);
    I4 acc = v.op<15>(mul(v1, bc<0>(v5)));
    acc = v.op<15>(madd(acc, v2, bc<1>(v5)));
    acc = v.op<15>(madd(acc, v3, bc<2>(v5)));
    const I4 v6 = v.last<15>(madd(acc, v4, bc<3>(v5)));
    st4(v.s.vf[1], v1);
    st4(v.s.vf[2], v2);
    st4(v.s.vf[3], v3);
    if (Four) st4(v.s.vf[4], v4);
    st4(v.s.vf[5], v5);
    st4(v.s.vf[6], v6);
    st4(v.s.acc, acc);
    v.done();
    stq(c.r32(4), v6);
}
// a0's rows 0..2 = a1's rows 0..2 times a2's (each a2 row r: a1.r0 * r.x + a1.r1 * r.y + a1.r2 * r.z, four lanes)
void mat3_mul(Ctx& c) {
    Vm v;
    const uint32_t a = c.r32(5), b = c.r32(6), o = c.r32(4);
    const I4 v4 = ldq(a), v5 = ldq(a + 0x10), v6 = ldq(a + 0x20);
    I4 r[3] = {ldq(b), ldq(b + 0x10), ldq(b + 0x20)};
    I4 acc{};
    for (int k = 0; k < 3; ++k) {
        acc = v.op<15>(mul(v4, bc<0>(r[k])));
        acc = v.op<15>(madd(acc, v5, bc<1>(r[k])));
        r[k] = k < 2 ? v.op<15>(madd(acc, v6, bc<2>(r[k]))) : v.last<15>(madd(acc, v6, bc<2>(r[k])));
    }
    st4(v.s.vf[1], r[0]);
    st4(v.s.vf[2], r[1]);
    st4(v.s.vf[3], r[2]);
    st4(v.s.vf[4], v4);
    st4(v.s.vf[5], v5);
    st4(v.s.vf[6], v6);
    st4(v.s.acc, acc);
    v.done();
    stq(o, r[0]);
    stq(o + 0x10, r[1]);
    stq(o + 0x20, r[2]);
}
// a0's four rows = a1's four rows times each of a2's (a column at a time: loaded, then stored)
void mat4_mul(Ctx& c) {
    Vm v;
    const uint32_t a = c.r32(5);
    uint32_t b = c.r32(6), o = c.r32(4);
    c.set32(7, static_cast<int32_t>(b + 0x40));
    const I4 v4 = ldq(a), v5 = ldq(a + 0x10), v6 = ldq(a + 0x20), v7 = ldq(a + 0x30);
    I4 v8{}, v9{}, acc{};
    for (int k = 0; k < 4; ++k, b += 0x10, o += 0x10) {
        v8 = ldq(b);
        acc = v.op<15>(mul(v4, bc<0>(v8)));
        acc = v.op<15>(madd(acc, v5, bc<1>(v8)));
        acc = v.op<15>(madd(acc, v6, bc<2>(v8)));
        v9 = k < 3 ? v.op<15>(madd(acc, v7, bc<3>(v8))) : v.last<15>(madd(acc, v7, bc<3>(v8)));
        stq(o, v9);
    }
    c.set32(6, static_cast<int32_t>(b));
    c.set32(4, static_cast<int32_t>(o));
    st4(v.s.vf[4], v4);
    st4(v.s.vf[5], v5);
    st4(v.s.vf[6], v6);
    st4(v.s.vf[7], v7);
    st4(v.s.vf[8], v8);
    st4(v.s.vf[9], v9);
    st4(v.s.acc, acc);
    v.done();
}
// the address a LUI / ADDIU pair at `at` builds (the image's own: each level's copy reads its own tables)
uint32_t lui_addiu(uint32_t at) {
    const uint32_t hi = rc::rd<uint32_t>(at) & 0xffffu, lo = rc::rd<uint32_t>(at + 4) & 0xffffu;
    return (hi << 16) + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(lo)));
}
// f0 = atan2(f12, f13): the octant from the signs and |f12| against |f13|, then (pi/4 + an odd polynomial of degree 15 in
// (a - b) / (a + b)) * the octant's factor + its offset (the image's tables: level 1's at 0x1ac6e0, the coefficients, then the
// octants' pairs; each copy's own, read from its LUI / ADDIU). The FPU part as the generated code's, the polynomial on four lanes.
void vu0_atan2(Ctx& c) {
    const uint32_t F = image_row("vu0_atan2").f.vu0_atan2;
    c.set32(15, static_cast<int32_t>(lui_addiu(F)));
    const I4 v14 = ldq(c.r32(15));
    I_ABS_S(c, 1, 12, 0);
    I_ABS_S(c, 2, 13, 0);
    I_SUB_S(c, 3, 1, 2);
    I_MFC1(c, 3, 3);
    const bool br = B_LTZ(c, 3);
    I_MTC1(c, 0, 14);
    if (!br) {
        I_ABS_S(c, 1, 13, 0);
        I_ABS_S(c, 2, 12, 0);
    }
    I_C_LE_S(c, 0, 2, 14);
    I_SUB_S(c, 3, 1, 2);
    const bool zero = B_C1(c);
    I_ADD_S(c, 4, 1, 2);
    VUState& s = rc::vu0_sync();
    st4(s.vf[14], v14);
    if (zero) {
        I_MTC1(c, 0, 0);
        return;
    }
    I_DIV_S(c, 3, 3, 4);
    I_MFC1(c, 1, 12);
    I_MFC1(c, 2, 13);
    const I4 v15 = ldq(c.r32(15) + 16);
    c.set32(4, static_cast<int32_t>(lui_addiu(F + 0x58)));
    I_SRL(c, 3, 3, 31);
    I_SRL(c, 2, 2, 31);
    I_SRL(c, 1, 1, 31);
    I_SLL(c, 3, 3, 3);
    I_SLL(c, 2, 2, 4);
    I_SLL(c, 1, 1, 5);
    I_ADD(c, 4, 4, 3);
    I_ADD(c, 4, 4, 2);
    I_ADD(c, 4, 4, 1);
    I_MFC1(c, 1, 3);
    I4 v1 = from_gpr(c.gpr[1]);
    I_LWC1(c, 1, 4, 0);
    I_LWC1(c, 2, 4, 4);
    Vm v;
    const I4 v0 = v.vf(0);
    // t, t^3 .. t^15 (vf1: t, t^3, t^5, t^7; vf2: t^9 .. t^15), times the coefficients, summed
    v1 = lanes<6>(v1, v.op<6>(add(v0, bc<0>(v1))));
    v1 = lanes<8>(v1, v.op<8>(mul(v0, bc<0>(v1))));
    I4 v2 = v.op<15>(mul(v1, v1));
    const I4 v5 = lanes<7>(v.vf(5), v.op<7>(add(v0, bc<3>(v0))));
    const I4 v3 = v.op<15>(mul(v2, v2));
    v1 = lanes<2>(v1, v.op<2>(mul(v1, v2)));
    const I4 v4 = v.op<15>(mul(v3, v3));
    v1 = lanes<12>(v1, v.op<12>(mul(v1, v3)));
    v1 = lanes<8>(v1, v.op<8>(mul(v1, v2)));
    v2 = v.op<15>(mul(v1, v4));
    v1 = v.op<15>(mul(v1, v14));
    v2 = v.op<15>(mul(v2, v15));
    I4 acc = lanes<1>(ld4(s.acc), v.op<1>(add(v1, bc<1>(v1))));
    acc = lanes<1>(acc, v.op<1>(madd(acc, v5, bc<2>(v1))));
    acc = lanes<1>(acc, v.op<1>(madd(acc, v5, bc<3>(v1))));
    acc = lanes<1>(acc, v.op<1>(madd(acc, v5, bc<0>(v2))));
    acc = lanes<1>(acc, v.op<1>(madd(acc, v5, bc<1>(v2))));
    acc = lanes<1>(acc, v.op<1>(madd(acc, v5, bc<2>(v2))));
    v1 = lanes<1>(v1, v.last<1>(madd(acc, v5, bc<3>(v2))));
    st4(s.vf[1], v1);
    st4(s.vf[2], v2);
    st4(s.vf[3], v3);
    st4(s.vf[4], v4);
    st4(s.vf[5], v5);
    st4(s.vf[15], v15);
    st4(s.acc, acc);
    v.done();
    I_LUI(c, 1, 0x3f49u);
    I_ORI(c, 1, 1, 0xfdbu);
    I_MTC1(c, 1, 3);
    c.gpr[1] = to_gpr(v1);
    I_MTC1(c, 1, 4);
    I_ADD_S(c, 3, 3, 4);
    I_MUL_S(c, 3, 3, 1);
    I_ADD_S(c, 0, 3, 2);
}

// The helpers: level 1's copy (the others the same words), the port, what it stores (for the check): 0 nothing, else the
// register holding the address and the bytes
struct Helper {
    const char* name;
    uint32_t addr;
    Fn port;
    int out_reg, out_bytes;
};
const Helper kHelpers[] = {
    {"vec3_add", 0x002e3470u, vec3_add_sub<false, 4>, 4, 16},
    {"vec3_add_in_place", 0x002e3488u, vec3_add_sub<false, 5>, 5, 16},
    {"vec3_sub", 0x002e34a0u, vec3_add_sub<true, 4>, 4, 16},
    {"vec3_lerp", 0x002e34b8u, vec3_lerp, 4, 16},
    {"vec3_scale", 0x002e34e0u, vec_scale<7, 4>, 4, 16},
    {"vec3_scale_in_place", 0x002e34f8u, vec_scale<7, 5>, 5, 16},
    {"vec4_scale", 0x002e3510u, vec_scale<15, 4>, 4, 16},
    {"vec4_mul", 0x002e3528u, vec4_mul, 4, 16},
    {"vec3_div", 0x002e3540u, vec3_div, 4, 16},
    {"vec3_dot", 0x002e3560u, vec3_dot, 0, 0},
    {"vec3_cross", 0x002e3588u, vec3_cross, 4, 16},
    {"vec3_length", 0x002e35a0u, vec3_length, 0, 0},
    {"vec2_length", 0x002e35d0u, vec2_length, 0, 0},
    {"vec3_length_sq", 0x002e35f8u, vec3_length_sq, 0, 0},
    {"vec3_dist", 0x002e3618u, vec3_dist, 0, 0},
    {"vec2_dist", 0x002e3650u, vec2_dist, 0, 0},
    {"mat4_apply", 0x002e3918u, mat4_apply<false>, 4, 16},
    {"mat4_apply4", 0x002e3940u, mat4_apply<true>, 4, 16},
    {"mat3_mul", 0x002e4000u, mat3_mul, 4, 48},
    {"mat4_mul", 0x002e4050u, mat4_mul, 4, 64},
};
constexpr int kCount = static_cast<int>(sizeof kHelpers / sizeof kHelpers[0]);

// (atan2: every image's copy through the images' table, its own tables read; checked against the loaded image's copy)
const Helper kAtan2 = {"vu0_atan2", 0, vu0_atan2, 0, 0};

// RAC2_VU0_MATH_CHECK=1: each call checked against the generated function (see the file's comment)
bool check_wanted() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_VU0_MATH_CHECK");
        return e != nullptr && std::atoi(e) != 0;
    }();
    return on;
}

void check(const Helper& h, Ctx& c) {
    static int calls[kCount + 1] = {}, bad[kCount + 1] = {};
    const int k = &h == &kAtan2 ? kCount : static_cast<int>(&h - kHelpers);
    VUState& s = rc::vu0_sync();
    const Ctx in = c;
    const VUState vin = s;
    const uint32_t out = h.out_bytes != 0 ? (c.r32(h.out_reg) & ~15u) : 0;
    uint8_t mem0[64] = {}, mem1[64] = {};
    for (int b = 0; b < h.out_bytes; ++b) mem0[b] = rc::rd<uint8_t>(out + static_cast<uint32_t>(b));
    if (h.addr != 0) rc::generated("level01", h.addr)(c);
    else rc::generated(image_row(h.name).image, image_row(h.name).f.vu0_atan2)(c);
    const Ctx want = c;
    const VUState vwant = s;
    for (int b = 0; b < h.out_bytes; ++b) {
        mem1[b] = rc::rd<uint8_t>(out + static_cast<uint32_t>(b));
        rc::wr<uint8_t>(out + static_cast<uint32_t>(b), mem0[b]);
    }
    c = in;
    s = vin;
    h.port(c);
    ++calls[k];
    std::string d;
    char b[200];
    for (int r = 0; r < 32; ++r)
        if (want.gpr[r].lo != c.gpr[r].lo || want.gpr[r].hi != c.gpr[r].hi) {
            std::snprintf(b, sizeof b, " r%d %016llx%016llx/%016llx%016llx", r, static_cast<unsigned long long>(want.gpr[r].hi),
                          static_cast<unsigned long long>(want.gpr[r].lo), static_cast<unsigned long long>(c.gpr[r].hi),
                          static_cast<unsigned long long>(c.gpr[r].lo));
            d += b;
        }
    if (std::memcmp(want.fpr, c.fpr, sizeof c.fpr) != 0) d += " fpr";
    if (want.fcr_c != c.fcr_c) d += " fcc";
    for (int r = 0; r < 32; ++r)
        for (int l = 0; l < 4; ++l)
            if (vwant.vf[r].u[l] != s.vf[r].u[l]) {
                std::snprintf(b, sizeof b, " vf%d.%d %08x/%08x", r, l, vwant.vf[r].u[l], s.vf[r].u[l]);
                d += b;
            }
    for (int l = 0; l < 4; ++l)
        if (vwant.acc.u[l] != s.acc.u[l]) {
            std::snprintf(b, sizeof b, " acc.%d %08x/%08x", l, vwant.acc.u[l], s.acc.u[l]);
            d += b;
        }
    if (std::memcmp(vwant.vi.data(), s.vi.data(), sizeof s.vi) != 0) d += " vi";
    if (std::memcmp(&vwant.q, &s.q, sizeof s.q) != 0) d += " q";
    if (std::memcmp(&vwant.i, &s.i, sizeof s.i) != 0) d += " i";
    if (vwant.macflag != s.macflag) {
        std::snprintf(b, sizeof b, " mac %x/%x", vwant.macflag, s.macflag);
        d += b;
    }
    if (vwant.statusflag != s.statusflag) {
        std::snprintf(b, sizeof b, " status %x/%x", vwant.statusflag, s.statusflag);
        d += b;
    }
    if (vwant.clipflag != s.clipflag) d += " clip";
    for (int a = 0; a < h.out_bytes; ++a)
        if (rc::rd<uint8_t>(out + static_cast<uint32_t>(a)) != mem1[a]) {
            std::snprintf(b, sizeof b, " [%08x+%d]", out, a);
            d += b;
            break;
        }
    if (!d.empty() && bad[k]++ < 5) std::fprintf(stderr, "[vu0-math] %s call %d differs (the generated / the port):%s\n", h.name, calls[k], d.c_str());
    if ((calls[k] & (calls[k] - 1)) == 0 && calls[k] >= 256)
        std::fprintf(stderr, "[vu0-math] %s: %d calls checked, %d differ\n", h.name, calls[k], bad[k]);
}

template <int K>
void entry(Ctx& c) {
    if (check_wanted()) check(kHelpers[K], c);
    else kHelpers[K].port(c);
}
template <int... K>
constexpr auto entries(std::integer_sequence<int, K...>) {
    return std::array<Fn, sizeof...(K)>{entry<K>...};
}
constexpr auto kEntries = entries(std::make_integer_sequence<int, kCount>{});
void atan2_entry(Ctx& c) {
    if (check_wanted()) check(kAtan2, c);
    else vu0_atan2(c);
}

}  // namespace

void vu0_helpers_register() {
    const std::string gen = std::string(",") + (std::getenv("RAC2_GENERATED") != nullptr ? std::getenv("RAC2_GENERATED") : "") + ",";
    for (int k = 0; k < kCount; ++k) {
        const Helper& h = kHelpers[k];
        if (gen.find(std::string(",") + h.name + ",") != std::string::npos || gen.find(",vu0_helpers,") != std::string::npos) {
            std::fprintf(stderr, "[port] %s: the generated copies (RAC2_GENERATED)\n", h.name);
            continue;
        }
        const bool f0 = h.out_bytes == 0;  // (the length / dot / atan2 helpers return f0)
        rc::register_port("level01", h.addr, kEntries[static_cast<size_t>(k)], h.name, f0 ? Ret::Float : Ret::None);
    }
    if (gen.find(",vu0_helpers,") != std::string::npos) std::fprintf(stderr, "[port] vu0_atan2: the generated copies (RAC2_GENERATED)\n");
    else register_copies([](const ImageTable& t) { return t.f.vu0_atan2; }, atan2_entry, "vu0_atan2");
}

}  // namespace rac2::game
