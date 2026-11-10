// The ties' lighting's VU0 micro program (world_tie_lighting, world_tie.cpp: VCALLMS 0x58, 0x84, 0xb0 -- micro 0x058..0x0c8 of the
// image the level loads, fce451ebf0c49264's, its code checked below) as straight C++ on four lanes, run at the VCALLMS as vu0::call
// runs it (to its end at once): every register the program writes (vf, ACC, I, Q) and the MAC and status flags, bit for bit,
// without the micro program's cycle-by-cycle pipeline (0x0b0's run past 0x0b0 had no port: the interpreter ran it). The three entries are
// straight runs, no branch:
//   0x058 / 0x084: four instances each (vf1..vf4 / vf5..vf8 in and out) through vf24..vf26 and vf27..vf29, vf13..vf16 added,
//   the MAX with vf17..vf20 / vf30's products, a MINI with I (0x478000f3),
//   0x0b0: one more (ITOF, FTOI) with an RSQRT whose Q the run's later ops read.
// Each op's operands and result clamped as vu2cpp's (vun's cop4 / fin; an operand one of the run's own ops wrote is clamped
// already), no fused multiply-add; the MAC flag the last FMAC op's, the status flag's sticky bits every op's (vun::FinAcc), RSQRT's
// D / I bits set at its issue as the generated code's status_efu.
// Transcribed from vu2cpp.py's lane-by-lane form of the image's code (one statement per instruction, its address beside it).
// RAC2_TIE_LIGHT_CHECK=1: each call also runs vu0::call from the same state, the two compared (stderr); RAC2_TIE_LIGHT_SELFTEST=<n>
// (testing): n random states per entry through both at the first call, and their times; RAC2_GENERATED=world_tie_light: vu0::call
// instead.
#include "game/ports.h"
#include "game/vu_lanes.h"

#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace rac2::game {

