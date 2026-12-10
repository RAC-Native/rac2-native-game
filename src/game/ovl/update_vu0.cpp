// VU0's angle program (micro 0x190..0x1ed, its code's hash 115121753a51f441; docs/native-update.md) run as straight C++ on VU0's
// registers, without the micro program's cycle-by-cycle pipeline (runtime/vu/vu0.cpp, the generated program
// build/gen/vu0/p115121753a51f441.cpp): its entries
//   0x190 cos(vf1.x) -> vf1.x, 0x192 sin(vf1.x) -> vf1.x (a polynomial of degree 9 on the angle folded into [-pi/2, pi/2]),
//   0x1a3 the rotation rows vf20..vf22 (vf23 = vf0) of the Euler angles vf1.xyz, x first, a zero angle's rotation skipped.
// The EE code waits for the program's end before it reads its results (QMFC2.I, or a macro op), and runs nothing on the
// registers the program uses meanwhile, so running it at once at the VCALLMS gives what the micro program gives: every
// register it writes (vf, vi, ACC, I) and the MAC and status flags, bit for bit (RAC2_UPDATE_VU0_CHECK=1 compares each call
// with the generated program; RAC2_GENERATED=vu0_angles runs the generated program instead). The arithmetic is on four lanes
// (vu_lanes.h), the Euler rows' three sin / cos runs at once, one angle a lane, their flags OR'd into the status flag's sticky
// bits as the runs' one by one would be. Its callers ported here: the engine's cos / sin (L1 0x2e3a48 / 0x2e3a60) and Euler
// rows (0x2e3cb8 / 0x2e3cd8), and the moby transform (update_mobys.cpp).
#include "game/ovl/update.h"

#include "game/ports.h"
#include "game/vu_lanes.h"

#include <runtime/recomp/rc_oracle.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu_native.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace rac2::game {

