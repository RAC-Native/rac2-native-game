// VU0's angle program (micro 0x190..0x1ed, its code's hash 115121753a51f441; docs/native-update.md) run as straight C++ on VU0's
// registers, without the micro program's cycle-by-cycle pipeline (runtime/vu/vu0.cpp, the generated program
// build/gen/vu0/p115121753a51f441.cpp): its entries
//   0x190 cos(vf1.x) -> vf1.x, 0x192 sin(vf1.x) -> vf1.x (a polynomial of degree 9 on the angle folded into [-pi/2, pi/2]),
//   0x1a3 the rotation rows vf20..vf22 (vf23 = vf0) of the Euler angles vf1.xyz, x first, a zero angle's rotation skipped.
// The EE code waits for the program's end before it reads its results (QMFC2.I, or a macro op), and runs nothing on the
// registers the program uses meanwhile, so running it at once at the VCALLMS gives what the micro program gives: every
// register it writes (vf, vi, ACC, I) and the MAC and status flags, bit for bit (RAC2_UPDATE_VU0_CHECK=1 compares each call
// with the generated program). Its callers ported here: the engine's cos / sin (L1 0x2e3a48 / 0x2e3a60) and Euler rows
// (0x2e3cb8 / 0x2e3cd8), and the moby transform (update_mobys.cpp).
#include "game/update.h"

#include "game/ports.h"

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

using vun::cop;
using vun::copf;
using vun::f_of;
using vun::fmax_u;
using vun::fmin_u;

constexpr uint32_t kHalfPi = 0x3fc90fdau, kPi = 0x40490fdau, kMinusPi = 0xc0490fdau;
constexpr uint32_t kC3 = 0xbe2aaaa4u, kC5 = 0x3c08873eu, kC7 = 0xb94fb21du, kC9 = 0x362e9c14u;  // (-1/3!, 1/5!, -1/7!, 1/9!)

// The FMAC ops' results and flags as the generated program's macw / macclr / status give them, the flags kept in locals: `mac` the
// current op's MAC flag (its lanes'; the others cleared, as macclr does), `all` every op's OR'd (the status flag's sticky bits are
// its kinds); VU0's flags written once at the end (finish).
struct Ops {
    VUState& s;
    uint32_t mac = 0, all = 0;
    // a result lane through the MAC flags: its sign; a zero (Z), a denormal (Z and U: its sign kept), an overflow (O: the signed
    // largest float)
    VUN_INLINE uint32_t r(int l, float v) {
        const uint32_t u = vun::u_of(v), sh = 3u - static_cast<uint32_t>(l), e = u & 0x7f800000u;
        mac |= (u >> 31) << (4 + sh);
        if (e - 0x00800000u < 0x7f000000u) return u;
        if (e == 0) {
            mac |= ((u & 0x7fffffu) != 0 ? 0x101u : 1u) << sh;
            return u & 0x80000000u;
        }
        mac |= 0x1000u << sh;
        return (u & 0x80000000u) | 0x7f7fffffu;
    }
    VUN_INLINE void begin() { mac = 0; }
    VUN_INLINE void end() { all |= mac; }
    void one(VUVector& d, float v) {  // (.x)
        begin();
        d.u[0] = r(0, v);
        end();
    }
    float x(int reg) const { return cop(s.vf[reg].u[0]); }
    float ax() const { return cop(s.acc.u[0]); }
    // a register's lanes M (bit l: lane l) set to fs.lane * ft.k (VMULk with vf0 operands)
    template <int M>
    void mulbc(VUVector& d, const VUVector& a, float b) {
        begin();
        uint32_t res[4];
        for (int l = 0; l < 4; ++l)
            if ((M >> l) & 1) res[l] = r(l, cop(a.u[l]) * b);
        for (int l = 0; l < 4; ++l)
            if ((M >> l) & 1) d.u[l] = res[l];
        end();
    }
    // a lane set to a + b (VADDw / VADDx / VSUB on one lane)
    void lane(VUVector& d, int l, float v) {
        begin();
        d.u[l] = r(l, v);
        end();
    }
    // VU0's MAC flag (the last op's) and status flag (its kinds, and the sticky bits of all of them added)
    static uint32_t kinds(uint32_t m) {
        return ((m & 0x000fu) != 0 ? 1u : 0u) | ((m & 0x00f0u) != 0 ? 2u : 0u) | ((m & 0x0f00u) != 0 ? 4u : 0u) | ((m & 0xf000u) != 0 ? 8u : 0u);
    }
    void finish() {
        s.macflag = mac;
        s.statusflag = (s.statusflag & 0xfc0u) | kinds(mac) | (kinds(all) << 6);
    }
};