namespace {

using namespace vun;

// micro 0x058..0x0c8 as the image holds them (the native runs only while VU0's micro memory has these)
constexpr uint64_t kCode[0xc9 - 0x58] = {
    0x8181085a478000f3ull, 0x0182109a8000033cull, 0x018318da8000033cull, 0x0184211a8000033cull,
    0x01e1c1bc8000033cull, 0x01e1c8bd8000033cull, 0x01e1d04b8000033cull, 0x01e2c1bc8000033cull,
    0x01e2c8bd8000033cull, 0x01e2d08b8000033cull, 0x01e3c1bc8000033cull, 0x01e3c8bd8000033cull,
    0x01e3d0cb8000033cull, 0x01e4c1bc8000033cull, 0x01e4c8bd8000033cull, 0x01e4d10b8000033cull,
    0x01de0c6a8000033cull, 0x01de14aa8000033cull, 0x01de1cea8000033cull, 0x01de252a8000033cull,
    0x01d1086b8000033cull, 0x01d210ab8000033cull, 0x01d318eb8000033cull, 0x01d4212b8000033cull,
    0x01e049bf8000033cull, 0x01e1d8bc8000033cull, 0x01e1e0bd8000033cull, 0x01e1e84a8000033cull,
    0x01e051bf8000033cull, 0x01e2d8bc8000033cull, 0x01e2e0bd8000033cull, 0x01e2e88a8000033cull,
    0x01e059bf8000033cull, 0x01e3d8bc8000033cull, 0x01e3e0bd8000033cull, 0x01e3e8ca8000033cull,
    0x01e061bf8000033cull, 0x01e4d8bc8000033cull, 0x01e4e0bd8000033cull, 0x01e4e90a8000033cull,
    0x01c0085f8000033cull, 0x01c0109f8000033cull, 0x41c018df8000033cull, 0x01c0211f8000033cull,
    0x8185295a478000f3ull, 0x0186319a8000033cull, 0x018739da8000033cull, 0x0188421a8000033cull,
    0x01e5c1bc8000033cull, 0x01e5c8bd8000033cull, 0x01e5d14b8000033cull, 0x01e6c1bc8000033cull,
    0x01e6c8bd8000033cull, 0x01e6d18b8000033cull, 0x01e7c1bc8000033cull, 0x01e7c8bd8000033cull,
    0x01e7d1cb8000033cull, 0x01e8c1bc8000033cull, 0x01e8c8bd8000033cull, 0x01e8d20b8000033cull,
    0x01de2c6a8000033cull, 0x01de34aa8000033cull, 0x01de3cea8000033cull, 0x01de452a8000033cull,
    0x01d1296b8000033cull, 0x01d231ab8000033cull, 0x01d339eb8000033cull, 0x01d4422b8000033cull,
    0x01e069bf8000033cull, 0x01e5d8bc8000033cull, 0x01e5e0bd8000033cull, 0x01e5e94a8000033cull,
    0x01e071bf8000033cull, 0x01e6d8bc8000033cull, 0x01e6e0bd8000033cull, 0x01e6e98a8000033cull,
    0x01e079bf8000033cull, 0x01e7d8bc8000033cull, 0x01e7e0bd8000033cull, 0x01e7e9ca8000033cull,
    0x01e081bf8000033cull, 0x01e8d8bc8000033cull, 0x01e8e0bd8000033cull, 0x01e8ea0a8000033cull,
    0x01c0295f8000033cull, 0x01c0319f8000033cull, 0x41c039df8000033cull, 0x01c0421f8000033cull,
    0x01005b508009cbbeull, 0x01c5293c8000033cull, 0x0186319a8000033cull, 0x01c452ea8000033cull,
    0x01cd40988000033cull, 0x01e5e1bc8000033cull, 0x01e5e8bd8000033cull, 0x01e5f0be8000033cull,
    0x01c1117c8000033cull, 0x01e0f8cb8000033cull, 0x01e6a9bc8000033cull, 0x01e6b0bd8000033cull,
    0x01e6b90b8000033cull, 0x01004a5c8000033cull, 0x01c3d2ac8000033cull, 0x01e05adc8000033cull,
    0x0029d2448000033cull, 0x01ca532a8000033cull, 0x01c9da1b8000033cull, 0x0029c1db8000033cull,
    0x010b583d8000033cull, 0x010bcaca8000033cull, 0x010c603d8000033cull, 0x410cca4a8000033cull,
    0x01075ac38000033cull,
};

// micro 0x058..0x083
void micro_58(VUState& s) {
    FinAcc a{_mm_setzero_si128(), _mm_setzero_si128(), _mm_setzero_si128(), _mm_setzero_si128()};
    { const I4 r = fin_acc<3>(a, vmul(vun::cop4(ld4(s.vf[1])), vun::cop4(VUN_BC(ld4(s.vf[1]), 2)))); st4m<3>(s.vf[1], r); }  // 0x058
    s.i = f_of(0x478000f3u);  // 0x058
    { const I4 r = fin_acc<3>(a, vmul(vun::cop4(ld4(s.vf[2])), vun::cop4(VUN_BC(ld4(s.vf[2]), 2)))); st4m<3>(s.vf[2], r); }  // 0x059
    { const I4 r = fin_acc<3>(a, vmul(vun::cop4(ld4(s.vf[3])), vun::cop4(VUN_BC(ld4(s.vf[3]), 2)))); st4m<3>(s.vf[3], r); }  // 0x05a
    { const I4 r = fin_acc<3>(a, vmul(vun::cop4(ld4(s.vf[4])), vun::cop4(VUN_BC(ld4(s.vf[4]), 2)))); st4m<3>(s.vf[4], r); }  // 0x05b
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[24])), VUN_BC(ld4(s.vf[1]), 0))); st4m<15>(s.acc, r); }  // 0x05c
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[25])), VUN_BC(ld4(s.vf[1]), 1)))); st4m<15>(s.acc, r); }  // 0x05d
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[26])), vun::cop4(VUN_BC(ld4(s.vf[1]), 3))))); st4m<15>(s.vf[1], r); }  // 0x05e
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[24])), VUN_BC(ld4(s.vf[2]), 0))); st4m<15>(s.acc, r); }  // 0x05f
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[25])), VUN_BC(ld4(s.vf[2]), 1)))); st4m<15>(s.acc, r); }  // 0x060
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[26])), vun::cop4(VUN_BC(ld4(s.vf[2]), 3))))); st4m<15>(s.vf[2], r); }  // 0x061
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[24])), VUN_BC(ld4(s.vf[3]), 0))); st4m<15>(s.acc, r); }  // 0x062
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[25])), VUN_BC(ld4(s.vf[3]), 1)))); st4m<15>(s.acc, r); }  // 0x063
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[26])), vun::cop4(VUN_BC(ld4(s.vf[3]), 3))))); st4m<15>(s.vf[3], r); }  // 0x064
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[24])), VUN_BC(ld4(s.vf[4]), 0))); st4m<15>(s.acc, r); }  // 0x065
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[25])), VUN_BC(ld4(s.vf[4]), 1)))); st4m<15>(s.acc, r); }  // 0x066
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[26])), vun::cop4(VUN_BC(ld4(s.vf[4]), 3))))); st4m<15>(s.vf[4], r); }  // 0x067
    { const I4 r = fin_acc<7>(a, vmul(ld4(s.vf[1]), vun::cop4(ld4(s.vf[30])))); st4m<7>(s.vf[17], r); }  // 0x068
    { const I4 r = fin_acc<7>(a, vmul(ld4(s.vf[2]), vun::cop4(ld4(s.vf[30])))); st4m<7>(s.vf[18], r); }  // 0x069
    { const I4 r = fin_acc<7>(a, vmul(ld4(s.vf[3]), vun::cop4(ld4(s.vf[30])))); st4m<7>(s.vf[19], r); }  // 0x06a
    { const I4 r = fin_acc<7>(a, vmul(ld4(s.vf[4]), vun::cop4(ld4(s.vf[30])))); st4m<7>(s.vf[20], r); }  // 0x06b
    { const I4 r = vl::vmax(ld4(s.vf[1]), ld4(s.vf[17])); st4m<7>(s.vf[1], r); }  // 0x06c
    { const I4 r = vl::vmax(ld4(s.vf[2]), ld4(s.vf[18])); st4m<7>(s.vf[2], r); }  // 0x06d
    { const I4 r = vl::vmax(ld4(s.vf[3]), ld4(s.vf[19])); st4m<7>(s.vf[3], r); }  // 0x06e
    { const I4 r = vl::vmax(ld4(s.vf[4]), ld4(s.vf[20])); st4m<7>(s.vf[4], r); }  // 0x06f
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[9])), VUN_BC(ld4(s.vf[0]), 3))); st4m<15>(s.acc, r); }  // 0x070
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[27])), VUN_BC(ld4(s.vf[1]), 0)))); st4m<15>(s.acc, r); }  // 0x071
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[28])), VUN_BC(ld4(s.vf[1]), 1)))); st4m<15>(s.acc, r); }  // 0x072
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[29])), VUN_BC(ld4(s.vf[1]), 2)))); st4m<15>(s.vf[1], r); }  // 0x073
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[10])), VUN_BC(ld4(s.vf[0]), 3))); st4m<15>(s.acc, r); }  // 0x074
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[27])), VUN_BC(ld4(s.vf[2]), 0)))); st4m<15>(s.acc, r); }  // 0x075
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[28])), VUN_BC(ld4(s.vf[2]), 1)))); st4m<15>(s.acc, r); }  // 0x076
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[29])), VUN_BC(ld4(s.vf[2]), 2)))); st4m<15>(s.vf[2], r); }  // 0x077
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[11])), VUN_BC(ld4(s.vf[0]), 3))); st4m<15>(s.acc, r); }  // 0x078
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[27])), VUN_BC(ld4(s.vf[3]), 0)))); st4m<15>(s.acc, r); }  // 0x079
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[28])), VUN_BC(ld4(s.vf[3]), 1)))); st4m<15>(s.acc, r); }  // 0x07a
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[29])), VUN_BC(ld4(s.vf[3]), 2)))); st4m<15>(s.vf[3], r); }  // 0x07b
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[12])), VUN_BC(ld4(s.vf[0]), 3))); st4m<15>(s.acc, r); }  // 0x07c
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[27])), VUN_BC(ld4(s.vf[4]), 0)))); st4m<15>(s.acc, r); }  // 0x07d
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[28])), VUN_BC(ld4(s.vf[4]), 1)))); st4m<15>(s.acc, r); }  // 0x07e
    FlagRegs f;
    f.statusflag = s.statusflag;
    { const I4 r = fin_end<15>(f, a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[29])), VUN_BC(ld4(s.vf[4]), 2)))); st4m<15>(s.vf[4], r); }  // 0x07f
    s.macflag = f.macflag;
    s.statusflag = f.statusflag;
    { const I4 r = vl::vmin(ld4(s.vf[1]), vun::bits4(vun::u_of(s.i))); st4m<7>(s.vf[1], r); }  // 0x080
    { const I4 r = vl::vmin(ld4(s.vf[2]), vun::bits4(vun::u_of(s.i))); st4m<7>(s.vf[2], r); }  // 0x081
    { const I4 r = vl::vmin(ld4(s.vf[3]), vun::bits4(vun::u_of(s.i))); st4m<7>(s.vf[3], r); }  // 0x082
    { const I4 r = vl::vmin(ld4(s.vf[4]), vun::bits4(vun::u_of(s.i))); st4m<7>(s.vf[4], r); }  // 0x083
}
// micro 0x084..0x0af
void micro_84(VUState& s) {
    FinAcc a{_mm_setzero_si128(), _mm_setzero_si128(), _mm_setzero_si128(), _mm_setzero_si128()};
    { const I4 r = fin_acc<3>(a, vmul(vun::cop4(ld4(s.vf[5])), vun::cop4(VUN_BC(ld4(s.vf[5]), 2)))); st4m<3>(s.vf[5], r); }  // 0x084
    s.i = f_of(0x478000f3u);  // 0x084
    { const I4 r = fin_acc<3>(a, vmul(vun::cop4(ld4(s.vf[6])), vun::cop4(VUN_BC(ld4(s.vf[6]), 2)))); st4m<3>(s.vf[6], r); }  // 0x085
    { const I4 r = fin_acc<3>(a, vmul(vun::cop4(ld4(s.vf[7])), vun::cop4(VUN_BC(ld4(s.vf[7]), 2)))); st4m<3>(s.vf[7], r); }  // 0x086
    { const I4 r = fin_acc<3>(a, vmul(vun::cop4(ld4(s.vf[8])), vun::cop4(VUN_BC(ld4(s.vf[8]), 2)))); st4m<3>(s.vf[8], r); }  // 0x087
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[24])), VUN_BC(ld4(s.vf[5]), 0))); st4m<15>(s.acc, r); }  // 0x088
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[25])), VUN_BC(ld4(s.vf[5]), 1)))); st4m<15>(s.acc, r); }  // 0x089
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[26])), vun::cop4(VUN_BC(ld4(s.vf[5]), 3))))); st4m<15>(s.vf[5], r); }  // 0x08a
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[24])), VUN_BC(ld4(s.vf[6]), 0))); st4m<15>(s.acc, r); }  // 0x08b
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[25])), VUN_BC(ld4(s.vf[6]), 1)))); st4m<15>(s.acc, r); }  // 0x08c
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[26])), vun::cop4(VUN_BC(ld4(s.vf[6]), 3))))); st4m<15>(s.vf[6], r); }  // 0x08d
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[24])), VUN_BC(ld4(s.vf[7]), 0))); st4m<15>(s.acc, r); }  // 0x08e
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[25])), VUN_BC(ld4(s.vf[7]), 1)))); st4m<15>(s.acc, r); }  // 0x08f
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[26])), vun::cop4(VUN_BC(ld4(s.vf[7]), 3))))); st4m<15>(s.vf[7], r); }  // 0x090
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[24])), VUN_BC(ld4(s.vf[8]), 0))); st4m<15>(s.acc, r); }  // 0x091
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[25])), VUN_BC(ld4(s.vf[8]), 1)))); st4m<15>(s.acc, r); }  // 0x092
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[26])), vun::cop4(VUN_BC(ld4(s.vf[8]), 3))))); st4m<15>(s.vf[8], r); }  // 0x093
    { const I4 r = fin_acc<7>(a, vmul(ld4(s.vf[5]), vun::cop4(ld4(s.vf[30])))); st4m<7>(s.vf[17], r); }  // 0x094
    { const I4 r = fin_acc<7>(a, vmul(ld4(s.vf[6]), vun::cop4(ld4(s.vf[30])))); st4m<7>(s.vf[18], r); }  // 0x095
    { const I4 r = fin_acc<7>(a, vmul(ld4(s.vf[7]), vun::cop4(ld4(s.vf[30])))); st4m<7>(s.vf[19], r); }  // 0x096
    { const I4 r = fin_acc<7>(a, vmul(ld4(s.vf[8]), vun::cop4(ld4(s.vf[30])))); st4m<7>(s.vf[20], r); }  // 0x097
    { const I4 r = vl::vmax(ld4(s.vf[5]), ld4(s.vf[17])); st4m<7>(s.vf[5], r); }  // 0x098
    { const I4 r = vl::vmax(ld4(s.vf[6]), ld4(s.vf[18])); st4m<7>(s.vf[6], r); }  // 0x099
    { const I4 r = vl::vmax(ld4(s.vf[7]), ld4(s.vf[19])); st4m<7>(s.vf[7], r); }  // 0x09a
    { const I4 r = vl::vmax(ld4(s.vf[8]), ld4(s.vf[20])); st4m<7>(s.vf[8], r); }  // 0x09b
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[13])), VUN_BC(ld4(s.vf[0]), 3))); st4m<15>(s.acc, r); }  // 0x09c
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[27])), VUN_BC(ld4(s.vf[5]), 0)))); st4m<15>(s.acc, r); }  // 0x09d
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[28])), VUN_BC(ld4(s.vf[5]), 1)))); st4m<15>(s.acc, r); }  // 0x09e
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[29])), VUN_BC(ld4(s.vf[5]), 2)))); st4m<15>(s.vf[5], r); }  // 0x09f
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[14])), VUN_BC(ld4(s.vf[0]), 3))); st4m<15>(s.acc, r); }  // 0x0a0
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[27])), VUN_BC(ld4(s.vf[6]), 0)))); st4m<15>(s.acc, r); }  // 0x0a1
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[28])), VUN_BC(ld4(s.vf[6]), 1)))); st4m<15>(s.acc, r); }  // 0x0a2
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[29])), VUN_BC(ld4(s.vf[6]), 2)))); st4m<15>(s.vf[6], r); }  // 0x0a3
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[15])), VUN_BC(ld4(s.vf[0]), 3))); st4m<15>(s.acc, r); }  // 0x0a4
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[27])), VUN_BC(ld4(s.vf[7]), 0)))); st4m<15>(s.acc, r); }  // 0x0a5
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[28])), VUN_BC(ld4(s.vf[7]), 1)))); st4m<15>(s.acc, r); }  // 0x0a6
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[29])), VUN_BC(ld4(s.vf[7]), 2)))); st4m<15>(s.vf[7], r); }  // 0x0a7
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[16])), VUN_BC(ld4(s.vf[0]), 3))); st4m<15>(s.acc, r); }  // 0x0a8
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[27])), VUN_BC(ld4(s.vf[8]), 0)))); st4m<15>(s.acc, r); }  // 0x0a9
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[28])), VUN_BC(ld4(s.vf[8]), 1)))); st4m<15>(s.acc, r); }  // 0x0aa
    FlagRegs f;
    f.statusflag = s.statusflag;
    { const I4 r = fin_end<15>(f, a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[29])), VUN_BC(ld4(s.vf[8]), 2)))); st4m<15>(s.vf[8], r); }  // 0x0ab
    s.macflag = f.macflag;
    s.statusflag = f.statusflag;
    { const I4 r = vl::vmin(ld4(s.vf[5]), vun::bits4(vun::u_of(s.i))); st4m<7>(s.vf[5], r); }  // 0x0ac
    { const I4 r = vl::vmin(ld4(s.vf[6]), vun::bits4(vun::u_of(s.i))); st4m<7>(s.vf[6], r); }  // 0x0ad
    { const I4 r = vl::vmin(ld4(s.vf[7]), vun::bits4(vun::u_of(s.i))); st4m<7>(s.vf[7], r); }  // 0x0ae
    { const I4 r = vl::vmin(ld4(s.vf[8]), vun::bits4(vun::u_of(s.i))); st4m<7>(s.vf[8], r); }  // 0x0af
}
// micro 0x0b0..0x0c8
void micro_b0(VUState& s) {
    FinAcc a{_mm_setzero_si128(), _mm_setzero_si128(), _mm_setzero_si128(), _mm_setzero_si128()};
    { const I4 r = vl::vmax(ld4(s.vf[11]), ld4(s.vf[0])); st4m<1>(s.vf[13], r); }  // 0x0b0
    vrsqrt(s, s.vf[25].u[0], s.vf[9].u[0]);  // 0x0b0
    { const I4 r = vl::itof0(ld4(s.vf[5])); st4m<7>(s.vf[5], r); }  // 0x0b1
    { const I4 r = fin_acc<3>(a, vmul(vun::cop4(ld4(s.vf[6])), vun::cop4(VUN_BC(ld4(s.vf[6]), 2)))); st4m<3>(s.vf[6], r); }  // 0x0b2
    { const I4 r = fin_acc<7>(a, vmul(vun::cop4(ld4(s.vf[10])), vun::cop4(ld4(s.vf[4])))); st4m<7>(s.vf[11], r); }  // 0x0b3
    { const I4 r = fin_acc<7>(a, vmul(vun::cop4(ld4(s.vf[8])), vun::cop4(VUN_BC(ld4(s.vf[13]), 0)))); st4m<7>(s.vf[2], r); }  // 0x0b4
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[28])), VUN_BC(ld4(s.vf[5]), 0))); st4m<15>(s.acc, r); }  // 0x0b5
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[29])), VUN_BC(ld4(s.vf[5]), 1)))); st4m<15>(s.acc, r); }  // 0x0b6
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[30])), VUN_BC(ld4(s.vf[5]), 2)))); st4m<15>(s.acc, r); }  // 0x0b7
    { const I4 r = vl::ftoi0(ld4(s.vf[2])); st4m<7>(s.vf[1], r); }  // 0x0b8
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[31])), VUN_BC(ld4(s.vf[0]), 3)))); st4m<15>(s.vf[3], r); }  // 0x0b9
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[21])), VUN_BC(ld4(s.vf[6]), 0))); st4m<15>(s.acc, r); }  // 0x0ba
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[22])), VUN_BC(ld4(s.vf[6]), 1)))); st4m<15>(s.acc, r); }  // 0x0bb
    { const I4 r = fin_acc<15>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[23])), vun::cop4(VUN_BC(ld4(s.vf[6]), 3))))); st4m<15>(s.vf[4], r); }  // 0x0bc
    { const I4 r = fin_acc<1>(a, vmul(vun::cop4(ld4(s.vf[9])), vq(s.q))); st4m<1>(s.vf[9], r); }  // 0x0bd
    { const I4 r = fin_acc<7>(a, vsub(vun::cop4(ld4(s.vf[26])), ld4(s.vf[3]))); st4m<7>(s.vf[10], r); }  // 0x0be
    { const I4 r = fin_acc<15>(a, vmul(vun::cop4(ld4(s.vf[11])), vq(s.q))); st4m<15>(s.vf[11], r); }  // 0x0bf
    { const I4 r = fin_acc<8>(a, vsub(vun::cop4(ld4(s.vf[26])), VUN_BC(ld4(s.vf[9]), 0))); st4m<8>(s.vf[9], r); }  // 0x0c0
    { const I4 r = fin_acc<7>(a, vmul(ld4(s.vf[10]), ld4(s.vf[10]))); st4m<7>(s.vf[12], r); }  // 0x0c1
    { const I4 r = fin_acc<7>(a, vmul(vun::cop4(ld4(s.vf[27])), VUN_BC(ld4(s.vf[9]), 3))); st4m<7>(s.vf[8], r); }  // 0x0c2
    { const I4 r = fin_acc<8>(a, vmul(vun::cop4(ld4(s.vf[24])), ld4(s.vf[9]))); st4m<8>(s.vf[7], r); }  // 0x0c3
    { const I4 r = fin_acc<1>(a, vadd(ld4(s.vf[11]), VUN_BC(ld4(s.vf[11]), 1))); st4m<1>(s.acc, r); }  // 0x0c4
    { const I4 r = fin_acc<1>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[25])), VUN_BC(ld4(s.vf[11]), 2)))); st4m<1>(s.vf[11], r); }  // 0x0c5
    { const I4 r = fin_acc<1>(a, vadd(ld4(s.vf[12]), VUN_BC(ld4(s.vf[12]), 1))); st4m<1>(s.acc, r); }  // 0x0c6
    { const I4 r = fin_acc<1>(a, vadd(ld4(s.acc), vmul(vun::cop4(ld4(s.vf[25])), VUN_BC(ld4(s.vf[12]), 2)))); st4m<1>(s.vf[9], r); }  // 0x0c7
    FlagRegs f;
    f.statusflag = s.statusflag;
    { const I4 r = fin_end<1>(f, a, vadd(ld4(s.vf[11]), VUN_BC(ld4(s.vf[7]), 3))); st4m<1>(s.vf[11], r); }  // 0x0c8
    s.macflag = f.macflag;
    s.statusflag = f.statusflag;
}