namespace {

using namespace vl;

constexpr uint32_t kHalfPi = 0x3fc90fdau, kPi = 0x40490fdau, kMinusPi = 0xc0490fdau;
constexpr uint32_t kC3 = 0xbe2aaaa4u, kC5 = 0x3c08873eu, kC7 = 0xb94fb21du, kC9 = 0x362e9c14u;  // (-1/3!, 1/5!, -1/7!, 1/9!)
constexpr uint32_t kOne = 0x3f800000u;

// The FMAC ops' flags as the generated program's macw / macclr / status give them, kept in locals: each op's lane sets (zero,
// sign, underflow, overflow) of its lanes OR'd as vectors (the status flag's sticky bits are their kinds, wherever the lanes
// sit); `mac` the MAC flag of the ops whose own flag counts (fm: the angles' read by FMOR, the program's last op); VU0's flags
// written once at the end (finish). An op's result is clamped as vun::fin's.
struct Flags {
    I4 z = _mm_setzero_si128(), sg = _mm_setzero_si128(), u = _mm_setzero_si128(), o = _mm_setzero_si128();
    uint32_t mac = 0;
    // the lane masks by their bits
    static I4 m(uint32_t bits) {
        alignas(16) static const int32_t k[16][4] = {
            {0, 0, 0, 0},    {-1, 0, 0, 0},    {0, -1, 0, 0},    {-1, -1, 0, 0},    {0, 0, -1, 0},    {-1, 0, -1, 0},
            {0, -1, -1, 0},  {-1, -1, -1, 0},  {0, 0, 0, -1},    {-1, 0, 0, -1},    {0, -1, 0, -1},   {-1, -1, 0, -1},
            {0, 0, -1, -1},  {-1, 0, -1, -1},  {0, -1, -1, -1},  {-1, -1, -1, -1}};
        return _mm_load_si128(reinterpret_cast<const __m128i*>(k[bits & 15]));
    }
    VUN_INLINE I4 f(I4 v, uint32_t bits) {
        const I4 mk = m(bits);
        const I4 expm = _mm_set1_epi32(0x7f800000);
        const I4 e = _mm_and_si128(v, expm);
        const I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
        const I4 isi = _mm_cmpeq_epi32(e, expm);
        const I4 nz = _mm_cmpeq_epi32(_mm_and_si128(v, _mm_set1_epi32(0x007fffff)), _mm_setzero_si128());
        z = _mm_or_si128(z, _mm_and_si128(isz, mk));
        sg = _mm_or_si128(sg, _mm_and_si128(v, mk));
        u = _mm_or_si128(u, _mm_and_si128(_mm_andnot_si128(nz, isz), mk));
        o = _mm_or_si128(o, _mm_and_si128(isi, mk));
        const I4 sgn = _mm_and_si128(v, _mm_set1_epi32(static_cast<int>(0x80000000u)));
        const I4 r = _mm_andnot_si128(_mm_and_si128(isz, _mm_set1_epi32(0x7fffffff)), v);
        return _mm_or_si128(_mm_andnot_si128(isi, r), _mm_and_si128(isi, _mm_or_si128(sgn, _mm_set1_epi32(0x7f7fffff))));
    }
    // the same, and this op's MAC flag kept
    I4 fm(I4 v, uint32_t bits) {
        mac = mac_of(v, bits);
        return f(v, bits);
    }
    static uint32_t mac_of(I4 v, uint32_t bits) {
        const I4 expm = _mm_set1_epi32(0x7f800000);
        const I4 e = _mm_and_si128(v, expm);
        const I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
        const I4 isi = _mm_cmpeq_epi32(e, expm);
        const I4 nz = _mm_cmpeq_epi32(_mm_and_si128(v, _mm_set1_epi32(0x007fffff)), _mm_setzero_si128());
        const uint32_t zm = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(isz))) & bits;
        const uint32_t sm = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(v))) & bits;
        const uint32_t um = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(_mm_andnot_si128(nz, isz)))) & bits;
        const uint32_t om = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(isi))) & bits;
        const uint32_t x = zm | (sm << 4) | (um << 8) | (om << 12);
        return ((x & 0x1111u) << 3) | ((x & 0x2222u) << 1) | ((x & 0x4444u) >> 1) | ((x & 0x8888u) >> 3);
    }
    VUN_INLINE I4 add(I4 a, I4 b, uint32_t m) { return f(fadd(op(a), op(b)), m); }
    VUN_INLINE I4 sub(I4 a, I4 b, uint32_t m) { return f(fsub(op(a), op(b)), m); }
    VUN_INLINE I4 mul(I4 a, I4 b, uint32_t m) { return f(fmul(op(a), op(b)), m); }
    VUN_INLINE I4 madd(I4 acc, I4 a, I4 b, uint32_t m) { return f(fadd(op(acc), fmul(op(a), op(b))), m); }
    // VU0's MAC flag (the last op's) and status flag (its kinds, and the sticky bits of all of them added)
    static uint32_t kinds(uint32_t m) {
        return ((m & 0x000fu) != 0 ? 1u : 0u) | ((m & 0x00f0u) != 0 ? 2u : 0u) | ((m & 0x0f00u) != 0 ? 4u : 0u) | ((m & 0xf000u) != 0 ? 8u : 0u);
    }
    void finish(VUState& s) const {
        const auto any = [](I4 v) { return _mm_movemask_ps(_mm_castsi128_ps(v)) != 0 ? 1u : 0u; };
        const uint32_t all = any(z) | (any(sg) << 1) | (any(u) << 2) | (any(o) << 3);
        s.macflag = mac;
        s.statusflag = (s.statusflag & 0xfc0u) | kinds(mac) | (all << 6);
        s.mac_visible = s.macflag;
        s.status_visible = s.statusflag;
    }
};