// the subroutine at 0x1c4 (BAL vi15 from 0x1ac / 0x1b4 / 0x1bc, back by JR vi15 at 0x1e3): vf1.x = sin(vf1.x), vf2.x = cos(vf1.x)
// (the angle and the angle + pi/2 folded into [-pi/2, pi/2] by MINI / MAX against +-pi - itself, then the odd polynomial)
void sincos(Ops& o) {
    VUState& s = o.s;
    s.i = f_of(kHalfPi);
    o.one(s.vf[11], o.x(1) + copf(s.i));  // 0x1c5 vaddi.x vf11, vf1, I
    s.i = f_of(kPi);
    o.one(s.vf[5], o.x(0) + copf(s.i));   // 0x1c6
    s.i = f_of(kMinusPi);
    o.one(s.vf[6], o.x(0) + copf(s.i));   // 0x1c7
    o.one(s.vf[2], o.x(5) - o.x(1));      // 0x1c8
    o.one(s.vf[12], o.x(5) - o.x(11));    // 0x1c9
    o.one(s.vf[3], o.x(6) - o.x(1));      // 0x1ca
    o.one(s.vf[13], o.x(6) - o.x(11));    // 0x1cb
    s.vf[1].u[0] = fmin_u(s.vf[1].u[0], s.vf[2].u[0]);     // 0x1cc vminii.x
    s.vf[11].u[0] = fmin_u(s.vf[11].u[0], s.vf[12].u[0]);  // 0x1cd
    s.vf[1].u[0] = fmax_u(s.vf[1].u[0], s.vf[3].u[0]);     // 0x1ce vmax.x
    s.vf[11].u[0] = fmax_u(s.vf[11].u[0], s.vf[13].u[0]);  // 0x1cf
    o.one(s.vf[2], o.x(1) * o.x(1));      // 0x1d0 x^2
    o.one(s.vf[12], o.x(11) * o.x(11));
    o.one(s.vf[3], o.x(1) * o.x(2));      // 0x1d2 x^3
    o.one(s.vf[13], o.x(11) * o.x(12));
    o.one(s.vf[4], o.x(3) * o.x(2));      // 0x1d4 x^5
    o.one(s.vf[14], o.x(13) * o.x(12));
    o.one(s.vf[5], o.x(4) * o.x(2));      // 0x1d6 x^7
    o.one(s.vf[15], o.x(14) * o.x(12));
    o.one(s.vf[6], o.x(5) * o.x(2));      // 0x1d8 x^9
    o.one(s.vf[16], o.x(15) * o.x(12));
    o.one(s.acc, o.x(1) * cop(s.vf[0].u[3]));  // 0x1da vmulaw.x ACC, vf1, vf0
    s.i = f_of(kC3);
    o.one(s.acc, o.ax() + o.x(3) * copf(s.i));  // 0x1db vmaddai.x
    s.i = f_of(kC5);
    o.one(s.acc, o.ax() + o.x(4) * copf(s.i));
    s.i = f_of(kC7);
    o.one(s.acc, o.ax() + o.x(5) * copf(s.i));
    s.i = f_of(kC9);
    o.one(s.vf[1], o.ax() + o.x(6) * copf(s.i));  // 0x1de: sin
    o.one(s.acc, o.x(11) * cop(s.vf[0].u[3]));    // 0x1df
    s.i = f_of(kC3);
    o.one(s.acc, o.ax() + o.x(13) * copf(s.i));
    s.i = f_of(kC5);
    o.one(s.acc, o.ax() + o.x(14) * copf(s.i));
    s.i = f_of(kC7);
    o.one(s.acc, o.ax() + o.x(15) * copf(s.i));
    s.i = f_of(kC9);
    o.one(s.vf[2], o.ax() + o.x(16) * copf(s.i));  // 0x1e3 (JR vi15): cos
}