bool generated_wanted() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_GENERATED");
        const bool g = e != nullptr && (std::string(",") + e + ",").find(",world_tie_light,") != std::string::npos;
        if (g) std::fprintf(stderr, "[port] world_tie_light: VU0's micro program (RAC2_GENERATED)\n");
        return g;
    }();
    return on;
}
bool check_wanted() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_TIE_LIGHT_CHECK");
        return e != nullptr && std::atoi(e) != 0;
    }();
    return on;
}
void native(VUState& s, uint32_t start) {
    if (start == 0x58) micro_58(s);
    else if (start == 0x84) micro_84(s);
    else micro_b0(s);
}

// the two states' differences (stderr, at most `left` reports); true: the same
bool same_state(const VUState& a, const VUState& b, uint32_t start, int call, int& left) {
    const bool same = std::memcmp(a.vf.data(), b.vf.data(), sizeof a.vf) == 0 && std::memcmp(a.vi.data(), b.vi.data(), sizeof a.vi) == 0 &&
                      std::memcmp(&a.acc, &b.acc, sizeof a.acc) == 0 && std::memcmp(&a.i, &b.i, 4) == 0 && std::memcmp(&a.q, &b.q, 4) == 0 &&
                      a.macflag == b.macflag && a.statusflag == b.statusflag && a.clipflag == b.clipflag;
    if (!same && left-- > 0) {
        std::fprintf(stderr, "[tie-light] micro 0x%03x call %d differs:", start, call);
        for (int r = 0; r < 32; ++r)
            for (int l = 0; l < 4; ++l)
                if (a.vf[r].u[l] != b.vf[r].u[l]) std::fprintf(stderr, " vf%d.%d %08x/%08x", r, l, a.vf[r].u[l], b.vf[r].u[l]);
        for (int l = 0; l < 4; ++l)
            if (a.acc.u[l] != b.acc.u[l]) std::fprintf(stderr, " acc.%d %08x/%08x", l, a.acc.u[l], b.acc.u[l]);
        if (std::memcmp(&a.q, &b.q, 4) != 0) std::fprintf(stderr, " q %08x/%08x", u_of(a.q), u_of(b.q));
        if (std::memcmp(&a.i, &b.i, 4) != 0) std::fprintf(stderr, " i");
        if (a.macflag != b.macflag) std::fprintf(stderr, " mac %x/%x", a.macflag, b.macflag);
        if (a.statusflag != b.statusflag) std::fprintf(stderr, " status %x/%x", a.statusflag, b.statusflag);
        std::fprintf(stderr, " (the original's / the port's)\n");
    }
    return same;
}