// The registers the sin / cos subroutine leaves (lane l: the angle in lane l; the program's results are in x)
struct SinCos {
    I4 v1, v2, v3, v4, v5, v6, v11, v12, v13, v14, v15, v16, acc;
};
// the subroutine at 0x1c4 (BAL vi15 from 0x1ac / 0x1b4 / 0x1bc, back by JR vi15 at 0x1e3) on each lane of `a` at once: v1 =
// sin(a), v2 = cos(a) (the angle and the angle + pi/2 folded into [-pi/2, pi/2] by MINI / MAX against +-pi - itself, then the odd
// polynomial); the lanes of mask m flagged
SinCos sincos(Flags& fl, I4 a, uint32_t m) {
    const I4 zero = _mm_setzero_si128();
    SinCos r;
    r.v11 = fl.add(a, splat(kHalfPi), m);         // 0x1c5 vaddi.x vf11, vf1, I
    r.v5 = fl.add(zero, splat(kPi), m);           // 0x1c6
    r.v6 = fl.add(zero, splat(kMinusPi), m);      // 0x1c7
    r.v2 = fl.sub(r.v5, a, m);                    // 0x1c8
    r.v12 = fl.sub(r.v5, r.v11, m);
    r.v3 = fl.sub(r.v6, a, m);
    r.v13 = fl.sub(r.v6, r.v11, m);
    r.v1 = vmax(vmin(a, r.v2), r.v3);             // 0x1cc vminii.x, 0x1ce vmax.x
    r.v11 = vmax(vmin(r.v11, r.v12), r.v13);
    r.v2 = fl.mul(r.v1, r.v1, m);                 // 0x1d0 x^2
    r.v12 = fl.mul(r.v11, r.v11, m);
    r.v3 = fl.mul(r.v1, r.v2, m);                 // x^3
    r.v13 = fl.mul(r.v11, r.v12, m);
    r.v4 = fl.mul(r.v3, r.v2, m);                 // x^5
    r.v14 = fl.mul(r.v13, r.v12, m);
    r.v5 = fl.mul(r.v4, r.v2, m);                 // x^7
    r.v15 = fl.mul(r.v14, r.v12, m);
    r.v6 = fl.mul(r.v5, r.v2, m);                 // x^9
    r.v16 = fl.mul(r.v15, r.v12, m);
    I4 acc = fl.mul(r.v1, splat(kOne), m);        // 0x1da vmulaw.x ACC, vf1, vf0
    acc = fl.madd(acc, r.v3, splat(kC3), m);
    acc = fl.madd(acc, r.v4, splat(kC5), m);
    acc = fl.madd(acc, r.v5, splat(kC7), m);
    r.v1 = fl.madd(acc, r.v6, splat(kC9), m);     // 0x1de: sin
    acc = fl.mul(r.v11, splat(kOne), m);          // 0x1df
    acc = fl.madd(acc, r.v13, splat(kC3), m);
    acc = fl.madd(acc, r.v14, splat(kC5), m);
    acc = fl.madd(acc, r.v15, splat(kC7), m);
    r.acc = acc;
    r.v2 = fl.madd(acc, r.v16, splat(kC9), m);    // 0x1e3 (JR vi15): cos
    return r;
}

// the subroutine at 0x1e5 (BAL vi15 from 0x1b8 / 0x1c0, back by JR vi15 at 0x1ec, its delay slot 0x1ed): each of the rows vf20,
// vf21, vf22 times the rotation vf24..vf26 (ACC = vf24 * r.x + vf25 * r.y, then r = ACC + vf26 * r.z, four lanes)
void rows_times(Flags& fl, I4 rows[3], I4 m24, I4 m25, I4 m26, I4& acc, bool last) {
    for (int k = 0; k < 3; ++k) {
        acc = fl.mul(m24, bc<0>(rows[k]), 15);
        acc = fl.madd(acc, m25, bc<1>(rows[k]), 15);
        const I4 r = fadd(op(acc), fmul(op(m26), op(bc<2>(rows[k]))));
        rows[k] = last && k == 2 ? fl.fm(r, 15) : fl.f(r, 15);
    }
}

// a register's x set to `from`'s lane l
void set_x(VUVector& d, I4 from, int l) {
    alignas(16) uint32_t w[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(w), from);
    d.u[0] = w[l];
}

}  // namespace