// the subroutine at 0x1e5 (BAL vi15 from 0x1b8 / 0x1c0, back by JR vi15 at 0x1ec, its delay slot 0x1ed): each of the rows vf20,
// vf21, vf22 times the rotation vf24..vf26 (ACC = vf24 * r.x + vf25 * r.y, then r = ACC + vf26 * r.z, four lanes)
void rows_times(Ops& o) {
    VUState& s = o.s;
    float m24[4], m25[4], m26[4];
    for (int l = 0; l < 4; ++l) {
        m24[l] = cop(s.vf[24].u[l]);
        m25[l] = cop(s.vf[25].u[l]);
        m26[l] = cop(s.vf[26].u[l]);
    }
    for (const int row : {20, 21, 22}) {
        const float rx = cop(s.vf[row].u[0]), ry = cop(s.vf[row].u[1]), rz = cop(s.vf[row].u[2]);
        float acc[4];
        o.begin();
        for (int l = 0; l < 4; ++l) acc[l] = cop(o.r(l, m24[l] * rx));
        o.end();
        o.begin();
        for (int l = 0; l < 4; ++l) acc[l] = cop(o.r(l, acc[l] + m25[l] * ry));
        o.end();
        for (int l = 0; l < 4; ++l) s.acc.u[l] = vun::u_of(acc[l]);
        o.begin();
        for (int l = 0; l < 4; ++l) s.vf[row].u[l] = o.r(l, acc[l] + m26[l] * rz);
        o.end();
    }
}

// VMR32.xyzw of vf0: (0, 0, 1, 0)
void vmr32_vf0(VUState& s, VUVector& d) {
    const VUVector z = s.vf[0];
    d.u[0] = z.u[1];
    d.u[1] = z.u[2];
    d.u[2] = z.u[3];
    d.u[3] = z.u[0];
}

}  // namespace

// orig: (vu0 micro) 0x192 and 0x190 (0x190: I = pi/2, vf1.x += I, then 0x192's)
void vu0_sin_cos(VUState& s, bool cos) {
    Ops o{s};
    if (cos) {
        s.i = f_of(kHalfPi);
        o.one(s.vf[1], o.x(1) + copf(s.i));
    }
    s.i = f_of(kPi);
    o.one(s.vf[5], o.x(0) + copf(s.i));  // 0x193
    s.i = f_of(kMinusPi);
    o.one(s.vf[6], o.x(0) + copf(s.i));  // 0x194
    o.one(s.vf[2], o.x(5) - o.x(1));
    o.one(s.vf[3], o.x(6) - o.x(1));
    s.vf[1].u[0] = fmin_u(s.vf[1].u[0], s.vf[2].u[0]);  // 0x197
    s.vf[1].u[0] = fmax_u(s.vf[1].u[0], s.vf[3].u[0]);
    o.one(s.vf[2], o.x(1) * o.x(1));  // 0x199
    o.one(s.vf[3], o.x(1) * o.x(2));
    o.one(s.vf[4], o.x(3) * o.x(2));
    o.one(s.vf[5], o.x(4) * o.x(2));
    o.one(s.vf[6], o.x(5) * o.x(2));
    o.one(s.acc, o.x(1) * cop(s.vf[0].u[3]));  // 0x19e
    s.i = f_of(kC3);
    o.one(s.acc, o.ax() + o.x(3) * copf(s.i));
    s.i = f_of(kC5);
    o.one(s.acc, o.ax() + o.x(4) * copf(s.i));
    s.i = f_of(kC7);
    o.one(s.acc, o.ax() + o.x(5) * copf(s.i));  // 0x1a1 (E bit)
    s.i = f_of(kC9);
    o.one(s.vf[1], o.ax() + o.x(6) * copf(s.i));  // 0x1a2
    o.finish();
    s.mac_visible = s.macflag;
    s.status_visible = s.statusflag;
}