// (testing, RAC2_TIE_LIGHT_SELFTEST=<n>) at the first call with the lighting's code loaded: n random states per entry -- floats of
// every size, zeros, denormals, Inf / NaN, small integers (ITOF's lanes) -- through vu0::call and the port, compared; the state
// put back after
void self_test(int n) {
    vu0::Vu0& v = vu0::global();
    const VUState keep = v.st;
    uint64_t x = 0x9e3779b97f4a7c15ull;
    const auto rnd = [&] {
        x ^= x << 13, x ^= x >> 7, x ^= x << 17;
        return x;
    };
    const auto word = [&]() -> uint32_t {
        const uint64_t r = rnd();
        switch (r % 8) {
        case 0: return 0;
        case 1: return static_cast<uint32_t>(r >> 32) & 0x807fffffu;                      // (a denormal)
        case 2: return (static_cast<uint32_t>(r >> 32) & 0x807fffffu) | 0x7f800000u;      // (Inf / NaN)
        case 3: return static_cast<uint32_t>(static_cast<int32_t>((r >> 40) & 0xffff) - 0x8000);  // (an integer)
        case 4: return static_cast<uint32_t>(r >> 32);                                   // (any)
        default: return u_of(static_cast<float>(static_cast<int64_t>(r >> 34) - (1ll << 29)) / static_cast<float>(1u << ((r >> 8) % 24)));
        }
    };
    int bad = 0, left = 8;
    for (const uint32_t start : {0x58u, 0x84u, 0xb0u})
        for (int k = 0; k < n; ++k) {
            VUState in = keep;
            for (int r = 1; r < 32; ++r)
                for (int l = 0; l < 4; ++l) in.vf[r].u[l] = word();
            for (int l = 0; l < 4; ++l) in.acc.u[l] = word();
            in.q = f_of(word());
            in.i = f_of(word());
            in.macflag = static_cast<uint32_t>(rnd()) & 0xffff;
            in.statusflag = static_cast<uint32_t>(rnd()) & 0xfff;
            v.st = in;
            vu0::call(start);
            vu0::drain();
            const VUState original = v.st;
            v.st = in;
            native(v.st, start);
            bad += !same_state(original, v.st, start, k, left);
        }
    // the time a call of each (the same states, one after the other)
    double ns[2][3] = {};
    for (int which = 0; which < 2; ++which)
        for (int e = 0; e < 3; ++e) {
            const uint32_t start = e == 0 ? 0x58u : e == 1 ? 0x84u : 0xb0u;
            VUState in = keep;
            const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < n; ++k) {
                v.st.vf = in.vf;
                v.st.acc = in.acc;
                if (which == 0) {
                    vu0::call(start);
                    vu0::drain();
                } else {
                    native(v.st, start);
                }
            }
            ns[which][e] = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / n;
        }
    v.st = keep;
    std::fprintf(stderr, "[tie-light] self-test: %d random states per entry (0x58, 0x84, 0xb0), %d differ; ns a call, VU0's / native: "
                 "%.0f / %.0f, %.0f / %.0f, %.0f / %.0f\n", n, bad, ns[0][0], ns[1][0], ns[0][1], ns[1][1], ns[0][2], ns[1][2]);
}

}  // namespace