// orig: (vu0 micro) 0x192 and 0x190 (0x190: I = pi/2, vf1.x += I, then 0x192's)
void vu0_sin_cos(VUState& s, bool cos) {
    Flags fl;
    const I4 zero = _mm_setzero_si128();
    I4 a = ldv(s.vf[1]);
    if (cos) {
        s.i = vun::f_of(kHalfPi);
        a = fl.add(a, splat(kHalfPi), 1);
    }
    const I4 v5 = fl.add(zero, splat(kPi), 1);       // 0x193
    const I4 v6 = fl.add(zero, splat(kMinusPi), 1);  // 0x194
    I4 v2 = fl.sub(v5, a, 1);
    I4 v3 = fl.sub(v6, a, 1);
    const I4 x = vmax(vmin(a, v2), v3);               // 0x197
    v2 = fl.mul(x, x, 1);                             // 0x199
    v3 = fl.mul(x, v2, 1);
    const I4 v4 = fl.mul(v3, v2, 1);
    const I4 p7 = fl.mul(v4, v2, 1);
    const I4 p9 = fl.mul(p7, v2, 1);
    I4 acc = fl.mul(x, splat(kOne), 1);               // 0x19e
    acc = fl.madd(acc, v3, splat(kC3), 1);
    acc = fl.madd(acc, v4, splat(kC5), 1);
    acc = fl.madd(acc, p7, splat(kC7), 1);            // 0x1a1 (E bit)
    const I4 sn = fl.fm(fadd(op(acc), fmul(op(p9), op(splat(kC9)))), 1);  // 0x1a2 (the last op: its MAC flag)
    s.i = vun::f_of(kC9);
    s.vf[1].u[0] = lane<0>(sn);
    s.vf[2].u[0] = lane<0>(v2);
    s.vf[3].u[0] = lane<0>(v3);
    s.vf[4].u[0] = lane<0>(v4);
    s.vf[5].u[0] = lane<0>(p7);
    s.vf[6].u[0] = lane<0>(p9);
    s.acc.u[0] = lane<0>(acc);
    fl.finish(s);
}