// orig: (vu0 micro) 0x1a3
void vu0_euler_rows(VUState& s) {
    Ops o{s};
    // 0x1a3: vf22 = vmr32(vf0); vf31.xyz = vf1 + vf0 (the angles' MAC flags: a zero angle's Z bit, read at 0x1a7)
    vmr32_vf0(s, s.vf[22]);
    o.begin();
    {
        uint32_t res[3];
        for (int l = 0; l < 3; ++l) res[l] = o.r(l, cop(s.vf[1].u[l]) + cop(s.vf[0].u[l]));
        for (int l = 0; l < 3; ++l) s.vf[31].u[l] = res[l];
    }
    o.end();
    const uint32_t angles_mac = o.mac;
    s.vi[11] = 8;                                           // 0x1a4
    o.mulbc<14>(s.vf[20], s.vf[0], cop(s.vf[0].u[0]));     // vmulx.yzw vf20, vf0, vf0
    s.vi[12] = 4;                                           // 0x1a5
    o.mulbc<13>(s.vf[21], s.vf[0], cop(s.vf[0].u[0]));     // vmulx.xzw vf21, vf0, vf0
    s.vi[13] = 2;                                           // 0x1a6
    o.lane(s.vf[20], 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3]));  // vaddw.x vf20, vf0, vf0
    s.vi[10] = static_cast<int16_t>(angles_mac & 0xffff);  // 0x1a7 fmor vi10, vi0 (the MAC flags of 0x1a3)
    o.lane(s.vf[21], 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3]));  // vaddw.y vf21, vf0, vf0
    s.vi[11] = static_cast<int16_t>(s.vi[11] & s.vi[10]);  // 0x1a8
    s.vi[12] = static_cast<int16_t>(s.vi[12] & s.vi[10]);  // 0x1a9
    o.mulbc<15>(s.vf[24], s.vf[0], cop(s.vf[0].u[0]));     // 0x1aa vmulx vf24 (ibne vi0, vi11, 0x1b2)
    const bool skip_x = s.vi[11] != 0;
    s.vi[13] = static_cast<int16_t>(s.vi[13] & s.vi[10]);  // 0x1ab (the delay slot)
    o.mulbc<15>(s.vf[25], s.vf[0], cop(s.vf[0].u[0]));
    if (!skip_x) {
        s.vi[15] = 0x1ae;  // 0x1ac bal vi15, 0x1c4
        sincos(o);
        o.lane(s.vf[21], 1, cop(s.vf[0].u[1]) + o.x(2));  // 0x1ae: the x rotation into the identity rows
        o.lane(s.vf[21], 2, cop(s.vf[0].u[2]) + o.x(1));
        o.lane(s.vf[22], 2, cop(s.vf[0].u[2]) + o.x(2));
        o.lane(s.vf[22], 1, cop(s.vf[0].u[1]) - o.x(1));
    }
    o.lane(s.vf[1], 0, cop(s.vf[0].u[0]) + cop(s.vf[31].u[1]));  // 0x1b2 (ibne vi0, vi12, 0x1ba): the y angle
    if (s.vi[12] == 0) {
        s.vi[15] = 0x1b6;                                    // 0x1b4 bal vi15, 0x1c4
        o.mulbc<15>(s.vf[26], s.vf[0], cop(s.vf[0].u[0]));
        o.lane(s.vf[25], 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3]));  // 0x1b5 (the delay slot)
        sincos(o);
        o.lane(s.vf[24], 0, cop(s.vf[0].u[0]) + o.x(2));    // 0x1b6
        o.lane(s.vf[24], 2, cop(s.vf[0].u[2]) - o.x(1));
        s.vi[15] = 0x1ba;                                    // 0x1b8 bal vi15, 0x1e5
        o.lane(s.vf[26], 2, cop(s.vf[0].u[2]) + o.x(2));
        o.lane(s.vf[26], 0, cop(s.vf[0].u[0]) + o.x(1));    // 0x1b9 (the delay slot)
        rows_times(o);
    }
    o.lane(s.vf[1], 0, cop(s.vf[0].u[0]) + cop(s.vf[31].u[2]));  // 0x1ba (ibne vi0, vi13, 0x1c2): the z angle
    vmr32_vf0(s, s.vf[26]);                                  // 0x1bb (the delay slot)
    if (s.vi[13] == 0) {
        s.vi[15] = 0x1be;                                    // 0x1bc bal vi15, 0x1c4
        o.mulbc<15>(s.vf[24], s.vf[0], cop(s.vf[0].u[0]));
        o.mulbc<15>(s.vf[25], s.vf[0], cop(s.vf[0].u[0]));  // 0x1bd (the delay slot)
        sincos(o);
        o.lane(s.vf[24], 0, cop(s.vf[0].u[0]) + o.x(2));    // 0x1be
        o.lane(s.vf[24], 1, cop(s.vf[0].u[1]) + o.x(1));
        s.vi[15] = 0x1c2;                                    // 0x1c0 bal vi15, 0x1e5
        o.lane(s.vf[25], 1, cop(s.vf[0].u[1]) + o.x(2));
        o.lane(s.vf[25], 0, cop(s.vf[0].u[0]) - o.x(1));    // 0x1c1 (the delay slot)
        rows_times(o);
    }
    s.vf[23] = s.vf[0];  // 0x1c2 (E bit) vmove vf23, vf0
    o.finish();
    s.mac_visible = s.macflag;
    s.status_visible = s.statusflag;
}

namespace {

// RAC2_UPDATE_VU0_CHECK=1: each call also runs the generated micro program from the same state, and the two states compared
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
    c.fpr[0] = f_of(s.vf[1].u[0]);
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