// VCALLMS 0x58 / 0x84 / 0xb0 of world_tie_lighting
void tie_light_vcallms(rc::Ctx& c, uint32_t start) {
    vu0::Vu0& v = vu0::global();
    static uint64_t gen_seen = 0;  // (the micro memory's code checked again only when it may have changed)
    static bool code_ok = false;
    if (vu0::micro_gen() != gen_seen) {
        gen_seen = vu0::micro_gen();
        code_ok = std::memcmp(&v.micro[0x58], kCode, sizeof kCode) == 0;
    }
    if (generated_wanted() || !code_ok) {
        static bool said = false;
        if (!said && !generated_wanted()) {
            said = true;
            std::fprintf(stderr, "[port] world_tie_light: VU0's micro memory is not the lighting's: its micro program runs\n");
        }
        rc::vcallms(c, start);
        return;
    }
    if (vu0::running()) vu0::drain();
    static const int selftest = std::getenv("RAC2_TIE_LIGHT_SELFTEST") != nullptr ? std::atoi(std::getenv("RAC2_TIE_LIGHT_SELFTEST")) : 0;
    static bool tested = false;
    if (selftest > 0 && !tested) {
        tested = true;
        self_test(selftest);
    }
    if (!check_wanted()) {
        native(v.st, start);
        return;
    }
    static VUState before, original;
    static int calls = 0, bad = 0, per[3] = {};
    ++per[start == 0x58 ? 0 : start == 0x84 ? 1 : 2];
    before = v.st;
    vu0::call(start);
    vu0::drain();
    original = v.st;
    v.st = before;
    native(v.st, start);
    ++calls;
    static int left = 8;
    bad += !same_state(original, v.st, start, calls, left);
    if ((calls & (calls - 1)) == 0 && calls >= 1024) std::fprintf(stderr, "[tie-light] %d micro calls checked (0x58 %d, 0x84 %d, 0xb0 %d), %d differ\n", calls, per[0], per[1], per[2], bad);
}

}  // namespace rac2::game