// orig: (vu0 micro) 0x1a3
void vu0_euler_rows(VUState& s) {
    Flags fl;
    const I4 v0 = ldv(s.vf[0]);
    // 0x1a3: vf22 = vmr32(vf0); vf31.xyz = vf1 + vf0 (the angles' MAC flags: a zero angle's Z bit, read at 0x1a7)
    const I4 in = ldv(s.vf[1]);
    const I4 v31 = lanes<7>(ldv(s.vf[31]), fl.fm(fadd(op(in), op(v0)), 7));
    const uint32_t angles_mac = fl.mac;
    // the rows: vf20 = (1, 0, 0, 0), vf21 = (0, 1, 0, 0) (0x1a4 .. 0x1a7: their zero lanes VMULx of vf0, their ones VADDw), vf22
    I4 rows[3];
    {
        const I4 m20 = fl.mul(v0, bc<0>(v0), 14);
        const I4 m21 = fl.mul(v0, bc<0>(v0), 13);
        const I4 a20 = fl.add(v0, bc<3>(v0), 1);
        const I4 a21 = fl.add(v0, bc<3>(v0), 2);
        rows[0] = lanes<1>(lanes<14>(ldv(s.vf[20]), m20), a20);
        rows[1] = lanes<2>(lanes<13>(ldv(s.vf[21]), m21), a21);
        rows[2] = mr32(v0);
    }
    const int16_t vi10 = static_cast<int16_t>(angles_mac & 0xffff);  // 0x1a7 fmor vi10, vi0 (the MAC flags of 0x1a3)
    const bool rx = (vi10 & 8) == 0, ry = (vi10 & 4) == 0, rz = (vi10 & 2) == 0;  // (vi11..13: a zero angle skipped)
    I4 m24 = fl.mul(v0, bc<0>(v0), 15);  // 0x1aa vmulx vf24, 0x1ab vf25
    I4 m25 = fl.mul(v0, bc<0>(v0), 15);
    I4 m26 = ldv(s.vf[26]);
    I4 acc = ldv(s.acc);
    // the three angles' sin / cos at once, lane l the angle of axis l: x as given, y and z as 0x1b2 / 0x1ba read them (0 + vf31)
    const I4 a1y = fl.add(v0, bc<1>(v31), 1);   // 0x1b2 vf1.x = vf0.x + vf31.y
    const I4 a1z = fl.fm(fadd(op(v0), op(bc<2>(v31))), 1);   // 0x1ba vf1.x = vf0.x + vf31.z
    const uint32_t mac_1ba = fl.mac;
    const uint32_t on = (rx ? 1u : 0u) | (ry ? 2u : 0u) | (rz ? 4u : 0u);
    SinCos sc{};
    if (on != 0) {
        const I4 ang = _mm_unpacklo_epi64(_mm_unpacklo_epi32(in, a1y), a1z);  // (x, y, z, -)
        sc = sincos(fl, ang, on);
    }
    if (rx) {
        // 0x1ae: the x rotation into the identity rows
        const I4 c = bc<0>(sc.v2), sn = bc<0>(sc.v1);
        rows[1] = lanes<2>(rows[1], fl.add(v0, c, 2));
        rows[1] = lanes<4>(rows[1], fl.add(v0, sn, 4));
        rows[2] = lanes<4>(rows[2], fl.add(v0, c, 4));
        rows[2] = lanes<2>(rows[2], fl.sub(v0, sn, 2));
        acc = lanes<1>(acc, sc.acc);
    }
    if (ry) {
        // 0x1b4: the y rotation (vf24 .. vf26), the rows times it
        const I4 c = bc<1>(sc.v2), sn = bc<1>(sc.v1);
        m26 = fl.mul(v0, bc<0>(v0), 15);
        m25 = lanes<2>(m25, fl.add(v0, bc<3>(v0), 2));
        m24 = lanes<1>(m24, fl.add(v0, c, 1));
        m24 = lanes<4>(m24, fl.sub(v0, sn, 4));
        m26 = lanes<4>(m26, fl.add(v0, c, 4));
        m26 = lanes<1>(m26, fl.add(v0, sn, 1));
        rows_times(fl, rows, m24, m25, m26, acc, false);
    }
    m26 = mr32(v0);  // 0x1bb (the delay slot)
    if (rz) {
        const I4 c = bc<2>(sc.v2), sn = bc<2>(sc.v1);
        m24 = fl.mul(v0, bc<0>(v0), 15);
        m25 = fl.mul(v0, bc<0>(v0), 15);
        m24 = lanes<1>(m24, fl.add(v0, c, 1));
        m24 = lanes<2>(m24, fl.add(v0, sn, 2));
        m25 = lanes<2>(m25, fl.add(v0, c, 2));
        m25 = lanes<1>(m25, fl.sub(v0, sn, 1));
        rows_times(fl, rows, m24, m25, m26, acc, true);
    } else {
        fl.mac = mac_1ba;  // (the last FMAC op: 0x1ba's)
    }
    // the registers as the program leaves them: the last sin / cos run's in x, vf1.x 0x1ba's unless z's sin followed
    if (on != 0) {
        const int l = rz ? 2 : ry ? 1 : 0;
        set_x(s.vf[2], sc.v2, l);
        set_x(s.vf[3], sc.v3, l);
        set_x(s.vf[4], sc.v4, l);
        set_x(s.vf[5], sc.v5, l);
        set_x(s.vf[6], sc.v6, l);
        set_x(s.vf[11], sc.v11, l);
        set_x(s.vf[12], sc.v12, l);
        set_x(s.vf[13], sc.v13, l);
        set_x(s.vf[14], sc.v14, l);
        set_x(s.vf[15], sc.v15, l);
        set_x(s.vf[16], sc.v16, l);
        s.i = vun::f_of(kC9);
        s.vi[15] = static_cast<int16_t>(rz ? 0x1c2 : ry ? 0x1ba : 0x1ae);
    }
    s.vf[1].u[0] = rz ? lane<2>(sc.v1) : lane<0>(a1z);
    stv(s.vf[20], rows[0]);
    stv(s.vf[21], rows[1]);
    stv(s.vf[22], rows[2]);
    s.vf[23] = s.vf[0];  // 0x1c2 (E bit) vmove vf23, vf0
    stv(s.vf[24], m24);
    stv(s.vf[25], m25);
    stv(s.vf[26], m26);
    stv(s.vf[31], v31);
    stv(s.acc, acc);
    s.vi[10] = vi10;
    s.vi[11] = static_cast<int16_t>(8 & vi10);
    s.vi[12] = static_cast<int16_t>(4 & vi10);
    s.vi[13] = static_cast<int16_t>(2 & vi10);
    fl.finish(s);
}

namespace {

// RAC2_UPDATE_VU0_CHECK=1: each call also runs the generated micro program from the same state, and the two states compared
// RAC2_GENERATED=vu0_angles: the generated micro program run instead (VU0's own, vu0::call)
bool generated_wanted() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_GENERATED");
        const bool g = e != nullptr && (std::string(",") + e + ",").find(",vu0_angles,") != std::string::npos;
        if (g) std::fprintf(stderr, "[port] vu0_angles: the generated micro program (RAC2_GENERATED)\n");
        return g;
    }();
    return on;
}

bool check_wanted() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_UPDATE_VU0_CHECK");
        return e != nullptr && std::atoi(e) != 0;
    }();
    return on;
}

void run_checked(uint32_t start, void (*native)(VUState&, uint32_t)) {
    vu0::Vu0& v = vu0::global();
    if (vu0::running()) vu0::drain();
    if (generated_wanted()) {
        vu0::call(start);
        vu0::drain();
        return;
    }
    if (!check_wanted()) {
        native(v.st, start);
        return;
    }
    static VUState before, original;
    static int calls = 0, bad = 0;
    before = v.st;
    vu0::call(start);
    vu0::drain();
    original = v.st;
    v.st = before;
    native(v.st, start);
    ++calls;
    const VUState& a = original;
    const VUState& b = v.st;
    bool same = std::memcmp(a.vf.data(), b.vf.data(), sizeof a.vf) == 0 && std::memcmp(a.vi.data(), b.vi.data(), sizeof a.vi) == 0 &&
                std::memcmp(&a.acc, &b.acc, sizeof a.acc) == 0 && std::memcmp(&a.i, &b.i, 4) == 0 && std::memcmp(&a.q, &b.q, 4) == 0 &&
                a.macflag == b.macflag && a.statusflag == b.statusflag && a.clipflag == b.clipflag;
    if (!same && bad++ < 5) {
        std::fprintf(stderr, "[update-vu0] micro 0x%03x call %d differs:", start, calls);
        for (int r = 0; r < 32; ++r)
            for (int l = 0; l < 4; ++l)
                if (a.vf[r].u[l] != b.vf[r].u[l]) std::fprintf(stderr, " vf%d.%d %08x/%08x", r, l, a.vf[r].u[l], b.vf[r].u[l]);
        for (int r = 0; r < 16; ++r)
            if (a.vi[r] != b.vi[r]) std::fprintf(stderr, " vi%d %04x/%04x", r, a.vi[r] & 0xffff, b.vi[r] & 0xffff);
        for (int l = 0; l < 4; ++l)
            if (a.acc.u[l] != b.acc.u[l]) std::fprintf(stderr, " acc.%d %08x/%08x", l, a.acc.u[l], b.acc.u[l]);
        if (std::memcmp(&a.i, &b.i, 4) != 0) std::fprintf(stderr, " i");
        if (a.macflag != b.macflag) std::fprintf(stderr, " mac %x/%x", a.macflag, b.macflag);
        if (a.statusflag != b.statusflag) std::fprintf(stderr, " status %x/%x", a.statusflag, b.statusflag);
        std::fprintf(stderr, " (the original's / the port's)\n");
    }
    if ((calls & (calls - 1)) == 0 && calls >= 1024)
        std::fprintf(stderr, "[update-vu0] %d micro calls checked, %d differ\n", calls, bad);
}

void native_entry(VUState& s, uint32_t start) {
    if (start == 0x1a3) vu0_euler_rows(s);
    else vu0_sin_cos(s, start == 0x190);
}

// QMTC2 of a GPR into a VU0 register (its four words)
void qmtc2(VUVector& d, const u128& g) {
    d.u[0] = static_cast<uint32_t>(g.lo);
    d.u[1] = static_cast<uint32_t>(g.lo >> 32);
    d.u[2] = static_cast<uint32_t>(g.hi);
    d.u[3] = static_cast<uint32_t>(g.hi >> 32);
}
u128 qmfc2(const VUVector& v) {
    return {(static_cast<uint64_t>(v.u[1]) << 32) | v.u[0], (static_cast<uint64_t>(v.u[3]) << 32) | v.u[2]};
}
void lqc2(VUVector& d, uint32_t addr) {
    addr &= ~15u;
    for (int l = 0; l < 4; ++l) d.u[l] = rc::rd<uint32_t>(addr + 4u * l);
}
void sqc2(uint32_t addr, const VUVector& v) {
    addr &= ~15u;
    for (int l = 0; l < 4; ++l) rc::wr<uint32_t>(addr + 4u * l, v.u[l]);
}

// cos / sin (f12) -> f0: mfc1 at, f12; qmtc2 at, vf1; vcallms; qmfc2.I at, vf1; mtc1 at, f0 (at keeps the register's upper half)
void sin_cos_ee(rc::Ctx& c, uint32_t start) {
    VUState& s = vu0::global().st;
    c.set32(1, static_cast<int32_t>(vun::u_of(c.fpr[12])));
    if (vu0::running()) vu0::drain();
    qmtc2(s.vf[1], c.gpr[1]);
    run_checked(start, native_entry);
    c.gpr[1] = qmfc2(s.vf[1]);
    c.fpr[0] = vun::f_of(s.vf[1].u[0]);
}

}  // namespace

// orig: L1:0x002e3a48 (the same code in every level and the front end; the images' table's "vu0_tan")
// f0 = cos(f12) by VU0's micro 0x190
void vu0_cos(rc::Ctx& c) { sin_cos_ee(c, 0x190); }
// orig: L1:0x002e3a60
// f0 = sin(f12) by VU0's micro 0x192
void vu0_sin(rc::Ctx& c) { sin_cos_ee(c, 0x192); }

// orig: L1:0x002e3cb8
// a0's rows 0..2 = the rotation of the Euler angles at a1 (micro 0x1a3); at = vf20
void euler_rows(rc::Ctx& c) {
    VUState& s = vu0::global().st;
    if (vu0::running()) vu0::drain();
    lqc2(s.vf[1], c.r32(5));
    run_checked(0x1a3, native_entry);
    c.gpr[1] = qmfc2(s.vf[20]);
    const uint32_t a0 = c.r32(4);
    sqc2(a0, s.vf[20]);
    sqc2(a0 + 0x10, s.vf[21]);
    sqc2(a0 + 0x20, s.vf[22]);
}
// orig: L1:0x002e3cd8
// the same, and row 3 = vf23 (vf0: the matrix's translation 0, w 1)
void euler_matrix(rc::Ctx& c) {
    euler_rows(c);
    sqc2(c.r32(4) + 0x30, vu0::global().st.vf[23]);
}

// the micro program's entry run at once (the moby transform's VCALLMS 0x1a3): checked as the others with RAC2_UPDATE_VU0_CHECK
void vu0_run_angles(uint32_t start) { run_checked(start, native_entry); }

void update_vu0_register() {
    using rc::Ret;
    // (RAC2_GENERATED naming one keeps the generated copies, as for the table's ports)
    const std::string gen = std::string(",") + (std::getenv("RAC2_GENERATED") != nullptr ? std::getenv("RAC2_GENERATED") : "") + ",";
    auto reg = [&gen](uint32_t addr, rc::Fn port, const char* name, Ret ret) {
        if (gen.find(std::string(",") + name + ",") != std::string::npos) {
            std::fprintf(stderr, "[port] %s: the generated copies (RAC2_GENERATED)\n", name);
            return;
        }
        rc::register_port("level01", addr, port, name, ret);
    };
    reg(0x002e3a48u, vu0_cos, "vu0_cos", Ret::Float);
    reg(0x002e3a60u, vu0_sin, "vu0_sin", Ret::Float);
    reg(0x002e3cb8u, euler_rows, "euler_rows", Ret::None);
    reg(0x002e3cd8u, euler_matrix, "euler_matrix", Ret::None);
}

}  // namespace rac2::game
