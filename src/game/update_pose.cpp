// The game update's hand-written VU0 code (docs/native-update.md): the joints' poses a moby's joint chains read (the hero's
// and the enemies' hands, weapons and effects at their joints), the grid's filing of a moved moby and its query of the mobys
// near a point. Each is one port for every level's copy through the images' table (image_table.h), kept instruction for
// instruction from RC2's generated code by tools/recomp/port_body.py, as the collision tests are (collision.cpp): the same
// statements, so the same results bit for bit, in one body instead of the recompiler's split functions and their tail calls
// through the dispatch; the scratchpad's DMA started by its registers as the original does. Their own calls go straight to
// the ports.
#include "game/image_table.h"
#include "game/update.h"
#include "game/world_pass.h"

#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

namespace rac2::game {

using namespace rac2::rc;
using world::hi;
using world::lo;

// the flagged joints' matrices on the scratchpad (rac1's moby_pose_matrices_masked 0x254108): the class's bind pose, the
// animation's key frames +0x58 / +0x5c (blended by +0x44) brought by one toSPR chain (its tags at joint_tags), the layers and
// overrides, then each flagged joint's quaternion to a matrix times its parent's. a0 the moby, a1 the mask (joint_mask).
// orig: L1:0x0030c2c0
void moby_pose_masked(Ctx& c) {
    const ImageTable& t = image_row("moby_pose_masked");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    c.set32(7, static_cast<int32_t>(hi(G.joint_tags)));  // 0030c2c0 lui a3,0x1e
    I_ADDIU(c, 7, 7, lo(G.joint_tags));  // 0030c2c4 addiu a3,a3,-0x5e40
    I_LW(c, 15, 4, 36);  // 0030c2c8 lw t7,0x24(a0)
    I_LW(c, 12, 4, 88);  // 0030c2cc lw t4,0x58(a0)
    I_LBU(c, 10, 15, 8);  // 0030c2d0 lbu t2,0x8(t7)
    I_LUI(c, 8, 0x1000u);  // 0030c2d4 lui t0,0x1000
    I_LW(c, 13, 4, 92);  // 0030c2d8 lw t5,0x5c(a0)
    I_ORI(c, 8, 8, 0xd400u);  // 0030c2dc ori t0,t0,0xd400
    br = B_EQ(c, 10, 0);  // 0030c2e0 beq t2,zero,0x0030cd18 /0030c2e4 lw t1,0x44(a0)
    I_LW(c, 9, 4, 68);
    if (br) { goto L_0030cd18; }
    I_LW(c, 11, 15, 24);  // 0030c2e8 lw t3,0x18(t7)
    I_ORI(c, 1, 0, 0x3000u);  // 0030c2ec ori at,zero,0x3000
    I_SH(c, 10, 7, 0);  // 0030c2f0 sh t2,0x0(a3)
    I_ADDI(c, 12, 12, 16);  // 0030c2f4 addi t4,t4,0x10
    I_SH(c, 1, 7, 2);  // 0030c2f8 sh at,0x2(a3)
    I_ADDI(c, 13, 13, 16);  // 0030c2fc addi t5,t5,0x10
    I_SW(c, 11, 7, 4);  // 0030c300 sw t3,0x4(a3)
    I_DADDU(c, 24, 4, 0);  // 0030c304 move t8,a0
    I_LH(c, 4, 12, -10);  // 0030c308 lh a0,-0xa(t4)
    I_DADDU(c, 25, 5, 0);  // 0030c30c move t9,a1
    I_SH(c, 1, 7, 18);  // 0030c310 sh at,0x12(a3)
    I_LUI(c, 14, 0x7000u);  // 0030c314 lui t6,0x7000
    I_SH(c, 4, 7, 16);  // 0030c318 sh a0,0x10(a3)
    I_SLL(c, 1, 10, 4);  // 0030c31c sll at,t2,0x4
    I_SW(c, 12, 7, 20);  // 0030c320 sw t4,0x14(a3)
    I_ADD(c, 1, 1, 14);  // 0030c324 add at,at,t6
    I_LHU(c, 11, 13, -10);  // 0030c328 lhu t3,-0xa(t5)
    I_ADDI(c, 1, 1, 8192);  // 0030c32c addi at,at,0x2000
    I_SW(c, 13, 7, 36);  // 0030c330 sw t5,0x24(a3)
    I_SLL(c, 4, 4, 4);  // 0030c334 sll a0,a0,0x4
    I_SW(c, 11, 7, 32);  // 0030c338 sw t3,0x20(a3)
    I_ADD(c, 4, 4, 1);  // 0030c33c add a0,a0,at
    br = B_NE(c, 9, 0);  // 0030c340 bne t1,zero,0x0030c350 /0030c344 nop
    ;
    if (br) { goto L_0030c350; }
    I_SH(c, 0, 7, 18);  // 0030c348 sh zero,0x12(a3)
    ;  // 0030c34c nop 
L_0030c350:;
    ;  // 0030c350 sync 
    ;  // 0030c354 nop 
    ;  // 0030c358 cache 0x1c,0x0(a3)
    ;  // 0030c35c sync 
    I_SLL(c, 11, 11, 4);  // 0030c360 sll t3,t3,0x4
    I_ADDI(c, 2, 0, -1);  // 0030c364 addi v0,zero,-0x1
    I_SW(c, 2, 1, -4);  // 0030c368 sw v0,-0x4(at)
    I_ADD(c, 11, 11, 4);  // 0030c36c add t3,t3,a0
    I_SW(c, 2, 4, -4);  // 0030c370 sw v0,-0x4(a0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 0030c374 vmulx.xyzw vf1,vf0,vf0
    I_SW(c, 2, 11, -4);  // 0030c378 sw v0,-0x4(t3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[2], r_); }  // 0030c37c vmulx.xyzw vf2,vf0,vf0
    I_SW(c, 7, 8, 48);  // 0030c380 sw a3,0x30(t0)
    I_ORI(c, 7, 14, 0x2000u);  // 0030c384 ori a3,t6,0x2000
    I_LH(c, 2, 12, -6);  // 0030c388 lh v0,-0x6(t4)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[3].u[0] = f[1]; s.vf[3].u[1] = f[2]; s.vf[3].u[2] = f[3]; s.vf[3].u[3] = f[0]; }  // 0030c38c vmr32.xyzw vf3,vf0
    I_LH(c, 3, 12, -2);  // 0030c390 lh v1,-0x2(t4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[4], r_); }  // 0030c394 vaddw.xyz vf4,vf0,vf0
    I_SW(c, 7, 8, 128);  // 0030c398 sw a3,0x80(t0)
    I_ORI(c, 7, 0, 0x104u);  // 0030c39c ori a3,zero,0x104
    I_LH(c, 5, 13, -6);  // 0030c3a0 lh a1,-0x6(t5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[4], r_); }  // 0030c3a4 vsub.w vf4,vf0,vf0
    I_LH(c, 6, 13, -2);  // 0030c3a8 lh a2,-0x2(t5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[1], r_); }  // 0030c3ac vaddw.x vf1,vf1,vf0
    I_SW(c, 7, 8, 0);  // 0030c3b0 sw a3,0x0(t0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[2], r_); }  // 0030c3b4 vaddw.y vf2,vf2,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[9]; s.vf[7].u[0] = static_cast<uint32_t>(g.lo); s.vf[7].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[7].u[2] = static_cast<uint32_t>(g.hi); s.vf[7].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c3b8 qmtc2 t1,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[5], r_); }  // 0030c3bc vsubw.x vf5,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[6], r_); }  // 0030c3c0 vsub.x vf6,vf4,vf7
    ;  // 0030c3c4 nop 
    I_ADDI(c, 9, 14, -64);  // 0030c3c8 addi t1,t6,-0x40
    I_SLL(c, 7, 10, 6);  // 0030c3cc sll a3,t2,0x6
    I_ADD(c, 7, 7, 9);  // 0030c3d0 add a3,a3,t1
    ;  // 0030c3d4 nop 
L_0030c3d8:;
    I_ADDI(c, 9, 9, 64);  // 0030c3d8 addi t1,t1,0x40
    I_SQC2(c, 4, 9, 0);  // 0030c3dc sqc2 vf4,0x0(t1)
    ;  // 0030c3e0 nop 
    ;  // 0030c3e4 nop 
    ;  // 0030c3e8 nop 
    br = B_NE(c, 7, 9);  // 0030c3ec bne a3,t1,0x0030c3d8 /0030c3f0 sqc2 vf4,0x10(t1)
    I_SQC2(c, 4, 9, 16);
    if (br) { goto L_0030c3d8; }
    I_LBU(c, 7, 24, 64);  // 0030c3f4 lbu a3,0x40(t8)
    ;  // 0030c3f8 nop 
    I_LBU(c, 8, 24, 65);  // 0030c3fc lbu t0,0x41(t8)
    I_LBU(c, 9, 24, 66);  // 0030c400 lbu t1,0x42(t8)
    I_SUB(c, 8, 8, 7);  // 0030c404 sub t0,t0,a3
    I_LBU(c, 7, 24, 67);  // 0030c408 lbu a3,0x43(t8)
    I_ANDI(c, 8, 8, 0xfffeu);  // 0030c40c andi t0,t0,0xfffe
    I_SUB(c, 7, 9, 7);  // 0030c410 sub a3,t1,a3
    I_ADD(c, 8, 8, 7);  // 0030c414 add t0,t0,a3
    I_PCEQW(c, 8, 8, 0);  // 0030c418 pceqw t0,t0,zero
    I_ANDI(c, 8, 8, 0x400u);  // 0030c41c andi t0,t0,0x400
    I_PCPYLD(c, 25, 8, 25);  // 0030c420 pcpyld t9,t0,t9
L_0030c424:;
    I_LW(c, 7, 1, -4);  // 0030c424 lw a3,-0x4(at)
    I_ADDI(c, 8, 0, -1);  // 0030c428 addi t0,zero,-0x1
    ;  // 0030c42c nop 
    ;  // 0030c430 nop 
    ;  // 0030c434 nop 
    br = B_EQ(c, 7, 8);  // 0030c438 beq a3,t0,0x0030c424 /0030c43c nop
    ;
    if (br) { goto L_0030c424; }
    I_DADDU(c, 7, 10, 0);  // 0030c440 move a3,t2
    I_ORI(c, 8, 14, 0x2000u);  // 0030c444 ori t0,t6,0x2000
    I_ADDI(c, 9, 14, -256);  // 0030c448 addi t1,t6,-0x100
    ;  // 0030c44c nop 
L_0030c450:;
    I_LQC2(c, 16, 8, 0);  // 0030c450 lqc2 vf16,0x0(t0)
    I_ADDI(c, 9, 9, 256);  // 0030c454 addi t1,t1,0x100
    I_LQC2(c, 17, 8, 16);  // 0030c458 lqc2 vf17,0x10(t0)
    I_ADDI(c, 7, 7, -4);  // 0030c45c addi a3,a3,-0x4
    I_LQC2(c, 18, 8, 32);  // 0030c460 lqc2 vf18,0x20(t0)
    I_LQC2(c, 19, 8, 48);  // 0030c464 lqc2 vf19,0x30(t0)
    I_SQC2(c, 16, 9, 32);  // 0030c468 sqc2 vf16,0x20(t1)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[16], r_); }  // 0030c46c vmulx.w vf16,vf16,vf0
    I_SQC2(c, 17, 9, 96);  // 0030c470 sqc2 vf17,0x60(t1)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[17], r_); }  // 0030c474 vmulx.w vf17,vf17,vf0
    I_SQC2(c, 18, 9, 160);  // 0030c478 sqc2 vf18,0xa0(t1)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[18], r_); }  // 0030c47c vmulx.w vf18,vf18,vf0
    I_SQC2(c, 19, 9, 224);  // 0030c480 sqc2 vf19,0xe0(t1)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[19], r_); }  // 0030c484 vmulx.w vf19,vf19,vf0
    I_SQC2(c, 16, 9, 48);  // 0030c488 sqc2 vf16,0x30(t1)
    I_SQC2(c, 17, 9, 112);  // 0030c48c sqc2 vf17,0x70(t1)
    I_SQC2(c, 18, 9, 176);  // 0030c490 sqc2 vf18,0xb0(t1)
    I_ADDI(c, 8, 8, 64);  // 0030c494 addi t0,t0,0x40
    br = B_GTZ(c, 7);  // 0030c498 bgtz a3,0x0030c450 /0030c49c sqc2 vf19,0xf0(t1)
    I_SQC2(c, 19, 9, 240);
    if (br) { goto L_0030c450; }
L_0030c4a0:;
    I_LW(c, 7, 4, -4);  // 0030c4a0 lw a3,-0x4(a0)
    I_ADDI(c, 8, 0, -1);  // 0030c4a4 addi t0,zero,-0x1
    ;  // 0030c4a8 nop 
    ;  // 0030c4ac nop 
    ;  // 0030c4b0 nop 
    br = B_EQ(c, 7, 8);  // 0030c4b4 beq a3,t0,0x0030c4a0 /0030c4b8 nop
    ;
    if (br) { goto L_0030c4a0; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 0030c4bc qmfc2 a3,vf7
    ;  // 0030c4c0 nop 
    br = B_EQ(c, 7, 0);  // 0030c4c4 beq a3,zero,0x0030c884 /0030c4c8 sq zero,0x2000(t6)
    I_SQ(c, 0, 14, 8192);
    if (br) { goto L_0030c884; }
    I_SLL(c, 12, 10, 3);  // 0030c4cc sll t4,t2,0x3
    I_ADDI(c, 13, 14, 8180);  // 0030c4d0 addi t5,t6,0x1ff4
    I_ADD(c, 12, 12, 1);  // 0030c4d4 add t4,t4,at
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[9], r_); }  // 0030c4d8 vmulx.xyzw vf9,vf0,vf0
L_0030c4dc:;
    br = B_EQ(c, 2, 0);  // 0030c4dc beq v0,zero,0x0030c534 /0030c4e0 ld a3,0x0(t4)
    I_LD(c, 7, 12, 0);
    if (br) { goto L_0030c534; }
    I_LBU(c, 8, 12, 6);  // 0030c4e4 lbu t0,0x6(t4)
    I_ADDI(c, 2, 2, -1);  // 0030c4e8 addi v0,v0,-0x1
    I_PEXTLH(c, 9, 7, 0);  // 0030c4ec pextlh t1,a3,zero
    I_PSRLW(c, 9, 9, 13);  // 0030c4f0 psrlw t1,t1,0xd
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[9]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c4f4 qmtc2 t1,vf8
    I_ADDI(c, 12, 12, 8);  // 0030c4f8 addi t4,t4,0x8
    br = B_GEZ(c, 7);  // 0030c4fc bgez a3,0x0030c4dc /0030c500 sll t1,t0,0x6
    I_SLL(c, 9, 8, 6);
    if (br) { goto L_0030c4dc; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; }  // 0030c504 vitof15.xyz vf9,vf8
    I_ADD(c, 9, 9, 14);  // 0030c508 add t1,t1,t6
    I_SW(c, 9, 13, 12);  // 0030c50c sw t1,0xc(t5)
    I_DADDU(c, 13, 9, 0);  // 0030c510 move t5,t1
    I_DSRL32(c, 7, 7, 30);  // 0030c514 dsrl32 a3,a3,0x1e
    ;  // 0030c518 nop 
    I_ADDI(c, 7, 7, -1);  // 0030c51c addi a3,a3,-0x1
    ;  // 0030c520 nop 
    I_SW(c, 7, 9, 28);  // 0030c524 sw a3,0x1c(t1)
    ;  // 0030c528 nop 
    I_SQC2(c, 9, 9, 0);  // 0030c52c j 0x0030c4dc /0030c530 sqc2 vf9,0x0(t1)
    goto L_0030c4dc;
L_0030c534:;
    I_ADDI(c, 9, 14, 8136);  // 0030c534 addi t1,t6,0x1fc8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[9], r_); }  // 0030c538 vmulx.w vf9,vf9,vf0
L_0030c53c:;
    br = B_EQ(c, 3, 0);  // 0030c53c beq v1,zero,0x0030c584 /0030c540 ld a3,0x0(t4)
    I_LD(c, 7, 12, 0);
    if (br) { goto L_0030c584; }
    I_LBU(c, 8, 12, 6);  // 0030c544 lbu t0,0x6(t4)
    I_ADDI(c, 3, 3, -1);  // 0030c548 addi v1,v1,-0x1
    I_PEXTLH(c, 7, 7, 0);  // 0030c54c pextlh a3,a3,zero
    I_PSRAW(c, 7, 7, 16);  // 0030c550 psraw a3,a3,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c554 qmtc2 a3,vf8
    I_SLL(c, 8, 8, 6);  // 0030c558 sll t0,t0,0x6
    I_ADDI(c, 12, 12, 8);  // 0030c55c addi t4,t4,0x8
    I_ADD(c, 8, 8, 14);  // 0030c560 add t0,t0,t6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * 1.0f); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; }  // 0030c564 vitof0.xyz vf9,vf8
    I_LW(c, 7, 8, 44);  // 0030c568 lw a3,0x2c(t0)
    I_SW(c, 8, 9, 60);  // 0030c56c sw t0,0x3c(t1)
    I_DADDU(c, 9, 8, 0);  // 0030c570 move t1,t0
    I_SQC2(c, 9, 8, 32);  // 0030c574 sqc2 vf9,0x20(t0)
    ;  // 0030c578 nop 
    I_SW(c, 7, 8, 44);  // 0030c57c j 0x0030c53c /0030c580 sw a3,0x2c(t0)
    goto L_0030c53c;
L_0030c584:;
    I_SW(c, 0, 9, 60);  // 0030c584 sw zero,0x3c(t1)
    ;  // 0030c588 nop 
L_0030c58c:;
    I_LW(c, 7, 11, -4);  // 0030c58c lw a3,-0x4(t3)
    I_ADDI(c, 8, 0, -1);  // 0030c590 addi t0,zero,-0x1
    ;  // 0030c594 nop 
    ;  // 0030c598 nop 
    ;  // 0030c59c nop 
    br = B_EQ(c, 7, 8);  // 0030c5a0 beq a3,t0,0x0030c58c /0030c5a4 nop
    ;
    if (br) { goto L_0030c58c; }
    I_SLL(c, 12, 10, 3);  // 0030c5a8 sll t4,t2,0x3
    I_ADD(c, 12, 12, 4);  // 0030c5ac add t4,t4,a0
L_0030c5b0:;
    br = B_EQ(c, 5, 0);  // 0030c5b0 beq a1,zero,0x0030c608 /0030c5b4 ld a3,0x0(t4)
    I_LD(c, 7, 12, 0);
    if (br) { goto L_0030c608; }
    I_LBU(c, 11, 12, 6);  // 0030c5b8 lbu t3,0x6(t4)
    I_ADDI(c, 5, 5, -1);  // 0030c5bc addi a1,a1,-0x1
    I_PEXTLH(c, 8, 7, 0);  // 0030c5c0 pextlh t0,a3,zero
    I_PSRLW(c, 8, 8, 13);  // 0030c5c4 psrlw t0,t0,0xd
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c5c8 qmtc2 t0,vf8
    I_SLL(c, 11, 11, 6);  // 0030c5cc sll t3,t3,0x6
    I_ADD(c, 11, 11, 14);  // 0030c5d0 add t3,t3,t6
    I_ADDI(c, 12, 12, 8);  // 0030c5d4 addi t4,t4,0x8
    I_LW(c, 8, 11, 12);  // 0030c5d8 lw t0,0xc(t3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; }  // 0030c5dc vitof15.xyz vf8,vf8
    br = B_GEZ(c, 7);  // 0030c5e0 bgez a3,0x0030c5b0 /0030c5e4 dsrl32 a3,a3,0x1e
    I_DSRL32(c, 7, 7, 30);
    if (br) { goto L_0030c5b0; }
    I_ADDI(c, 7, 7, -1);  // 0030c5e8 addi a3,a3,-0x1
    I_SQC2(c, 8, 11, 16);  // 0030c5ec sqc2 vf8,0x10(t3)
    br = B_NE(c, 8, 0);  // 0030c5f0 bne t0,zero,0x0030c5b0 /0030c5f4 sw a3,0x1c(t3)
    I_SW(c, 7, 11, 28);
    if (br) { goto L_0030c5b0; }
    I_SW(c, 11, 13, 12);  // 0030c5f8 sw t3,0xc(t5)
    I_DADDU(c, 13, 11, 0);  // 0030c5fc move t5,t3
    I_SW(c, 0, 13, 12);  // 0030c600 j 0x0030c5b0 /0030c604 sw zero,0xc(t5)
    goto L_0030c5b0;
L_0030c608:;
    br = B_EQ(c, 6, 0);  // 0030c608 beq a2,zero,0x0030c658 /0030c60c ld a3,0x0(t4)
    I_LD(c, 7, 12, 0);
    if (br) { goto L_0030c658; }
    I_LBU(c, 11, 12, 6);  // 0030c610 lbu t3,0x6(t4)
    I_ADDI(c, 6, 6, -1);  // 0030c614 addi a2,a2,-0x1
    I_PEXTLH(c, 8, 7, 0);  // 0030c618 pextlh t0,a3,zero
    I_PSRAW(c, 8, 8, 16);  // 0030c61c psraw t0,t0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c620 qmtc2 t0,vf8
    I_SLL(c, 11, 11, 6);  // 0030c624 sll t3,t3,0x6
    I_ADD(c, 11, 11, 14);  // 0030c628 add t3,t3,t6
    I_ADDI(c, 12, 12, 8);  // 0030c62c addi t4,t4,0x8
    I_LW(c, 8, 11, 60);  // 0030c630 lw t0,0x3c(t3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * 1.0f); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; }  // 0030c634 vitof0.xyz vf8,vf8
    I_SQC2(c, 8, 11, 48);  // 0030c638 sqc2 vf8,0x30(t3)
    ;  // 0030c63c nop 
    br = B_NE(c, 8, 0);  // 0030c640 bne t0,zero,0x0030c608 /0030c644 sw t0,0x3c(t3)
    I_SW(c, 8, 11, 60);
    if (br) { goto L_0030c608; }
    I_SW(c, 11, 9, 60);  // 0030c648 sw t3,0x3c(t1)
    I_DADDU(c, 9, 11, 0);  // 0030c64c move t1,t3
    I_SW(c, 0, 9, 60);  // 0030c650 j 0x0030c608 /0030c654 sw zero,0x3c(t1)
    goto L_0030c608;
L_0030c658:;
    I_LW(c, 3, 14, 8192);  // 0030c658 lw v1,0x2000(t6)
    ;  // 0030c65c nop 
L_0030c660:;
    br = B_EQ(c, 3, 0);  // 0030c660 beq v1,zero,0x0030c688 /0030c664 move v0,v1
    I_DADDU(c, 2, 3, 0);
    if (br) { goto L_0030c688; }
    I_LQC2(c, 8, 2, 0);  // 0030c668 lqc2 vf8,0x0(v0)
    I_LQC2(c, 9, 2, 16);  // 0030c66c lqc2 vf9,0x10(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 0030c670 vmulax.xyz ACC,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[9], r_); }  // 0030c674 vmaddx.xyz vf9,vf9,vf7
    I_LW(c, 3, 2, 12);  // 0030c678 lw v1,0xc(v0)
    rc::vu0_sync();  // 0030c67c vnop 
    I_SQC2(c, 9, 2, 16);  // 0030c680 j 0x0030c660 /0030c684 sqc2 vf9,0x10(v0)
    goto L_0030c660;
L_0030c688:;
    I_LW(c, 2, 14, 8196);  // 0030c688 lw v0,0x2004(t6)
    ;  // 0030c68c nop 
L_0030c690:;
    br = B_EQ(c, 2, 0);  // 0030c690 beq v0,zero,0x0030c6b4 /0030c694 move v1,v0
    I_DADDU(c, 3, 2, 0);
    if (br) { goto L_0030c6b4; }
    I_LQC2(c, 8, 3, 32);  // 0030c698 lqc2 vf8,0x20(v1)
    I_LQC2(c, 9, 3, 48);  // 0030c69c lqc2 vf9,0x30(v1)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 0030c6a0 vmulax.xyz ACC,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[8], r_); }  // 0030c6a4 vmaddx.xyz vf8,vf9,vf7
    I_LW(c, 2, 2, 60);  // 0030c6a8 lw v0,0x3c(v0)
    I_SQC2(c, 8, 3, 32);  // 0030c6ac j 0x0030c690 /0030c6b0 sqc2 vf8,0x20(v1)
    goto L_0030c690;
L_0030c6b4:;
    I_PCPYUD(c, 2, 25, 0);  // 0030c6b4 pcpyud v0,t9,zero
    (void)rc::vu0_xfer(false);  // 0030c6b8 qmtc2 zero,vf0
    I_ANDI(c, 2, 2, 0x400u);  // 0030c6bc andi v0,v0,0x400
    ;  // 0030c6c0 nop 
    br = B_NE(c, 2, 0);  // 0030c6c4 bne v0,zero,0x0030c7ec /0030c6c8 nop
    ;
    if (br) { goto L_0030c7ec; }
    I_LBU(c, 2, 25, 127);  // 0030c6cc lbu v0,0x7f(t9)
    I_ADDI(c, 12, 14, -128);  // 0030c6d0 addi t4,t6,-0x80
L_0030c6d4:;
    br = B_LEZ(c, 2);  // 0030c6d4 blez v0,0x0030c988 /0030c6d8 lq a3,0x0(at)
    I_LQ(c, 7, 1, 0);
    if (br) { goto L_0030c988; }
    I_ADDI(c, 2, 2, -2);  // 0030c6dc addi v0,v0,-0x2
    I_LQ(c, 8, 4, 0);  // 0030c6e0 lq t0,0x0(a0)
    I_PEXTLH(c, 5, 7, 0);  // 0030c6e4 pextlh a1,a3,zero
    (void)rc::vu0_xfer(false);  // 0030c6e8 qmtc2 zero,vf0
    I_PSRAW(c, 5, 5, 16);  // 0030c6ec psraw a1,a1,0x10
    (void)rc::vu0_xfer(false);  // 0030c6f0 qmtc2 zero,vf0
    I_PEXTLH(c, 6, 8, 0);  // 0030c6f4 pextlh a2,t0,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c6f8 qmtc2 a1,vf8
    I_PSRAW(c, 6, 6, 16);  // 0030c6fc psraw a2,a2,0x10
    (void)rc::vu0_xfer(false);  // 0030c700 qmtc2 zero,vf0
    I_PEXTUH(c, 7, 7, 0);  // 0030c704 pextuh a3,a3,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[6]; s.vf[9].u[0] = static_cast<uint32_t>(g.lo); s.vf[9].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[9].u[2] = static_cast<uint32_t>(g.hi); s.vf[9].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c708 qmtc2 a2,vf9
    I_PSRAW(c, 7, 7, 16);  // 0030c70c psraw a3,a3,0x10
    I_PEXTUH(c, 8, 8, 0);  // 0030c710 pextuh t0,t0,zero
    I_PSRAW(c, 8, 8, 16);  // 0030c714 psraw t0,t0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c718 qmtc2 a3,vf10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c71c qmtc2 t0,vf11
    ;  // 0030c720 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[3])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; }  // 0030c724 vitof15.xyzw vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[3])) * (1.0f / 32768.0f)); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; }  // 0030c728 vitof15.xyzw vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[3])) * (1.0f / 32768.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; }  // 0030c72c vitof15.xyzw vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[3])) * (1.0f / 32768.0f)); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; }  // 0030c730 vitof15.xyzw vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[12], r_); }  // 0030c734 vmul.xyzw vf12,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[13], r_); }  // 0030c738 vmul.xyzw vf13,vf10,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[14], r_); }  // 0030c73c vmulx.xyzw vf14,vf9,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[15], r_); }  // 0030c740 vmulx.xyzw vf15,vf11,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0030c744 vmulax.xyzw ACC,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[8], r_); }  // 0030c748 vmaddx.xyzw vf8,vf9,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[9], r_); }  // 0030c74c vmaddx.xyzw vf9,vf14,vf7
    I_ADDI(c, 1, 1, 16);  // 0030c750 addi at,at,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 0030c754 vaddax.y ACC,vf12,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 0030c758 vmaddaz.y ACC,vf4,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[12], r_); }  // 0030c75c vmaddw.y vf12,vf4,vf12
    I_ADDI(c, 4, 4, 16);  // 0030c760 addi a0,a0,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 0030c764 vaddax.y ACC,vf13,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 0030c768 vmaddaz.y ACC,vf4,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[13], r_); }  // 0030c76c vmaddw.y vf13,vf4,vf13
    ;  // 0030c770 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0030c774 vmulax.xyzw ACC,vf10,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[12].u[1]) << 32) | s.vf[12].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[12].u[3]) << 32) | s.vf[12].u[2]; }  // 0030c778 qmfc2 a3,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[10], r_); }  // 0030c77c vmaddx.xyzw vf10,vf11,vf7
    I_ADDI(c, 12, 12, 128);  // 0030c780 addi t4,t4,0x80
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[11], r_); }  // 0030c784 vmaddx.xyzw vf11,vf15,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[13].u[1]) << 32) | s.vf[13].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[13].u[3]) << 32) | s.vf[13].u[2]; }  // 0030c788 qmfc2 t0,vf13
    if (B_GEZ(c, 7)) {  // 0030c78c bgezl a3,0x0030c79c /0030c790 vmul.xyzw vf9,vf8,vf8
      { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[9], r_); }
      goto L_0030c79c;
    }
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[9].u[0], s.vf[9].u[1], s.vf[9].u[2], s.vf[9].u[3]}; s.vf[8].u[0] = f[0]; s.vf[8].u[1] = f[1]; s.vf[8].u[2] = f[2]; s.vf[8].u[3] = f[3]; }  // 0030c794 vmove.xyzw vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[9], r_); }  // 0030c798 vmul.xyzw vf9,vf9,vf9
L_0030c79c:;
    if (B_GEZ(c, 8)) {  // 0030c79c bgezl t0,0x0030c7ac /0030c7a0 vmul.xyzw vf11,vf10,vf10
      { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[10])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[11], r_); }
      goto L_0030c7ac;
    }
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[11].u[0], s.vf[11].u[1], s.vf[11].u[2], s.vf[11].u[3]}; s.vf[10].u[0] = f[0]; s.vf[10].u[1] = f[1]; s.vf[10].u[2] = f[2]; s.vf[10].u[3] = f[3]; }  // 0030c7a4 vmove.xyzw vf10,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[11], r_); }  // 0030c7a8 vmul.xyzw vf11,vf11,vf11
L_0030c7ac:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030c7ac vadday.x ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030c7b0 vmaddaz.x ACC,vf4,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[9], r_); }  // 0030c7b4 vmaddw.x vf9,vf4,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030c7b8 vadday.x ACC,vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030c7bc vmaddaz.x ACC,vf4,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[11], r_); }  // 0030c7c0 vmaddw.x vf11,vf4,vf11
    { VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[0].u[3], s.vf[9].u[0]); }  // 0030c7c4 vrsqrt Q,vf0,vf9
    rc::vu0_sync();  // 0030c7c8 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[8], r_); }  // 0030c7cc vmulq.xyzw vf8,vf8,Q
    { VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[0].u[3], s.vf[11].u[0]); }  // 0030c7d0 vrsqrt Q,vf0,vf11
    rc::vu0_sync();  // 0030c7d4 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[10], r_); }  // 0030c7d8 vmulq.xyzw vf10,vf10,Q
    I_SQC2(c, 8, 12, 0);  // 0030c7dc sqc2 vf8,0x0(t4)
    ;  // 0030c7e0 nop 
    I_SQC2(c, 10, 12, 64);  // 0030c7e4 j 0x0030c6d4 /0030c7e8 sqc2 vf10,0x40(t4)
    goto L_0030c6d4;
L_0030c7ec:;
    I_LBU(c, 2, 25, 127);  // 0030c7ec lbu v0,0x7f(t9)
    I_ADDI(c, 12, 14, -128);  // 0030c7f0 addi t4,t6,-0x80
L_0030c7f4:;
    br = B_LEZ(c, 2);  // 0030c7f4 blez v0,0x0030c87c /0030c7f8 lq a3,0x0(at)
    I_LQ(c, 7, 1, 0);
    if (br) { goto L_0030c87c; }
    I_ADDI(c, 2, 2, -2);  // 0030c7fc addi v0,v0,-0x2
    I_LQ(c, 8, 4, 0);  // 0030c800 lq t0,0x0(a0)
    I_PEXTLH(c, 5, 7, 0);  // 0030c804 pextlh a1,a3,zero
    (void)rc::vu0_xfer(false);  // 0030c808 qmtc2 zero,vf0
    I_PSRAW(c, 5, 5, 16);  // 0030c80c psraw a1,a1,0x10
    (void)rc::vu0_xfer(false);  // 0030c810 qmtc2 zero,vf0
    I_PEXTLH(c, 6, 8, 0);  // 0030c814 pextlh a2,t0,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c818 qmtc2 a1,vf8
    I_PSRAW(c, 6, 6, 16);  // 0030c81c psraw a2,a2,0x10
    (void)rc::vu0_xfer(false);  // 0030c820 qmtc2 zero,vf0
    I_PEXTUH(c, 7, 7, 0);  // 0030c824 pextuh a3,a3,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[6]; s.vf[9].u[0] = static_cast<uint32_t>(g.lo); s.vf[9].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[9].u[2] = static_cast<uint32_t>(g.hi); s.vf[9].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c828 qmtc2 a2,vf9
    I_PSRAW(c, 7, 7, 16);  // 0030c82c psraw a3,a3,0x10
    I_PEXTUH(c, 8, 8, 0);  // 0030c830 pextuh t0,t0,zero
    I_PSRAW(c, 8, 8, 16);  // 0030c834 psraw t0,t0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c838 qmtc2 a3,vf10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c83c qmtc2 t0,vf11
    ;  // 0030c840 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[3])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; }  // 0030c844 vitof15.xyzw vf8,vf8
    I_ADDI(c, 12, 12, 128);  // 0030c848 addi t4,t4,0x80
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[3])) * (1.0f / 32768.0f)); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; }  // 0030c84c vitof15.xyzw vf9,vf9
    I_ADDI(c, 1, 1, 16);  // 0030c850 addi at,at,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[3])) * (1.0f / 32768.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; }  // 0030c854 vitof15.xyzw vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[3])) * (1.0f / 32768.0f)); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; }  // 0030c858 vitof15.xyzw vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0030c85c vmulax.xyzw ACC,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[8], r_); }  // 0030c860 vmaddx.xyzw vf8,vf9,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0030c864 vmulax.xyzw ACC,vf10,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[10], r_); }  // 0030c868 vmaddx.xyzw vf10,vf11,vf7
    I_SQC2(c, 8, 12, 0);  // 0030c86c sqc2 vf8,0x0(t4)
    I_ADDI(c, 4, 4, 16);  // 0030c870 addi a0,a0,0x10
    I_SQC2(c, 10, 12, 64);  // 0030c874 j 0x0030c7f4 /0030c878 sqc2 vf10,0x40(t4)
    goto L_0030c7f4;
L_0030c87c:;
    ;  // 0030c87c j 0x0030c988 /0030c880 nop
    goto L_0030c988;
L_0030c884:;
    I_SLL(c, 12, 10, 3);  // 0030c884 sll t4,t2,0x3
    I_ADD(c, 12, 12, 1);  // 0030c888 add t4,t4,at
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[9], r_); }  // 0030c88c vmulx.xyzw vf9,vf0,vf0
L_0030c890:;
    br = B_EQ(c, 2, 0);  // 0030c890 beq v0,zero,0x0030c8e0 /0030c894 ld a3,0x0(t4)
    I_LD(c, 7, 12, 0);
    if (br) { goto L_0030c8e0; }
    I_LBU(c, 8, 12, 6);  // 0030c898 lbu t0,0x6(t4)
    I_ADDI(c, 2, 2, -1);  // 0030c89c addi v0,v0,-0x1
    I_PEXTLH(c, 9, 7, 0);  // 0030c8a0 pextlh t1,a3,zero
    I_PSRLW(c, 9, 9, 13);  // 0030c8a4 psrlw t1,t1,0xd
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[9]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c8a8 qmtc2 t1,vf8
    I_ADDI(c, 12, 12, 8);  // 0030c8ac addi t4,t4,0x8
    br = B_GEZ(c, 7);  // 0030c8b0 bgez a3,0x0030c890 /0030c8b4 sll t1,t0,0x6
    I_SLL(c, 9, 8, 6);
    if (br) { goto L_0030c890; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; }  // 0030c8b8 vitof15.xyz vf9,vf8
    I_ADD(c, 9, 9, 14);  // 0030c8bc add t1,t1,t6
    I_DSRL32(c, 7, 7, 30);  // 0030c8c0 dsrl32 a3,a3,0x1e
    ;  // 0030c8c4 nop 
    I_ADDI(c, 7, 7, -1);  // 0030c8c8 addi a3,a3,-0x1
    ;  // 0030c8cc nop 
    I_SQC2(c, 9, 9, 16);  // 0030c8d0 sqc2 vf9,0x10(t1)
    ;  // 0030c8d4 nop 
    I_SW(c, 7, 9, 28);  // 0030c8d8 j 0x0030c890 /0030c8dc sw a3,0x1c(t1)
    goto L_0030c890;
L_0030c8e0:;
    I_DADDU(c, 9, 14, 0);  // 0030c8e0 move t1,t6
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[9].u[3] = f[3]; }  // 0030c8e4 vmove.w vf9,vf0
L_0030c8e8:;
    br = B_EQ(c, 3, 0);  // 0030c8e8 beq v1,zero,0x0030c930 /0030c8ec ld a3,0x0(t4)
    I_LD(c, 7, 12, 0);
    if (br) { goto L_0030c930; }
    I_LBU(c, 8, 12, 6);  // 0030c8f0 lbu t0,0x6(t4)
    I_ADDI(c, 3, 3, -1);  // 0030c8f4 addi v1,v1,-0x1
    I_PEXTLH(c, 7, 7, 0);  // 0030c8f8 pextlh a3,a3,zero
    I_PSRAW(c, 7, 7, 16);  // 0030c8fc psraw a3,a3,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c900 qmtc2 a3,vf8
    I_SLL(c, 8, 8, 6);  // 0030c904 sll t0,t0,0x6
    I_ADDI(c, 12, 12, 8);  // 0030c908 addi t4,t4,0x8
    I_ADD(c, 8, 8, 14);  // 0030c90c add t0,t0,t6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * 1.0f); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; }  // 0030c910 vitof0.xyz vf9,vf8
    I_LW(c, 7, 8, 44);  // 0030c914 lw a3,0x2c(t0)
    I_SQC2(c, 0, 8, 48);  // 0030c918 sqc2 vf0,0x30(t0)
    ;  // 0030c91c nop 
    I_SQC2(c, 9, 8, 32);  // 0030c920 sqc2 vf9,0x20(t0)
    ;  // 0030c924 nop 
    I_SW(c, 7, 8, 44);  // 0030c928 j 0x0030c8e8 /0030c92c sw a3,0x2c(t0)
    goto L_0030c8e8;
L_0030c930:;
    I_LBU(c, 2, 25, 127);  // 0030c930 lbu v0,0x7f(t9)
    I_ADDI(c, 12, 14, -128);  // 0030c934 addi t4,t6,-0x80
L_0030c938:;
    br = B_LEZ(c, 2);  // 0030c938 blez v0,0x0030c980 /0030c93c lq a3,0x0(at)
    I_LQ(c, 7, 1, 0);
    if (br) { goto L_0030c980; }
    I_ADDI(c, 2, 2, -2);  // 0030c940 addi v0,v0,-0x2
    I_ADDI(c, 12, 12, 128);  // 0030c944 addi t4,t4,0x80
    I_PEXTLH(c, 5, 7, 0);  // 0030c948 pextlh a1,a3,zero
    (void)rc::vu0_xfer(false);  // 0030c94c qmtc2 zero,vf0
    I_PSRAW(c, 5, 5, 16);  // 0030c950 psraw a1,a1,0x10
    (void)rc::vu0_xfer(false);  // 0030c954 qmtc2 zero,vf0
    I_PEXTUH(c, 7, 7, 0);  // 0030c958 pextuh a3,a3,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c95c qmtc2 a1,vf8
    I_PSRAW(c, 7, 7, 16);  // 0030c960 psraw a3,a3,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c964 qmtc2 a3,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[3])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; }  // 0030c968 vitof15.xyzw vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[3])) * (1.0f / 32768.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; }  // 0030c96c vitof15.xyzw vf10,vf10
    I_SQC2(c, 8, 12, 0);  // 0030c970 sqc2 vf8,0x0(t4)
    I_ADDI(c, 1, 1, 16);  // 0030c974 addi at,at,0x10
    I_SQC2(c, 10, 12, 64);  // 0030c978 j 0x0030c938 /0030c97c sqc2 vf10,0x40(t4)
    goto L_0030c938;
L_0030c980:;
    ;  // 0030c980 j 0x0030c988 /0030c984 nop
    goto L_0030c988;
L_0030c988:;
    I_LW(c, 15, 24, 80);  // 0030c988 lw t7,0x50(t8)
    ;  // 0030c98c nop 
L_0030c990:;
    br = B_EQ(c, 15, 0);  // 0030c990 beq t7,zero,0x0030cad4 /0030c994 lui at,0x1000
    I_LUI(c, 1, 0x1000u);
    if (br) { goto L_0030cad4; }
    I_LHU(c, 14, 15, 2);  // 0030c998 lhu t6,0x2(t7)
    I_ORI(c, 1, 1, 0xd400u);  // 0030c99c ori at,at,0xd400
    I_LW(c, 13, 15, 16);  // 0030c9a0 lw t5,0x10(t7)
    I_ADD(c, 2, 14, 14);  // 0030c9a4 add v0,t6,t6
    I_SW(c, 13, 1, 16);  // 0030c9a8 sw t5,0x10(at)
    I_ADD(c, 14, 14, 2);  // 0030c9ac add t6,t6,v0
    I_SW(c, 14, 1, 32);  // 0030c9b0 sw t6,0x20(at)
    I_ADDI(c, 2, 0, 8192);  // 0030c9b4 addi v0,zero,0x2000
    I_SW(c, 2, 1, 128);  // 0030c9b8 sw v0,0x80(at)
    I_ADDI(c, 2, 0, 256);  // 0030c9bc addi v0,zero,0x100
    I_SW(c, 2, 1, 0);  // 0030c9c0 sw v0,0x0(at)
    I_SLL(c, 14, 14, 4);  // 0030c9c4 sll t6,t6,0x4
    I_LW(c, 2, 15, 8);  // 0030c9c8 lw v0,0x8(t7)
    I_LUI(c, 12, 0x7000u);  // 0030c9cc lui t4,0x7000
    I_ADDI(c, 13, 12, 8192);  // 0030c9d0 addi t5,t4,0x2000
    I_ADD(c, 14, 14, 13);  // 0030c9d4 add t6,t6,t5
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[7].u[0] = static_cast<uint32_t>(g.lo); s.vf[7].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[7].u[2] = static_cast<uint32_t>(g.hi); s.vf[7].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030c9d8 qmtc2 v0,vf7
    I_LW(c, 15, 15, 28);  // 0030c9dc lw t7,0x1c(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[6], r_); }  // 0030c9e0 vsub.x vf6,vf4,vf7
    ;  // 0030c9e4 nop 
L_0030c9e8:;
    I_LW(c, 2, 1, 0);  // 0030c9e8 lw v0,0x0(at)
    I_ANDI(c, 2, 2, 0x100u);  // 0030c9ec andi v0,v0,0x100
    ;  // 0030c9f0 nop 
    ;  // 0030c9f4 nop 
    ;  // 0030c9f8 nop 
    br = B_NE(c, 2, 0);  // 0030c9fc bne v0,zero,0x0030c9e8 /0030ca00 nop
    ;
    if (br) { goto L_0030c9e8; }
L_0030ca04:;
    I_LW(c, 1, 13, 44);  // 0030ca04 lw at,0x2c(t5)
    I_ADDI(c, 13, 13, 48);  // 0030ca08 addi t5,t5,0x30
    I_LQC2(c, 13, 13, -48);  // 0030ca0c lqc2 vf13,-0x30(t5)
    I_LQC2(c, 14, 13, -32);  // 0030ca10 lqc2 vf14,-0x20(t5)
    I_LQC2(c, 15, 13, -16);  // 0030ca14 lqc2 vf15,-0x10(t5)
    I_LQC2(c, 10, 1, 0);  // 0030ca18 lqc2 vf10,0x0(at)
    I_LQC2(c, 11, 1, 16);  // 0030ca1c lqc2 vf11,0x10(at)
    I_LQC2(c, 12, 1, 32);  // 0030ca20 lqc2 vf12,0x20(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[10], r_); }  // 0030ca24 vmulx.xyzw vf10,vf10,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[13], r_); }  // 0030ca28 vmulx.xyzw vf13,vf13,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[11], r_); }  // 0030ca2c vmulx.xyz vf11,vf11,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[14], r_); }  // 0030ca30 vmulx.xyz vf14,vf14,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[12], r_); }  // 0030ca34 vmulx.xyz vf12,vf12,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[15], r_); }  // 0030ca38 vmulx.xyz vf15,vf15,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[13])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[16], r_); }  // 0030ca3c vadd.xyzw vf16,vf10,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[13])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[18], r_); }  // 0030ca40 vmul.xyzw vf18,vf10,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(ld4(s.vf[14])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[11], r_); }  // 0030ca44 vadd.xyz vf11,vf11,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(ld4(s.vf[15])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[12], r_); }  // 0030ca48 vadd.xyz vf12,vf12,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(ld4(s.vf[16])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[17], r_); }  // 0030ca4c vmul.xyzw vf17,vf16,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 0030ca50 vaddax.y ACC,vf18,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 0030ca54 vmaddaz.y ACC,vf4,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[18], r_); }  // 0030ca58 vmaddw.y vf18,vf4,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[17]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030ca5c vadday.x ACC,vf17,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[17]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030ca60 vmaddaz.x ACC,vf4,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[17]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[17], r_); }  // 0030ca64 vmaddw.x vf17,vf4,vf17
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[18].u[1]) << 32) | s.vf[18].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[18].u[3]) << 32) | s.vf[18].u[2]; }  // 0030ca68 qmfc2 v0,vf18
    br = B_GEZ(c, 2);  // 0030ca6c bgez v0,0x0030ca8c /0030ca70 nop
    ;
    if (br) { goto L_0030ca8c; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[13])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vsub(a_, b_)); st4m<15>(s.vf[16], r_); }  // 0030ca74 vsub.xyzw vf16,vf10,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(ld4(s.vf[16])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[17], r_); }  // 0030ca78 vmul.xyzw vf17,vf16,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[17]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030ca7c vadday.x ACC,vf17,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[17]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030ca80 vmaddaz.x ACC,vf4,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[17]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[17], r_); }  // 0030ca84 vmaddw.x vf17,vf4,vf17
    ;  // 0030ca88 nop 
L_0030ca8c:;
    ;  // 0030ca8c nop 
    ;  // 0030ca90 nop 
    { VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[0].u[3], s.vf[17].u[0]); }  // 0030ca94 vrsqrt Q,vf0,vf17
    ;  // 0030ca98 nop 
    I_SQC2(c, 11, 1, 16);  // 0030ca9c sqc2 vf11,0x10(at)
    I_SQC2(c, 12, 1, 32);  // 0030caa0 sqc2 vf12,0x20(at)
    I_LW(c, 2, 1, 28);  // 0030caa4 lw v0,0x1c(at)
    I_LW(c, 3, 13, -20);  // 0030caa8 lw v1,-0x14(t5)
    br = B_NE(c, 2, 0);  // 0030caac bne v0,zero,0x0030cabc /0030cab0 nop
    ;
    if (br) { goto L_0030cabc; }
    I_SW(c, 3, 1, 28);  // 0030cab4 sw v1,0x1c(at)
    ;  // 0030cab8 nop 
L_0030cabc:;
    rc::vu0_sync();  // 0030cabc vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[10], r_); }  // 0030cac0 vmulq.xyzw vf10,vf16,Q
    br = B_NE(c, 13, 14);  // 0030cac4 bne t5,t6,0x0030ca04 /0030cac8 sqc2 vf10,0x0(at)
    I_SQC2(c, 10, 1, 0);
    if (br) { goto L_0030ca04; }
    br = B_NE(c, 15, 0);  // 0030cacc bne t7,zero,0x0030c990 /0030cad0 nop
    ;
    if (br) { goto L_0030c990; }
L_0030cad4:;
    I_LW(c, 15, 24, 84);  // 0030cad4 lw t7,0x54(t8)
    ;  // 0030cad8 nop 
L_0030cadc:;
    br = B_EQ(c, 15, 0);  // 0030cadc beq t7,zero,0x0030cbec /0030cae0 addi v1,t7,0x0
    I_ADDI(c, 3, 15, 0);
    if (br) { goto L_0030cbec; }
    I_LW(c, 1, 3, 4);  // 0030cae4 lw at,0x4(v1)
    I_LBU(c, 2, 3, 3);  // 0030cae8 lbu v0,0x3(v1)
    I_LQC2(c, 6, 1, 0);  // 0030caec lqc2 vf6,0x0(at)
    I_LQC2(c, 8, 1, 16);  // 0030caf0 lqc2 vf8,0x10(at)
    I_LQC2(c, 10, 1, 32);  // 0030caf4 lqc2 vf10,0x20(at)
    I_LQC2(c, 7, 3, 16);  // 0030caf8 lqc2 vf7,0x10(v1)
    I_LQC2(c, 9, 3, 32);  // 0030cafc lqc2 vf9,0x20(v1)
    I_LQC2(c, 11, 3, 48);  // 0030cb00 lqc2 vf11,0x30(v1)
    br = B_NE(c, 2, 0);  // 0030cb04 bne v0,zero,0x0030cb44 /0030cb08 lw t7,0x8(v1)
    I_LW(c, 15, 3, 8);
    if (br) { goto L_0030cb44; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[12], r_); }  // 0030cb0c vmul.w vf12,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[13], r_); }  // 0030cb10 vmul.xyz vf13,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[14], r_); }  // 0030cb14 vmulw.xyz vf14,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[15], r_); }  // 0030cb18 vmulw.xyz vf15,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[6]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[7]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 0030cb1c vopmula.xyz ACC,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[7]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[6]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[16], r_); }  // 0030cb20 vopmsub.xyz vf16,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030cb24 vadday.x ACC,vf13,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[13], r_); }  // 0030cb28 vmaddz.x vf13,vf4,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(ld4(s.vf[15])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[6], r_); }  // 0030cb2c vadd.xyz vf6,vf14,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[16])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[6], r_); }  // 0030cb30 vadd.xyz vf6,vf6,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[6], r_); }  // 0030cb34 vsubx.w vf6,vf12,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 0030cb38 vmul.xyz vf8,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[10], r_); }  // 0030cb3c j 0x0030cbd4 /0030cb40 vadd.xyz vf10,vf10,vf11
    goto L_0030cbd4;
L_0030cb44:;
    I_LW(c, 3, 3, 12);  // 0030cb44 lw v1,0xc(v1)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[18].u[0] = static_cast<uint32_t>(g.lo); s.vf[18].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[18].u[2] = static_cast<uint32_t>(g.hi); s.vf[18].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030cb48 qmtc2 v1,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[18], r_); }  // 0030cb4c vsubx.w vf18,vf0,vf18
    ;  // 0030cb50 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 0030cb54 vmulw.xyzw vf6,vf6,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[7], r_); }  // 0030cb58 vmulx.xyzw vf7,vf7,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 0030cb5c vmulw.xyz vf8,vf8,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 0030cb60 vmulx.xyz vf9,vf9,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 0030cb64 vmulw.xyz vf10,vf10,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[11], r_); }  // 0030cb68 vmulx.xyz vf11,vf11,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[14], r_); }  // 0030cb6c vadd.xyzw vf14,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[16], r_); }  // 0030cb70 vmul.xyzw vf16,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 0030cb74 vadd.xyz vf8,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[10], r_); }  // 0030cb78 vadd.xyz vf10,vf10,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(ld4(s.vf[14])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[15], r_); }  // 0030cb7c vmul.xyzw vf15,vf14,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 0030cb80 vaddax.y ACC,vf16,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 0030cb84 vmaddaz.y ACC,vf4,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[16], r_); }  // 0030cb88 vmaddw.y vf16,vf4,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030cb8c vadday.x ACC,vf15,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030cb90 vmaddaz.x ACC,vf4,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[15], r_); }  // 0030cb94 vmaddw.x vf15,vf4,vf15
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[16].u[1]) << 32) | s.vf[16].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[16].u[3]) << 32) | s.vf[16].u[2]; }  // 0030cb98 qmfc2 v0,vf16
    br = B_GEZ(c, 2);  // 0030cb9c bgez v0,0x0030cbbc /0030cba0 nop
    ;
    if (br) { goto L_0030cbbc; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vsub(a_, b_)); st4m<15>(s.vf[14], r_); }  // 0030cba4 vsub.xyzw vf14,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(ld4(s.vf[14])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[15], r_); }  // 0030cba8 vmul.xyzw vf15,vf14,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030cbac vadday.x ACC,vf15,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030cbb0 vmaddaz.x ACC,vf4,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[15], r_); }  // 0030cbb4 vmaddw.x vf15,vf4,vf15
    ;  // 0030cbb8 nop 
L_0030cbbc:;
    ;  // 0030cbbc nop 
    ;  // 0030cbc0 nop 
    { VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[0].u[3], s.vf[15].u[0]); }  // 0030cbc4 vrsqrt Q,vf0,vf15
    ;  // 0030cbc8 nop 
    rc::vu0_sync();  // 0030cbcc vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 0030cbd0 vmulq.xyzw vf6,vf14,Q
L_0030cbd4:;
    I_SQC2(c, 6, 1, 0);  // 0030cbd4 sqc2 vf6,0x0(at)
    I_SQC2(c, 8, 1, 16);  // 0030cbd8 sqc2 vf8,0x10(at)
    I_SQC2(c, 10, 1, 32);  // 0030cbdc sqc2 vf10,0x20(at)
    I_ADDI(c, 2, 0, 1);  // 0030cbe0 addi v0,zero,0x1
    br = B_NE(c, 15, 0);  // 0030cbe4 bne t7,zero,0x0030cadc /0030cbe8 sw v0,0x1c(at)
    I_SW(c, 2, 1, 28);
    if (br) { goto L_0030cadc; }
L_0030cbec:;
    I_LB(c, 12, 25, 127);  // 0030cbec lb t4,0x7f(t9)
    I_LUI(c, 14, 0x7000u);  // 0030cbf0 lui t6,0x7000
    I_SLL(c, 12, 12, 6);  // 0030cbf4 sll t4,t4,0x6
    I_DADDU(c, 7, 14, 0);  // 0030cbf8 move a3,t6
    I_ADD(c, 12, 12, 14);  // 0030cbfc add t4,t4,t6
    I_DADDU(c, 5, 25, 0);  // 0030cc00 move a1,t9
L_0030cc04:;
    I_LB(c, 6, 5, 0);  // 0030cc04 lb a2,0x0(a1)
    I_ADDI(c, 5, 5, 1);  // 0030cc08 addi a1,a1,0x1
    I_LQC2(c, 10, 7, 0);  // 0030cc0c lqc2 vf10,0x0(a3)
    I_ADDI(c, 7, 7, 64);  // 0030cc10 addi a3,a3,0x40
    ;  // 0030cc14 nop 
    br = B_EQ(c, 6, 0);  // 0030cc18 beq a2,zero,0x0030cc04 /0030cc1c nop
    ;
    if (br) { goto L_0030cc04; }
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[16].u[0] = f[0]; s.vf[16].u[1] = f[1]; s.vf[16].u[2] = f[2]; s.vf[16].u[3] = f[3]; }  // 0030cc20 vmove.xyzw vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[10])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[11], r_); }  // 0030cc24 vadd.xyzw vf11,vf10,vf10
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[2].u[0], s.vf[2].u[1], s.vf[2].u[2], s.vf[2].u[3]}; s.vf[17].u[0] = f[0]; s.vf[17].u[1] = f[1]; s.vf[17].u[2] = f[2]; s.vf[17].u[3] = f[3]; }  // 0030cc28 vmove.xyzw vf17,vf2
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[3].u[0], s.vf[3].u[1], s.vf[3].u[2], s.vf[3].u[3]}; s.vf[18].u[0] = f[0]; s.vf[18].u[1] = f[1]; s.vf[18].u[2] = f[2]; s.vf[18].u[3] = f[3]; }  // 0030cc2c vmove.xyzw vf18,vf3
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[19].u[0] = f[0]; s.vf[19].u[1] = f[1]; s.vf[19].u[2] = f[2]; s.vf[19].u[3] = f[3]; }  // 0030cc30 vmove.xyzw vf19,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[12], r_); }  // 0030cc34 vmulw.xyz vf12,vf11,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[13], r_); }  // 0030cc38 vmulx.xyz vf13,vf11,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<6>(s, vmul(a_, b_)); st4m<6>(s.vf[14], r_); }  // 0030cc3c vmuly.yz vf14,vf11,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vmul(a_, b_)); st4m<4>(s.vf[15], r_); }  // 0030cc40 vmulz.z vf15,vf11,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[17], r_); }  // 0030cc44 vaddz.x vf17,vf0,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[18], r_); }  // 0030cc48 vsuby.x vf18,vf0,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[18], r_); }  // 0030cc4c vaddx.y vf18,vf0,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[14]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[16], r_); }  // 0030cc50 vsuby.x vf16,vf16,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[17], r_); }  // 0030cc54 vsubx.y vf17,vf17,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[18], r_); }  // 0030cc58 vsubx.z vf18,vf18,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[16], r_); }  // 0030cc5c vsubz.y vf16,vf13,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[16], r_); }  // 0030cc60 vaddy.z vf16,vf13,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[17], r_); }  // 0030cc64 vsubx.z vf17,vf14,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[17], r_); }  // 0030cc68 vaddy.x vf17,vf17,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[18], r_); }  // 0030cc6c vaddz.x vf18,vf18,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[14]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[18], r_); }  // 0030cc70 vaddz.y vf18,vf18,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[16], r_); }  // 0030cc74 vsubz.x vf16,vf16,vf15
    I_LW(c, 8, 7, -36);  // 0030cc78 lw t0,-0x24(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[17], r_); }  // 0030cc7c vsubz.y vf17,vf17,vf15
    I_LW(c, 9, 7, -20);  // 0030cc80 lw t1,-0x14(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[14]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[18], r_); }  // 0030cc84 vsuby.z vf18,vf18,vf14
    I_LQC2(c, 8, 7, -48);  // 0030cc88 lqc2 vf8,-0x30(a3)
    br = B_EQ(c, 8, 0);  // 0030cc8c beq t0,zero,0x0030cca4 /0030cc90 lqc2 vf9,-0x20(a3)
    I_LQC2(c, 9, 7, -32);
    if (br) { goto L_0030cca4; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[16], r_); }  // 0030cc94 vmulx.xyz vf16,vf16,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[17], r_); }  // 0030cc98 vmuly.xyz vf17,vf17,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[18], r_); }  // 0030cc9c vmulz.xyz vf18,vf18,vf8
    ;  // 0030cca0 nop 
L_0030cca4:;
    br = B_NE(c, 9, 0);  // 0030cca4 bne t1,zero,0x0030ccbc /0030cca8 vmove.xyzw vf12,vf1
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[12].u[0] = f[0]; s.vf[12].u[1] = f[1]; s.vf[12].u[2] = f[2]; s.vf[12].u[3] = f[3]; }
    if (br) { goto L_0030ccbc; }
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[2].u[0], s.vf[2].u[1], s.vf[2].u[2], s.vf[2].u[3]}; s.vf[13].u[0] = f[0]; s.vf[13].u[1] = f[1]; s.vf[13].u[2] = f[2]; s.vf[13].u[3] = f[3]; }  // 0030ccac vmove.xyzw vf13,vf2
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[3].u[0], s.vf[3].u[1], s.vf[3].u[2], s.vf[3].u[3]}; s.vf[14].u[0] = f[0]; s.vf[14].u[1] = f[1]; s.vf[14].u[2] = f[2]; s.vf[14].u[3] = f[3]; }  // 0030ccb0 vmove.xyzw vf14,vf3
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[15].u[0] = f[0]; s.vf[15].u[1] = f[1]; s.vf[15].u[2] = f[2]; s.vf[15].u[3] = f[3]; }  // 0030ccb4 j 0x0030cccc /0030ccb8 vmove.xyzw vf15,vf0
    goto L_0030cccc;
L_0030ccbc:;
    I_LQC2(c, 12, 9, 0);  // 0030ccbc lqc2 vf12,0x0(t1)
    I_LQC2(c, 13, 9, 16);  // 0030ccc0 lqc2 vf13,0x10(t1)
    I_LQC2(c, 14, 9, 32);  // 0030ccc4 lqc2 vf14,0x20(t1)
    I_LQC2(c, 15, 9, 48);  // 0030ccc8 lqc2 vf15,0x30(t1)
L_0030cccc:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[19], r_); }  // 0030cccc vadd.xyz vf19,vf19,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0030ccd0 vmulax.xyzw ACC,vf12,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0030ccd4 vmadday.xyzw ACC,vf13,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[20], r_); }  // 0030ccd8 vmaddz.xyzw vf20,vf14,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[17]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0030ccdc vmulax.xyzw ACC,vf12,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[17]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0030cce0 vmadday.xyzw ACC,vf13,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[17]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[21], r_); }  // 0030cce4 vmaddz.xyzw vf21,vf14,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0030cce8 vmulax.xyzw ACC,vf12,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0030ccec vmadday.xyzw ACC,vf13,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[22], r_); }  // 0030ccf0 vmaddz.xyzw vf22,vf14,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[19]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0030ccf4 vmulax.xyzw ACC,vf12,vf19
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[19]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0030ccf8 vmadday.xyzw ACC,vf13,vf19
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[19]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0030ccfc vmaddaz.xyzw ACC,vf14,vf19
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[23], r_); }  // 0030cd00 vmaddw.xyzw vf23,vf15,vf0
    I_SQC2(c, 20, 7, -64);  // 0030cd04 sqc2 vf20,-0x40(a3)
    I_SQC2(c, 21, 7, -48);  // 0030cd08 sqc2 vf21,-0x30(a3)
    I_SQC2(c, 22, 7, -32);  // 0030cd0c sqc2 vf22,-0x20(a3)
    br = B_NE(c, 7, 12);  // 0030cd10 bne a3,t4,0x0030cc04 /0030cd14 sqc2 vf23,-0x10(a3)
    I_SQC2(c, 23, 7, -16);
    if (br) { goto L_0030cc04; }
L_0030cd18:;
    ;  // 0030cd18 jr ra /0030cd1c nop
    return;
    // (not reached: the last block jumps back or returns)
}

// a moby's whole local pose on the scratchpad (rac1's moby_pose_eval 0x254b58): records of 0x40 a joint, quaternion,
// scale, translation, the key frames blended over the bind pose.
// orig: L1:0x0030cd20
void moby_pose_local(Ctx& c) {
    const ImageTable& t = image_row("moby_pose_local");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_PCPYLD(c, 31, 31, 0);  // 0030cd20 pcpyld ra,ra,zero
    I_LW(c, 15, 4, 36);  // 0030cd24 lw t7,0x24(a0)
    I_ADDI(c, 24, 4, 0);  // 0030cd28 addi t8,a0,0x0
    ;  // 0030cd2c nop 
    I_LW(c, 12, 24, 88);  // 0030cd30 lw t4,0x58(t8)
    I_LUI(c, 8, 0x1000u);  // 0030cd34 lui t0,0x1000
    I_LW(c, 13, 24, 92);  // 0030cd38 lw t5,0x5c(t8)
    I_ORI(c, 8, 8, 0xd400u);  // 0030cd3c ori t0,t0,0xd400
    I_LW(c, 11, 15, 24);  // 0030cd40 lw t3,0x18(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[5], r_); }  // 0030cd44 vaddw.xyz vf5,vf0,vf0
    I_LBU(c, 10, 15, 8);  // 0030cd48 lbu t2,0x8(t7)
    I_ORI(c, 1, 0, 0x2000u);  // 0030cd4c ori at,zero,0x2000
    I_SW(c, 1, 8, 128);  // 0030cd50 sw at,0x80(t0)
    I_LUI(c, 25, 0x7000u);  // 0030cd54 lui t9,0x7000
    I_SW(c, 11, 8, 16);  // 0030cd58 sw t3,0x10(t0)
    I_SLL(c, 15, 10, 4);  // 0030cd5c sll t7,t2,0x4
    I_SW(c, 10, 8, 32);  // 0030cd60 sw t2,0x20(t0)
    I_ADD(c, 15, 15, 25);  // 0030cd64 add t7,t7,t9
    I_SD(c, 0, 15, 8184);  // 0030cd68 sd zero,0x1ff8(t7)
    I_ORI(c, 1, 0, 0x100u);  // 0030cd6c ori at,zero,0x100
    I_SW(c, 1, 8, 0);  // 0030cd70 sw at,0x0(t0)
    I_ADDI(c, 12, 12, 16);  // 0030cd74 addi t4,t4,0x10
    I_LH(c, 4, 12, -10);  // 0030cd78 lh a0,-0xa(t4)
    I_ADDI(c, 13, 13, 16);  // 0030cd7c addi t5,t5,0x10
    I_LW(c, 9, 24, 68);  // 0030cd80 lw t1,0x44(t8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[5], r_); }  // 0030cd84 vmulx.w vf5,vf0,vf0
    I_SLL(c, 14, 4, 4);  // 0030cd88 sll t6,a0,0x4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 0030cd8c vmulx.xyzw vf1,vf0,vf0
    I_LH(c, 2, 12, -6);  // 0030cd90 lh v0,-0x6(t4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[2], r_); }  // 0030cd94 vmulx.xyzw vf2,vf0,vf0
    I_ADD(c, 14, 14, 25);  // 0030cd98 add t6,t6,t9
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[3].u[0] = f[1]; s.vf[3].u[1] = f[2]; s.vf[3].u[2] = f[3]; s.vf[3].u[3] = f[0]; }  // 0030cd9c vmr32.xyzw vf3,vf0
    I_LH(c, 3, 12, -2);  // 0030cda0 lh v1,-0x2(t4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[1], r_); }  // 0030cda4 vaddw.x vf1,vf1,vf0
    I_SQ(c, 0, 14, 12272);  // 0030cda8 sq zero,0x2ff0(t6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[2], r_); }  // 0030cdac vaddw.y vf2,vf2,vf0
    I_ADDI(c, 5, 25, -128);  // 0030cdb0 addi a1,t9,-0x80
    I_ADDI(c, 6, 10, 0);  // 0030cdb4 addi a2,t2,0x0
L_0030cdb8:;
    I_SQC2(c, 5, 5, 128);  // 0030cdb8 sqc2 vf5,0x80(a1)
    ;  // 0030cdbc nop 
    I_SQC2(c, 5, 5, 144);  // 0030cdc0 sqc2 vf5,0x90(a1)
    I_ADDI(c, 5, 5, 128);  // 0030cdc4 addi a1,a1,0x80
    I_SQC2(c, 5, 5, 64);  // 0030cdc8 sqc2 vf5,0x40(a1)
    I_ADDI(c, 6, 6, -2);  // 0030cdcc addi a2,a2,-0x2
    br = B_GTZ(c, 6);  // 0030cdd0 bgtz a2,0x0030cdb8 /0030cdd4 sqc2 vf5,0x50(a1)
    I_SQC2(c, 5, 5, 80);
    if (br) { goto L_0030cdb8; }
L_0030cdd8:;
    I_LD(c, 1, 15, 8184);  // 0030cdd8 ld at,0x1ff8(t7)
    I_ADDI(c, 5, 25, 12288);  // 0030cddc addi a1,t9,0x3000
    I_ORI(c, 6, 0, 0x100u);  // 0030cde0 ori a2,zero,0x100
    ;  // 0030cde4 nop 
    ;  // 0030cde8 nop 
    ;  // 0030cdec nop 
    br = B_EQ(c, 1, 0);  // 0030cdf0 beq at,zero,0x0030cdd8 /0030cdf4 nop
    ;
    if (br) { goto L_0030cdd8; }
    I_SW(c, 5, 8, 128);  // 0030cdf8 sw a1,0x80(t0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[9], r_); }  // 0030cdfc vmulx.w vf9,vf0,vf0
    I_SW(c, 12, 8, 16);  // 0030ce00 sw t4,0x10(t0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[10], r_); }  // 0030ce04 vmulx.w vf10,vf0,vf0
    I_SW(c, 4, 8, 32);  // 0030ce08 sw a0,0x20(t0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[11], r_); }  // 0030ce0c vmulx.w vf11,vf0,vf0
    I_SW(c, 6, 8, 0);  // 0030ce10 sw a2,0x0(t0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[12], r_); }  // 0030ce14 vmulx.w vf12,vf0,vf0
    I_ADDI(c, 5, 10, 0);  // 0030ce18 addi a1,t2,0x0
    I_ADDI(c, 6, 25, 8192);  // 0030ce1c addi a2,t9,0x2000
    I_ADDI(c, 7, 25, -256);  // 0030ce20 addi a3,t9,-0x100
    ;  // 0030ce24 nop 
L_0030ce28:;
    I_LQC2(c, 5, 6, 0);  // 0030ce28 lqc2 vf5,0x0(a2)
    I_ADDI(c, 7, 7, 256);  // 0030ce2c addi a3,a3,0x100
    I_LQC2(c, 6, 6, 16);  // 0030ce30 lqc2 vf6,0x10(a2)
    I_ADDI(c, 5, 5, -4);  // 0030ce34 addi a1,a1,-0x4
    I_LQC2(c, 7, 6, 32);  // 0030ce38 lqc2 vf7,0x20(a2)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 0030ce3c vmulw.xyz vf9,vf5,vf0
    I_LQC2(c, 8, 6, 48);  // 0030ce40 lqc2 vf8,0x30(a2)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 0030ce44 vmulw.xyz vf10,vf6,vf0
    I_SQC2(c, 5, 7, 32);  // 0030ce48 sqc2 vf5,0x20(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[11], r_); }  // 0030ce4c vmulw.xyz vf11,vf7,vf0
    I_SQC2(c, 6, 7, 96);  // 0030ce50 sqc2 vf6,0x60(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[12], r_); }  // 0030ce54 vmulw.xyz vf12,vf8,vf0
    I_SQC2(c, 7, 7, 160);  // 0030ce58 sqc2 vf7,0xa0(a3)
    I_SQC2(c, 8, 7, 224);  // 0030ce5c sqc2 vf8,0xe0(a3)
    I_SQC2(c, 9, 7, 48);  // 0030ce60 sqc2 vf9,0x30(a3)
    I_SQC2(c, 10, 7, 112);  // 0030ce64 sqc2 vf10,0x70(a3)
    I_SQC2(c, 11, 7, 176);  // 0030ce68 sqc2 vf11,0xb0(a3)
    I_ADDI(c, 6, 6, 64);  // 0030ce6c addi a2,a2,0x40
    br = B_GTZ(c, 5);  // 0030ce70 bgtz a1,0x0030ce28 /0030ce74 sqc2 vf12,0xf0(a3)
    I_SQC2(c, 12, 7, 240);
    if (br) { goto L_0030ce28; }
    br = B_EQ(c, 9, 0);  // 0030ce78 beq t1,zero,0x0030d3b0 /0030ce7c nop
    ;
    if (br) { goto L_0030d3b0; }
    I_LBU(c, 7, 24, 66);  // 0030ce80 lbu a3,0x42(t8)
    I_LBU(c, 8, 24, 67);  // 0030ce84 lbu t0,0x43(t8)
    I_LBU(c, 5, 24, 64);  // 0030ce88 lbu a1,0x40(t8)
    ;  // 0030ce8c nop 
    I_LBU(c, 6, 24, 65);  // 0030ce90 lbu a2,0x41(t8)
    I_SUB(c, 31, 7, 8);  // 0030ce94 sub ra,a3,t0
    I_LH(c, 7, 13, -10);  // 0030ce98 lh a3,-0xa(t5)
    I_ADDI(c, 5, 5, 1);  // 0030ce9c addi a1,a1,0x1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[9]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030cea0 qmtc2 t1,vf4
    I_SUB(c, 5, 5, 6);  // 0030cea4 sub a1,a1,a2
    I_OR(c, 31, 31, 5);  // 0030cea8 or ra,ra,a1
    ;  // 0030ceac nop 
    I_SLL(c, 15, 7, 4);  // 0030ceb0 sll t7,a3,0x4
    I_LH(c, 5, 13, -6);  // 0030ceb4 lh a1,-0x6(t5)
    I_ADD(c, 15, 15, 25);  // 0030ceb8 add t7,t7,t9
    I_LH(c, 6, 13, -2);  // 0030cebc lh a2,-0x2(t5)
    I_SQ(c, 0, 15, 13808);  // 0030cec0 sq zero,0x35f0(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[4], r_); }  // 0030cec4 vsubx.w vf4,vf0,vf4
L_0030cec8:;
    I_LD(c, 1, 14, 12272);  // 0030cec8 ld at,0x2ff0(t6)
    I_LUI(c, 8, 0x1000u);  // 0030cecc lui t0,0x1000
    I_ORI(c, 8, 8, 0xd400u);  // 0030ced0 ori t0,t0,0xd400
    ;  // 0030ced4 nop 
    ;  // 0030ced8 nop 
    ;  // 0030cedc nop 
    br = B_EQ(c, 1, 0);  // 0030cee0 beq at,zero,0x0030cec8 /0030cee4 nop
    ;
    if (br) { goto L_0030cec8; }
    I_SW(c, 13, 8, 16);  // 0030cee8 sw t5,0x10(t0)
    I_ADDI(c, 1, 25, 13824);  // 0030ceec addi at,t9,0x3600
    I_SW(c, 1, 8, 128);  // 0030cef0 sw at,0x80(t0)
    I_ADDI(c, 14, 25, 15616);  // 0030cef4 addi t6,t9,0x3d00
    I_SW(c, 7, 8, 32);  // 0030cef8 sw a3,0x20(t0)
    I_ORI(c, 1, 0, 0x100u);  // 0030cefc ori at,zero,0x100
    I_SW(c, 1, 8, 0);  // 0030cf00 sw at,0x0(t0)
    I_ADDI(c, 13, 25, 15360);  // 0030cf04 addi t5,t9,0x3c00
    I_SLL(c, 7, 10, 3);  // 0030cf08 sll a3,t2,0x3
    I_ADDI(c, 4, 25, 12288);  // 0030cf0c addi a0,t9,0x3000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[5], r_); }  // 0030cf10 vmulx.xyzw vf5,vf0,vf0
    I_ADD(c, 4, 4, 7);  // 0030cf14 add a0,a0,a3
    br = B_EQ(c, 2, 0);  // 0030cf18 beq v0,zero,0x0030cf80 /0030cf1c ld a3,0x0(a0)
    I_LD(c, 7, 4, 0);
    if (br) { goto L_0030cf80; }
    I_LBU(c, 8, 4, 6);  // 0030cf20 lbu t0,0x6(a0)
    I_PEXTLH(c, 9, 7, 0);  // 0030cf24 pextlh t1,a3,zero
    (void)rc::vu0_xfer(false);  // 0030cf28 qmtc2 zero,vf0
    I_PSRLW(c, 9, 9, 13);  // 0030cf2c psrlw t1,t1,0xd
L_0030cf30:;
    br = B_LEZ(c, 2);  // 0030cf30 blez v0,0x0030cf80 /0030cf34 nop
    ;
    if (br) { goto L_0030cf80; }
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[9]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030cf38 qmtc2 t1,vf6
    I_DSRL32(c, 12, 7, 30);  // 0030cf3c dsrl32 t4,a3,0x1e
    I_SLL(c, 11, 8, 6);  // 0030cf40 sll t3,t0,0x6
    I_LD(c, 7, 4, 8);  // 0030cf44 ld a3,0x8(a0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[2])) * (1.0f / 32768.0f)); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; }  // 0030cf48 vitof15.xyz vf5,vf6
    I_ADD(c, 11, 11, 25);  // 0030cf4c add t3,t3,t9
    I_ADDI(c, 4, 4, 8);  // 0030cf50 addi a0,a0,0x8
    I_ADDI(c, 2, 2, -1);  // 0030cf54 addi v0,v0,-0x1
    I_LBU(c, 8, 4, 6);  // 0030cf58 lbu t0,0x6(a0)
    I_PEXTLH(c, 9, 7, 0);  // 0030cf5c pextlh t1,a3,zero
    br = B_EQ(c, 12, 0);  // 0030cf60 beq t4,zero,0x0030cf30 /0030cf64 psrlw t1,t1,0xd
    I_PSRLW(c, 9, 9, 13);
    if (br) { goto L_0030cf30; }
    I_SW(c, 11, 13, 0);  // 0030cf68 sw t3,0x0(t5)
    I_ADDI(c, 13, 13, 4);  // 0030cf6c addi t5,t5,0x4
    I_SQC2(c, 5, 11, 0);  // 0030cf70 sqc2 vf5,0x0(t3)
    I_ADDI(c, 1, 0, -4);  // 0030cf74 addi at,zero,-0x4
    br = B_GTZ(c, 2);  // 0030cf78 bgtz v0,0x0030cf30 /0030cf7c sw at,0xc(t3)
    I_SW(c, 1, 11, 12);
    if (br) { goto L_0030cf30; }
L_0030cf80:;
    br = B_EQ(c, 3, 0);  // 0030cf80 beq v1,zero,0x0030cfe0 /0030cf84 ld a3,0x0(a0)
    I_LD(c, 7, 4, 0);
    if (br) { goto L_0030cfe0; }
    I_LBU(c, 8, 4, 6);  // 0030cf88 lbu t0,0x6(a0)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[5].u[3] = f[3]; }  // 0030cf8c vmove.w vf5,vf0
    I_PEXTLH(c, 7, 7, 0);  // 0030cf90 pextlh a3,a3,zero
    I_PSRAW(c, 7, 7, 16);  // 0030cf94 psraw a3,a3,0x10
L_0030cf98:;
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030cf98 qmtc2 a3,vf6
    I_SLL(c, 12, 8, 6);  // 0030cf9c sll t4,t0,0x6
    I_ADD(c, 12, 12, 25);  // 0030cfa0 add t4,t4,t9
    I_LD(c, 7, 4, 8);  // 0030cfa4 ld a3,0x8(a0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[2])) * 1.0f); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; }  // 0030cfa8 vitof0.xyz vf5,vf6
    I_ADDI(c, 4, 4, 8);  // 0030cfac addi a0,a0,0x8
    I_LBU(c, 8, 4, 6);  // 0030cfb0 lbu t0,0x6(a0)
    I_PEXTLH(c, 7, 7, 0);  // 0030cfb4 pextlh a3,a3,zero
    I_SW(c, 12, 14, 0);  // 0030cfb8 sw t4,0x0(t6)
    I_ADDI(c, 14, 14, 4);  // 0030cfbc addi t6,t6,0x4
    I_LW(c, 11, 12, 44);  // 0030cfc0 lw t3,0x2c(t4)
    I_PSRAW(c, 7, 7, 16);  // 0030cfc4 psraw a3,a3,0x10
    I_SQC2(c, 5, 12, 32);  // 0030cfc8 sqc2 vf5,0x20(t4)
    I_ADDI(c, 3, 3, -1);  // 0030cfcc addi v1,v1,-0x1
    I_SW(c, 11, 12, 44);  // 0030cfd0 sw t3,0x2c(t4)
    I_ADDI(c, 1, 0, -4);  // 0030cfd4 addi at,zero,-0x4
    br = B_GTZ(c, 3);  // 0030cfd8 bgtz v1,0x0030cf98 /0030cfdc sw at,0x3c(t4)
    I_SW(c, 1, 12, 60);
    if (br) { goto L_0030cf98; }
L_0030cfe0:;
    I_LD(c, 1, 15, 13808);  // 0030cfe0 ld at,0x35f0(t7)
    I_SLL(c, 7, 10, 3);  // 0030cfe4 sll a3,t2,0x3
    I_ADDI(c, 4, 25, 13824);  // 0030cfe8 addi a0,t9,0x3600
    ;  // 0030cfec nop 
    ;  // 0030cff0 nop 
    ;  // 0030cff4 nop 
    br = B_EQ(c, 1, 0);  // 0030cff8 beq at,zero,0x0030cfe0 /0030cffc add a0,a0,a3
    I_ADD(c, 4, 4, 7);
    if (br) { goto L_0030cfe0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[5], r_); }  // 0030d000 vmulx.xyzw vf5,vf0,vf0
    ;  // 0030d004 nop 
    br = B_EQ(c, 5, 0);  // 0030d008 beq a1,zero,0x0030d070 /0030d00c ld a3,0x0(a0)
    I_LD(c, 7, 4, 0);
    if (br) { goto L_0030d070; }
    I_LBU(c, 8, 4, 6);  // 0030d010 lbu t0,0x6(a0)
    I_PEXTLH(c, 9, 7, 0);  // 0030d014 pextlh t1,a3,zero
    (void)rc::vu0_xfer(false);  // 0030d018 qmtc2 zero,vf0
    I_PSRLW(c, 9, 9, 13);  // 0030d01c psrlw t1,t1,0xd
L_0030d020:;
    br = B_LEZ(c, 5);  // 0030d020 blez a1,0x0030d070 /0030d024 nop
    ;
    if (br) { goto L_0030d070; }
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[9]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d028 qmtc2 t1,vf6
    I_DSRL32(c, 12, 7, 30);  // 0030d02c dsrl32 t4,a3,0x1e
    I_SLL(c, 11, 8, 6);  // 0030d030 sll t3,t0,0x6
    I_LD(c, 7, 4, 8);  // 0030d034 ld a3,0x8(a0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[2])) * (1.0f / 32768.0f)); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; }  // 0030d038 vitof15.xyz vf5,vf6
    I_ADD(c, 11, 11, 25);  // 0030d03c add t3,t3,t9
    I_LBU(c, 8, 4, 14);  // 0030d040 lbu t0,0xe(a0)
    I_ADDI(c, 4, 4, 8);  // 0030d044 addi a0,a0,0x8
    I_PEXTLH(c, 9, 7, 0);  // 0030d048 pextlh t1,a3,zero
    I_SW(c, 11, 13, 0);  // 0030d04c sw t3,0x0(t5)
    I_PSRLW(c, 9, 9, 13);  // 0030d050 psrlw t1,t1,0xd
    I_LW(c, 1, 11, 12);  // 0030d054 lw at,0xc(t3)
    br = B_EQ(c, 12, 0);  // 0030d058 beq t4,zero,0x0030d020 /0030d05c addi a1,a1,-0x1
    I_ADDI(c, 5, 5, -1);
    if (br) { goto L_0030d020; }
    I_SQC2(c, 5, 11, 16);  // 0030d060 sqc2 vf5,0x10(t3)
    I_ADDI(c, 13, 13, 4);  // 0030d064 addi t5,t5,0x4
    br = B_NE(c, 5, 0);  // 0030d068 bne a1,zero,0x0030d020 /0030d06c add t5,t5,at
    I_ADD(c, 13, 13, 1);
    if (br) { goto L_0030d020; }
L_0030d070:;
    br = B_EQ(c, 6, 0);  // 0030d070 beq a2,zero,0x0030d0c8 /0030d074 ld a3,0x0(a0)
    I_LD(c, 7, 4, 0);
    if (br) { goto L_0030d0c8; }
    I_LBU(c, 8, 4, 6);  // 0030d078 lbu t0,0x6(a0)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[5].u[3] = f[3]; }  // 0030d07c vmove.w vf5,vf0
    I_PEXTLH(c, 7, 7, 0);  // 0030d080 pextlh a3,a3,zero
    I_PSRAW(c, 7, 7, 16);  // 0030d084 psraw a3,a3,0x10
L_0030d088:;
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d088 qmtc2 a3,vf6
    I_SLL(c, 12, 8, 6);  // 0030d08c sll t4,t0,0x6
    I_ADD(c, 12, 12, 25);  // 0030d090 add t4,t4,t9
    I_LD(c, 7, 4, 8);  // 0030d094 ld a3,0x8(a0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[2])) * 1.0f); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; }  // 0030d098 vitof0.xyz vf5,vf6
    I_ADDI(c, 4, 4, 8);  // 0030d09c addi a0,a0,0x8
    I_LBU(c, 8, 4, 6);  // 0030d0a0 lbu t0,0x6(a0)
    I_PEXTLH(c, 7, 7, 0);  // 0030d0a4 pextlh a3,a3,zero
    I_SW(c, 12, 14, 0);  // 0030d0a8 sw t4,0x0(t6)
    I_PSRAW(c, 7, 7, 16);  // 0030d0ac psraw a3,a3,0x10
    I_LW(c, 1, 12, 60);  // 0030d0b0 lw at,0x3c(t4)
    I_ADDI(c, 14, 14, 4);  // 0030d0b4 addi t6,t6,0x4
    I_SQC2(c, 5, 12, 48);  // 0030d0b8 sqc2 vf5,0x30(t4)
    I_ADDI(c, 6, 6, -1);  // 0030d0bc addi a2,a2,-0x1
    br = B_GTZ(c, 6);  // 0030d0c0 bgtz a2,0x0030d088 /0030d0c4 add t6,t6,at
    I_ADD(c, 14, 14, 1);
    if (br) { goto L_0030d088; }
L_0030d0c8:;
    I_ADDI(c, 1, 25, 15360);  // 0030d0c8 addi at,t9,0x3c00
    ;  // 0030d0cc nop 
    I_LW(c, 2, 1, 0);  // 0030d0d0 lw v0,0x0(at)
    I_ADDI(c, 3, 25, 8192);  // 0030d0d4 addi v1,t9,0x2000
    br = B_EQ(c, 1, 13);  // 0030d0d8 beq at,t5,0x0030d118 /0030d0dc sw v1,0x0(t5)
    I_SW(c, 3, 13, 0);
    if (br) { goto L_0030d118; }
    I_LQC2(c, 5, 2, 0);  // 0030d0e0 lqc2 vf5,0x0(v0)
    I_LQC2(c, 6, 2, 16);  // 0030d0e4 lqc2 vf6,0x10(v0)
L_0030d0e8:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 0030d0e8 vmulaw.xyz ACC,vf5,vf4
    I_ADDI(c, 3, 2, 0);  // 0030d0ec addi v1,v0,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[7], r_); }  // 0030d0f0 vmaddx.xyz vf7,vf6,vf4
    I_LW(c, 4, 2, 28);  // 0030d0f4 lw a0,0x1c(v0)
    I_LW(c, 2, 1, 4);  // 0030d0f8 lw v0,0x4(at)
    I_ADDI(c, 1, 1, 4);  // 0030d0fc addi at,at,0x4
    I_LQC2(c, 5, 2, 0);  // 0030d100 lqc2 vf5,0x0(v0)
    I_LQC2(c, 6, 2, 16);  // 0030d104 lqc2 vf6,0x10(v0)
    I_SQC2(c, 7, 3, 16);  // 0030d108 sqc2 vf7,0x10(v1)
    ;  // 0030d10c nop 
    br = B_NE(c, 1, 13);  // 0030d110 bne at,t5,0x0030d0e8 /0030d114 sw a0,0x1c(v1)
    I_SW(c, 4, 3, 28);
    if (br) { goto L_0030d0e8; }
L_0030d118:;
    I_ADDI(c, 1, 25, 15616);  // 0030d118 addi at,t9,0x3d00
    ;  // 0030d11c nop 
    I_LW(c, 2, 1, 0);  // 0030d120 lw v0,0x0(at)
    I_ADDI(c, 3, 25, 8192);  // 0030d124 addi v1,t9,0x2000
    br = B_EQ(c, 1, 14);  // 0030d128 beq at,t6,0x0030d168 /0030d12c sw v1,0x0(t6)
    I_SW(c, 3, 14, 0);
    if (br) { goto L_0030d168; }
    I_LQC2(c, 5, 2, 32);  // 0030d130 lqc2 vf5,0x20(v0)
    I_LQC2(c, 6, 2, 48);  // 0030d134 lqc2 vf6,0x30(v0)
L_0030d138:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 0030d138 vmulaw.xyz ACC,vf5,vf4
    I_ADDI(c, 3, 2, 0);  // 0030d13c addi v1,v0,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[7], r_); }  // 0030d140 vmaddx.xyz vf7,vf6,vf4
    I_LW(c, 4, 2, 44);  // 0030d144 lw a0,0x2c(v0)
    I_LW(c, 2, 1, 4);  // 0030d148 lw v0,0x4(at)
    I_ADDI(c, 1, 1, 4);  // 0030d14c addi at,at,0x4
    I_LQC2(c, 5, 2, 32);  // 0030d150 lqc2 vf5,0x20(v0)
    I_LQC2(c, 6, 2, 48);  // 0030d154 lqc2 vf6,0x30(v0)
    I_SQC2(c, 7, 3, 32);  // 0030d158 sqc2 vf7,0x20(v1)
    ;  // 0030d15c nop 
    br = B_NE(c, 1, 14);  // 0030d160 bne at,t6,0x0030d138 /0030d164 sw a0,0x2c(v1)
    I_SW(c, 4, 3, 44);
    if (br) { goto L_0030d138; }
L_0030d168:;
    I_ADDI(c, 1, 25, 12288);  // 0030d168 addi at,t9,0x3000
    I_ADDI(c, 2, 25, 13824);  // 0030d16c addi v0,t9,0x3600
    I_LQ(c, 6, 1, 0);  // 0030d170 lq a2,0x0(at)
    I_ADDI(c, 3, 10, 0);  // 0030d174 addi v1,t2,0x0
    I_LQ(c, 8, 2, 0);  // 0030d178 lq t0,0x0(v0)
    I_ADDI(c, 4, 25, -128);  // 0030d17c addi a0,t9,-0x80
    br = B_NE(c, 31, 0);  // 0030d180 bne ra,zero,0x0030d228 /0030d184 pextlh a1,a2,zero
    I_PEXTLH(c, 5, 6, 0);
    if (br) { goto L_0030d228; }
    (void)rc::vu0_xfer(false);  // 0030d188 qmtc2 zero,vf0
    I_PSRAW(c, 5, 5, 16);  // 0030d18c psraw a1,a1,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d190 qmtc2 a1,vf5
    I_PEXTUH(c, 6, 6, 0);  // 0030d194 pextuh a2,a2,zero
L_0030d198:;
    (void)rc::vu0_xfer(false);  // 0030d198 qmtc2 zero,vf0
    I_PSRAW(c, 6, 6, 16);  // 0030d19c psraw a2,a2,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[6]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d1a0 qmtc2 a2,vf6
    I_PEXTLH(c, 7, 8, 0);  // 0030d1a4 pextlh a3,t0,zero
    (void)rc::vu0_xfer(false);  // 0030d1a8 qmtc2 zero,vf0
    I_PSRAW(c, 7, 7, 16);  // 0030d1ac psraw a3,a3,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[7].u[0] = static_cast<uint32_t>(g.lo); s.vf[7].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[7].u[2] = static_cast<uint32_t>(g.hi); s.vf[7].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d1b0 qmtc2 a3,vf7
    I_PEXTUH(c, 8, 8, 0);  // 0030d1b4 pextuh t0,t0,zero
    (void)rc::vu0_xfer(false);  // 0030d1b8 qmtc2 zero,vf0
    I_PSRAW(c, 8, 8, 16);  // 0030d1bc psraw t0,t0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d1c0 qmtc2 t0,vf8
    I_ADDI(c, 4, 4, 128);  // 0030d1c4 addi a0,a0,0x80
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[3])) * (1.0f / 32768.0f)); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; s.vf[5].u[3] = r3; }  // 0030d1c8 vitof15.xyzw vf5,vf5
    I_ADDI(c, 1, 1, 16);  // 0030d1cc addi at,at,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[3])) * (1.0f / 32768.0f)); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 0030d1d0 vitof15.xyzw vf6,vf6
    I_ADDI(c, 2, 2, 16);  // 0030d1d4 addi v0,v0,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[3])) * (1.0f / 32768.0f)); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; s.vf[7].u[3] = r3; }  // 0030d1d8 vitof15.xyzw vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[3])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; }  // 0030d1dc vitof15.xyzw vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0030d1e0 vmulaw.xyzw ACC,vf5,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[9], r_); }  // 0030d1e4 vmaddx.xyzw vf9,vf7,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0030d1e8 vmulaw.xyzw ACC,vf6,vf4
    I_LQ(c, 6, 1, 0);  // 0030d1ec lq a2,0x0(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[10], r_); }  // 0030d1f0 vmaddx.xyzw vf10,vf8,vf4
    I_LQ(c, 8, 2, 0);  // 0030d1f4 lq t0,0x0(v0)
    (void)rc::vu0_xfer(false);  // 0030d1f8 qmtc2 zero,vf0
    I_PEXTLH(c, 5, 6, 0);  // 0030d1fc pextlh a1,a2,zero
    (void)rc::vu0_xfer(false);  // 0030d200 qmtc2 zero,vf0
    I_PSRAW(c, 5, 5, 16);  // 0030d204 psraw a1,a1,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d208 qmtc2 a1,vf5
    I_PEXTUH(c, 6, 6, 0);  // 0030d20c pextuh a2,a2,zero
    I_SQC2(c, 9, 4, 0);  // 0030d210 sqc2 vf9,0x0(a0)
    I_ADDI(c, 3, 3, -2);  // 0030d214 addi v1,v1,-0x2
    br = B_GTZ(c, 3);  // 0030d218 bgtz v1,0x0030d198 /0030d21c sqc2 vf10,0x40(a0)
    I_SQC2(c, 10, 4, 64);
    if (br) { goto L_0030d198; }
    ;  // 0030d220 j 0x0030d510 /0030d224 nop
    goto L_0030d510;
L_0030d228:;
    (void)rc::vu0_xfer(false);  // 0030d228 qmtc2 zero,vf0
    I_PSRAW(c, 5, 5, 16);  // 0030d22c psraw a1,a1,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d230 qmtc2 a1,vf5
    I_PEXTUH(c, 6, 6, 0);  // 0030d234 pextuh a2,a2,zero
    (void)rc::vu0_xfer(false);  // 0030d238 qmtc2 zero,vf0
    I_PSRAW(c, 6, 6, 16);  // 0030d23c psraw a2,a2,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[6]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d240 qmtc2 a2,vf6
    I_PEXTLH(c, 7, 8, 0);  // 0030d244 pextlh a3,t0,zero
    (void)rc::vu0_xfer(false);  // 0030d248 qmtc2 zero,vf0
    I_PSRAW(c, 7, 7, 16);  // 0030d24c psraw a3,a3,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[7].u[0] = static_cast<uint32_t>(g.lo); s.vf[7].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[7].u[2] = static_cast<uint32_t>(g.hi); s.vf[7].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d250 qmtc2 a3,vf7
    I_PEXTUH(c, 8, 8, 0);  // 0030d254 pextuh t0,t0,zero
    (void)rc::vu0_xfer(false);  // 0030d258 qmtc2 zero,vf0
    I_PSRAW(c, 8, 8, 16);  // 0030d25c psraw t0,t0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d260 qmtc2 t0,vf8
    ;  // 0030d264 nop 
L_0030d268:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[3])) * (1.0f / 32768.0f)); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; s.vf[5].u[3] = r3; }  // 0030d268 vitof15.xyzw vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[3])) * (1.0f / 32768.0f)); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; s.vf[7].u[3] = r3; }  // 0030d26c vitof15.xyzw vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[3])) * (1.0f / 32768.0f)); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 0030d270 vitof15.xyzw vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[3])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; }  // 0030d274 vitof15.xyzw vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[5], r_); }  // 0030d278 vmulw.xyzw vf5,vf5,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[7], r_); }  // 0030d27c vmulx.xyzw vf7,vf7,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 0030d280 vmulw.xyzw vf6,vf6,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[8], r_); }  // 0030d284 vmulx.xyzw vf8,vf8,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[9], r_); }  // 0030d288 vadd.xyzw vf9,vf5,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[10], r_); }  // 0030d28c vmul.xyzw vf10,vf5,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[11], r_); }  // 0030d290 vadd.xyzw vf11,vf6,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[12], r_); }  // 0030d294 vmul.xyzw vf12,vf6,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[13], r_); }  // 0030d298 vmul.xyzw vf13,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 0030d29c vaddax.y ACC,vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 0030d2a0 vmaddaz.y ACC,vf2,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[14], r_); }  // 0030d2a4 vmaddw.y vf14,vf2,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030d2a8 vadday.x ACC,vf13,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030d2ac vmaddaz.x ACC,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[13], r_); }  // 0030d2b0 vmaddw.x vf13,vf1,vf13
    { const VUState& s = rc::vu0_xfer(false); c.gpr[5].lo = (static_cast<uint64_t>(s.vf[14].u[1]) << 32) | s.vf[14].u[0]; c.gpr[5].hi = (static_cast<uint64_t>(s.vf[14].u[3]) << 32) | s.vf[14].u[2]; }  // 0030d2b4 qmfc2 a1,vf14
    br = B_GEZ(c, 5);  // 0030d2b8 bgez a1,0x0030d2d8 /0030d2bc nop
    ;
    if (br) { goto L_0030d2d8; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vsub(a_, b_)); st4m<15>(s.vf[9], r_); }  // 0030d2c0 vsub.xyzw vf9,vf5,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[13], r_); }  // 0030d2c4 vmul.xyzw vf13,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030d2c8 vadday.x ACC,vf13,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030d2cc vmaddaz.x ACC,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[13], r_); }  // 0030d2d0 vmaddw.x vf13,vf1,vf13
    ;  // 0030d2d4 nop 
L_0030d2d8:;
    ;  // 0030d2d8 nop 
    ;  // 0030d2dc nop 
    { VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[0].u[3], s.vf[13].u[0]); }  // 0030d2e0 vrsqrt Q,vf0,vf13
    ;  // 0030d2e4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[15], r_); }  // 0030d2e8 vmul.xyzw vf15,vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 0030d2ec vaddax.y ACC,vf12,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 0030d2f0 vmaddaz.y ACC,vf2,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[16], r_); }  // 0030d2f4 vmaddw.y vf16,vf2,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030d2f8 vadday.x ACC,vf15,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030d2fc vmaddaz.x ACC,vf1,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[15], r_); }  // 0030d300 vmaddw.x vf15,vf1,vf15
    { const VUState& s = rc::vu0_xfer(false); c.gpr[5].lo = (static_cast<uint64_t>(s.vf[16].u[1]) << 32) | s.vf[16].u[0]; c.gpr[5].hi = (static_cast<uint64_t>(s.vf[16].u[3]) << 32) | s.vf[16].u[2]; }  // 0030d304 qmfc2 a1,vf16
    br = B_GEZ(c, 5);  // 0030d308 bgez a1,0x0030d328 /0030d30c nop
    ;
    if (br) { goto L_0030d328; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vsub(a_, b_)); st4m<15>(s.vf[11], r_); }  // 0030d310 vsub.xyzw vf11,vf6,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[15], r_); }  // 0030d314 vmul.xyzw vf15,vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030d318 vadday.x ACC,vf15,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030d31c vmaddaz.x ACC,vf1,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[15], r_); }  // 0030d320 vmaddw.x vf15,vf1,vf15
    ;  // 0030d324 nop 
L_0030d328:;
    rc::vu0_sync();  // 0030d328 vnop 
    rc::vu0_sync();  // 0030d32c vnop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[9], r_); }  // 0030d330 vmulq.xyzw vf9,vf9,Q
    { VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[0].u[3], s.vf[15].u[0]); }  // 0030d334 vrsqrt Q,vf0,vf15
    I_LQ(c, 6, 1, 16);  // 0030d338 lq a2,0x10(at)
    I_ADDI(c, 1, 1, 16);  // 0030d33c addi at,at,0x10
    I_LQ(c, 8, 2, 16);  // 0030d340 lq t0,0x10(v0)
    I_ADDI(c, 2, 2, 16);  // 0030d344 addi v0,v0,0x10
    (void)rc::vu0_xfer(false);  // 0030d348 qmtc2 zero,vf0
    I_PEXTLH(c, 5, 6, 0);  // 0030d34c pextlh a1,a2,zero
    (void)rc::vu0_xfer(false);  // 0030d350 qmtc2 zero,vf0
    I_PSRAW(c, 5, 5, 16);  // 0030d354 psraw a1,a1,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d358 qmtc2 a1,vf5
    I_PEXTUH(c, 6, 6, 0);  // 0030d35c pextuh a2,a2,zero
    (void)rc::vu0_xfer(false);  // 0030d360 qmtc2 zero,vf0
    I_PSRAW(c, 6, 6, 16);  // 0030d364 psraw a2,a2,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[6]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d368 qmtc2 a2,vf6
    I_PEXTLH(c, 7, 8, 0);  // 0030d36c pextlh a3,t0,zero
    (void)rc::vu0_xfer(false);  // 0030d370 qmtc2 zero,vf0
    I_PSRAW(c, 7, 7, 16);  // 0030d374 psraw a3,a3,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[7].u[0] = static_cast<uint32_t>(g.lo); s.vf[7].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[7].u[2] = static_cast<uint32_t>(g.hi); s.vf[7].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d378 qmtc2 a3,vf7
    I_PEXTUH(c, 8, 8, 0);  // 0030d37c pextuh t0,t0,zero
    (void)rc::vu0_xfer(false);  // 0030d380 qmtc2 zero,vf0
    I_PSRAW(c, 8, 8, 16);  // 0030d384 psraw t0,t0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d388 qmtc2 t0,vf8
    ;  // 0030d38c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[11], r_); }  // 0030d390 vmulq.xyzw vf11,vf11,Q
    I_ADDI(c, 4, 4, 128);  // 0030d394 addi a0,a0,0x80
    I_SQC2(c, 9, 4, 0);  // 0030d398 sqc2 vf9,0x0(a0)
    I_ADDI(c, 3, 3, -2);  // 0030d39c addi v1,v1,-0x2
    br = B_GTZ(c, 3);  // 0030d3a0 bgtz v1,0x0030d268 /0030d3a4 sqc2 vf11,0x40(a0)
    I_SQC2(c, 11, 4, 64);
    if (br) { goto L_0030d268; }
    ;  // 0030d3a8 j 0x0030d510 /0030d3ac nop
    goto L_0030d510;
L_0030d3b0:;
    I_LD(c, 1, 14, 12272);  // 0030d3b0 ld at,0x2ff0(t6)
    I_SLL(c, 5, 10, 3);  // 0030d3b4 sll a1,t2,0x3
    I_ADDI(c, 12, 25, 12288);  // 0030d3b8 addi t4,t9,0x3000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[5], r_); }  // 0030d3bc vmulx.xyzw vf5,vf0,vf0
    ;  // 0030d3c0 nop 
    ;  // 0030d3c4 nop 
    br = B_EQ(c, 1, 0);  // 0030d3c8 beq at,zero,0x0030d3b0 /0030d3cc add t4,t4,a1
    I_ADD(c, 12, 12, 5);
    if (br) { goto L_0030d3b0; }
    br = B_EQ(c, 2, 0);  // 0030d3d0 beq v0,zero,0x0030d428 /0030d3d4 ld a1,0x0(t4)
    I_LD(c, 5, 12, 0);
    if (br) { goto L_0030d428; }
    I_LBU(c, 6, 12, 6);  // 0030d3d8 lbu a2,0x6(t4)
    I_PEXTLH(c, 7, 5, 0);  // 0030d3dc pextlh a3,a1,zero
    (void)rc::vu0_xfer(false);  // 0030d3e0 qmtc2 zero,vf0
    I_PSRLW(c, 7, 7, 13);  // 0030d3e4 psrlw a3,a3,0xd
L_0030d3e8:;
    br = B_LEZ(c, 2);  // 0030d3e8 blez v0,0x0030d428 /0030d3ec nop
    ;
    if (br) { goto L_0030d428; }
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d3f0 qmtc2 a3,vf6
    I_DSRL32(c, 9, 5, 30);  // 0030d3f4 dsrl32 t1,a1,0x1e
    I_SLL(c, 8, 6, 6);  // 0030d3f8 sll t0,a2,0x6
    I_LD(c, 5, 12, 8);  // 0030d3fc ld a1,0x8(t4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[2])) * (1.0f / 32768.0f)); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; }  // 0030d400 vitof15.xyz vf5,vf6
    I_ADD(c, 8, 8, 25);  // 0030d404 add t0,t0,t9
    I_ADDI(c, 12, 12, 8);  // 0030d408 addi t4,t4,0x8
    I_ADDI(c, 2, 2, -1);  // 0030d40c addi v0,v0,-0x1
    I_LBU(c, 6, 12, 6);  // 0030d410 lbu a2,0x6(t4)
    I_PEXTLH(c, 7, 5, 0);  // 0030d414 pextlh a3,a1,zero
    br = B_EQ(c, 9, 0);  // 0030d418 beq t1,zero,0x0030d3e8 /0030d41c psrlw a3,a3,0xd
    I_PSRLW(c, 7, 7, 13);
    if (br) { goto L_0030d3e8; }
    br = B_GTZ(c, 2);  // 0030d420 bgtz v0,0x0030d3e8 /0030d424 sqc2 vf5,0x10(t0)
    I_SQC2(c, 5, 8, 16);
    if (br) { goto L_0030d3e8; }
L_0030d428:;
    br = B_EQ(c, 3, 0);  // 0030d428 beq v1,zero,0x0030d478 /0030d42c ld a1,0x0(t4)
    I_LD(c, 5, 12, 0);
    if (br) { goto L_0030d478; }
    I_LBU(c, 6, 12, 6);  // 0030d430 lbu a2,0x6(t4)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[5].u[3] = f[3]; }  // 0030d434 vmove.w vf5,vf0
    I_PEXTLH(c, 5, 5, 0);  // 0030d438 pextlh a1,a1,zero
    I_PSRAW(c, 5, 5, 16);  // 0030d43c psraw a1,a1,0x10
L_0030d440:;
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d440 qmtc2 a1,vf6
    I_SLL(c, 8, 6, 6);  // 0030d444 sll t0,a2,0x6
    I_ADD(c, 8, 8, 25);  // 0030d448 add t0,t0,t9
    I_LD(c, 5, 12, 8);  // 0030d44c ld a1,0x8(t4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[2])) * 1.0f); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; }  // 0030d450 vitof0.xyz vf5,vf6
    I_ADDI(c, 12, 12, 8);  // 0030d454 addi t4,t4,0x8
    I_LBU(c, 6, 12, 6);  // 0030d458 lbu a2,0x6(t4)
    I_PEXTLH(c, 5, 5, 0);  // 0030d45c pextlh a1,a1,zero
    I_LW(c, 7, 8, 44);  // 0030d460 lw a3,0x2c(t0)
    I_PSRAW(c, 5, 5, 16);  // 0030d464 psraw a1,a1,0x10
    I_SQC2(c, 5, 8, 32);  // 0030d468 sqc2 vf5,0x20(t0)
    I_ADDI(c, 3, 3, -1);  // 0030d46c addi v1,v1,-0x1
    br = B_GTZ(c, 3);  // 0030d470 bgtz v1,0x0030d440 /0030d474 sw a3,0x2c(t0)
    I_SW(c, 7, 8, 44);
    if (br) { goto L_0030d440; }
L_0030d478:;
    I_ADDI(c, 1, 25, 12288);  // 0030d478 addi at,t9,0x3000
    I_ADDI(c, 2, 25, -256);  // 0030d47c addi v0,t9,-0x100
    I_LQ(c, 6, 1, 0);  // 0030d480 lq a2,0x0(at)
    I_ADDI(c, 3, 10, 0);  // 0030d484 addi v1,t2,0x0
    I_LQ(c, 8, 1, 16);  // 0030d488 lq t0,0x10(at)
    ;  // 0030d48c nop 
L_0030d490:;
    (void)rc::vu0_xfer(false);  // 0030d490 qmtc2 zero,vf0
    I_PEXTLH(c, 5, 6, 0);  // 0030d494 pextlh a1,a2,zero
    (void)rc::vu0_xfer(false);  // 0030d498 qmtc2 zero,vf0
    I_PSRAW(c, 5, 5, 16);  // 0030d49c psraw a1,a1,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d4a0 qmtc2 a1,vf5
    I_PEXTUH(c, 6, 6, 0);  // 0030d4a4 pextuh a2,a2,zero
    (void)rc::vu0_xfer(false);  // 0030d4a8 qmtc2 zero,vf0
    I_PSRAW(c, 6, 6, 16);  // 0030d4ac psraw a2,a2,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[6]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d4b0 qmtc2 a2,vf6
    I_PEXTLH(c, 7, 8, 0);  // 0030d4b4 pextlh a3,t0,zero
    (void)rc::vu0_xfer(false);  // 0030d4b8 qmtc2 zero,vf0
    I_PSRAW(c, 7, 7, 16);  // 0030d4bc psraw a3,a3,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[7].u[0] = static_cast<uint32_t>(g.lo); s.vf[7].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[7].u[2] = static_cast<uint32_t>(g.hi); s.vf[7].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d4c0 qmtc2 a3,vf7
    I_PEXTUH(c, 8, 8, 0);  // 0030d4c4 pextuh t0,t0,zero
    (void)rc::vu0_xfer(false);  // 0030d4c8 qmtc2 zero,vf0
    I_PSRAW(c, 8, 8, 16);  // 0030d4cc psraw t0,t0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d4d0 qmtc2 t0,vf8
    ;  // 0030d4d4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[3])) * (1.0f / 32768.0f)); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; s.vf[5].u[3] = r3; }  // 0030d4d8 vitof15.xyzw vf5,vf5
    I_ADDI(c, 1, 1, 32);  // 0030d4dc addi at,at,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[6].u[3])) * (1.0f / 32768.0f)); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 0030d4e0 vitof15.xyzw vf6,vf6
    I_ADDI(c, 2, 2, 256);  // 0030d4e4 addi v0,v0,0x100
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[3])) * (1.0f / 32768.0f)); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; s.vf[7].u[3] = r3; }  // 0030d4e8 vitof15.xyzw vf7,vf7
    I_LQ(c, 6, 1, 0);  // 0030d4ec lq a2,0x0(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[3])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; }  // 0030d4f0 vitof15.xyzw vf8,vf8
    I_LQ(c, 8, 1, 16);  // 0030d4f4 lq t0,0x10(at)
    I_SQC2(c, 5, 2, 0);  // 0030d4f8 sqc2 vf5,0x0(v0)
    I_SQC2(c, 6, 2, 64);  // 0030d4fc sqc2 vf6,0x40(v0)
    I_SQC2(c, 7, 2, 128);  // 0030d500 sqc2 vf7,0x80(v0)
    I_ADDI(c, 3, 3, -4);  // 0030d504 addi v1,v1,-0x4
    br = B_GTZ(c, 3);  // 0030d508 bgtz v1,0x0030d490 /0030d50c sqc2 vf8,0xc0(v0)
    I_SQC2(c, 8, 2, 192);
    if (br) { goto L_0030d490; }
L_0030d510:;
    I_LW(c, 14, 24, 80);  // 0030d510 lw t6,0x50(t8)
    I_LW(c, 15, 24, 84);  // 0030d514 lw t7,0x54(t8)
L_0030d518:;
    br = B_EQ(c, 14, 0);  // 0030d518 beq t6,zero,0x0030d680 /0030d51c lui ra,0x1000
    I_LUI(c, 31, 0x1000u);
    if (br) { goto L_0030d680; }
    I_LHU(c, 13, 14, 2);  // 0030d520 lhu t5,0x2(t6)
    I_ORI(c, 31, 31, 0xd400u);  // 0030d524 ori ra,ra,0xd400
    I_LW(c, 12, 14, 16);  // 0030d528 lw t4,0x10(t6)
    I_ADDI(c, 1, 0, 8192);  // 0030d52c addi at,zero,0x2000
    I_SW(c, 1, 31, 128);  // 0030d530 sw at,0x80(ra)
    I_ADD(c, 1, 13, 13);  // 0030d534 add at,t5,t5
    I_SW(c, 12, 31, 16);  // 0030d538 sw t4,0x10(ra)
    I_ADD(c, 13, 13, 1);  // 0030d53c add t5,t5,at
    I_SW(c, 13, 31, 32);  // 0030d540 sw t5,0x20(ra)
    I_ADDI(c, 1, 0, 256);  // 0030d544 addi at,zero,0x100
    I_SW(c, 1, 31, 0);  // 0030d548 sw at,0x0(ra)
    I_SLL(c, 13, 13, 4);  // 0030d54c sll t5,t5,0x4
    I_LW(c, 1, 14, 8);  // 0030d550 lw at,0x8(t6)
    I_ADDI(c, 12, 25, 8192);  // 0030d554 addi t4,t9,0x2000
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d558 qmtc2 at,vf4
    I_ADD(c, 13, 13, 12);  // 0030d55c add t5,t5,t4
    I_LW(c, 14, 14, 28);  // 0030d560 lw t6,0x1c(t6)
    I_ADDI(c, 1, 25, 8192);  // 0030d564 addi at,t9,0x2000
    I_SW(c, 1, 13, 44);  // 0030d568 sw at,0x2c(t5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[4], r_); }  // 0030d56c vsubx.w vf4,vf0,vf4
L_0030d570:;
    I_LW(c, 2, 31, 0);  // 0030d570 lw v0,0x0(ra)
    (void)rc::vu0_xfer(false);  // 0030d574 qmtc2 zero,vf0
    (void)rc::vu0_xfer(false);  // 0030d578 qmtc2 zero,vf0
    (void)rc::vu0_xfer(false);  // 0030d57c qmtc2 zero,vf0
    (void)rc::vu0_xfer(false);  // 0030d580 qmtc2 zero,vf0
    I_ANDI(c, 2, 2, 0x100u);  // 0030d584 andi v0,v0,0x100
    br = B_NE(c, 2, 0);  // 0030d588 bne v0,zero,0x0030d570 /0030d58c nop
    ;
    if (br) { goto L_0030d570; }
    I_LW(c, 11, 12, 44);  // 0030d590 lw t3,0x2c(t4)
    I_LQC2(c, 9, 12, 0);  // 0030d594 lqc2 vf9,0x0(t4)
    I_LQC2(c, 10, 12, 16);  // 0030d598 lqc2 vf10,0x10(t4)
    I_LQC2(c, 11, 12, 32);  // 0030d59c lqc2 vf11,0x20(t4)
    I_LQC2(c, 6, 11, 0);  // 0030d5a0 lqc2 vf6,0x0(t3)
    I_LQC2(c, 7, 11, 16);  // 0030d5a4 lqc2 vf7,0x10(t3)
    I_LQC2(c, 8, 11, 32);  // 0030d5a8 lqc2 vf8,0x20(t3)
    ;  // 0030d5ac nop 
L_0030d5b0:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 0030d5b0 vmulw.xyzw vf6,vf6,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[9], r_); }  // 0030d5b4 vmulx.xyzw vf9,vf9,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 0030d5b8 vmulw.xyz vf7,vf7,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 0030d5bc vmulx.xyz vf10,vf10,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 0030d5c0 vmulw.xyz vf8,vf8,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[11], r_); }  // 0030d5c4 vmulx.xyz vf11,vf11,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[12], r_); }  // 0030d5c8 vadd.xyzw vf12,vf6,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[14], r_); }  // 0030d5cc vmul.xyzw vf14,vf6,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[10])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 0030d5d0 vadd.xyz vf7,vf7,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 0030d5d4 vadd.xyz vf8,vf8,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(ld4(s.vf[12])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[13], r_); }  // 0030d5d8 vmul.xyzw vf13,vf12,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[14]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 0030d5dc vaddax.y ACC,vf14,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[14]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 0030d5e0 vmaddaz.y ACC,vf2,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[14]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[14], r_); }  // 0030d5e4 vmaddw.y vf14,vf2,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030d5e8 vadday.x ACC,vf13,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030d5ec vmaddaz.x ACC,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[13], r_); }  // 0030d5f0 vmaddw.x vf13,vf1,vf13
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[14].u[1]) << 32) | s.vf[14].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[14].u[3]) << 32) | s.vf[14].u[2]; }  // 0030d5f4 qmfc2 v0,vf14
    br = B_GEZ(c, 2);  // 0030d5f8 bgez v0,0x0030d618 /0030d5fc nop
    ;
    if (br) { goto L_0030d618; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vsub(a_, b_)); st4m<15>(s.vf[12], r_); }  // 0030d600 vsub.xyzw vf12,vf6,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(ld4(s.vf[12])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[13], r_); }  // 0030d604 vmul.xyzw vf13,vf12,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030d608 vadday.x ACC,vf13,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030d60c vmaddaz.x ACC,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[13], r_); }  // 0030d610 vmaddw.x vf13,vf1,vf13
    ;  // 0030d614 nop 
L_0030d618:;
    ;  // 0030d618 nop 
    ;  // 0030d61c nop 
    { VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[0].u[3], s.vf[13].u[0]); }  // 0030d620 vrsqrt Q,vf0,vf13
    I_LW(c, 3, 12, 28);  // 0030d624 lw v1,0x1c(t4)
    I_LW(c, 1, 12, 92);  // 0030d628 lw at,0x5c(t4)
    I_LQC2(c, 9, 12, 48);  // 0030d62c lqc2 vf9,0x30(t4)
    I_LQC2(c, 10, 12, 64);  // 0030d630 lqc2 vf10,0x40(t4)
    I_LQC2(c, 11, 12, 80);  // 0030d634 lqc2 vf11,0x50(t4)
    I_SQC2(c, 7, 11, 16);  // 0030d638 sqc2 vf7,0x10(t3)
    I_SQC2(c, 8, 11, 32);  // 0030d63c sqc2 vf8,0x20(t3)
    I_LQC2(c, 6, 1, 0);  // 0030d640 lqc2 vf6,0x0(at)
    I_LQC2(c, 7, 1, 16);  // 0030d644 lqc2 vf7,0x10(at)
    I_LQC2(c, 8, 1, 32);  // 0030d648 lqc2 vf8,0x20(at)
    I_LW(c, 2, 11, 28);  // 0030d64c lw v0,0x1c(t3)
    br = B_NE(c, 2, 0);  // 0030d650 bne v0,zero,0x0030d660 /0030d654 nop
    ;
    if (br) { goto L_0030d660; }
    I_SW(c, 3, 11, 28);  // 0030d658 sw v1,0x1c(t3)
    ;  // 0030d65c nop 
L_0030d660:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[12], r_); }  // 0030d660 vmulq.xyzw vf12,vf12,Q
    I_ADDI(c, 12, 12, 48);  // 0030d664 addi t4,t4,0x30
    I_SQC2(c, 12, 11, 0);  // 0030d668 sqc2 vf12,0x0(t3)
    I_ADDI(c, 11, 1, 0);  // 0030d66c addi t3,at,0x0
    br = B_NE(c, 12, 13);  // 0030d670 bne t4,t5,0x0030d5b0 /0030d674 nop
    ;
    if (br) { goto L_0030d5b0; }
    br = B_NE(c, 14, 0);  // 0030d678 bne t6,zero,0x0030d518 /0030d67c nop
    ;
    if (br) { goto L_0030d518; }
L_0030d680:;
    br = B_EQ(c, 15, 0);  // 0030d680 beq t7,zero,0x0030d790 /0030d684 addi t6,t7,0x0
    I_ADDI(c, 14, 15, 0);
    if (br) { goto L_0030d790; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[5], r_); }  // 0030d688 vaddw.xyz vf5,vf0,vf0
    ;  // 0030d68c nop 
    I_LW(c, 1, 14, 4);  // 0030d690 lw at,0x4(t6)
    I_LBU(c, 2, 14, 3);  // 0030d694 lbu v0,0x3(t6)
    I_LQC2(c, 6, 1, 0);  // 0030d698 lqc2 vf6,0x0(at)
    I_LQC2(c, 8, 1, 16);  // 0030d69c lqc2 vf8,0x10(at)
    I_LQC2(c, 10, 1, 32);  // 0030d6a0 lqc2 vf10,0x20(at)
    I_LQC2(c, 7, 14, 16);  // 0030d6a4 lqc2 vf7,0x10(t6)
    I_LQC2(c, 9, 14, 32);  // 0030d6a8 lqc2 vf9,0x20(t6)
    I_LQC2(c, 11, 14, 48);  // 0030d6ac lqc2 vf11,0x30(t6)
    br = B_NE(c, 2, 0);  // 0030d6b0 bne v0,zero,0x0030d6f0 /0030d6b4 lw t7,0x8(t6)
    I_LW(c, 15, 14, 8);
    if (br) { goto L_0030d6f0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[12], r_); }  // 0030d6b8 vmul.w vf12,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[13], r_); }  // 0030d6bc vmul.xyz vf13,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[14], r_); }  // 0030d6c0 vmulw.xyz vf14,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[15], r_); }  // 0030d6c4 vmulw.xyz vf15,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[6]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[7]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 0030d6c8 vopmula.xyz ACC,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[7]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[6]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[16], r_); }  // 0030d6cc vopmsub.xyz vf16,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030d6d0 vadday.x ACC,vf13,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[13], r_); }  // 0030d6d4 vmaddz.x vf13,vf5,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(ld4(s.vf[15])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[6], r_); }  // 0030d6d8 vadd.xyz vf6,vf14,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[16])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[6], r_); }  // 0030d6dc vadd.xyz vf6,vf6,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[6], r_); }  // 0030d6e0 vsubx.w vf6,vf12,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 0030d6e4 vmul.xyz vf8,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[10], r_); }  // 0030d6e8 j 0x0030d780 /0030d6ec vadd.xyz vf10,vf10,vf11
    goto L_0030d780;
L_0030d6f0:;
    I_LW(c, 3, 14, 12);  // 0030d6f0 lw v1,0xc(t6)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[18].u[0] = static_cast<uint32_t>(g.lo); s.vf[18].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[18].u[2] = static_cast<uint32_t>(g.hi); s.vf[18].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030d6f4 qmtc2 v1,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[18], r_); }  // 0030d6f8 vsubx.w vf18,vf0,vf18
    ;  // 0030d6fc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 0030d700 vmulw.xyzw vf6,vf6,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[7], r_); }  // 0030d704 vmulx.xyzw vf7,vf7,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 0030d708 vmulw.xyz vf8,vf8,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 0030d70c vmulx.xyz vf9,vf9,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 0030d710 vmulw.xyz vf10,vf10,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[11], r_); }  // 0030d714 vmulx.xyz vf11,vf11,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[14], r_); }  // 0030d718 vadd.xyzw vf14,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[16], r_); }  // 0030d71c vmul.xyzw vf16,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 0030d720 vadd.xyz vf8,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[10], r_); }  // 0030d724 vadd.xyz vf10,vf10,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(ld4(s.vf[14])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[15], r_); }  // 0030d728 vmul.xyzw vf15,vf14,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 0030d72c vaddax.y ACC,vf16,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 0030d730 vmaddaz.y ACC,vf2,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[16], r_); }  // 0030d734 vmaddw.y vf16,vf2,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030d738 vadday.x ACC,vf15,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030d73c vmaddaz.x ACC,vf1,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[15], r_); }  // 0030d740 vmaddw.x vf15,vf1,vf15
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[16].u[1]) << 32) | s.vf[16].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[16].u[3]) << 32) | s.vf[16].u[2]; }  // 0030d744 qmfc2 v0,vf16
    br = B_GEZ(c, 2);  // 0030d748 bgez v0,0x0030d768 /0030d74c nop
    ;
    if (br) { goto L_0030d768; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vsub(a_, b_)); st4m<15>(s.vf[14], r_); }  // 0030d750 vsub.xyzw vf14,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(ld4(s.vf[14])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[15], r_); }  // 0030d754 vmul.xyzw vf15,vf14,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0030d758 vadday.x ACC,vf15,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 0030d75c vmaddaz.x ACC,vf1,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[15], r_); }  // 0030d760 vmaddw.x vf15,vf1,vf15
    ;  // 0030d764 nop 
L_0030d768:;
    ;  // 0030d768 nop 
    ;  // 0030d76c nop 
    { VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[0].u[3], s.vf[15].u[0]); }  // 0030d770 vrsqrt Q,vf0,vf15
    ;  // 0030d774 nop 
    rc::vu0_sync();  // 0030d778 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 0030d77c vmulq.xyzw vf6,vf14,Q
L_0030d780:;
    I_SQC2(c, 6, 1, 0);  // 0030d780 sqc2 vf6,0x0(at)
    I_SQC2(c, 8, 1, 16);  // 0030d784 sqc2 vf8,0x10(at)
    br = B_NE(c, 15, 0);  // 0030d788 bne t7,zero,0x0030d680 /0030d78c sqc2 vf10,0x20(at)
    I_SQC2(c, 10, 1, 32);
    if (br) { goto L_0030d680; }
L_0030d790:;
    I_PCPYUD(c, 31, 31, 0);  // 0030d790 pcpyud ra,ra,zero
    (void)rc::vu0_xfer(false);  // 0030d794 qmtc2 zero,vf0
    ;  // 0030d798 jr ra /0030d79c nop
    return;
    // (not reached: the last block jumps back or returns)
}

// the matrices of a moby's joint chains (rac1's moby_chain_matrices 0x253fa0): a0 the moby, a1 the chains' count, a2 their
// ids, a3 where each chain's last joint's matrix goes; every chain's joints flagged in joint_mask, then moby_pose_masked.
// orig: L1:0x0030c158
void moby_chain_pose(Ctx& c) {
    const ImageTable& t = image_row("moby_chain_pose");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.moby_chain_pose;
    bool br = false; (void)br;
    I_LW(c, 24, 4, 36);  // 0030c158 lw t8,0x24(a0)
    c.set32(15, static_cast<int32_t>(hi(G.joint_mask)));  // 0030c15c lui t7,0x1e
    I_ADDIU(c, 15, 15, lo(G.joint_mask));  // 0030c160 addiu t7,t7,-0x5f40
    I_LW(c, 24, 24, 28);  // 0030c164 lw t8,0x1c(t8)
    I_SQ(c, 0, 15, 0);  // 0030c168 sq zero,0x0(t7)
    I_PCPYLD(c, 20, 20, 4);  // 0030c16c pcpyld s4,s4,a0
    I_SQ(c, 0, 15, 16);  // 0030c170 sq zero,0x10(t7)
    I_PCPYLD(c, 21, 21, 5);  // 0030c174 pcpyld s5,s5,a1
    I_SQ(c, 0, 15, 32);  // 0030c178 sq zero,0x20(t7)
    I_PCPYLD(c, 22, 22, 6);  // 0030c17c pcpyld s6,s6,a2
    I_SQ(c, 0, 15, 48);  // 0030c180 sq zero,0x30(t7)
    I_PCPYLD(c, 23, 23, 7);  // 0030c184 pcpyld s7,s7,a3
    I_SQ(c, 0, 15, 64);  // 0030c188 sq zero,0x40(t7)
    I_PCPYLD(c, 31, 31, 31);  // 0030c18c pcpyld ra,ra,ra
    I_SQ(c, 0, 15, 80);  // 0030c190 sq zero,0x50(t7)
    I_SQ(c, 0, 15, 96);  // 0030c194 sq zero,0x60(t7)
    I_SQ(c, 0, 15, 112);  // 0030c198 sq zero,0x70(t7)
    I_DADDU(c, 14, 0, 0);  // 0030c19c move t6,zero
    I_ADDI(c, 1, 0, 1);  // 0030c1a0 addi at,zero,0x1
    I_DADDU(c, 2, 21, 0);  // 0030c1a4 move v0,s5
    I_ADDI(c, 3, 15, 128);  // 0030c1a8 addi v1,t7,0x80
    I_DADDU(c, 4, 22, 0);  // 0030c1ac move a0,s6
L_0030c1b0:;
    I_LW(c, 5, 4, 0);  // 0030c1b0 lw a1,0x0(a0)
    I_ADDI(c, 4, 4, 4);  // 0030c1b4 addi a0,a0,0x4
    ;  // 0030c1b8 nop 
    ;  // 0030c1bc nop 
    I_SLL(c, 5, 5, 2);  // 0030c1c0 sll a1,a1,0x2
    ;  // 0030c1c4 nop 
    I_ADD(c, 5, 5, 24);  // 0030c1c8 add a1,a1,t8
    ;  // 0030c1cc nop 
    I_LW(c, 5, 5, 4);  // 0030c1d0 lw a1,0x4(a1)
    ;  // 0030c1d4 nop 
    I_LHU(c, 6, 5, 0);  // 0030c1d8 lhu a2,0x0(a1)
    ;  // 0030c1dc nop 
L_0030c1e0:;
    I_LBU(c, 7, 5, 4);  // 0030c1e0 lbu a3,0x4(a1)
    I_ADDI(c, 5, 5, 1);  // 0030c1e4 addi a1,a1,0x1
    I_ADDI(c, 6, 6, -1);  // 0030c1e8 addi a2,a2,-0x1
    ;  // 0030c1ec nop 
    I_ADD(c, 8, 7, 15);  // 0030c1f0 add t0,a3,t7
    ;  // 0030c1f4 nop 
    br = B_GTZ(c, 6);  // 0030c1f8 bgtz a2,0x0030c1e0 /0030c1fc sb at,0x0(t0)
    I_SB(c, 1, 8, 0);
    if (br) { goto L_0030c1e0; }
    I_SB(c, 7, 3, 0);  // 0030c200 sb a3,0x0(v1)
    I_ADDI(c, 3, 3, 1);  // 0030c204 addi v1,v1,0x1
    I_ADDI(c, 2, 2, -1);  // 0030c208 addi v0,v0,-0x1
    ;  // 0030c20c nop 
    br = B_GTZ(c, 2);  // 0030c210 bgtz v0,0x0030c1b0 /0030c214 pmaxw t6,t6,a3
    I_PMAXW(c, 14, 14, 7);
    if (br) { goto L_0030c1b0; }
    I_ADDI(c, 1, 0, 255);  // 0030c218 addi at,zero,0xff
    I_ADDI(c, 2, 14, 1);  // 0030c21c addi v0,t6,0x1
    I_SB(c, 2, 15, 127);  // 0030c220 sb v0,0x7f(t7)
    I_ADD(c, 14, 14, 15);  // 0030c224 add t6,t6,t7
    I_SB(c, 1, 14, 0);  // 0030c228 sb at,0x0(t6)
    ;  // 0030c22c nop 
    I_DADDU(c, 4, 20, 0);  // 0030c230 move a0,s4
    I_DADDU(c, 5, 15, 0);  // 0030c234 move a1,t7
    setw(c, 31, F + 0xe8u);  // 0030c238 jal 0x0030c2c0 /0030c23c nop
    ;
    moby_pose_masked(c);
    I_DADDU(c, 1, 21, 0);  // 0030c240 move at,s5
    c.set32(15, static_cast<int32_t>(hi(G.joint_mask)));  // 0030c244 lui t7,0x1e
    I_ADDIU(c, 15, 15, lo(G.joint_mask));  // 0030c248 addiu t7,t7,-0x5f40
    I_ADDI(c, 2, 23, -64);  // 0030c24c addi v0,s7,-0x40
    I_ADDI(c, 3, 15, 128);  // 0030c250 addi v1,t7,0x80
    I_LUI(c, 14, 0x7000u);  // 0030c254 lui t6,0x7000
L_0030c258:;
    I_LBU(c, 4, 3, 0);  // 0030c258 lbu a0,0x0(v1)
    I_ADDI(c, 3, 3, 1);  // 0030c25c addi v1,v1,0x1
    I_ADDI(c, 1, 1, -1);  // 0030c260 addi at,at,-0x1
    ;  // 0030c264 nop 
    I_SLL(c, 4, 4, 6);  // 0030c268 sll a0,a0,0x6
    ;  // 0030c26c nop 
    I_ADD(c, 4, 4, 14);  // 0030c270 add a0,a0,t6
    ;  // 0030c274 nop 
    I_LQ(c, 5, 4, 0);  // 0030c278 lq a1,0x0(a0)
    I_ADDI(c, 2, 2, 64);  // 0030c27c addi v0,v0,0x40
    I_LQ(c, 6, 4, 16);  // 0030c280 lq a2,0x10(a0)
    I_LQ(c, 7, 4, 32);  // 0030c284 lq a3,0x20(a0)
    I_LQ(c, 8, 4, 48);  // 0030c288 lq t0,0x30(a0)
    I_SQ(c, 5, 2, 0);  // 0030c28c sq a1,0x0(v0)
    I_SQ(c, 6, 2, 16);  // 0030c290 sq a2,0x10(v0)
    I_SQ(c, 7, 2, 32);  // 0030c294 sq a3,0x20(v0)
    br = B_GTZ(c, 1);  // 0030c298 bgtz at,0x0030c258 /0030c29c sq t0,0x30(v0)
    I_SQ(c, 8, 2, 48);
    if (br) { goto L_0030c258; }
    I_PCPYUD(c, 20, 20, 0);  // 0030c2a0 pcpyud s4,s4,zero
    I_PCPYUD(c, 21, 21, 0);  // 0030c2a4 pcpyud s5,s5,zero
    I_PCPYUD(c, 22, 22, 0);  // 0030c2a8 pcpyud s6,s6,zero
    I_PCPYUD(c, 23, 23, 0);  // 0030c2ac pcpyud s7,s7,zero
    I_PCPYUD(c, 31, 31, 0);  // 0030c2b0 pcpyud ra,ra,zero
    ;  // 0030c2b4 jr ra /0030c2b8 nop
    return;
    // (not reached: the last block jumps back or returns)
}

// the same, each chain's last joint's translation row only (a quadword each).
// orig: L1:0x0030c000
void moby_chain_points_pose(Ctx& c) {
    const ImageTable& t = image_row("moby_chain_points_pose");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.moby_chain_points_pose;
    bool br = false; (void)br;
    I_LW(c, 24, 4, 36);  // 0030c000 lw t8,0x24(a0)
    c.set32(15, static_cast<int32_t>(hi(G.joint_mask)));  // 0030c004 lui t7,0x1e
    I_ADDIU(c, 15, 15, lo(G.joint_mask));  // 0030c008 addiu t7,t7,-0x5f40
    I_LW(c, 24, 24, 28);  // 0030c00c lw t8,0x1c(t8)
    I_SQ(c, 0, 15, 0);  // 0030c010 sq zero,0x0(t7)
    I_PCPYLD(c, 20, 20, 4);  // 0030c014 pcpyld s4,s4,a0
    I_SQ(c, 0, 15, 16);  // 0030c018 sq zero,0x10(t7)
    I_PCPYLD(c, 21, 21, 5);  // 0030c01c pcpyld s5,s5,a1
    I_SQ(c, 0, 15, 32);  // 0030c020 sq zero,0x20(t7)
    I_PCPYLD(c, 22, 22, 6);  // 0030c024 pcpyld s6,s6,a2
    I_SQ(c, 0, 15, 48);  // 0030c028 sq zero,0x30(t7)
    I_PCPYLD(c, 23, 23, 7);  // 0030c02c pcpyld s7,s7,a3
    I_SQ(c, 0, 15, 64);  // 0030c030 sq zero,0x40(t7)
    I_PCPYLD(c, 31, 31, 31);  // 0030c034 pcpyld ra,ra,ra
    I_SQ(c, 0, 15, 80);  // 0030c038 sq zero,0x50(t7)
    I_SQ(c, 0, 15, 96);  // 0030c03c sq zero,0x60(t7)
    I_SQ(c, 0, 15, 112);  // 0030c040 sq zero,0x70(t7)
    I_DADDU(c, 14, 0, 0);  // 0030c044 move t6,zero
    I_ADDI(c, 1, 0, 1);  // 0030c048 addi at,zero,0x1
    I_DADDU(c, 2, 21, 0);  // 0030c04c move v0,s5
    I_ADDI(c, 3, 15, 128);  // 0030c050 addi v1,t7,0x80
    I_DADDU(c, 4, 22, 0);  // 0030c054 move a0,s6
L_0030c058:;
    I_LW(c, 5, 4, 0);  // 0030c058 lw a1,0x0(a0)
    I_ADDI(c, 4, 4, 4);  // 0030c05c addi a0,a0,0x4
    ;  // 0030c060 nop 
    ;  // 0030c064 nop 
    I_SLL(c, 5, 5, 2);  // 0030c068 sll a1,a1,0x2
    ;  // 0030c06c nop 
    I_ADD(c, 5, 5, 24);  // 0030c070 add a1,a1,t8
    ;  // 0030c074 nop 
    I_LW(c, 5, 5, 4);  // 0030c078 lw a1,0x4(a1)
    ;  // 0030c07c nop 
    I_LHU(c, 6, 5, 0);  // 0030c080 lhu a2,0x0(a1)
    ;  // 0030c084 nop 
L_0030c088:;
    I_LBU(c, 7, 5, 4);  // 0030c088 lbu a3,0x4(a1)
    I_ADDI(c, 5, 5, 1);  // 0030c08c addi a1,a1,0x1
    I_ADDI(c, 6, 6, -1);  // 0030c090 addi a2,a2,-0x1
    ;  // 0030c094 nop 
    I_ADD(c, 8, 7, 15);  // 0030c098 add t0,a3,t7
    ;  // 0030c09c nop 
    br = B_GTZ(c, 6);  // 0030c0a0 bgtz a2,0x0030c088 /0030c0a4 sb at,0x0(t0)
    I_SB(c, 1, 8, 0);
    if (br) { goto L_0030c088; }
    I_SB(c, 7, 3, 0);  // 0030c0a8 sb a3,0x0(v1)
    I_ADDI(c, 3, 3, 1);  // 0030c0ac addi v1,v1,0x1
    I_ADDI(c, 2, 2, -1);  // 0030c0b0 addi v0,v0,-0x1
    ;  // 0030c0b4 nop 
    br = B_GTZ(c, 2);  // 0030c0b8 bgtz v0,0x0030c058 /0030c0bc pmaxw t6,t6,a3
    I_PMAXW(c, 14, 14, 7);
    if (br) { goto L_0030c058; }
    I_ADDI(c, 1, 0, 255);  // 0030c0c0 addi at,zero,0xff
    I_ADDI(c, 2, 14, 1);  // 0030c0c4 addi v0,t6,0x1
    I_SB(c, 2, 15, 127);  // 0030c0c8 sb v0,0x7f(t7)
    I_ADD(c, 14, 14, 15);  // 0030c0cc add t6,t6,t7
    I_SB(c, 1, 14, 0);  // 0030c0d0 sb at,0x0(t6)
    ;  // 0030c0d4 nop 
    I_DADDU(c, 4, 20, 0);  // 0030c0d8 move a0,s4
    I_DADDU(c, 5, 15, 0);  // 0030c0dc move a1,t7
    setw(c, 31, F + 0xe8u);  // 0030c0e0 jal 0x0030c2c0 /0030c0e4 nop
    ;
    moby_pose_masked(c);
    I_DADDU(c, 1, 21, 0);  // 0030c0e8 move at,s5
    c.set32(15, static_cast<int32_t>(hi(G.joint_mask)));  // 0030c0ec lui t7,0x1e
    I_ADDIU(c, 15, 15, lo(G.joint_mask));  // 0030c0f0 addiu t7,t7,-0x5f40
    I_ADDI(c, 2, 23, -16);  // 0030c0f4 addi v0,s7,-0x10
    I_ADDI(c, 3, 15, 128);  // 0030c0f8 addi v1,t7,0x80
    I_LUI(c, 14, 0x7000u);  // 0030c0fc lui t6,0x7000
L_0030c100:;
    I_LBU(c, 4, 3, 0);  // 0030c100 lbu a0,0x0(v1)
    I_ADDI(c, 3, 3, 1);  // 0030c104 addi v1,v1,0x1
    I_ADDI(c, 1, 1, -1);  // 0030c108 addi at,at,-0x1
    ;  // 0030c10c nop 
    I_SLL(c, 4, 4, 6);  // 0030c110 sll a0,a0,0x6
    ;  // 0030c114 nop 
    I_ADD(c, 4, 4, 14);  // 0030c118 add a0,a0,t6
    ;  // 0030c11c nop 
    I_LQ(c, 5, 4, 48);  // 0030c120 lq a1,0x30(a0)
    I_ADDI(c, 2, 2, 16);  // 0030c124 addi v0,v0,0x10
    ;  // 0030c128 nop 
    ;  // 0030c12c nop 
    br = B_GTZ(c, 1);  // 0030c130 bgtz at,0x0030c100 /0030c134 sq a1,0x0(v0)
    I_SQ(c, 5, 2, 0);
    if (br) { goto L_0030c100; }
    I_PCPYUD(c, 20, 20, 0);  // 0030c138 pcpyud s4,s4,zero
    I_PCPYUD(c, 21, 21, 0);  // 0030c13c pcpyud s5,s5,zero
    I_PCPYUD(c, 22, 22, 0);  // 0030c140 pcpyud s6,s6,zero
    I_PCPYUD(c, 23, 23, 0);  // 0030c144 pcpyud s7,s7,zero
    I_PCPYUD(c, 31, 31, 0);  // 0030c148 pcpyud ra,ra,zero
    ;  // 0030c14c jr ra /0030c150 nop
    return;
    // (not reached: the last block jumps back or returns)
}

// a moby (a0) filed again in the grid's cells for its new cell rectangle (a1, bytes x0 y0 x1 y1; +0xa4 the old one):
// out of the old cells it left, into the new ones (their lists grown by grid_bits_alloc, shrunk by grid_bits_free).
// orig: L1:0x00308658
void moby_grid_move(Ctx& c) {
    const ImageTable& t = image_row("moby_grid_move");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.moby_grid_move;
    bool br = false; (void)br;
    I_LW(c, 12, 28, static_cast<int32_t>(G.moby_list - t.gp));  // 00308658 lw t4,0x356c(gp)
    c.set32(14, static_cast<int32_t>(hi(G.coll_grid)));  // 0030865c lui t6,0x1e
    I_ADDIU(c, 14, 14, lo(G.coll_grid));  // 00308660 addiu t6,t6,-0x10a0
    I_ADDI(c, 15, 4, 0);  // 00308664 addi t7,a0,0x0
    I_ADDI(c, 24, 5, 0);  // 00308668 addi t8,a1,0x0
    I_SUB(c, 12, 4, 12);  // 0030866c sub t4,a0,t4
    I_ADDI(c, 13, 14, 16384);  // 00308670 addi t5,t6,0x4000
    I_SRL(c, 12, 12, 8);  // 00308674 srl t4,t4,0x8
    I_LW(c, 1, 15, 164);  // 00308678 lw at,0xa4(t7)
    I_LBU(c, 2, 15, 165);  // 0030867c lbu v0,0xa5(t7)
    br = B_LTZ(c, 1);  // 00308680 bltz at,0x00308760 /00308684 andi at,at,0xff
    I_ANDI(c, 1, 1, 0xffu);
    if (br) { goto L_00308760; }
L_00308688:;
    I_PEXTLB(c, 3, 2, 1);  // 00308688 pextlb v1,v0,at
    I_PEXTLH(c, 3, 3, 3);  // 0030868c pextlh v1,v1,v1
    I_PSUBSB(c, 4, 3, 24);  // 00308690 psubsb a0,v1,t8
    (void)rc::vu0_xfer(false);  // 00308694 qmtc2 zero,vf0
    I_ANDI(c, 5, 4, 0x8080u);  // 00308698 andi a1,a0,0x8080
    I_SLL(c, 6, 4, 8);  // 0030869c sll a2,a0,0x8
    br = B_GTZ(c, 5);  // 003086a0 bgtz a1,0x003086b8 /003086a4 sra a1,a2,0x18
    I_SRA(c, 5, 6, 24);
    if (br) { goto L_003086b8; }
    br = B_GTZ(c, 5);  // 003086a8 bgtz a1,0x003086b8 /003086ac sra a1,a0,0x18
    I_SRA(c, 5, 4, 24);
    if (br) { goto L_003086b8; }
    br = B_LEZ(c, 5);  // 003086b0 blez a1,0x00308740 /003086b4 nop
    ;
    if (br) { goto L_00308740; }
L_003086b8:;
    I_SLL(c, 3, 1, 2);  // 003086b8 sll v1,at,0x2
    I_SLL(c, 4, 2, 8);  // 003086bc sll a0,v0,0x8
    I_ADD(c, 11, 3, 4);  // 003086c0 add t3,v1,a0
    I_ADD(c, 11, 11, 14);  // 003086c4 add t3,t3,t6
    I_LHU(c, 3, 11, 0);  // 003086c8 lhu v1,0x0(t3)
    I_LBU(c, 4, 11, 2);  // 003086cc lbu a0,0x2(t3)
    I_SLL(c, 3, 3, 5);  // 003086d0 sll v1,v1,0x5
    I_SLL(c, 4, 4, 1);  // 003086d4 sll a0,a0,0x1
    I_ADD(c, 3, 3, 13);  // 003086d8 add v1,v1,t5
    I_ADD(c, 4, 4, 3);  // 003086dc add a0,a0,v1
L_003086e0:;
    br = B_EQ(c, 3, 4);  // 003086e0 beq v1,a0,0x00308930 /003086e4 lhu a1,0x0(v1)
    I_LHU(c, 5, 3, 0);
    if (br) { goto L_00308930; }
    ;  // 003086e8 nop 
    ;  // 003086ec nop 
    ;  // 003086f0 nop 
    ;  // 003086f4 nop 
    br = B_NE(c, 5, 12);  // 003086f8 bne a1,t4,0x003086e0 /003086fc addi v1,v1,0x2
    I_ADDI(c, 3, 3, 2);
    if (br) { goto L_003086e0; }
    I_LHU(c, 5, 4, -2);  // 00308700 lhu a1,-0x2(a0)
    I_SH(c, 5, 3, -2);  // 00308704 sh a1,-0x2(v1)
    I_SH(c, 0, 4, -2);  // 00308708 sh zero,-0x2(a0)
    ;  // 0030870c nop 
    I_LBU(c, 4, 11, 2);  // 00308710 lbu a0,0x2(t3)
    I_LBU(c, 3, 11, 3);  // 00308714 lbu v1,0x3(t3)
    I_ADDI(c, 4, 4, -1);  // 00308718 addi a0,a0,-0x1
    I_ADDI(c, 5, 0, 1);  // 0030871c addi a1,zero,0x1
    br = B_EQ(c, 4, 0);  // 00308720 beq a0,zero,0x00308820 /00308724 sb a0,0x2(t3)
    I_SB(c, 4, 11, 2);
    if (br) { goto L_00308820; }
    br = B_EQ(c, 3, 5);  // 00308728 beq v1,a1,0x00308740 /0030872c sll a1,v1,0x3
    I_SLL(c, 5, 3, 3);
    if (br) { goto L_00308740; }
    I_ADDI(c, 5, 5, -4);  // 00308730 addi a1,a1,-0x4
    I_SUB(c, 5, 5, 4);  // 00308734 sub a1,a1,a0
    br = B_GTZ(c, 5);  // 00308738 bgtz a1,0x00308820 /0030873c nop
    ;
    if (br) { goto L_00308820; }
L_00308740:;
    I_LBU(c, 3, 15, 166);  // 00308740 lbu v1,0xa6(t7)
    I_LBU(c, 4, 15, 167);  // 00308744 lbu a0,0xa7(t7)
    br = B_NE(c, 1, 3);  // 00308748 bne at,v1,0x00308688 /0030874c addi at,at,0x1
    I_ADDI(c, 1, 1, 1);
    if (br) { goto L_00308688; }
    I_LBU(c, 1, 15, 164);  // 00308750 lbu at,0xa4(t7)
    ;  // 00308754 nop 
    br = B_NE(c, 2, 4);  // 00308758 bne v0,a0,0x00308688 /0030875c addi v0,v0,0x1
    I_ADDI(c, 2, 2, 1);
    if (br) { goto L_00308688; }
L_00308760:;
    I_LW(c, 25, 15, 164);  // 00308760 lw t9,0xa4(t7)
    I_ANDI(c, 1, 24, 0xffu);  // 00308764 andi at,t8,0xff
    I_SW(c, 24, 15, 164);  // 00308768 sw t8,0xa4(t7)
    I_ANDI(c, 2, 24, 0xff00u);  // 0030876c andi v0,t8,0xff00
    br = B_LTZ(c, 24);  // 00308770 bltz t8,0x00308818 /00308774 srl v0,v0,0x8
    I_SRL(c, 2, 2, 8);
    if (br) { goto L_00308818; }
L_00308778:;
    I_PEXTLB(c, 3, 2, 1);  // 00308778 pextlb v1,v0,at
    I_PEXTLH(c, 3, 3, 3);  // 0030877c pextlh v1,v1,v1
    I_PSUBSB(c, 4, 3, 25);  // 00308780 psubsb a0,v1,t9
    (void)rc::vu0_xfer(false);  // 00308784 qmtc2 zero,vf0
    I_ANDI(c, 5, 4, 0x8080u);  // 00308788 andi a1,a0,0x8080
    I_SLL(c, 6, 4, 8);  // 0030878c sll a2,a0,0x8
    br = B_GTZ(c, 5);  // 00308790 bgtz a1,0x003087a8 /00308794 sra a1,a2,0x18
    I_SRA(c, 5, 6, 24);
    if (br) { goto L_003087a8; }
    br = B_GTZ(c, 5);  // 00308798 bgtz a1,0x003087a8 /0030879c sra a1,a0,0x18
    I_SRA(c, 5, 4, 24);
    if (br) { goto L_003087a8; }
    br = B_LEZ(c, 5);  // 003087a0 blez a1,0x003087f8 /003087a4 nop
    ;
    if (br) { goto L_003087f8; }
L_003087a8:;
    I_SLL(c, 3, 1, 2);  // 003087a8 sll v1,at,0x2
    I_SLL(c, 4, 2, 8);  // 003087ac sll a0,v0,0x8
    I_ADD(c, 11, 3, 4);  // 003087b0 add t3,v1,a0
    I_ADD(c, 11, 11, 14);  // 003087b4 add t3,t3,t6
    I_LBU(c, 4, 11, 3);  // 003087b8 lbu a0,0x3(t3)
    I_LBU(c, 3, 11, 2);  // 003087bc lbu v1,0x2(t3)
    br = B_EQ(c, 4, 0);  // 003087c0 beq a0,zero,0x003088a0 /003087c4 sll a1,a0,0x4
    I_SLL(c, 5, 4, 4);
    if (br) { goto L_003088a0; }
    I_SUB(c, 5, 5, 3);  // 003087c8 sub a1,a1,v1
    ;  // 003087cc nop 
    br = B_LEZ(c, 5);  // 003087d0 blez a1,0x003088a0 /003087d4 nop
    ;
    if (br) { goto L_003088a0; }
L_003087d8:;
    I_LHU(c, 4, 11, 0);  // 003087d8 lhu a0,0x0(t3)
    I_ADDI(c, 5, 3, 1);  // 003087dc addi a1,v1,0x1
    I_SB(c, 5, 11, 2);  // 003087e0 sb a1,0x2(t3)
    I_SLL(c, 3, 3, 1);  // 003087e4 sll v1,v1,0x1
    I_SLL(c, 4, 4, 5);  // 003087e8 sll a0,a0,0x5
    I_ADD(c, 3, 3, 13);  // 003087ec add v1,v1,t5
    I_ADD(c, 3, 3, 4);  // 003087f0 add v1,v1,a0
    I_SH(c, 12, 3, 0);  // 003087f4 sh t4,0x0(v1)
L_003087f8:;
    I_LBU(c, 3, 15, 166);  // 003087f8 lbu v1,0xa6(t7)
    I_LBU(c, 4, 15, 167);  // 003087fc lbu a0,0xa7(t7)
    br = B_NE(c, 1, 3);  // 00308800 bne at,v1,0x00308778 /00308804 addi at,at,0x1
    I_ADDI(c, 1, 1, 1);
    if (br) { goto L_00308778; }
    I_LBU(c, 1, 15, 164);  // 00308808 lbu at,0xa4(t7)
    ;  // 0030880c nop 
    br = B_NE(c, 2, 4);  // 00308810 bne v0,a0,0x00308778 /00308814 addi v0,v0,0x1
    I_ADDI(c, 2, 2, 1);
    if (br) { goto L_00308778; }
L_00308818:;
    ;  // 00308818 jr ra /0030881c nop
    return;
L_00308820:;
    I_PCPYLD(c, 1, 1, 0);  // 00308820 pcpyld at,at,zero
    I_PCPYLD(c, 2, 2, 0);  // 00308824 pcpyld v0,v0,zero
    I_LHU(c, 4, 11, 0);  // 00308828 lhu a0,0x0(t3)
    I_PCPYLD(c, 31, 31, 0);  // 0030882c pcpyld ra,ra,zero
    setw(c, 31, F + 0x1e0u);  // 00308830 jal 0x00308578 /00308834 lbu a1,0x3(t3)
    I_LBU(c, 5, 11, 3);
    grid_bits_free(c);
    I_LBU(c, 4, 11, 3);  // 00308838 lbu a0,0x3(t3)
    I_LH(c, 10, 11, 0);  // 0030883c lh t2,0x0(t3)
    I_SRL(c, 4, 4, 1);  // 00308840 srl a0,a0,0x1
    I_SH(c, 0, 11, 0);  // 00308844 sh zero,0x0(t3)
    br = B_EQ(c, 4, 0);  // 00308848 beq a0,zero,0x00308890 /0030884c sb a0,0x3(t3)
    I_SB(c, 4, 11, 3);
    if (br) { goto L_00308890; }
    setw(c, 31, F + 0x200u);  // 00308850 jal 0x003085d8 /00308854 nop
    ;
    grid_bits_alloc(c);
    I_SH(c, 2, 11, 0);  // 00308858 sh v0,0x0(t3)
    I_SLL(c, 1, 10, 5);  // 0030885c sll at,t2,0x5
    I_LB(c, 3, 11, 3);  // 00308860 lb v1,0x3(t3)
    I_SLL(c, 2, 2, 5);  // 00308864 sll v0,v0,0x5
    I_ADD(c, 1, 1, 13);  // 00308868 add at,at,t5
    I_ADD(c, 2, 2, 13);  // 0030886c add v0,v0,t5
L_00308870:;
    I_LQ(c, 4, 1, 0);  // 00308870 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 00308874 lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 00308878 sq a0,0x0(v0)
    I_ADDI(c, 3, 3, -1);  // 0030887c addi v1,v1,-0x1
    I_SQ(c, 5, 2, 16);  // 00308880 sq a1,0x10(v0)
    I_ADDI(c, 1, 1, 32);  // 00308884 addi at,at,0x20
    br = B_GTZ(c, 3);  // 00308888 bgtz v1,0x00308870 /0030888c addi v0,v0,0x20
    I_ADDI(c, 2, 2, 32);
    if (br) { goto L_00308870; }
L_00308890:;
    I_PCPYUD(c, 1, 1, 0);  // 00308890 pcpyud at,at,zero
    I_PCPYUD(c, 2, 2, 0);  // 00308894 pcpyud v0,v0,zero
    I_PCPYUD(c, 31, 31, 0);  // 00308898 j 0x00308740 /0030889c pcpyud ra,ra,zero
    goto L_00308740;
L_003088a0:;
    I_LBU(c, 10, 11, 3);  // 003088a0 lbu t2,0x3(t3)
    I_PCPYLD(c, 31, 31, 0);  // 003088a4 pcpyld ra,ra,zero
    I_PCPYLD(c, 1, 1, 0);  // 003088a8 pcpyld at,at,zero
    I_PCPYLD(c, 2, 2, 0);  // 003088ac pcpyld v0,v0,zero
    I_SLL(c, 4, 10, 1);  // 003088b0 sll a0,t2,0x1
    I_ADDI(c, 1, 0, 1);  // 003088b4 addi at,zero,0x1
    I_PMAXW(c, 4, 4, 1);  // 003088b8 pmaxw a0,a0,at
    (void)rc::vu0_xfer(false);  // 003088bc qmtc2 zero,vf0
    setw(c, 31, F + 0x270u);  // 003088c0 jal 0x003085d8 /003088c4 sb a0,0x3(t3)
    I_SB(c, 4, 11, 3);
    grid_bits_alloc(c);
    I_LHU(c, 4, 11, 0);  // 003088c8 lhu a0,0x0(t3)
    I_ADDI(c, 5, 10, 0);  // 003088cc addi a1,t2,0x0
    br = B_EQ(c, 10, 0);  // 003088d0 beq t2,zero,0x00308918 /003088d4 sh v0,0x0(t3)
    I_SH(c, 2, 11, 0);
    if (br) { goto L_00308918; }
    setw(c, 31, F + 0x288u);  // 003088d8 jal 0x00308578 /003088dc sll t2,a0,0x5
    I_SLL(c, 10, 4, 5);
    grid_bits_free(c);
    I_LHU(c, 2, 11, 0);  // 003088e0 lhu v0,0x0(t3)
    I_ADD(c, 1, 10, 13);  // 003088e4 add at,t2,t5
    I_LBU(c, 3, 11, 3);  // 003088e8 lbu v1,0x3(t3)
    I_SLL(c, 2, 2, 5);  // 003088ec sll v0,v0,0x5
    I_ADD(c, 2, 2, 13);  // 003088f0 add v0,v0,t5
    I_SRL(c, 3, 3, 1);  // 003088f4 srl v1,v1,0x1
L_003088f8:;
    I_LQ(c, 4, 1, 0);  // 003088f8 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 003088fc lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 00308900 sq a0,0x0(v0)
    I_ADDI(c, 3, 3, -1);  // 00308904 addi v1,v1,-0x1
    I_SQ(c, 5, 2, 16);  // 00308908 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 0030890c addi v0,v0,0x20
    br = B_GTZ(c, 3);  // 00308910 bgtz v1,0x003088f8 /00308914 addi at,at,0x20
    I_ADDI(c, 1, 1, 32);
    if (br) { goto L_003088f8; }
L_00308918:;
    I_PCPYUD(c, 1, 1, 0);  // 00308918 pcpyud at,at,zero
    (void)rc::vu0_xfer(false);  // 0030891c qmtc2 zero,vf0
    I_PCPYUD(c, 2, 2, 0);  // 00308920 pcpyud v0,v0,zero
    I_LBU(c, 3, 11, 2);  // 00308924 lbu v1,0x2(t3)
    I_PCPYUD(c, 31, 31, 0);  // 00308928 j 0x003087d8 /0030892c pcpyud ra,ra,zero
    goto L_003087d8;
L_00308930:;
    ;  // 00308930 .word 0x00000034
    ;  // 00308934 nop 
    // (not reached: the last block jumps back or returns)
}

// a1 of the grid's blocks from block a0 given back (their bits in grid_bits cleared).
// orig: L1:0x00308578
void grid_bits_free(Ctx& c) {
    const ImageTable& t = image_row("grid_bits_free");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_ADDI(c, 2, 0, 1);  // 00308578 addi v0,zero,0x1
    c.set32(1, static_cast<int32_t>(hi(G.grid_bits)));  // 0030857c lui at,0x20
    I_ADDIU(c, 1, 1, lo(G.grid_bits));  // 00308580 addiu at,at,-0x50a0
    I_ADDI(c, 3, 0, -1);  // 00308584 addi v1,zero,-0x1
L_00308588:;
    I_ANDI(c, 6, 4, 0x7u);  // 00308588 andi a2,a0,0x7
    I_SRL(c, 7, 4, 3);  // 0030858c srl a3,a0,0x3
    I_ADD(c, 7, 7, 1);  // 00308590 add a3,a3,at
    I_SLLV(c, 6, 2, 6);  // 00308594 sllv a2,v0,a2
    I_LBU(c, 8, 7, 0);  // 00308598 lbu t0,0x0(a3)
    I_XOR(c, 6, 6, 3);  // 0030859c xor a2,a2,v1
    I_ADDI(c, 4, 4, 1);  // 003085a0 addi a0,a0,0x1
    I_ADDI(c, 5, 5, -1);  // 003085a4 addi a1,a1,-0x1
    I_AND(c, 6, 8, 6);  // 003085a8 and a2,t0,a2
    ;  // 003085ac nop 
    br = B_EQ(c, 6, 8);  // 003085b0 beq a2,t0,0x003085c8 /003085b4 nop
    ;
    if (br) { goto L_003085c8; }
    br = B_GTZ(c, 5);  // 003085b8 bgtz a1,0x00308588 /003085bc sb a2,0x0(a3)
    I_SB(c, 6, 7, 0);
    if (br) { goto L_00308588; }
    ;  // 003085c0 jr ra /003085c4 nop
    return;
L_003085c8:;
    ;  // 003085c8 .word 0x00000034
    ;  // 003085cc nop 
    ;  // 003085d0 jr ra /003085d4 nop
    return;
    // (not reached: the last block jumps back or returns)
}

// v0 the first of 2^a0 free blocks (their bits in grid_bits set).
// orig: L1:0x003085d8
void grid_bits_alloc(Ctx& c) {
    const ImageTable& t = image_row("grid_bits_alloc");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_ADDI(c, 2, 0, -32);  // 003085d8 addi v0,zero,-0x20
    c.set32(1, static_cast<int32_t>(hi(G.grid_bits)));  // 003085dc lui at,0x20
    I_ADDIU(c, 1, 1, lo(G.grid_bits));  // 003085e0 addiu at,at,-0x50a0
    I_ADDI(c, 8, 0, 1);  // 003085e4 addi t0,zero,0x1
    I_ADDI(c, 7, 4, 0);  // 003085e8 addi a3,a0,0x0
    I_SLLV(c, 8, 8, 4);  // 003085ec sllv t0,t0,a0
    I_ADDI(c, 8, 8, -1);  // 003085f0 addi t0,t0,-0x1
    ;  // 003085f4 nop 
L_003085f8:;
    I_LWU(c, 3, 1, 0);  // 003085f8 lwu v1,0x0(at)
    I_ADDI(c, 4, 0, -1);  // 003085fc addi a0,zero,-0x1
    I_DSRL32(c, 4, 4, 0);  // 00308600 dsrl32 a0,a0,0x0
    I_ADDI(c, 1, 1, 4);  // 00308604 addi at,at,0x4
    ;  // 00308608 nop 
    br = B_EQ(c, 3, 4);  // 0030860c beq v1,a0,0x003085f8 /00308610 addi v0,v0,0x20
    I_ADDI(c, 2, 2, 32);
    if (br) { goto L_003085f8; }
    I_ADDI(c, 4, 8, 0);  // 00308614 addi a0,t0,0x0
    I_ADDI(c, 6, 0, 0);  // 00308618 addi a2,zero,0x0
L_0030861c:;
    I_AND(c, 5, 3, 4);  // 0030861c and a1,v1,a0
    I_DSLLV(c, 4, 4, 7);  // 00308620 dsllv a0,a0,a3
    ;  // 00308624 nop 
    ;  // 00308628 nop 
    ;  // 0030862c nop 
    br = B_NE(c, 5, 0);  // 00308630 bne a1,zero,0x0030861c /00308634 add a2,a2,a3
    I_ADD(c, 6, 6, 7);
    if (br) { goto L_0030861c; }
    I_SUB(c, 6, 6, 7);  // 00308638 sub a2,a2,a3
    I_ADDI(c, 5, 0, 32);  // 0030863c addi a1,zero,0x20
    br = B_EQ(c, 6, 5);  // 00308640 beq a2,a1,0x003085f8 /00308644 dsrlv a0,a0,a3
    I_DSRLV(c, 4, 4, 7);
    if (br) { goto L_003085f8; }
    I_ADD(c, 2, 2, 6);  // 00308648 add v0,v0,a2
    I_OR(c, 3, 3, 4);  // 0030864c or v1,v1,a0
    I_SW(c, 3, 1, -4);  // 00308650 jr ra /00308654 sw v1,-0x4(at)
    return;
    // (not reached: the last block jumps back or returns)
}

// the mobys whose spheres a sphere (a0 its centre, f12 its radius) reaches, by the grid's cells (coll_grid), each tested
// with coll_moby_test; the hits at grid_query_out.
// orig: L1:0x002d68b8
void mobys_in_sphere(Ctx& c) {
    const ImageTable& t = image_row("mobys_in_sphere");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.mobys_in_sphere;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x4480u);  // 002d68b8 lui at,0x4480
    c.set32(15, static_cast<int32_t>(hi(G.coll_out)));  // 002d68bc lui t7,0x1c
    I_ADDIU(c, 15, 15, lo(G.coll_out));  // 002d68c0 addiu t7,t7,-0x700
    I_LUI(c, 2, 0x4480u);  // 002d68c4 lui v0,0x4480
    I_PCPYLD(c, 16, 16, 0);  // 002d68c8 pcpyld s0,s0,zero
    I_LQC2(c, 31, 4, 0);  // 002d68cc lqc2 vf31,0x0(a0)
    I_PCPYLD(c, 17, 17, 0);  // 002d68d0 pcpyld s1,s1,zero
    I_MFC1(c, 3, 12);  // 002d68d4 mfc1 v1,f12
    I_PCPYLD(c, 18, 18, 0);  // 002d68d8 pcpyld s2,s2,zero
    I_LW(c, 17, 15, 16);  // 002d68dc lw s1,0x10(t7)
    I_PCPYLD(c, 19, 19, 0);  // 002d68e0 pcpyld s3,s3,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[30].u[0] = static_cast<uint32_t>(g.lo); s.vf[30].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[30].u[2] = static_cast<uint32_t>(g.hi); s.vf[30].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d68e4 qmtc2 v1,vf30
    I_PCPYLD(c, 20, 20, 0);  // 002d68e8 pcpyld s4,s4,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d68ec qmtc2 at,vf1
    I_PCPYLD(c, 21, 21, 0);  // 002d68f0 pcpyld s5,s5,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d68f4 qmtc2 v0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[30]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[19], r_); }  // 002d68f8 vsubx.xyz vf19,vf31,vf30
    I_ADDI(c, 18, 6, 0);  // 002d68fc addi s2,a2,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[30]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[20], r_); }  // 002d6900 vaddx.xyz vf20,vf31,vf30
    I_ADDI(c, 19, 5, 0);  // 002d6904 addi s3,a1,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[31], r_); }  // 002d6908 vmulx.xyz vf31,vf31,vf1
    I_ADDI(c, 20, 0, 0);  // 002d690c addi s4,zero,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[30], r_); }  // 002d6910 vmul.x vf30,vf30,vf1
    I_ADDI(c, 21, 7, 0);  // 002d6914 addi s5,a3,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[3], r_); }  // 002d6918 vsub.xyz vf3,vf19,vf0
    I_LUI(c, 16, 0x7000u);  // 002d691c lui s0,0x7000
    I_PCPYLD(c, 22, 22, 0);  // 002d6920 pcpyld s6,s6,zero
    (void)rc::vu0_xfer(false);  // 002d6924 qmtc2 zero,vf0
    I_PCPYLD(c, 23, 23, 0);  // 002d6928 pcpyld s7,s7,zero
    (void)rc::vu0_xfer(false);  // 002d692c qmtc2 zero,vf0
    br = B_LTZ(c, 17);  // 002d6930 bltz s1,0x002d71a0 /002d6934 pcpyld ra,ra,zero
    I_PCPYLD(c, 31, 31, 0);
    if (br) { goto L_002d71a0; }
    c.set32(22, static_cast<int32_t>(hi(G.grid_query_out)));  // 002d6938 lui s6,0x1c
    I_ADDIU(c, 22, 22, lo(G.grid_query_out));  // 002d693c addiu s6,s6,0x3980
    rc::cop2(c, 0x48418800u);  // 002d6940 cfc2 at,vc1
    I_ADDI(c, 17, 17, 1);  // 002d6944 addi s1,s1,0x1
    I_SW(c, 17, 15, 16);  // 002d6948 sw s1,0x10(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d694c vsubx.xyz vf2,vf20,vf2
    I_ANDI(c, 1, 1, 0xe0u);  // 002d6950 andi at,at,0xe0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[19].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[19].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[19].u[2], 1.0f); const uint32_t r3 = ftoi(s.vf[19].u[3], 1.0f); s.vf[19].u[0] = r0; s.vf[19].u[1] = r1; s.vf[19].u[2] = r2; s.vf[19].u[3] = r3; }  // 002d6954 vftoi0.xyzw vf19,vf19
    br = B_NE(c, 1, 0);  // 002d6958 bne at,zero,0x002d71a0 /002d695c vftoi0.xyzw vf20,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[20].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[20].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[20].u[2], 1.0f); const uint32_t r3 = ftoi(s.vf[20].u[3], 1.0f); s.vf[20].u[0] = r0; s.vf[20].u[1] = r1; s.vf[20].u[2] = r2; s.vf[20].u[3] = r3; }
    if (br) { goto L_002d71a0; }
    br = B_LEZ(c, 3);  // 002d6960 blez v1,0x002d71a0 /002d6964 vnop
    rc::vu0_sync();
    if (br) { goto L_002d71a0; }
    rc::vu0_sync();  // 002d6968 vnop 
    ;  // 002d696c nop 
    rc::cop2(c, 0x48418800u);  // 002d6970 cfc2 at,vc1
    I_ORI(c, 2, 0, 0xe0u);  // 002d6974 ori v0,zero,0xe0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(ld4(s.vf[30])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[24], r_); }  // 002d6978 vmul.x vf24,vf30,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[21], r_); }  // 002d697c vaddw.xyz vf21,vf0,vf0
    I_ANDI(c, 1, 1, 0xe0u);  // 002d6980 andi at,at,0xe0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[12].lo = (static_cast<uint64_t>(s.vf[19].u[1]) << 32) | s.vf[19].u[0]; c.gpr[12].hi = (static_cast<uint64_t>(s.vf[19].u[3]) << 32) | s.vf[19].u[2]; }  // 002d6984 qmfc2 t4,vf19
    br = B_NE(c, 1, 2);  // 002d6988 bne at,v0,0x002d71a0 /002d698c qmfc2 t5,vf20
    { const VUState& s = rc::vu0_xfer(false); c.gpr[13].lo = (static_cast<uint64_t>(s.vf[20].u[1]) << 32) | s.vf[20].u[0]; c.gpr[13].hi = (static_cast<uint64_t>(s.vf[20].u[3]) << 32) | s.vf[20].u[2]; }
    if (br) { goto L_002d71a0; }
    I_LW(c, 15, 28, static_cast<int32_t>(G.moby_list - t.gp));  // 002d6990 lw t7,0x356c(gp)
    I_ADDI(c, 25, 16, 14336);  // 002d6994 addi t9,s0,0x3800
    I_SRL(c, 3, 12, 4);  // 002d6998 srl v1,t4,0x4
    I_DSRL32(c, 4, 12, 4);  // 002d699c dsrl32 a0,t4,0x4
    I_SRL(c, 5, 13, 4);  // 002d69a0 srl a1,t5,0x4
    I_DSRL32(c, 6, 13, 4);  // 002d69a4 dsrl32 a2,t5,0x4
    I_ADDI(c, 2, 4, 0);  // 002d69a8 addi v0,a0,0x0
    c.set32(7, static_cast<int32_t>(hi(G.coll_grid)));  // 002d69ac lui a3,0x1e
    I_ADDIU(c, 7, 7, lo(G.coll_grid));  // 002d69b0 addiu a3,a3,-0x10a0
    I_PCPYLD(c, 15, 15, 0);  // 002d69b4 pcpyld t7,t7,zero
L_002d69b8:;
    I_ADDI(c, 1, 3, 0);  // 002d69b8 addi at,v1,0x0
    ;  // 002d69bc nop 
L_002d69c0:;
    I_SLL(c, 8, 1, 2);  // 002d69c0 sll t0,at,0x2
    I_SLL(c, 9, 2, 8);  // 002d69c4 sll t1,v0,0x8
    I_ADD(c, 8, 8, 9);  // 002d69c8 add t0,t0,t1
    I_ADD(c, 8, 8, 7);  // 002d69cc add t0,t0,a3
    I_LHU(c, 9, 8, 0);  // 002d69d0 lhu t1,0x0(t0)
    I_ADDI(c, 10, 7, 16384);  // 002d69d4 addi t2,a3,0x4000
    I_LBU(c, 8, 8, 2);  // 002d69d8 lbu t0,0x2(t0)
    I_SLL(c, 9, 9, 5);  // 002d69dc sll t1,t1,0x5
    I_SLL(c, 8, 8, 1);  // 002d69e0 sll t0,t0,0x1
    I_ADD(c, 9, 9, 10);  // 002d69e4 add t1,t1,t2
    I_SW(c, 9, 25, 0);  // 002d69e8 sw t1,0x0(t9)
    I_ADD(c, 8, 8, 9);  // 002d69ec add t0,t0,t1
    I_SW(c, 8, 25, 4);  // 002d69f0 sw t0,0x4(t9)
    I_ADDI(c, 25, 25, 8);  // 002d69f4 addi t9,t9,0x8
    br = B_NE(c, 1, 5);  // 002d69f8 bne at,a1,0x002d69c0 /002d69fc addi at,at,0x1
    I_ADDI(c, 1, 1, 1);
    if (br) { goto L_002d69c0; }
    br = B_NE(c, 2, 6);  // 002d6a00 bne v0,a2,0x002d69b8 /002d6a04 addi v0,v0,0x1
    I_ADDI(c, 2, 2, 1);
    if (br) { goto L_002d69b8; }
    I_SD(c, 0, 25, 0);  // 002d6a08 sd zero,0x0(t9)
    I_ADDI(c, 25, 16, 14328);  // 002d6a0c addi t9,s0,0x37f8
L_002d6a10:;
    I_LW(c, 23, 25, 8);  // 002d6a10 lw s7,0x8(t9)
    I_ADDI(c, 25, 25, 8);  // 002d6a14 addi t9,t9,0x8
    br = B_EQ(c, 23, 0);  // 002d6a18 beq s7,zero,0x002d70b8 /002d6a1c nop
    ;
    if (br) { goto L_002d70b8; }
L_002d6a20:;
    I_LHU(c, 24, 23, 0);  // 002d6a20 lhu t8,0x0(s7)
    I_PCPYUD(c, 2, 15, 0);  // 002d6a24 pcpyud v0,t7,zero
    I_LW(c, 1, 25, 4);  // 002d6a28 lw at,0x4(t9)
    I_SLL(c, 24, 24, 8);  // 002d6a2c sll t8,t8,0x8
    br = B_EQ(c, 23, 1);  // 002d6a30 beq s7,at,0x002d6a10 /002d6a34 add t8,t8,v0
    I_ADD(c, 24, 24, 2);
    if (br) { goto L_002d6a10; }
    I_LQC2(c, 1, 24, 0);  // 002d6a38 lqc2 vf1,0x0(t8)
    I_ADDI(c, 23, 23, 2);  // 002d6a3c addi s7,s7,0x2
    br = B_EQ(c, 24, 18);  // 002d6a40 beq t8,s2,0x002d6a20 /002d6a44 nop
    ;
    if (br) { goto L_002d6a20; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d6a48 vaddw.x vf3,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[31])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6a4c vsub.xyz vf2,vf1,vf31
    I_LW(c, 20, 24, 152);  // 002d6a50 lw s4,0x98(t8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d6a54 vmul.x vf3,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6a58 vmul.xyz vf2,vf2,vf2
    I_ANDI(c, 5, 19, 0x4u);  // 002d6a5c andi a1,s3,0x4
    I_SLTI(c, 5, 5, 1);  // 002d6a60 slti a1,a1,0x1
    c.set32(10, static_cast<int32_t>(hi(G.coll_out)));  // 002d6a64 lui t2,0x1c
    I_ADDIU(c, 10, 10, lo(G.coll_out));  // 002d6a68 addiu t2,t2,-0x700
    I_SLL(c, 5, 5, 1);  // 002d6a6c sll a1,a1,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6a70 vsuba.x ACC,vf2,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.acc, r_); }  // 002d6a74 vmadday.x ACC,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[2], r_); }  // 002d6a78 vmaddz.x vf2,vf21,vf2
    I_LW(c, 3, 24, 160);  // 002d6a7c lw v1,0xa0(t8)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d6a80 qmfc2 at,vf2
    I_ADD(c, 5, 5, 20);  // 002d6a84 add a1,a1,s4
    br = B_EQ(c, 3, 17);  // 002d6a88 beq v1,s1,0x002d6a20 /002d6a8c nop
    ;
    if (br) { goto L_002d6a20; }
    br = B_EQ(c, 20, 0);  // 002d6a90 beq s4,zero,0x002d6a20 /002d6a94 dsll32 at,at,0x0
    I_DSLL32(c, 1, 1, 0);
    if (br) { goto L_002d6a20; }
    br = B_GTZ(c, 1);  // 002d6a98 bgtz at,0x002d6a20 /002d6a9c nop
    ;
    if (br) { goto L_002d6a20; }
    I_LHU(c, 5, 5, 0);  // 002d6aa0 lhu a1,0x0(a1)
    I_LW(c, 3, 24, 172);  // 002d6aa4 lw v1,0xac(t8)
    br = B_EQ(c, 5, 0);  // 002d6aa8 beq a1,zero,0x002d6b20 /002d6aac sw s1,0xa0(t8)
    I_SW(c, 17, 24, 160);
    if (br) { goto L_002d6b20; }
    I_LW(c, 1, 10, 8);  // 002d6ab0 lw at,0x8(t2)
    I_ADDI(c, 2, 0, 8);  // 002d6ab4 addi v0,zero,0x8
    I_LW(c, 16, 10, 4);  // 002d6ab8 lw s0,0x4(t2)
    ;  // 002d6abc nop 
L_002d6ac0:;
    I_LW(c, 6, 1, 0);  // 002d6ac0 lw a2,0x0(at)
    I_ADDI(c, 1, 1, 8);  // 002d6ac4 addi at,at,0x8
    I_ADDI(c, 2, 2, -1);  // 002d6ac8 addi v0,v0,-0x1
    ;  // 002d6acc nop 
    br = B_EQ(c, 6, 3);  // 002d6ad0 beq a2,v1,0x002d6b20 /002d6ad4 nop
    ;
    if (br) { goto L_002d6b20; }
    br = B_GTZ(c, 2);  // 002d6ad8 bgtz v0,0x002d6ac0 /002d6adc addi s0,s0,0x800
    I_ADDI(c, 16, 16, 2048);
    if (br) { goto L_002d6ac0; }
    I_LW(c, 2, 10, 12);  // 002d6ae0 lw v0,0xc(t2)
    I_LW(c, 6, 10, 4);  // 002d6ae4 lw a2,0x4(t2)
    I_ADDI(c, 1, 2, 1);  // 002d6ae8 addi at,v0,0x1
    I_LW(c, 4, 10, 8);  // 002d6aec lw a0,0x8(t2)
    I_ANDI(c, 1, 1, 0x7u);  // 002d6af0 andi at,at,0x7
    I_SW(c, 1, 10, 12);  // 002d6af4 sw at,0xc(t2)
    I_SLL(c, 1, 2, 3);  // 002d6af8 sll at,v0,0x3
    I_SLL(c, 2, 2, 11);  // 002d6afc sll v0,v0,0xb
    I_ADD(c, 4, 4, 1);  // 002d6b00 add a0,a0,at
    I_ADD(c, 6, 6, 2);  // 002d6b04 add a2,a2,v0
    I_SW(c, 3, 4, 0);  // 002d6b08 sw v1,0x0(a0)
    I_SW(c, 7, 4, 4);  // 002d6b0c sw a3,0x4(a0)
    setw(c, 31, F + 0x260u);  // 002d6b10 jal 0x0030b358 /002d6b14 addi a0,t8,0x0
    I_ADDI(c, 4, 24, 0);
    rc::call(c, t.f.coll_moby_test);
    I_LUI(c, 16, 0x7000u);  // 002d6b18 lui s0,0x7000
    ;  // 002d6b1c nop 
L_002d6b20:;
    I_LQC2(c, 15, 24, 16);  // 002d6b20 lqc2 vf15,0x10(t8)
    I_LQC2(c, 16, 24, 192);  // 002d6b24 lqc2 vf16,0xc0(t8)
    I_LQC2(c, 17, 24, 208);  // 002d6b28 lqc2 vf17,0xd0(t8)
    I_LQC2(c, 18, 24, 224);  // 002d6b2c lqc2 vf18,0xe0(t8)
    I_LW(c, 2, 24, 44);  // 002d6b30 lw v0,0x2c(t8)
    ;  // 002d6b34 nop 
    I_LW(c, 15, 20, 12);  // 002d6b38 lw t7,0xc(s4)
    I_LUI(c, 1, 0x4480u);  // 002d6b3c lui at,0x4480
    I_LW(c, 3, 24, 156);  // 002d6b40 lw v1,0x9c(t8)
    ;  // 002d6b44 nop 
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d6b48 qmtc2 at,vf1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[13].u[0] = static_cast<uint32_t>(g.lo); s.vf[13].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[13].u[2] = static_cast<uint32_t>(g.hi); s.vf[13].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d6b4c qmtc2 v0,vf13
    br = B_EQ(c, 15, 0);  // 002d6b50 beq t7,zero,0x002d6eb0 /002d6b54 vmulx.xyz vf15,vf15,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[15], r_); }
    if (br) { goto L_002d6eb0; }
    br = B_LTZ(c, 3);  // 002d6b58 bltz v1,0x002d6eb0 /002d6b5c nop
    ;
    if (br) { goto L_002d6eb0; }
    I_LUI(c, 13, 0x7000u);  // 002d6b60 lui t5,0x7000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 002d6b64 vmulx.xyz vf3,vf16,vf13
    I_ORI(c, 13, 13, 0x1fe0u);  // 002d6b68 ori t5,t5,0x1fe0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 002d6b6c vmulx.xyz vf4,vf17,vf13
    I_LW(c, 11, 20, 4);  // 002d6b70 lw t3,0x4(s4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d6b74 vmulx.xyz vf5,vf18,vf13
    I_LUI(c, 12, 0x80u);  // 002d6b78 lui t4,0x80
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[15])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[22], r_); }  // 002d6b7c vsub.xyz vf22,vf31,vf15
    I_ORI(c, 12, 12, 0x8080u);  // 002d6b80 ori t4,t4,0x8080
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[15].u[0], s.vf[15].u[1], s.vf[15].u[2], s.vf[15].u[3]}; s.vf[23].u[0] = f[0]; s.vf[23].u[1] = f[1]; s.vf[23].u[2] = f[2]; }  // 002d6b84 vmove.xyz vf23,vf15
    I_PEXTLB(c, 12, 12, 0);  // 002d6b88 pextlb t4,t4,zero
    I_PEXTLH(c, 12, 12, 0);  // 002d6b8c pextlh t4,t4,zero
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[30]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[11], r_); }  // 002d6b90 vsubx.xyz vf11,vf22,vf30
    I_ADDI(c, 11, 11, 16);  // 002d6b94 addi t3,t3,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[30]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[12], r_); }  // 002d6b98 vaddx.xyz vf12,vf22,vf30
    I_ADD(c, 14, 20, 11);  // 002d6b9c add t6,s4,t3
    I_LD(c, 1, 14, 0);  // 002d6ba0 ld at,0x0(t6)
    I_LD(c, 2, 14, 8);  // 002d6ba4 ld v0,0x8(t6)
    I_PEXTLH(c, 1, 1, 0);  // 002d6ba8 pextlh at,at,zero
    I_PEXTLH(c, 2, 2, 0);  // 002d6bac pextlh v0,v0,zero
    I_PSRAW(c, 1, 1, 16);  // 002d6bb0 psraw at,at,0x10
    I_PSRAW(c, 2, 2, 16);  // 002d6bb4 psraw v0,v0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d6bb8 qmtc2 at,vf1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d6bbc qmtc2 v0,vf2
L_002d6bc0:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d6bc0 vitof0.xyz vf1,vf1
    I_LD(c, 1, 14, 16);  // 002d6bc4 ld at,0x10(t6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[2])) * 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d6bc8 vitof0.xyz vf2,vf2
    I_LD(c, 2, 14, 24);  // 002d6bcc ld v0,0x18(t6)
    I_PEXTLH(c, 1, 1, 0);  // 002d6bd0 pextlh at,at,zero
    I_PEXTLH(c, 2, 2, 0);  // 002d6bd4 pextlh v0,v0,zero
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6bd8 vmulax.xyz ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6bdc vmadday.xyz ACC,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d6be0 vmaddz.xyz vf1,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6be4 vmulax.xyz ACC,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6be8 vmadday.xyz ACC,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 002d6bec vmaddz.xyz vf2,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[6], r_); }  // 002d6bf0 vsub.xyz vf6,vf1,vf11
    I_ADDI(c, 13, 13, 32);  // 002d6bf4 addi t5,t5,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6bf8 vsub.xyz vf7,vf12,vf1
    I_ADDI(c, 14, 14, 16);  // 002d6bfc addi t6,t6,0x10
    I_SQC2(c, 1, 13, 0);  // 002d6c00 sqc2 vf1,0x0(t5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6c04 vsub.xyz vf8,vf2,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d6c08 vsub.xyz vf9,vf12,vf2
    I_SQC2(c, 2, 13, 16);  // 002d6c0c sqc2 vf2,0x10(t5)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 002d6c10 qmfc2 a2,vf6
    I_PSRAW(c, 1, 1, 16);  // 002d6c14 psraw at,at,0x10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d6c18 qmfc2 a3,vf7
    I_PSRAW(c, 2, 2, 16);  // 002d6c1c psraw v0,v0,0x10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d6c20 qmfc2 t0,vf8
    I_PAND(c, 6, 6, 12);  // 002d6c24 pand a2,a2,t4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }  // 002d6c28 qmfc2 t1,vf9
    I_PAND(c, 7, 7, 12);  // 002d6c2c pand a3,a3,t4
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d6c30 qmtc2 at,vf1
    I_PAND(c, 8, 8, 12);  // 002d6c34 pand t0,t0,t4
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d6c38 qmtc2 v0,vf2
    I_PAND(c, 9, 9, 12);  // 002d6c3c pand t1,t1,t4
    I_PSRLW(c, 6, 6, 31);  // 002d6c40 psrlw a2,a2,0x1f
    I_PSRLW(c, 7, 7, 30);  // 002d6c44 psrlw a3,a3,0x1e
    I_PSRLW(c, 8, 8, 31);  // 002d6c48 psrlw t0,t0,0x1f
    I_PSRLW(c, 9, 9, 30);  // 002d6c4c psrlw t1,t1,0x1e
    I_POR(c, 6, 6, 7);  // 002d6c50 por a2,a2,a3
    I_POR(c, 8, 8, 9);  // 002d6c54 por t0,t0,t1
    I_PPACH(c, 6, 0, 6);  // 002d6c58 ppach a2,zero,a2
    I_PPACH(c, 8, 0, 8);  // 002d6c5c ppach t0,zero,t0
    I_PPACB(c, 6, 0, 6);  // 002d6c60 ppacb a2,zero,a2
    I_PPACB(c, 8, 0, 8);  // 002d6c64 ppacb t0,zero,t0
    I_SW(c, 6, 13, 12);  // 002d6c68 sw a2,0xc(t5)
    I_ADDI(c, 15, 15, -16);  // 002d6c6c addi t7,t7,-0x10
    br = B_GTZ(c, 15);  // 002d6c70 bgtz t7,0x002d6bc0 /002d6c74 sw t0,0x1c(t5)
    I_SW(c, 8, 13, 28);
    if (br) { goto L_002d6bc0; }
    I_LW(c, 1, 20, 12);  // 002d6c78 lw at,0xc(s4)
    I_LUI(c, 13, 0x7000u);  // 002d6c7c lui t5,0x7000
    I_LW(c, 14, 20, 8);  // 002d6c80 lw t6,0x8(s4)
    I_ADD(c, 15, 20, 11);  // 002d6c84 add t7,s4,t3
    I_ADD(c, 15, 15, 1);  // 002d6c88 add t7,t7,at
    I_LUI(c, 11, 0x2u);  // 002d6c8c lui t3,0x2
    I_LW(c, 5, 15, 0);  // 002d6c90 lw a1,0x0(t7)
    I_ADD(c, 14, 14, 15);  // 002d6c94 add t6,t6,t7
    I_ORI(c, 11, 11, 0x202u);  // 002d6c98 ori t3,t3,0x202
    I_ORI(c, 12, 0, 0x700u);  // 002d6c9c ori t4,zero,0x700
    I_PCPYH(c, 12, 0, 12);  // 002d6ca0 pcpyh t4,t4
    I_PEXTLB(c, 5, 11, 5);  // 002d6ca4 pextlb a1,t3,a1
    I_ORI(c, 13, 13, 0x2000u);  // 002d6ca8 ori t5,t5,0x2000
    ;  // 002d6cac nop 
L_002d6cb0:;
    br = B_EQ(c, 15, 14);  // 002d6cb0 beq t7,t6,0x002d6eb0 /002d6cb4 pextlh at,t4,a1
    I_PEXTLH(c, 1, 12, 5);
    if (br) { goto L_002d6eb0; }
    I_PSLLW(c, 1, 1, 4);  // 002d6cb8 psllw at,at,0x4
    (void)rc::vu0_xfer(false);  // 002d6cbc qmtc2 zero,vf0
    I_LW(c, 6, 1, 12);  // 002d6cc0 lw a2,0xc(at)
    I_DSRL32(c, 2, 1, 0);  // 002d6cc4 dsrl32 v0,at,0x0
    I_LW(c, 7, 2, 12);  // 002d6cc8 lw a3,0xc(v0)
    I_PCPYUD(c, 3, 1, 0);  // 002d6ccc pcpyud v1,at,zero
    I_LW(c, 8, 3, 12);  // 002d6cd0 lw t0,0xc(v1)
    I_DSRL32(c, 4, 5, 16);  // 002d6cd4 dsrl32 a0,a1,0x10
    I_LW(c, 5, 15, 4);  // 002d6cd8 lw a1,0x4(t7)
    I_AND(c, 6, 6, 7);  // 002d6cdc and a2,a2,a3
    I_AND(c, 6, 6, 8);  // 002d6ce0 and a2,a2,t0
    I_ADDI(c, 15, 15, 4);  // 002d6ce4 addi t7,t7,0x4
    br = B_GTZ(c, 6);  // 002d6ce8 bgtz a2,0x002d6cb0 /002d6cec pextlb a1,t3,a1
    I_PEXTLB(c, 5, 11, 5);
    if (br) { goto L_002d6cb0; }
    I_LQC2(c, 1, 1, 0);  // 002d6cf0 lqc2 vf1,0x0(at)
    I_ANDI(c, 6, 19, 0x80u);  // 002d6cf4 andi a2,s3,0x80
    I_LQC2(c, 2, 2, 0);  // 002d6cf8 lqc2 vf2,0x0(v0)
    I_AND(c, 6, 6, 4);  // 002d6cfc and a2,a2,a0
    br = B_GTZ(c, 6);  // 002d6d00 bgtz a2,0x002d6cb0 /002d6d04 lqc2 vf3,0x0(v1)
    I_LQC2(c, 3, 3, 0);
    if (br) { goto L_002d6cb0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6d08 vsub.xyz vf2,vf2,vf1
    I_ANDI(c, 6, 19, 0x20u);  // 002d6d0c andi a2,s3,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[3], r_); }  // 002d6d10 vsub.xyz vf3,vf3,vf1
    I_SLTI(c, 6, 6, 1);  // 002d6d14 slti a2,a2,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }  // 002d6d18 vsub.xyz vf4,vf22,vf1
    I_SRL(c, 7, 19, 8);  // 002d6d1c srl a3,s3,0x8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6d20 vopmula.xyz ACC,vf3,vf2
    I_XOR(c, 7, 7, 4);  // 002d6d24 xor a3,a3,a0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[6], r_); }  // 002d6d28 vopmsub.xyz vf6,vf2,vf3
    I_ANDI(c, 7, 7, 0x1fu);  // 002d6d2c andi a3,a3,0x1f
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6d30 vmul.xyz vf7,vf4,vf6
    I_OR(c, 6, 6, 7);  // 002d6d34 or a2,a2,a3
    br = B_EQ(c, 6, 0);  // 002d6d38 beq a2,zero,0x002d6cb0 /002d6d3c vmul.xyz vf8,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }
    if (br) { goto L_002d6cb0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6d40 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[7], r_); }  // 002d6d44 vmaddz.x vf7,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6d48 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[8], r_); }  // 002d6d4c vmaddz.x vf8,vf21,vf8
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[7].u[0], s.vf[8].u[0]); }  // 002d6d50 vdiv Q,vf7x,vf8x
    I_ANDI(c, 6, 19, 0x10u);  // 002d6d54 andi a2,s3,0x10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d6d58 qmfc2 a3,vf7
    rc::vu0_sync();  // 002d6d5c vnop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d6d60 vsub.xyz vf5,vf0,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6d64 vadda.xyz ACC,vf4,vf0
    br = B_GTZ(c, 6);  // 002d6d68 bgtz a2,0x002d6d78 /002d6d6c dsll32 a3,a3,0x0
    I_DSLL32(c, 7, 7, 0);
    if (br) { goto L_002d6d78; }
    br = B_LTZ(c, 7);  // 002d6d70 bltz a3,0x002d6cb0 /002d6d74 nop
    ;
    if (br) { goto L_002d6cb0; }
L_002d6d78:;
    rc::vu0_sync();  // 002d6d78 vnop 
    rc::vu0_sync();  // 002d6d7c vnop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6d80 vmulq.xyz vf7,vf6,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = vun::vq(s.q); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[4], r_); }  // 002d6d84 vmaddq.xyz vf4,vf5,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6d88 vmul.xyz vf7,vf7,vf7
    ;  // 002d6d8c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d6d90 vsub.xyz vf9,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d6d94 vsub.xyz vf10,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6d98 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[5], r_); }  // 002d6d9c vmaddz.x vf5,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6da0 vopmula.xyz ACC,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[7], r_); }  // 002d6da4 vopmsub.xyz vf7,vf2,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6da8 vopmula.xyz ACC,vf3,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[8], r_); }  // 002d6dac vopmsub.xyz vf8,vf4,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[11], r_); }  // 002d6db0 vsub.x vf11,vf24,vf5
    ;  // 002d6db4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[10]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[9]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6db8 vopmula.xyz ACC,vf10,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[9]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[10]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[9], r_); }  // 002d6dbc vopmsub.xyz vf9,vf9,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6dc0 vmul.xyz vf7,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6dc4 vmul.xyz vf8,vf8,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[11].u[1]) << 32) | s.vf[11].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[11].u[3]) << 32) | s.vf[11].u[2]; }  // 002d6dc8 qmfc2 t0,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d6dcc vmul.xyz vf9,vf9,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d6dd0 vaddax.y ACC,vf7,vf7
    I_DSLL32(c, 8, 8, 0);  // 002d6dd4 dsll32 t0,t0,0x0
    br = B_LTZ(c, 8);  // 002d6dd8 bltz t0,0x002d6cb0 /002d6ddc vmaddz.y vf7,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[7], r_); }
    if (br) { goto L_002d6cb0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d6de0 vaddax.y ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[8], r_); }  // 002d6de4 vmaddz.y vf8,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d6de8 vaddax.y ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[9], r_); }  // 002d6dec vmaddz.y vf9,vf21,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d6df0 qmfc2 a3,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d6df4 qmfc2 t0,vf8
    br = B_LTZ(c, 7);  // 002d6df8 bltz a3,0x002d6e30 /002d6dfc qmfc2 t1,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }
    if (br) { goto L_002d6e30; }
    br = B_LTZ(c, 8);  // 002d6e00 bltz t0,0x002d6e20 /002d6e04 nop
    ;
    if (br) { goto L_002d6e20; }
    br = B_GEZ(c, 9);  // 002d6e08 bgez t1,0x002d6ea0 /002d6e0c nop
    ;
    if (br) { goto L_002d6ea0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6e10 vadd.xyz vf7,vf2,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6e14 vadd.xyz vf8,vf3,vf0
    ;  // 002d6e18 j 0x002d6e38 /002d6e1c nop
    goto L_002d6e38;
L_002d6e20:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6e20 vadd.xyz vf7,vf3,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6e24 vadd.xyz vf8,vf0,vf0
    ;  // 002d6e28 j 0x002d6e38 /002d6e2c nop
    goto L_002d6e38;
L_002d6e30:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6e30 vadd.xyz vf7,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6e34 vadd.xyz vf8,vf2,vf0
L_002d6e38:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d6e38 vsub.xyz vf9,vf4,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6e3c vsub.xyz vf8,vf8,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d6e40 vmul.xyz vf10,vf9,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[11], r_); }  // 002d6e44 vmul.xyz vf11,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6e48 vadday.x ACC,vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[10], r_); }  // 002d6e4c vmaddz.x vf10,vf21,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6e50 vadday.x ACC,vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[11], r_); }  // 002d6e54 vmaddz.x vf11,vf21,vf11
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[10].u[0], s.vf[11].u[0]); }  // 002d6e58 vdiv Q,vf10x,vf11x
    rc::vu0_sync();  // 002d6e5c vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[10], r_); }  // 002d6e60 vaddq.x vf10,vf0,Q
    ;  // 002d6e64 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[10].u[0], s.vf[0].u[0]); s.vf[10].u[0] = r0; }  // 002d6e68 vmax.x vf10,vf10,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[10].u[0], s.vf[21].u[0]); s.vf[10].u[0] = r0; }  // 002d6e6c vmini.x vf10,vf10,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6e70 vadda.xyz ACC,vf7,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[4], r_); }  // 002d6e74 vmaddx.xyz vf4,vf8,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6e78 vsub.xyz vf7,vf22,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6e7c vsub.xyz vf7,vf4,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6e80 vmul.xyz vf8,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6e84 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[5], r_); }  // 002d6e88 vmaddz.x vf5,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[8], r_); }  // 002d6e8c vsub.x vf8,vf24,vf5
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d6e90 qmfc2 t0,vf8
    I_DSLL32(c, 8, 8, 0);  // 002d6e94 dsll32 t0,t0,0x0
    br = B_LTZ(c, 8);  // 002d6e98 bltz t0,0x002d6cb0 /002d6e9c nop
    ;
    if (br) { goto L_002d6cb0; }
L_002d6ea0:;
    I_SW(c, 24, 22, 0);  // 002d6ea0 sw t8,0x0(s6)
    I_ADDI(c, 22, 22, 4);  // 002d6ea4 addi s6,s6,0x4
    ;  // 002d6ea8 j 0x002d6a20 /002d6eac nop
    goto L_002d6a20;
L_002d6eb0:;
    I_LW(c, 1, 20, 4);  // 002d6eb0 lw at,0x4(s4)
    I_ADDI(c, 15, 20, 16);  // 002d6eb4 addi t7,s4,0x10
    br = B_EQ(c, 1, 0);  // 002d6eb8 beq at,zero,0x002d6a20 /002d6ebc andi t5,s3,0x4
    I_ANDI(c, 13, 19, 0x4u);
    if (br) { goto L_002d6a20; }
    I_ADDI(c, 14, 0, 0);  // 002d6ec0 addi t6,zero,0x0
    I_SLTI(c, 13, 13, 1);  // 002d6ec4 slti t5,t5,0x1
    I_LW(c, 12, 24, 156);  // 002d6ec8 lw t4,0x9c(t8)
    I_ADDI(c, 13, 13, 1);  // 002d6ecc addi t5,t5,0x1
L_002d6ed0:;
    br = B_LTZ(c, 14);  // 002d6ed0 bltz t6,0x002d6a20 /002d6ed4 andi at,t4,0x1
    I_ANDI(c, 1, 12, 0x1u);
    if (br) { goto L_002d6a20; }
    I_SRL(c, 12, 12, 1);  // 002d6ed8 srl t4,t4,0x1
    I_LH(c, 14, 15, 2);  // 002d6edc lh t6,0x2(t7)
    I_LB(c, 2, 15, 0);  // 002d6ee0 lb v0,0x0(t7)
    I_ADDI(c, 15, 15, 32);  // 002d6ee4 addi t7,t7,0x20
    br = B_GTZ(c, 1);  // 002d6ee8 bgtz at,0x002d6ed0 /002d6eec and at,t5,t6
    I_AND(c, 1, 13, 14);
    if (br) { goto L_002d6ed0; }
    br = B_EQ(c, 1, 0);  // 002d6ef0 beq at,zero,0x002d6ed0 /002d6ef4 addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d6ed0; }
    br = B_EQ(c, 2, 0);  // 002d6ef8 beq v0,zero,0x002d7010 /002d6efc addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d7010; }
    br = B_EQ(c, 2, 0);  // 002d6f00 beq v0,zero,0x002d6fd8 /002d6f04 addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d6fd8; }
    br = B_EQ(c, 2, 0);  // 002d6f08 beq v0,zero,0x002d6fa8 /002d6f0c addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d6fa8; }
    I_LH(c, 1, 15, -28);  // 002d6f10 lh at,-0x1c(t7)
    I_LH(c, 2, 15, -26);  // 002d6f14 lh v0,-0x1a(t7)
    I_SLL(c, 1, 1, 4);  // 002d6f18 sll at,at,0x4
    I_SLL(c, 2, 2, 4);  // 002d6f1c sll v0,v0,0x4
    I_ADD(c, 1, 1, 16);  // 002d6f20 add at,at,s0
    I_ADD(c, 2, 2, 16);  // 002d6f24 add v0,v0,s0
    I_LQC2(c, 1, 1, 0);  // 002d6f28 lqc2 vf1,0x0(at)
    I_LQC2(c, 2, 2, 0);  // 002d6f2c lqc2 vf2,0x0(v0)
    I_LQC2(c, 3, 15, -32);  // 002d6f30 lqc2 vf3,-0x20(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d6f34 vmulx.xyz vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6f38 vmulx.xyz vf2,vf2,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[3], r_); }  // 002d6f3c vmulx.w vf3,vf3,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6f40 vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6f44 vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6f48 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d6f4c vmaddx.xyz vf1,vf15,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6f50 vmulax.xyz ACC,vf16,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6f54 vmadday.xyz ACC,vf17,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6f58 vmaddaz.xyz ACC,vf18,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 002d6f5c vmaddx.xyz vf2,vf15,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6f60 vsub.xyz vf2,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }  // 002d6f64 vsub.xyz vf4,vf31,vf1
L_002d6f68:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[6], r_); }  // 002d6f68 vmul.xyz vf6,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6f6c vmul.xyz vf7,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6f70 vadday.x ACC,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[6], r_); }  // 002d6f74 vmaddz.x vf6,vf21,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6f78 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[7], r_); }  // 002d6f7c vmaddz.x vf7,vf21,vf7
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[6].u[0], s.vf[7].u[0]); }  // 002d6f80 vdiv Q,vf6x,vf7x
    rc::vu0_sync();  // 002d6f84 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[6], r_); }  // 002d6f88 vaddq.x vf6,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[6].u[0], s.vf[0].u[0]); s.vf[6].u[0] = r0; }  // 002d6f8c vmax.x vf6,vf6,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[6].u[0], s.vf[21].u[0]); s.vf[6].u[0] = r0; }  // 002d6f90 vmini.x vf6,vf6,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6f94 vmulx.xyz vf2,vf2,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d6f98 vadd.xyz vf1,vf1,vf2
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[3].u[0], s.vf[3].u[1], s.vf[3].u[2], s.vf[3].u[3]}; s.vf[1].u[3] = f[3]; }  // 002d6f9c vmove.w vf1,vf3
    ;  // 002d6fa0 j 0x002d7028 /002d6fa4 nop
    goto L_002d7028;
L_002d6fa8:;
    I_LQC2(c, 1, 15, -16);  // 002d6fa8 lqc2 vf1,-0x10(t7)
    I_LQC2(c, 2, 15, -32);  // 002d6fac lqc2 vf2,-0x20(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 002d6fb0 vmulx.xyzw vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vmul(a_, b_)); st4m<2>(s.vf[2], r_); }  // 002d6fb4 vmulx.y vf2,vf2,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6fb8 vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6fbc vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6fc0 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d6fc4 vmaddw.xyz vf1,vf15,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6fc8 vmuly.xyz vf2,vf18,vf2
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[3].u[3] = f[3]; }  // 002d6fcc vmove.w vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }  // 002d6fd0 j 0x002d6f68 /002d6fd4 vsub.xyz vf4,vf31,vf1
    goto L_002d6f68;
L_002d6fd8:;
    I_LW(c, 1, 15, -28);  // 002d6fd8 lw at,-0x1c(t7)
    I_LQC2(c, 2, 15, -32);  // 002d6fdc lqc2 vf2,-0x20(t7)
    I_LQC2(c, 3, 15, -16);  // 002d6fe0 lqc2 vf3,-0x10(t7)
    I_SLL(c, 1, 1, 4);  // 002d6fe4 sll at,at,0x4
    I_ADD(c, 1, 1, 16);  // 002d6fe8 add at,at,s0
    I_LQC2(c, 1, 1, 0);  // 002d6fec lqc2 vf1,0x0(at)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[2].u[0], s.vf[2].u[1], s.vf[2].u[2], s.vf[2].u[3]}; s.vf[1].u[3] = f[3]; }  // 002d6ff0 vmove.w vf1,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d6ff4 vadd.xyz vf1,vf1,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 002d6ff8 vmulx.xyzw vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6ffc vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d7000 vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d7004 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d7008 j 0x002d7028 /002d700c vmaddx.xyz vf1,vf15,vf21
    goto L_002d7028;
L_002d7010:;
    I_LQC2(c, 1, 15, -16);  // 002d7010 lqc2 vf1,-0x10(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 002d7014 vmulx.xyzw vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d7018 vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d701c vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d7020 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d7024 vmaddx.xyz vf1,vf15,vf21
L_002d7028:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d7028 vaddw.x vf3,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[31])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d702c vsub.xyz vf2,vf1,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d7030 vmul.x vf3,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d7034 vmul.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d7038 vadday.x ACC,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[2], r_); }  // 002d703c vmaddz.x vf2,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[5], r_); }  // 002d7040 vsub.x vf5,vf3,vf2
    { VUState& s = rc::vu0_sync(); vun::vsqrt(s, s.vf[2].u[0]); }  // 002d7044 vsqrt Q,vf2x
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[5].u[1]) << 32) | s.vf[5].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[5].u[3]) << 32) | s.vf[5].u[2]; }  // 002d7048 qmfc2 at,vf5
    I_DSLL32(c, 1, 1, 0);  // 002d704c dsll32 at,at,0x0
    br = B_LTZ(c, 1);  // 002d7050 bltz at,0x002d6ed0 /002d7054 nop
    ;
    if (br) { goto L_002d6ed0; }
    rc::vu0_sync();  // 002d7058 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[2], r_); }  // 002d705c vaddq.x vf2,vf0,Q
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[0].u[3], s.vf[2].u[0]); }  // 002d7060 vdiv Q,vf0w,vf2x
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[2], r_); }  // 002d7064 vmul.x vf2,vf2,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[2].u[0], s.vf[1].u[3]); s.vf[3].u[0] = r0; }  // 002d7068 vminiw.x vf3,vf2,vf1
    rc::vu0_sync();  // 002d706c vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[2], r_); }  // 002d7070 vaddq.x vf2,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d7074 vsub.xyz vf5,vf31,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d7078 vmulx.xyz vf5,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d707c vmulx.xyz vf5,vf5,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d7080 vadd.xyz vf1,vf1,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[31])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d7084 vsub.xyz vf2,vf1,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d7088 vmul.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d708c vadday.x ACC,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[2], r_); }  // 002d7090 vmaddz.x vf2,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d7094 vsub.x vf3,vf24,vf2
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 002d7098 qmfc2 at,vf3
    I_DSLL32(c, 1, 1, 0);  // 002d709c dsll32 at,at,0x0
    br = B_LTZ(c, 1);  // 002d70a0 bltz at,0x002d6ed0 /002d70a4 nop
    ;
    if (br) { goto L_002d6ed0; }
    I_SW(c, 24, 22, 0);  // 002d70a8 sw t8,0x0(s6)
    I_ADDI(c, 22, 22, 4);  // 002d70ac addi s6,s6,0x4
    ;  // 002d70b0 j 0x002d6a20 /002d70b4 nop
    goto L_002d6a20;
L_002d70b8:;
    I_SW(c, 0, 22, 0);  // 002d70b8 sw zero,0x0(s6)
    c.set32(23, static_cast<int32_t>(hi(G.grid_query_out)));  // 002d70bc lui s7,0x1c
    I_ADDIU(c, 23, 23, lo(G.grid_query_out));  // 002d70c0 addiu s7,s7,0x3980
    c.set32(12, static_cast<int32_t>(hi(G.coll_out)));  // 002d70c4 lui t4,0x1c
    I_ADDIU(c, 12, 12, lo(G.coll_out));  // 002d70c8 addiu t4,t4,-0x700
    I_LW(c, 1, 23, 0);  // 002d70cc lw at,0x0(s7)
    I_SQC2(c, 0, 12, 32);  // 002d70d0 sqc2 vf0,0x20(t4)
    I_ADDI(c, 2, 0, 63);  // 002d70d4 addi v0,zero,0x3f
    I_SW(c, 2, 12, 28);  // 002d70d8 sw v0,0x1c(t4)
    I_SW(c, 1, 12, 24);  // 002d70dc sw at,0x18(t4)
    br = B_EQ(c, 21, 0);  // 002d70e0 beq s5,zero,0x002d7170 /002d70e4 nop
    ;
    if (br) { goto L_002d7170; }
    br = B_EQ(c, 23, 22);  // 002d70e8 beq s7,s6,0x002d7170 /002d70ec addi at,s7,0x0
    I_ADDI(c, 1, 23, 0);
    if (br) { goto L_002d7170; }
    c.set32(13, static_cast<int32_t>(hi(G.coll_hits)));  // 002d70f0 lui t5,0x1c
    I_ADDIU(c, 13, 13, lo(G.coll_hits));  // 002d70f4 addiu t5,t5,0x3b80
    I_LW(c, 14, 12, 20);  // 002d70f8 lw t6,0x14(t4)
    I_LQ(c, 5, 21, 0);  // 002d70fc lq a1,0x0(s5)
    I_LQ(c, 6, 21, 16);  // 002d7100 lq a2,0x10(s5)
    I_LD(c, 7, 21, 32);  // 002d7104 ld a3,0x20(s5)
L_002d7108:;
    br = B_EQ(c, 1, 22);  // 002d7108 beq at,s6,0x002d7168 /002d710c lw v0,0x0(at)
    I_LW(c, 2, 1, 0);
    if (br) { goto L_002d7168; }
    I_LHU(c, 3, 2, 52);  // 002d7110 lhu v1,0x34(v0)
    I_SLL(c, 4, 14, 6);  // 002d7114 sll a0,t6,0x6
    I_LB(c, 10, 2, 168);  // 002d7118 lb t2,0xa8(v0)
    I_ANDI(c, 3, 3, 0x4000u);  // 002d711c andi v1,v1,0x4000
    br = B_EQ(c, 3, 0);  // 002d7120 beq v1,zero,0x002d7108 /002d7124 addi at,at,0x4
    I_ADDI(c, 1, 1, 4);
    if (br) { goto L_002d7108; }
    I_LW(c, 8, 21, 20);  // 002d7128 lw t0,0x14(s5)
    I_ORI(c, 9, 0, 0x0u);  // 002d712c ori t1,zero,0x0
    br = B_GEZ(c, 10);  // 002d7130 bgez t2,0x002d71a8 /002d7134 add a0,a0,t5
    I_ADD(c, 4, 4, 13);
    if (br) { goto L_002d71a8; }
L_002d7138:;
    I_SQC2(c, 0, 4, 0);  // 002d7138 sqc2 vf0,0x0(a0)
    I_SW(c, 0, 4, 60);  // 002d713c sw zero,0x3c(a0)
    I_SQ(c, 5, 4, 16);  // 002d7140 sq a1,0x10(a0)
    I_SQ(c, 6, 4, 32);  // 002d7144 sq a2,0x20(a0)
    I_SD(c, 7, 4, 48);  // 002d7148 sd a3,0x30(a0)
    I_OR(c, 8, 8, 9);  // 002d714c or t0,t0,t1
    I_SW(c, 8, 4, 36);  // 002d7150 sw t0,0x24(a0)
    I_SW(c, 2, 4, 56);  // 002d7154 sw v0,0x38(a0)
    I_SB(c, 14, 2, 168);  // 002d7158 sb t6,0xa8(v0)
    I_ADDI(c, 14, 14, 1);  // 002d715c addi t6,t6,0x1
    I_ANDI(c, 14, 14, 0x3fu);  // 002d7160 j 0x002d7108 /002d7164 andi t6,t6,0x3f
    goto L_002d7108;
L_002d7168:;
    I_SW(c, 14, 12, 20);  // 002d7168 sw t6,0x14(t4)
    ;  // 002d716c nop 
L_002d7170:;
    I_SUB(c, 2, 22, 23);  // 002d7170 sub v0,s6,s7
    I_SRL(c, 2, 2, 2);  // 002d7174 srl v0,v0,0x2
L_002d7178:;
    I_PCPYUD(c, 31, 31, 0);  // 002d7178 pcpyud ra,ra,zero
    I_PCPYUD(c, 23, 23, 0);  // 002d717c pcpyud s7,s7,zero
    I_PCPYUD(c, 22, 22, 0);  // 002d7180 pcpyud s6,s6,zero
    I_PCPYUD(c, 21, 21, 0);  // 002d7184 pcpyud s5,s5,zero
    I_PCPYUD(c, 20, 20, 0);  // 002d7188 pcpyud s4,s4,zero
    I_PCPYUD(c, 19, 19, 0);  // 002d718c pcpyud s3,s3,zero
    I_PCPYUD(c, 18, 18, 0);  // 002d7190 pcpyud s2,s2,zero
    I_PCPYUD(c, 17, 17, 0);  // 002d7194 pcpyud s1,s1,zero
    I_PCPYUD(c, 16, 16, 0);  // 002d7198 jr ra /002d719c pcpyud s0,s0,zero
    return;
L_002d71a0:;
    I_ADDI(c, 2, 0, 0);  // 002d71a0 j 0x002d7178 /002d71a4 addi v0,zero,0x0
    goto L_002d7178;
L_002d71a8:;
    I_SLL(c, 10, 10, 6);  // 002d71a8 sll t2,t2,0x6
    I_ADD(c, 10, 10, 13);  // 002d71ac add t2,t2,t5
    I_LW(c, 11, 10, 56);  // 002d71b0 lw t3,0x38(t2)
    ;  // 002d71b4 nop 
    br = B_NE(c, 11, 2);  // 002d71b8 bne t3,v0,0x002d7138 /002d71bc lw t3,0x2c(t2)
    I_LW(c, 11, 10, 44);
    if (br) { goto L_002d7138; }
    I_LW(c, 9, 21, 28);  // 002d71c0 lw t1,0x1c(s5)
    I_SUB(c, 11, 11, 9);  // 002d71c4 sub t3,t3,t1
    br = B_LTZ(c, 11);  // 002d71c8 bltz t3,0x002d7138 /002d71cc lw t1,0x24(t2)
    I_LW(c, 9, 10, 36);
    if (br) { goto L_002d7138; }
    I_LW(c, 11, 21, 20);  // 002d71d0 lw t3,0x14(s5)
    I_OR(c, 9, 9, 11);  // 002d71d4 or t1,t1,t3
    I_SW(c, 9, 10, 36);  // 002d71d8 j 0x002d7108 /002d71dc sw t1,0x24(t2)
    goto L_002d7108;
    // (not reached: the last block jumps back or returns)
}

// rac1's capsule_collide_v (0x1f19a0): the nearest contact of an upright capsule (a0 its bottom, f12 its radius, f13 its
// height) with the level's collision and the mobys, as sphere_collide_v's (collision.cpp) against the capsule's axis.
// orig: L1:0x002d59d0
void capsule_collide_v(Ctx& c) {
    const ImageTable& t = image_row("capsule_collide_v");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.capsule_collide_v;
    bool br = false; (void)br;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[19], r_); }  // 002d59d0 vmulx.w vf19,vf0,vf0
    c.set32(15, static_cast<int32_t>(hi(G.coll_out)));  // 002d59d4 lui t7,0x1c
    I_ADDIU(c, 15, 15, lo(G.coll_out));  // 002d59d8 addiu t7,t7,-0x700
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[20], r_); }  // 002d59dc vmulx.w vf20,vf0,vf0
    I_LUI(c, 1, 0x4480u);  // 002d59e0 lui at,0x4480
    I_MFC1(c, 10, 12);  // 002d59e4 mfc1 t2,f12
    ;  // 002d59e8 nop 
    I_MFC1(c, 11, 13);  // 002d59ec mfc1 t3,f13
    I_PCPYLD(c, 16, 16, 0);  // 002d59f0 pcpyld s0,s0,zero
    I_LQC2(c, 31, 4, 0);  // 002d59f4 lqc2 vf31,0x0(a0)
    I_PCPYLD(c, 3, 11, 10);  // 002d59f8 pcpyld v1,t3,t2
    (void)rc::vu0_xfer(false);  // 002d59fc qmtc2 zero,vf0
    I_PCPYLD(c, 17, 17, 0);  // 002d5a00 pcpyld s1,s1,zero
    I_LW(c, 17, 15, 16);  // 002d5a04 lw s1,0x10(t7)
    I_PCPYLD(c, 18, 18, 0);  // 002d5a08 pcpyld s2,s2,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[30].u[0] = static_cast<uint32_t>(g.lo); s.vf[30].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[30].u[2] = static_cast<uint32_t>(g.hi); s.vf[30].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5a0c qmtc2 v1,vf30
    I_PCPYLD(c, 19, 19, 0);  // 002d5a10 pcpyld s3,s3,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5a14 qmtc2 at,vf1
    I_PCPYLD(c, 20, 20, 0);  // 002d5a18 pcpyld s4,s4,zero
    (void)rc::vu0_xfer(false);  // 002d5a1c qmtc2 zero,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[30]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[20], r_); }  // 002d5a20 vaddx.xyz vf20,vf31,vf30
    I_ADDI(c, 19, 5, 0);  // 002d5a24 addi s3,a1,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[30]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[19], r_); }  // 002d5a28 vsubx.xyz vf19,vf31,vf30
    I_ADDI(c, 18, 6, 0);  // 002d5a2c addi s2,a2,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[31], r_); }  // 002d5a30 vmulx.xyz vf31,vf31,vf1
    I_LUI(c, 1, 0x3f7fu);  // 002d5a34 lui at,0x3f7f
    I_PCPYLD(c, 21, 21, 0);  // 002d5a38 pcpyld s5,s5,zero
    (void)rc::vu0_xfer(false);  // 002d5a3c qmtc2 zero,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(ld4(s.vf[30])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[20], r_); }  // 002d5a40 vadd.z vf20,vf20,vf30
    I_ORI(c, 1, 1, 0xdf3bu);  // 002d5a44 ori at,at,0xdf3b
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<5>(s, vmul(a_, b_)); st4m<5>(s.vf[30], r_); }  // 002d5a48 vmulx.xz vf30,vf30,vf1
    ;  // 002d5a4c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[3], r_); }  // 002d5a50 vsub.xyz vf3,vf19,vf0
    I_LUI(c, 16, 0x7000u);  // 002d5a54 lui s0,0x7000
    I_PCPYLD(c, 22, 22, 0);  // 002d5a58 pcpyld s6,s6,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[21].u[0] = static_cast<uint32_t>(g.lo); s.vf[21].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[21].u[2] = static_cast<uint32_t>(g.hi); s.vf[21].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5a5c qmtc2 at,vf21
    I_PCPYLD(c, 23, 23, 0);  // 002d5a60 pcpyld s7,s7,zero
    (void)rc::vu0_xfer(false);  // 002d5a64 qmtc2 zero,vf0
    br = B_LTZ(c, 17);  // 002d5a68 bltz s1,0x002d6810 /002d5a6c pcpyld ra,ra,zero
    I_PCPYLD(c, 31, 31, 0);
    if (br) { goto L_002d6810; }
    I_ADDI(c, 20, 0, 0);  // 002d5a70 addi s4,zero,0x0
    I_ADDI(c, 22, 0, 0);  // 002d5a74 addi s6,zero,0x0
    rc::cop2(c, 0x48418800u);  // 002d5a78 cfc2 at,vc1
    I_ADDI(c, 17, 17, 1);  // 002d5a7c addi s1,s1,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(ld4(s.vf[30])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[24], r_); }  // 002d5a80 vmul.x vf24,vf30,vf30
    I_SW(c, 17, 15, 16);  // 002d5a84 sw s1,0x10(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d5a88 vsubx.xyz vf2,vf20,vf1
    I_ANDI(c, 1, 1, 0xe0u);  // 002d5a8c andi at,at,0xe0
    br = B_NE(c, 1, 0);  // 002d5a90 bne at,zero,0x002d6810 /002d5a94 vftoi0.xyzw vf3,vf19
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[19].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[19].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[19].u[2], 1.0f); const uint32_t r3 = ftoi(s.vf[19].u[3], 1.0f); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; s.vf[3].u[3] = r3; }
    if (br) { goto L_002d6810; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[20].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[20].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[20].u[2], 1.0f); const uint32_t r3 = ftoi(s.vf[20].u[3], 1.0f); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; s.vf[4].u[3] = r3; }  // 002d5a98 vftoi0.xyzw vf4,vf20
    I_LW(c, 24, 15, 0);  // 002d5a9c lw t8,0x0(t7)
    I_ADDI(c, 14, 0, 0);  // 002d5aa0 addi t6,zero,0x0
    I_ADDI(c, 15, 16, 14336);  // 002d5aa4 addi t7,s0,0x3800
    br = B_LEZ(c, 10);  // 002d5aa8 blez t2,0x002d6810 /002d5aac pref 0x0,0x0(t8)
    ;
    if (br) { goto L_002d6810; }
    rc::cop2(c, 0x48418800u);  // 002d5ab0 cfc2 at,vc1
    I_ORI(c, 2, 0, 0xe0u);  // 002d5ab4 ori v0,zero,0xe0
    I_ANDI(c, 1, 1, 0xe0u);  // 002d5ab8 andi at,at,0xe0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[12].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[12].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 002d5abc qmfc2 t4,vf3
    br = B_NE(c, 1, 2);  // 002d5ac0 bne at,v0,0x002d6810 /002d5ac4 qmfc2 t5,vf4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[13].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[13].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }
    if (br) { goto L_002d6810; }
    br = B_LEZ(c, 11);  // 002d5ac8 blez t3,0x002d6810 /002d5acc vmulx.xyz vf19,vf19,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[19], r_); }
    if (br) { goto L_002d6810; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[20], r_); }  // 002d5ad0 vmulx.xyz vf20,vf20,vf1
    ;  // 002d5ad4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[14], r_); }  // 002d5ad8 vsubx.y vf14,vf0,vf24
    I_LUI(c, 1, 0x4500u);  // 002d5adc lui at,0x4500
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[21], r_); }  // 002d5ae0 vmulx.w vf21,vf0,vf21
    I_LUI(c, 2, 0x4580u);  // 002d5ae4 lui v0,0x4580
    I_PSRLW(c, 12, 12, 2);  // 002d5ae8 psrlw t4,t4,0x2
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[12].u[0] = static_cast<uint32_t>(g.lo); s.vf[12].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[12].u[2] = static_cast<uint32_t>(g.hi); s.vf[12].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5aec qmtc2 at,vf12
    I_PSRLW(c, 13, 13, 2);  // 002d5af0 psrlw t5,t5,0x2
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[13].u[0] = static_cast<uint32_t>(g.lo); s.vf[13].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[13].u[2] = static_cast<uint32_t>(g.hi); s.vf[13].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5af4 qmtc2 v0,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[24], r_); }  // 002d5af8 vmulw.x vf24,vf24,vf21
    I_ANDI(c, 1, 19, 0x1u);  // 002d5afc andi at,s3,0x1
    br = B_GTZ(c, 1);  // 002d5b00 bgtz at,0x002d6230 /002d5b04 vaddw.xyz vf21,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[21], r_); }
    if (br) { goto L_002d6230; }
    I_PSLLW(c, 2, 12, 12);  // 002d5b08 psllw v0,t4,0xc
    I_SD(c, 0, 16, 0);  // 002d5b0c sd zero,0x0(s0)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5b10 qmtc2 v0,vf10
    I_PCPYUD(c, 8, 12, 0);  // 002d5b14 pcpyud t0,t4,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5b18 qmtc2 v0,vf11
    I_PCPYUD(c, 11, 13, 0);  // 002d5b1c pcpyud t3,t5,zero
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * 1.0f); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; }  // 002d5b20 vitof0.xyz vf10,vf10
    I_DSRL32(c, 10, 13, 0);  // 002d5b24 dsrl32 t2,t5,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[2])) * 1.0f); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; }  // 002d5b28 vitof0.xyz vf11,vf11
    I_SRL(c, 9, 13, 0);  // 002d5b2c srl t1,t5,0x0
L_002d5b30:;
    I_DSRL32(c, 7, 12, 0);  // 002d5b30 dsrl32 a3,t4,0x0
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[11].u[0], s.vf[11].u[1], s.vf[11].u[2], s.vf[11].u[3]}; s.vf[10].u[1] = f[1]; }  // 002d5b34 vmove.y vf10,vf11
L_002d5b38:;
    I_SRL(c, 6, 12, 0);  // 002d5b38 srl a2,t4,0x0
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[11].u[0], s.vf[11].u[1], s.vf[11].u[2], s.vf[11].u[3]}; s.vf[10].u[0] = f[0]; }  // 002d5b3c vmove.x vf10,vf11
L_002d5b40:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d5b40 vaddx.xyz vf2,vf10,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[10].u[0], s.vf[31].u[0]); const uint32_t r1 = fmax_u(s.vf[10].u[1], s.vf[31].u[1]); const uint32_t r2 = fmax_u(s.vf[10].u[2], s.vf[31].u[2]); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d5b44 vmax.xyz vf1,vf10,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[1].u[0], s.vf[2].u[0]); const uint32_t r1 = fmin_u(s.vf[1].u[1], s.vf[2].u[1]); const uint32_t r2 = fmin_u(s.vf[1].u[2], s.vf[2].u[2]); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d5b48 vmini.xyz vf1,vf1,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[3], r_); }  // 002d5b4c vaddx.xyz vf3,vf10,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[31])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d5b50 vsub.xyz vf1,vf1,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d5b54 vmul.xyz vf1,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d5b58 vaddax.y ACC,vf14,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(ld4(s.vf[1])); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 002d5b5c vmadda.y ACC,vf21,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[1], r_); }  // 002d5b60 vmaddz.y vf1,vf21,vf1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 002d5b64 qmfc2 a0,vf1
    I_ADDI(c, 1, 6, 0);  // 002d5b68 addi at,a2,0x0
    I_ADDI(c, 2, 7, 0);  // 002d5b6c addi v0,a3,0x0
    br = B_GEZ(c, 4);  // 002d5b70 bgez a0,0x002d5bc0 /002d5b74 addi v1,t0,0x0
    I_ADDI(c, 3, 8, 0);
    if (br) { goto L_002d5bc0; }
    setw(c, 31, F + 0x1b0u);  // 002d5b78 jal 0x002d3be0 /002d5b7c sqc2 vf3,0x0(t7)
    I_SQC2(c, 3, 15, 0);
    rc::call(c, t.f.coll_tree_walk);
    br = B_EQ(c, 1, 0);  // 002d5b80 beq at,zero,0x002d5bc0 /002d5b84 sw at,0xc(t7)
    I_SW(c, 1, 15, 12);
    if (br) { goto L_002d5bc0; }
    br = B_NE(c, 14, 0);  // 002d5b88 bne t6,zero,0x002d5bc0 /002d5b8c addi t7,t7,0x10
    I_ADDI(c, 15, 15, 16);
    if (br) { goto L_002d5bc0; }
    I_LUI(c, 14, 0x1000u);  // 002d5b90 lui t6,0x1000
    ;  // 002d5b94 nop 
    I_ANDI(c, 2, 1, 0xffu);  // 002d5b98 andi v0,at,0xff
    I_ORI(c, 14, 14, 0xd400u);  // 002d5b9c ori t6,t6,0xd400
    I_SW(c, 2, 14, 32);  // 002d5ba0 sw v0,0x20(t6)
    I_SRL(c, 1, 1, 8);  // 002d5ba4 srl at,at,0x8
    I_SW(c, 0, 14, 128);  // 002d5ba8 sw zero,0x80(t6)
    I_ADD(c, 1, 1, 24);  // 002d5bac add at,at,t8
    I_SW(c, 1, 14, 16);  // 002d5bb0 sw at,0x10(t6)
    I_ORI(c, 1, 0, 0x100u);  // 002d5bb4 ori at,zero,0x100
    I_SW(c, 1, 14, 0);  // 002d5bb8 sw at,0x0(t6)
    ;  // 002d5bbc nop 
L_002d5bc0:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[13])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[10], r_); }  // 002d5bc0 vadd.x vf10,vf10,vf13
    ;  // 002d5bc4 nop 
    br = B_NE(c, 6, 9);  // 002d5bc8 bne a2,t1,0x002d5b40 /002d5bcc addi a2,a2,0x1
    I_ADDI(c, 6, 6, 1);
    if (br) { goto L_002d5b40; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[10], r_); }  // 002d5bd0 vaddx.y vf10,vf10,vf13
    ;  // 002d5bd4 nop 
    br = B_NE(c, 7, 10);  // 002d5bd8 bne a3,t2,0x002d5b38 /002d5bdc addi a3,a3,0x1
    I_ADDI(c, 7, 7, 1);
    if (br) { goto L_002d5b38; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[10], r_); }  // 002d5be0 vaddx.z vf10,vf10,vf13
    ;  // 002d5be4 nop 
    br = B_NE(c, 8, 11);  // 002d5be8 bne t0,t3,0x002d5b30 /002d5bec addi t0,t0,0x1
    I_ADDI(c, 8, 8, 1);
    if (br) { goto L_002d5b30; }
    I_ADDI(c, 25, 16, 14336);  // 002d5bf0 addi t9,s0,0x3800
    I_ADDI(c, 23, 16, 4096);  // 002d5bf4 addi s7,s0,0x1000
    I_SW(c, 0, 15, 12);  // 002d5bf8 sw zero,0xc(t7)
    ;  // 002d5bfc nop 
L_002d5c00:;
    I_LW(c, 2, 25, 12);  // 002d5c00 lw v0,0xc(t9)
    I_LUI(c, 14, 0x1000u);  // 002d5c04 lui t6,0x1000
    I_LW(c, 1, 25, 28);  // 002d5c08 lw at,0x1c(t9)
    I_ORI(c, 14, 14, 0xd400u);  // 002d5c0c ori t6,t6,0xd400
    br = B_EQ(c, 2, 0);  // 002d5c10 beq v0,zero,0x002d6230 /002d5c14 lqc2 vf23,0x0(t9)
    I_LQC2(c, 23, 25, 0);
    if (br) { goto L_002d6230; }
    I_XORI(c, 23, 23, 0x1000u);  // 002d5c18 xori s7,s7,0x1000
    I_ADDI(c, 25, 25, 16);  // 002d5c1c addi t9,t9,0x10
L_002d5c20:;
    I_LW(c, 2, 14, 0);  // 002d5c20 lw v0,0x0(t6)
    I_ANDI(c, 2, 2, 0x100u);  // 002d5c24 andi v0,v0,0x100
    rc::vu0_sync();  // 002d5c28 vnop 
    ;  // 002d5c2c nop 
    rc::vu0_sync();  // 002d5c30 vnop 
    ;  // 002d5c34 nop 
    br = B_NE(c, 2, 0);  // 002d5c38 bne v0,zero,0x002d5c20 /002d5c3c nop
    ;
    if (br) { goto L_002d5c20; }
    br = B_EQ(c, 1, 0);  // 002d5c40 beq at,zero,0x002d5c70 /002d5c44 xori v1,s7,0x1000
    I_XORI(c, 3, 23, 0x1000u);
    if (br) { goto L_002d5c70; }
    I_ANDI(c, 2, 1, 0xffu);  // 002d5c48 andi v0,at,0xff
    I_SD(c, 0, 3, 0);  // 002d5c4c sd zero,0x0(v1)
    I_SW(c, 2, 14, 32);  // 002d5c50 sw v0,0x20(t6)
    I_SRL(c, 1, 1, 8);  // 002d5c54 srl at,at,0x8
    I_SW(c, 3, 14, 128);  // 002d5c58 sw v1,0x80(t6)
    I_ADD(c, 1, 1, 24);  // 002d5c5c add at,at,t8
    I_SW(c, 1, 14, 16);  // 002d5c60 sw at,0x10(t6)
    I_ORI(c, 1, 0, 0x100u);  // 002d5c64 ori at,zero,0x100
    I_SW(c, 1, 14, 0);  // 002d5c68 sw at,0x0(t6)
    ;  // 002d5c6c nop 
L_002d5c70:;
    I_LBU(c, 15, 23, 2);  // 002d5c70 lbu t7,0x2(s7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(ld4(s.vf[23])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d5c74 vsub.xyz vf1,vf19,vf23
    I_ADDI(c, 14, 23, 4);  // 002d5c78 addi t6,s7,0x4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(ld4(s.vf[23])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d5c7c vsub.xyz vf2,vf20,vf23
    br = B_EQ(c, 15, 0);  // 002d5c80 beq t7,zero,0x002d5c00 /002d5c84 vsub.xyz vf22,vf31,vf23
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[23])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[22], r_); }
    if (br) { goto L_002d5c00; }
    I_LUI(c, 8, 0x1u);  // 002d5c88 lui t0,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[1].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[1].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[1].u[2], 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d5c8c vftoi0.xyz vf1,vf1
    I_ORI(c, 8, 8, 0x101u);  // 002d5c90 ori t0,t0,0x101
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[2].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[2].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[2].u[2], 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d5c94 vftoi0.xyz vf2,vf2
    { const VUState& s = rc::vu0_xfer(false); c.gpr[11].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[11].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 002d5c98 qmfc2 t3,vf1
    I_PEXTLB(c, 8, 0, 8);  // 002d5c9c pextlb t0,zero,t0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[12].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[12].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d5ca0 qmfc2 t4,vf2
    I_PEXTLH(c, 8, 0, 8);  // 002d5ca4 pextlh t0,zero,t0
    I_PPACH(c, 11, 0, 11);  // 002d5ca8 ppach t3,zero,t3
    I_PPACH(c, 12, 0, 12);  // 002d5cac ppach t4,zero,t4
    I_PSLLW(c, 9, 8, 11);  // 002d5cb0 psllw t1,t0,0xb
    I_PSLLW(c, 10, 8, 15);  // 002d5cb4 psllw t2,t0,0xf
    I_PPACH(c, 10, 0, 10);  // 002d5cb8 ppach t2,zero,t2
    I_ADDI(c, 13, 16, 8160);  // 002d5cbc addi t5,s0,0x1fe0
    I_LW(c, 1, 14, 0);  // 002d5cc0 lw at,0x0(t6)
    I_LUI(c, 7, 0xfu);  // 002d5cc4 lui a3,0xf
    I_LW(c, 2, 14, 4);  // 002d5cc8 lw v0,0x4(t6)
    I_ORI(c, 7, 7, 0xfc00u);  // 002d5ccc ori a3,a3,0xfc00
L_002d5cd0:;
    I_ADDI(c, 13, 13, 32);  // 002d5cd0 addi t5,t5,0x20
    I_ADDI(c, 14, 14, 8);  // 002d5cd4 addi t6,t6,0x8
    I_ANDI(c, 3, 1, 0x3ffu);  // 002d5cd8 andi v1,at,0x3ff
    I_ANDI(c, 5, 2, 0x3ffu);  // 002d5cdc andi a1,v0,0x3ff
    I_AND(c, 4, 1, 7);  // 002d5ce0 and a0,at,a3
    I_AND(c, 6, 2, 7);  // 002d5ce4 and a2,v0,a3
    I_SLL(c, 3, 3, 6);  // 002d5ce8 sll v1,v1,0x6
    I_SLL(c, 5, 5, 6);  // 002d5cec sll a1,a1,0x6
    I_DSLL(c, 4, 4, 12);  // 002d5cf0 dsll a0,a0,0xc
    I_DSLL(c, 6, 6, 12);  // 002d5cf4 dsll a2,a2,0xc
    I_SRL(c, 1, 1, 20);  // 002d5cf8 srl at,at,0x14
    I_SRL(c, 2, 2, 20);  // 002d5cfc srl v0,v0,0x14
    I_DSLL32(c, 1, 1, 4);  // 002d5d00 dsll32 at,at,0x4
    I_DSLL32(c, 2, 2, 4);  // 002d5d04 dsll32 v0,v0,0x4
    I_OR(c, 3, 3, 4);  // 002d5d08 or v1,v1,a0
    I_OR(c, 5, 5, 6);  // 002d5d0c or a1,a1,a2
    I_OR(c, 1, 1, 3);  // 002d5d10 or at,at,v1
    I_OR(c, 2, 2, 5);  // 002d5d14 or v0,v0,a1
    I_PEXTLH(c, 3, 1, 0);  // 002d5d18 pextlh v1,at,zero
    I_PEXTLH(c, 4, 2, 0);  // 002d5d1c pextlh a0,v0,zero
    I_PSRAW(c, 3, 3, 16);  // 002d5d20 psraw v1,v1,0x10
    I_PSRAW(c, 4, 4, 16);  // 002d5d24 psraw a0,a0,0x10
    I_PSUBH(c, 5, 12, 1);  // 002d5d28 psubh a1,t4,at
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5d2c qmtc2 v1,vf1
    I_PSUBH(c, 6, 12, 2);  // 002d5d30 psubh a2,t4,v0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5d34 qmtc2 a0,vf2
    I_PSUBH(c, 3, 1, 11);  // 002d5d38 psubh v1,at,t3
    I_LW(c, 1, 14, 0);  // 002d5d3c lw at,0x0(t6)
    I_PSUBH(c, 4, 2, 11);  // 002d5d40 psubh a0,v0,t3
    I_LW(c, 2, 14, 4);  // 002d5d44 lw v0,0x4(t6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d5d48 vitof0.xyz vf1,vf1
    I_AND(c, 3, 3, 10);  // 002d5d4c and v1,v1,t2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[2])) * 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d5d50 vitof0.xyz vf2,vf2
    I_AND(c, 4, 4, 10);  // 002d5d54 and a0,a0,t2
    I_AND(c, 5, 5, 10);  // 002d5d58 and a1,a1,t2
    I_AND(c, 6, 6, 10);  // 002d5d5c and a2,a2,t2
    I_DSRL(c, 3, 3, 15);  // 002d5d60 dsrl v1,v1,0xf
    I_DSRL(c, 4, 4, 15);  // 002d5d64 dsrl a0,a0,0xf
    I_DSRL(c, 5, 5, 14);  // 002d5d68 dsrl a1,a1,0xe
    I_DSRL(c, 6, 6, 14);  // 002d5d6c dsrl a2,a2,0xe
    I_OR(c, 3, 3, 5);  // 002d5d70 or v1,v1,a1
    I_OR(c, 4, 4, 6);  // 002d5d74 or a0,a0,a2
    I_SQC2(c, 1, 13, 0);  // 002d5d78 sqc2 vf1,0x0(t5)
    I_PPACB(c, 3, 0, 3);  // 002d5d7c ppacb v1,zero,v1
    I_SQC2(c, 2, 13, 16);  // 002d5d80 sqc2 vf2,0x10(t5)
    I_PPACB(c, 4, 0, 4);  // 002d5d84 ppacb a0,zero,a0
    I_SW(c, 3, 13, 12);  // 002d5d88 sw v1,0xc(t5)
    I_ADDI(c, 15, 15, -2);  // 002d5d8c addi t7,t7,-0x2
    br = B_GTZ(c, 15);  // 002d5d90 bgtz t7,0x002d5cd0 /002d5d94 sw a0,0x1c(t5)
    I_SW(c, 4, 13, 28);
    if (br) { goto L_002d5cd0; }
    I_LBU(c, 1, 23, 2);  // 002d5d98 lbu at,0x2(s7)
    I_ADDI(c, 13, 16, 8192);  // 002d5d9c addi t5,s0,0x2000
    I_LBU(c, 14, 23, 0);  // 002d5da0 lbu t6,0x0(s7)
    I_ADDI(c, 15, 23, 4);  // 002d5da4 addi t7,s7,0x4
    I_SLL(c, 1, 1, 2);  // 002d5da8 sll at,at,0x2
    I_LUI(c, 11, 0x2u);  // 002d5dac lui t3,0x2
    I_ADD(c, 15, 15, 1);  // 002d5db0 add t7,t7,at
    I_SLL(c, 14, 14, 2);  // 002d5db4 sll t6,t6,0x2
    I_LW(c, 5, 15, 0);  // 002d5db8 lw a1,0x0(t7)
    I_ADD(c, 14, 14, 15);  // 002d5dbc add t6,t6,t7
    I_ORI(c, 11, 11, 0x202u);  // 002d5dc0 ori t3,t3,0x202
    I_ORI(c, 12, 0, 0x700u);  // 002d5dc4 ori t4,zero,0x700
    I_PCPYH(c, 12, 0, 12);  // 002d5dc8 pcpyh t4,t4
    I_PEXTLB(c, 5, 11, 5);  // 002d5dcc pextlb a1,t3,a1
    I_ADDI(c, 10, 15, 0);  // 002d5dd0 addi t2,t7,0x0
    ;  // 002d5dd4 nop 
L_002d5dd8:;
    br = B_EQ(c, 15, 14);  // 002d5dd8 beq t7,t6,0x002d61d8 /002d5ddc pextlh at,t4,a1
    I_PEXTLH(c, 1, 12, 5);
    if (br) { goto L_002d61d8; }
    I_PSLLW(c, 1, 1, 4);  // 002d5de0 psllw at,at,0x4
    (void)rc::vu0_xfer(false);  // 002d5de4 qmtc2 zero,vf0
    I_LW(c, 6, 1, 12);  // 002d5de8 lw a2,0xc(at)
    I_DSRL32(c, 2, 1, 0);  // 002d5dec dsrl32 v0,at,0x0
    I_LW(c, 7, 2, 12);  // 002d5df0 lw a3,0xc(v0)
    I_PCPYUD(c, 3, 1, 0);  // 002d5df4 pcpyud v1,at,zero
    I_LW(c, 8, 3, 12);  // 002d5df8 lw t0,0xc(v1)
    I_DSRL32(c, 4, 5, 16);  // 002d5dfc dsrl32 a0,a1,0x10
    I_LW(c, 5, 15, 4);  // 002d5e00 lw a1,0x4(t7)
    I_AND(c, 6, 6, 7);  // 002d5e04 and a2,a2,a3
    I_AND(c, 6, 6, 8);  // 002d5e08 and a2,a2,t0
    I_ADDI(c, 15, 15, 4);  // 002d5e0c addi t7,t7,0x4
    br = B_GTZ(c, 6);  // 002d5e10 bgtz a2,0x002d5dd8 /002d5e14 pextlb a1,t3,a1
    I_PEXTLB(c, 5, 11, 5);
    if (br) { goto L_002d5dd8; }
    I_LQC2(c, 1, 1, 0);  // 002d5e18 lqc2 vf1,0x0(at)
    I_ANDI(c, 6, 19, 0x80u);  // 002d5e1c andi a2,s3,0x80
    I_LQC2(c, 2, 2, 0);  // 002d5e20 lqc2 vf2,0x0(v0)
    I_AND(c, 6, 6, 4);  // 002d5e24 and a2,a2,a0
    br = B_GTZ(c, 6);  // 002d5e28 bgtz a2,0x002d5dd8 /002d5e2c lqc2 vf3,0x0(v1)
    I_LQC2(c, 3, 3, 0);
    if (br) { goto L_002d5dd8; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d5e30 vsub.xyz vf2,vf2,vf1
    I_ANDI(c, 6, 19, 0x20u);  // 002d5e34 andi a2,s3,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[3], r_); }  // 002d5e38 vsub.xyz vf3,vf3,vf1
    I_SLTI(c, 6, 6, 1);  // 002d5e3c slti a2,a2,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d5e40 vsub.xyz vf5,vf22,vf1
    I_SRL(c, 7, 19, 8);  // 002d5e44 srl a3,s3,0x8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }  // 002d5e48 vsub.xyz vf4,vf22,vf1
    I_XOR(c, 7, 7, 4);  // 002d5e4c xor a3,a3,a0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d5e50 vopmula.xyz ACC,vf3,vf2
    I_ANDI(c, 7, 7, 0x1fu);  // 002d5e54 andi a3,a3,0x1f
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[6], r_); }  // 002d5e58 vopmsub.xyz vf6,vf2,vf3
    I_OR(c, 6, 6, 7);  // 002d5e5c or a2,a2,a3
    br = B_EQ(c, 6, 0);  // 002d5e60 beq a2,zero,0x002d5dd8 /002d5e64 vadd.z vf5,vf5,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[30])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[5], r_); }
    if (br) { goto L_002d5dd8; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d5e68 vmul.xyz vf8,vf4,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d5e6c vmul.xyz vf9,vf5,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vmul(a_, b_)); st4m<4>(s.vf[10], r_); }  // 002d5e70 vmul.z vf10,vf30,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = (s.vf[6].u[2] & 0x7fffffffu); s.vf[13].u[2] = r2; }  // 002d5e74 vabs.z vf13,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d5e78 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[8], r_); }  // 002d5e7c vmaddz.x vf8,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d5e80 vadday.x ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[9], r_); }  // 002d5e84 vmaddz.x vf9,vf21,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[13].u[1]) << 32) | s.vf[13].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[13].u[3]) << 32) | s.vf[13].u[2]; }  // 002d5e88 qmfc2 t1,vf13
    ;  // 002d5e8c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[11], r_); }  // 002d5e90 vsub.z vf11,vf4,vf2
    I_LUI(c, 8, 0x3f80u);  // 002d5e94 lui t0,0x3f80
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[12], r_); }  // 002d5e98 vsub.z vf12,vf4,vf3
    I_ANDI(c, 6, 19, 0x10u);  // 002d5e9c andi a2,s3,0x10
    br = B_GTZ(c, 6);  // 002d5ea0 bgtz a2,0x002d5ec0 /002d5ea4 prot3w t1,t1
    I_PROT3W(c, 9, 0, 9);
    if (br) { goto L_002d5ec0; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d5ea8 qmfc2 a2,vf8
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }  // 002d5eac qmfc2 a3,vf9
    I_AND(c, 6, 6, 7);  // 002d5eb0 and a2,a2,a3
    I_DSLL32(c, 6, 6, 0);  // 002d5eb4 dsll32 a2,a2,0x0
    br = B_LTZ(c, 6);  // 002d5eb8 bltz a2,0x002d5dd8 /002d5ebc nop
    ;
    if (br) { goto L_002d5dd8; }
L_002d5ec0:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[13], r_); }  // 002d5ec0 vsub.z vf13,vf5,vf2
    I_DSRL32(c, 9, 9, 0);  // 002d5ec4 dsrl32 t1,t1,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[14], r_); }  // 002d5ec8 vsub.z vf14,vf5,vf3
    I_SUB(c, 9, 9, 8);  // 002d5ecc sub t1,t1,t0
    br = B_LTZ(c, 9);  // 002d5ed0 bltz t1,0x002d6010 /002d5ed4 vmove.z vf7,vf0
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[7].u[2] = f[2]; }
    if (br) { goto L_002d6010; }
    ;  // 002d5ed8 nop 
    ;  // 002d5edc nop 
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[8].u[0], s.vf[10].u[2]); }  // 002d5ee0 vdiv Q,vf8x,vf10z
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }  // 002d5ee4 qmfc2 a3,vf4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[11].u[1]) << 32) | s.vf[11].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[11].u[3]) << 32) | s.vf[11].u[2]; }  // 002d5ee8 qmfc2 t0,vf11
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[12].u[1]) << 32) | s.vf[12].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[12].u[3]) << 32) | s.vf[12].u[2]; }  // 002d5eec qmfc2 t1,vf12
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[5].u[1]) << 32) | s.vf[5].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[5].u[3]) << 32) | s.vf[5].u[2]; }  // 002d5ef0 qmfc2 at,vf5
    I_POR(c, 7, 7, 8);  // 002d5ef4 por a3,a3,t0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[13].u[1]) << 32) | s.vf[13].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[13].u[3]) << 32) | s.vf[13].u[2]; }  // 002d5ef8 qmfc2 v0,vf13
    I_POR(c, 7, 7, 9);  // 002d5efc por a3,a3,t1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[14].u[1]) << 32) | s.vf[14].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[14].u[3]) << 32) | s.vf[14].u[2]; }  // 002d5f00 qmfc2 v1,vf14
    I_PROT3W(c, 7, 0, 7);  // 002d5f04 prot3w a3,a3
    br = B_GEZ(c, 7);  // 002d5f08 bgez a3,0x002d6070 /002d5f0c pand a3,at,v0
    I_PAND(c, 7, 1, 2);
    if (br) { goto L_002d6070; }
    (void)rc::vu0_xfer(false);  // 002d5f10 qmtc2 zero,vf0
    I_PAND(c, 7, 7, 3);  // 002d5f14 pand a3,a3,v1
    (void)rc::vu0_xfer(false);  // 002d5f18 qmtc2 zero,vf0
    I_PROT3W(c, 7, 0, 7);  // 002d5f1c prot3w a3,a3
    br = B_LTZ(c, 7);  // 002d5f20 bltz a3,0x002d6050 /002d5f24 nop
    ;
    if (br) { goto L_002d6050; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vmul(a_, b_)); st4m<4>(s.vf[7], r_); }  // 002d5f28 vmulq.z vf7,vf30,Q
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[4].u[0], s.vf[4].u[1], s.vf[4].u[2], s.vf[4].u[3]}; s.vf[5].u[0] = f[0]; s.vf[5].u[1] = f[1]; }  // 002d5f2c vmove.xy vf5,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[5], r_); }  // 002d5f30 vsub.z vf5,vf4,vf7
    ;  // 002d5f34 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d5f38 vsub.xyz vf9,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d5f3c vsub.xyz vf10,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[5]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d5f40 vopmula.xyz ACC,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[5]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[7], r_); }  // 002d5f44 vopmsub.xyz vf7,vf2,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[5]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d5f48 vopmula.xyz ACC,vf3,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[5]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[8], r_); }  // 002d5f4c vopmsub.xyz vf8,vf5,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[10]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[9]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d5f50 vopmula.xyz ACC,vf10,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[9]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[10]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[9], r_); }  // 002d5f54 vopmsub.xyz vf9,vf9,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d5f58 vmul.xyz vf7,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d5f5c vmul.xyz vf8,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d5f60 vmul.xyz vf9,vf9,vf6
    ;  // 002d5f64 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d5f68 vaddax.y ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[7], r_); }  // 002d5f6c vmaddz.y vf7,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d5f70 vaddax.y ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[8], r_); }  // 002d5f74 vmaddz.y vf8,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d5f78 vaddax.y ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[9], r_); }  // 002d5f7c vmaddz.y vf9,vf21,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d5f80 qmfc2 a3,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d5f84 qmfc2 t0,vf8
    br = B_LTZ(c, 7);  // 002d5f88 bltz a3,0x002d5fc8 /002d5f8c qmfc2 t1,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }
    if (br) { goto L_002d5fc8; }
    br = B_LTZ(c, 8);  // 002d5f90 bltz t0,0x002d5fb8 /002d5f94 nop
    ;
    if (br) { goto L_002d5fb8; }
    br = B_LTZ(c, 9);  // 002d5f98 bltz t1,0x002d5fa8 /002d5f9c nop
    ;
    if (br) { goto L_002d5fa8; }
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[5].u[0], s.vf[5].u[1], s.vf[5].u[2], s.vf[5].u[3]}; s.vf[7].u[0] = f[0]; s.vf[7].u[1] = f[1]; s.vf[7].u[2] = f[2]; }  // 002d5fa0 j 0x002d6010 /002d5fa4 vmove.xyz vf7,vf5
    goto L_002d6010;
L_002d5fa8:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d5fa8 vadd.xyz vf7,vf2,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d5fac vadd.xyz vf8,vf3,vf0
    ;  // 002d5fb0 j 0x002d5fd0 /002d5fb4 nop
    goto L_002d5fd0;
L_002d5fb8:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d5fb8 vadd.xyz vf7,vf3,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d5fbc vadd.xyz vf8,vf0,vf0
    ;  // 002d5fc0 j 0x002d5fd0 /002d5fc4 nop
    goto L_002d5fd0;
L_002d5fc8:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d5fc8 vadd.xyz vf7,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d5fcc vadd.xyz vf8,vf2,vf0
L_002d5fd0:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d5fd0 vsub.xyz vf9,vf5,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d5fd4 vsub.xyz vf8,vf8,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d5fd8 vmul.xyz vf10,vf9,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[11], r_); }  // 002d5fdc vmul.xyz vf11,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d5fe0 vadday.x ACC,vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[10], r_); }  // 002d5fe4 vmaddz.x vf10,vf21,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d5fe8 vadday.x ACC,vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[11], r_); }  // 002d5fec vmaddz.x vf11,vf21,vf11
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[10].u[0], s.vf[11].u[0]); }  // 002d5ff0 vdiv Q,vf10x,vf11x
    rc::vu0_sync();  // 002d5ff4 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[10], r_); }  // 002d5ff8 vaddq.x vf10,vf0,Q
    ;  // 002d5ffc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[10].u[0], s.vf[0].u[0]); s.vf[10].u[0] = r0; }  // 002d6000 vmax.x vf10,vf10,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[10].u[0], s.vf[21].u[0]); s.vf[10].u[0] = r0; }  // 002d6004 vmini.x vf10,vf10,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6008 vadda.xyz ACC,vf7,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[7], r_); }  // 002d600c vmaddx.xyz vf7,vf8,vf10
L_002d6010:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[4])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[13], r_); }  // 002d6010 vsub.z vf13,vf7,vf4
    ;  // 002d6014 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmin_u(s.vf[13].u[2], s.vf[30].u[2]); s.vf[13].u[2] = r2; }  // 002d6018 vmini.z vf13,vf13,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmax_u(s.vf[13].u[2], s.vf[0].u[2]); s.vf[13].u[2] = r2; }  // 002d601c vmax.z vf13,vf13,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(ld4(s.vf[4])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[13], r_); }  // 002d6020 vadd.z vf13,vf13,vf4
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[4].u[0], s.vf[4].u[1], s.vf[4].u[2], s.vf[4].u[3]}; s.vf[13].u[0] = f[0]; s.vf[13].u[1] = f[1]; }  // 002d6024 vmove.xy vf13,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6028 vmul.xyz vf8,vf13,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d602c vmul.xyz vf10,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6030 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[8], r_); }  // 002d6034 vmaddz.x vf8,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6038 vadday.x ACC,vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[10], r_); }  // 002d603c vmaddz.x vf10,vf21,vf10
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[8].u[0], s.vf[10].u[0]); }  // 002d6040 vdiv Q,vf8x,vf10x
    rc::vu0_sync();  // 002d6044 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6048 j 0x002d6090 /002d604c vmulq.xyz vf8,vf6,Q
    goto L_002d6090;
L_002d6050:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d6050 vmul.xyz vf10,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6054 vadday.x ACC,vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[10], r_); }  // 002d6058 vmaddz.x vf10,vf21,vf10
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[9].u[0], s.vf[10].u[0]); }  // 002d605c vdiv Q,vf9x,vf10x
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[5].u[0], s.vf[5].u[1], s.vf[5].u[2], s.vf[5].u[3]}; s.vf[13].u[0] = f[0]; s.vf[13].u[1] = f[1]; s.vf[13].u[2] = f[2]; }  // 002d6060 vmove.xyz vf13,vf5
    rc::vu0_sync();  // 002d6064 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6068 j 0x002d6090 /002d606c vmulq.xyz vf8,vf6,Q
    goto L_002d6090;
L_002d6070:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d6070 vmul.xyz vf10,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6074 vadday.x ACC,vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[10], r_); }  // 002d6078 vmaddz.x vf10,vf21,vf10
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[8].u[0], s.vf[10].u[0]); }  // 002d607c vdiv Q,vf8x,vf10x
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[4].u[0], s.vf[4].u[1], s.vf[4].u[2], s.vf[4].u[3]}; s.vf[13].u[0] = f[0]; s.vf[13].u[1] = f[1]; s.vf[13].u[2] = f[2]; }  // 002d6080 vmove.xyz vf13,vf4
    rc::vu0_sync();  // 002d6084 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6088 vmulq.xyz vf8,vf6,Q
    ;  // 002d608c nop 
L_002d6090:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d6090 vmul.xyz vf9,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }  // 002d6094 vsub.xyz vf4,vf13,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6098 vadday.x ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[5], r_); }  // 002d609c vmaddz.x vf5,vf21,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d60a0 vopmula.xyz ACC,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[7], r_); }  // 002d60a4 vopmsub.xyz vf7,vf2,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d60a8 vsub.xyz vf10,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[11], r_); }  // 002d60ac vsub.xyz vf11,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[12], r_); }  // 002d60b0 vsub.x vf12,vf24,vf5
    ;  // 002d60b4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d60b8 vopmula.xyz ACC,vf3,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[8], r_); }  // 002d60bc vopmsub.xyz vf8,vf4,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[11]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[10]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d60c0 vopmula.xyz ACC,vf11,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[10]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[11]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[9], r_); }  // 002d60c4 vopmsub.xyz vf9,vf10,vf11
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[12].u[1]) << 32) | s.vf[12].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[12].u[3]) << 32) | s.vf[12].u[2]; }  // 002d60c8 qmfc2 a3,vf12
    ;  // 002d60cc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d60d0 vmul.xyz vf7,vf7,vf6
    I_DSLL32(c, 7, 7, 0);  // 002d60d4 dsll32 a3,a3,0x0
    br = B_LTZ(c, 7);  // 002d60d8 bltz a3,0x002d5dd8 /002d60dc vmul.xyz vf8,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }
    if (br) { goto L_002d5dd8; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d60e0 vmul.xyz vf9,vf9,vf6
    ;  // 002d60e4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d60e8 vaddax.y ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[7], r_); }  // 002d60ec vmaddz.y vf7,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d60f0 vaddax.y ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[8], r_); }  // 002d60f4 vmaddz.y vf8,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d60f8 vaddax.y ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[9], r_); }  // 002d60fc vmaddz.y vf9,vf21,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d6100 qmfc2 a3,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d6104 qmfc2 t0,vf8
    br = B_LTZ(c, 7);  // 002d6108 bltz a3,0x002d6140 /002d610c qmfc2 t1,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }
    if (br) { goto L_002d6140; }
    br = B_LTZ(c, 8);  // 002d6110 bltz t0,0x002d6130 /002d6114 nop
    ;
    if (br) { goto L_002d6130; }
    br = B_GEZ(c, 9);  // 002d6118 bgez t1,0x002d61b0 /002d611c nop
    ;
    if (br) { goto L_002d61b0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6120 vadd.xyz vf7,vf2,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6124 vadd.xyz vf8,vf3,vf0
    ;  // 002d6128 j 0x002d6148 /002d612c nop
    goto L_002d6148;
L_002d6130:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6130 vadd.xyz vf7,vf3,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6134 vadd.xyz vf8,vf0,vf0
    ;  // 002d6138 j 0x002d6148 /002d613c nop
    goto L_002d6148;
L_002d6140:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6140 vadd.xyz vf7,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6144 vadd.xyz vf8,vf2,vf0
L_002d6148:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d6148 vsub.xyz vf9,vf4,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d614c vsub.xyz vf8,vf8,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d6150 vmul.xyz vf10,vf9,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[11], r_); }  // 002d6154 vmul.xyz vf11,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6158 vadday.x ACC,vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[10], r_); }  // 002d615c vmaddz.x vf10,vf21,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6160 vadday.x ACC,vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[11], r_); }  // 002d6164 vmaddz.x vf11,vf21,vf11
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[10].u[0], s.vf[11].u[0]); }  // 002d6168 vdiv Q,vf10x,vf11x
    rc::vu0_sync();  // 002d616c vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[10], r_); }  // 002d6170 vaddq.x vf10,vf0,Q
    ;  // 002d6174 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[10].u[0], s.vf[0].u[0]); s.vf[10].u[0] = r0; }  // 002d6178 vmax.x vf10,vf10,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[10].u[0], s.vf[21].u[0]); s.vf[10].u[0] = r0; }  // 002d617c vmini.x vf10,vf10,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6180 vadda.xyz ACC,vf7,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[4], r_); }  // 002d6184 vmaddx.xyz vf4,vf8,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[13])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d6188 vsub.xyz vf7,vf4,vf13
    ;  // 002d618c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d6190 vmul.xyz vf8,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6194 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[5], r_); }  // 002d6198 vmaddz.x vf5,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[8], r_); }  // 002d619c vsub.x vf8,vf24,vf5
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d61a0 qmfc2 t0,vf8
    I_DSLL32(c, 8, 8, 0);  // 002d61a4 dsll32 t0,t0,0x0
    br = B_LTZ(c, 8);  // 002d61a8 bltz t0,0x002d5dd8 /002d61ac nop
    ;
    if (br) { goto L_002d5dd8; }
L_002d61b0:;
    I_ADDI(c, 21, 24, 0);  // 002d61b0 addi s5,t8,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[23])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d61b4 vadd.xyz vf1,vf1,vf23
    I_ADDI(c, 22, 4, 4096);  // 002d61b8 addi s6,a0,0x1000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[24], r_); }  // 002d61bc vmulw.x vf24,vf5,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[26], r_); }  // 002d61c0 vadd.xyz vf26,vf6,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[25], r_); }  // 002d61c4 vadd.xyz vf25,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[27], r_); }  // 002d61c8 vadd.xyz vf27,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[28], r_); }  // 002d61cc vadd.xyz vf28,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[29], r_); }  // 002d61d0 j 0x002d5dd8 /002d61d4 vadd.xyz vf29,vf3,vf1
    goto L_002d5dd8;
L_002d61d8:;
    br = B_NE(c, 20, 0);  // 002d61d8 bne s4,zero,0x002d65a8 /002d61dc nop
    ;
    if (br) { goto L_002d65a8; }
    br = B_EQ(c, 10, 0);  // 002d61e0 beq t2,zero,0x002d5c00 /002d61e4 lbu v1,0x3(s7)
    I_LBU(c, 3, 23, 3);
    if (br) { goto L_002d5c00; }
    I_ADDI(c, 1, 10, 0);  // 002d61e8 addi at,t2,0x0
    I_ADDI(c, 2, 15, 0);  // 002d61ec addi v0,t7,0x0
    br = B_EQ(c, 3, 0);  // 002d61f0 beq v1,zero,0x002d5c00 /002d61f4 sll t6,v1,0x2
    I_SLL(c, 14, 3, 2);
    if (br) { goto L_002d5c00; }
L_002d61f8:;
    I_LBU(c, 4, 1, 2);  // 002d61f8 lbu a0,0x2(at)
    I_ADDI(c, 3, 3, -1);  // 002d61fc addi v1,v1,-0x1
    I_LBU(c, 5, 2, 0);  // 002d6200 lbu a1,0x0(v0)
    I_ADDI(c, 2, 2, 1);  // 002d6204 addi v0,v0,0x1
    I_SB(c, 4, 1, 1);  // 002d6208 sb a0,0x1(at)
    I_SB(c, 5, 1, 2);  // 002d620c sb a1,0x2(at)
    br = B_NE(c, 3, 0);  // 002d6210 bne v1,zero,0x002d61f8 /002d6214 addi at,at,0x4
    I_ADDI(c, 1, 1, 4);
    if (br) { goto L_002d61f8; }
    I_LW(c, 5, 10, 0);  // 002d6218 lw a1,0x0(t2)
    I_ADDI(c, 15, 10, 0);  // 002d621c addi t7,t2,0x0
    I_ADD(c, 14, 14, 15);  // 002d6220 add t6,t6,t7
    I_ADDI(c, 10, 0, 0);  // 002d6224 addi t2,zero,0x0
    I_PEXTLB(c, 5, 11, 5);  // 002d6228 j 0x002d5dd8 /002d622c pextlb a1,t3,a1
    goto L_002d5dd8;
L_002d6230:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[19].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[19].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[19].u[2], 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d6230 vftoi0.xyz vf1,vf19
    I_LW(c, 15, 28, static_cast<int32_t>(G.moby_list - t.gp));  // 002d6234 lw t7,0x356c(gp)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[20].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[20].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[20].u[2], 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d6238 vftoi0.xyz vf2,vf20
    I_ADDI(c, 21, 0, 0);  // 002d623c addi s5,zero,0x0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 002d6240 qmfc2 a0,vf1
    ;  // 002d6244 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d6248 qmfc2 a2,vf2
    I_PCPYLD(c, 15, 15, 0);  // 002d624c pcpyld t7,t7,zero
    I_SRL(c, 3, 4, 14);  // 002d6250 srl v1,a0,0xe
    I_DSRL32(c, 4, 4, 14);  // 002d6254 dsrl32 a0,a0,0xe
    I_SRL(c, 5, 6, 14);  // 002d6258 srl a1,a2,0xe
    I_DSRL32(c, 6, 6, 14);  // 002d625c dsrl32 a2,a2,0xe
    I_ADDI(c, 25, 16, 14336);  // 002d6260 addi t9,s0,0x3800
    c.set32(7, static_cast<int32_t>(hi(G.coll_grid)));  // 002d6264 lui a3,0x1e
    I_ADDIU(c, 7, 7, lo(G.coll_grid));  // 002d6268 addiu a3,a3,-0x10a0
    I_ADDI(c, 2, 4, 0);  // 002d626c addi v0,a0,0x0
L_002d6270:;
    I_ADDI(c, 1, 3, 0);  // 002d6270 addi at,v1,0x0
    ;  // 002d6274 nop 
L_002d6278:;
    I_SLL(c, 8, 1, 2);  // 002d6278 sll t0,at,0x2
    I_SLL(c, 9, 2, 8);  // 002d627c sll t1,v0,0x8
    I_ADD(c, 8, 8, 9);  // 002d6280 add t0,t0,t1
    I_ADD(c, 8, 8, 7);  // 002d6284 add t0,t0,a3
    I_LHU(c, 9, 8, 0);  // 002d6288 lhu t1,0x0(t0)
    I_ADDI(c, 10, 7, 16384);  // 002d628c addi t2,a3,0x4000
    I_LBU(c, 8, 8, 2);  // 002d6290 lbu t0,0x2(t0)
    I_SLL(c, 9, 9, 5);  // 002d6294 sll t1,t1,0x5
    I_SLL(c, 8, 8, 1);  // 002d6298 sll t0,t0,0x1
    I_ADD(c, 9, 9, 10);  // 002d629c add t1,t1,t2
    I_SW(c, 9, 25, 0);  // 002d62a0 sw t1,0x0(t9)
    I_ADD(c, 8, 8, 9);  // 002d62a4 add t0,t0,t1
    I_SW(c, 8, 25, 4);  // 002d62a8 sw t0,0x4(t9)
    I_ADDI(c, 25, 25, 8);  // 002d62ac addi t9,t9,0x8
    br = B_NE(c, 1, 5);  // 002d62b0 bne at,a1,0x002d6278 /002d62b4 addi at,at,0x1
    I_ADDI(c, 1, 1, 1);
    if (br) { goto L_002d6278; }
    br = B_NE(c, 2, 6);  // 002d62b8 bne v0,a2,0x002d6270 /002d62bc addi v0,v0,0x1
    I_ADDI(c, 2, 2, 1);
    if (br) { goto L_002d6270; }
    I_SD(c, 0, 25, 0);  // 002d62c0 sd zero,0x0(t9)
    I_ADDI(c, 25, 16, 14328);  // 002d62c4 addi t9,s0,0x37f8
L_002d62c8:;
    I_LW(c, 23, 25, 8);  // 002d62c8 lw s7,0x8(t9)
    I_ADDI(c, 25, 25, 8);  // 002d62cc addi t9,t9,0x8
    br = B_EQ(c, 23, 0);  // 002d62d0 beq s7,zero,0x002d6810 /002d62d4 nop
    ;
    if (br) { goto L_002d6810; }
L_002d62d8:;
    I_LHU(c, 24, 23, 0);  // 002d62d8 lhu t8,0x0(s7)
    I_PCPYUD(c, 2, 15, 0);  // 002d62dc pcpyud v0,t7,zero
    I_LW(c, 1, 25, 4);  // 002d62e0 lw at,0x4(t9)
    I_SLL(c, 24, 24, 8);  // 002d62e4 sll t8,t8,0x8
    br = B_EQ(c, 23, 1);  // 002d62e8 beq s7,at,0x002d62c8 /002d62ec add t8,t8,v0
    I_ADD(c, 24, 24, 2);
    if (br) { goto L_002d62c8; }
    I_LQC2(c, 1, 24, 0);  // 002d62f0 lqc2 vf1,0x0(t8)
    I_ADDI(c, 23, 23, 2);  // 002d62f4 addi s7,s7,0x2
    br = B_EQ(c, 24, 18);  // 002d62f8 beq t8,s2,0x002d62d8 /002d62fc nop
    ;
    if (br) { goto L_002d62d8; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d6300 vaddw.x vf3,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[31])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[2], r_); }  // 002d6304 vsub.xy vf2,vf1,vf31
    I_LW(c, 20, 24, 152);  // 002d6308 lw s4,0x98(t8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[4], r_); }  // 002d630c vsubx.z vf4,vf1,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[5], r_); }  // 002d6310 vaddx.z vf5,vf1,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d6314 vmul.x vf3,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[2], r_); }  // 002d6318 vmul.xy vf2,vf2,vf2
    I_ANDI(c, 5, 19, 0x4u);  // 002d631c andi a1,s3,0x4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[31])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[4], r_); }  // 002d6320 vsub.z vf4,vf4,vf31
    I_SLTI(c, 5, 5, 1);  // 002d6324 slti a1,a1,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[31])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[5], r_); }  // 002d6328 vsub.z vf5,vf5,vf31
    I_SLL(c, 5, 5, 1);  // 002d632c sll a1,a1,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6330 vsuba.x ACC,vf2,vf3
    c.set32(10, static_cast<int32_t>(hi(G.coll_out)));  // 002d6334 lui t2,0x1c
    I_ADDIU(c, 10, 10, lo(G.coll_out));  // 002d6338 addiu t2,t2,-0x700
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[2], r_); }  // 002d633c vmaddy.x vf2,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[30])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[4], r_); }  // 002d6340 vsub.z vf4,vf4,vf30
    I_LW(c, 3, 24, 160);  // 002d6344 lw v1,0xa0(t8)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d6348 qmfc2 at,vf2
    I_ADD(c, 5, 5, 20);  // 002d634c add a1,a1,s4
    br = B_EQ(c, 3, 17);  // 002d6350 beq v1,s1,0x002d62d8 /002d6354 qmfc2 v0,vf5
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[5].u[1]) << 32) | s.vf[5].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[5].u[3]) << 32) | s.vf[5].u[2]; }
    if (br) { goto L_002d62d8; }
    br = B_EQ(c, 20, 0);  // 002d6358 beq s4,zero,0x002d62d8 /002d635c dsll32 at,at,0x0
    I_DSLL32(c, 1, 1, 0);
    if (br) { goto L_002d62d8; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }  // 002d6360 qmfc2 a0,vf4
    ;  // 002d6364 nop 
    br = B_GTZ(c, 1);  // 002d6368 bgtz at,0x002d62d8 /002d636c prot3w v0,v0
    I_PROT3W(c, 2, 0, 2);
    if (br) { goto L_002d62d8; }
    br = B_LEZ(c, 2);  // 002d6370 blez v0,0x002d62d8 /002d6374 prot3w a0,a0
    I_PROT3W(c, 4, 0, 4);
    if (br) { goto L_002d62d8; }
    br = B_GEZ(c, 4);  // 002d6378 bgez a0,0x002d62d8 /002d637c andi at,s3,0x2
    I_ANDI(c, 1, 19, 0x2u);
    if (br) { goto L_002d62d8; }
    I_LHU(c, 5, 5, 0);  // 002d6380 lhu a1,0x0(a1)
    ;  // 002d6384 nop 
    I_LW(c, 2, 20, 12);  // 002d6388 lw v0,0xc(s4)
    I_SLTI(c, 1, 1, 1);  // 002d638c slti at,at,0x1
    br = B_EQ(c, 5, 0);  // 002d6390 beq a1,zero,0x002d6410 /002d6394 sw s1,0xa0(t8)
    I_SW(c, 17, 24, 160);
    if (br) { goto L_002d6410; }
    br = B_EQ(c, 1, 2);  // 002d6398 beq at,v0,0x002d62d8 /002d639c lw v1,0xac(t8)
    I_LW(c, 3, 24, 172);
    if (br) { goto L_002d62d8; }
    I_LW(c, 1, 10, 8);  // 002d63a0 lw at,0x8(t2)
    I_ADDI(c, 2, 0, 8);  // 002d63a4 addi v0,zero,0x8
    I_LW(c, 16, 10, 4);  // 002d63a8 lw s0,0x4(t2)
    ;  // 002d63ac nop 
L_002d63b0:;
    I_LW(c, 6, 1, 0);  // 002d63b0 lw a2,0x0(at)
    I_ADDI(c, 1, 1, 8);  // 002d63b4 addi at,at,0x8
    I_ADDI(c, 2, 2, -1);  // 002d63b8 addi v0,v0,-0x1
    ;  // 002d63bc nop 
    br = B_EQ(c, 6, 3);  // 002d63c0 beq a2,v1,0x002d6410 /002d63c4 nop
    ;
    if (br) { goto L_002d6410; }
    br = B_GTZ(c, 2);  // 002d63c8 bgtz v0,0x002d63b0 /002d63cc addi s0,s0,0x800
    I_ADDI(c, 16, 16, 2048);
    if (br) { goto L_002d63b0; }
    I_LW(c, 2, 10, 12);  // 002d63d0 lw v0,0xc(t2)
    I_LW(c, 6, 10, 4);  // 002d63d4 lw a2,0x4(t2)
    I_ADDI(c, 1, 2, 1);  // 002d63d8 addi at,v0,0x1
    I_LW(c, 4, 10, 8);  // 002d63dc lw a0,0x8(t2)
    I_ANDI(c, 1, 1, 0x7u);  // 002d63e0 andi at,at,0x7
    I_SW(c, 1, 10, 12);  // 002d63e4 sw at,0xc(t2)
    I_SLL(c, 1, 2, 3);  // 002d63e8 sll at,v0,0x3
    I_SLL(c, 2, 2, 11);  // 002d63ec sll v0,v0,0xb
    I_ADD(c, 4, 4, 1);  // 002d63f0 add a0,a0,at
    I_ADD(c, 6, 6, 2);  // 002d63f4 add a2,a2,v0
    I_SW(c, 3, 4, 0);  // 002d63f8 sw v1,0x0(a0)
    I_SW(c, 7, 4, 4);  // 002d63fc sw a3,0x4(a0)
    setw(c, 31, F + 0xa38u);  // 002d6400 jal 0x0030b358 /002d6404 addi a0,t8,0x0
    I_ADDI(c, 4, 24, 0);
    rc::call(c, t.f.coll_moby_test);
    I_LUI(c, 16, 0x7000u);  // 002d6408 lui s0,0x7000
    ;  // 002d640c nop 
L_002d6410:;
    I_LQC2(c, 15, 24, 16);  // 002d6410 lqc2 vf15,0x10(t8)
    I_LQC2(c, 16, 24, 192);  // 002d6414 lqc2 vf16,0xc0(t8)
    I_LQC2(c, 17, 24, 208);  // 002d6418 lqc2 vf17,0xd0(t8)
    I_LQC2(c, 18, 24, 224);  // 002d641c lqc2 vf18,0xe0(t8)
    I_LW(c, 2, 24, 44);  // 002d6420 lw v0,0x2c(t8)
    ;  // 002d6424 nop 
    I_LW(c, 15, 20, 12);  // 002d6428 lw t7,0xc(s4)
    I_LUI(c, 1, 0x4480u);  // 002d642c lui at,0x4480
    I_LW(c, 3, 24, 156);  // 002d6430 lw v1,0x9c(t8)
    ;  // 002d6434 nop 
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d6438 qmtc2 at,vf1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[13].u[0] = static_cast<uint32_t>(g.lo); s.vf[13].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[13].u[2] = static_cast<uint32_t>(g.hi); s.vf[13].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d643c qmtc2 v0,vf13
    br = B_EQ(c, 15, 0);  // 002d6440 beq t7,zero,0x002d65b0 /002d6444 vmulx.xyz vf15,vf15,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[15], r_); }
    if (br) { goto L_002d65b0; }
    br = B_LTZ(c, 3);  // 002d6448 bltz v1,0x002d65b0 /002d644c nop
    ;
    if (br) { goto L_002d65b0; }
    I_LUI(c, 13, 0x7000u);  // 002d6450 lui t5,0x7000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 002d6454 vmulx.xyz vf3,vf16,vf13
    I_ORI(c, 13, 13, 0x1fe0u);  // 002d6458 ori t5,t5,0x1fe0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 002d645c vmulx.xyz vf4,vf17,vf13
    I_LW(c, 11, 20, 4);  // 002d6460 lw t3,0x4(s4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d6464 vmulx.xyz vf5,vf18,vf13
    I_LUI(c, 12, 0x80u);  // 002d6468 lui t4,0x80
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[15])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[22], r_); }  // 002d646c vsub.xyz vf22,vf31,vf15
    I_ORI(c, 12, 12, 0x8080u);  // 002d6470 ori t4,t4,0x8080
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[15].u[0], s.vf[15].u[1], s.vf[15].u[2], s.vf[15].u[3]}; s.vf[23].u[0] = f[0]; s.vf[23].u[1] = f[1]; s.vf[23].u[2] = f[2]; }  // 002d6474 vmove.xyz vf23,vf15
    I_PEXTLB(c, 12, 12, 0);  // 002d6478 pextlb t4,t4,zero
    I_PEXTLH(c, 12, 12, 0);  // 002d647c pextlh t4,t4,zero
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[30]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[12], r_); }  // 002d6480 vaddx.xyz vf12,vf22,vf30
    I_ADDI(c, 11, 11, 16);  // 002d6484 addi t3,t3,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[30]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[11], r_); }  // 002d6488 vsubx.xyz vf11,vf22,vf30
    I_ADD(c, 14, 20, 11);  // 002d648c add t6,s4,t3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(ld4(s.vf[30])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[12], r_); }  // 002d6490 vadd.z vf12,vf12,vf30
    ;  // 002d6494 nop 
    I_LD(c, 1, 14, 0);  // 002d6498 ld at,0x0(t6)
    I_LD(c, 2, 14, 8);  // 002d649c ld v0,0x8(t6)
    I_PEXTLH(c, 1, 1, 0);  // 002d64a0 pextlh at,at,zero
    I_PEXTLH(c, 2, 2, 0);  // 002d64a4 pextlh v0,v0,zero
    I_PSRAW(c, 1, 1, 16);  // 002d64a8 psraw at,at,0x10
    I_PSRAW(c, 2, 2, 16);  // 002d64ac psraw v0,v0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d64b0 qmtc2 at,vf1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d64b4 qmtc2 v0,vf2
L_002d64b8:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d64b8 vitof0.xyz vf1,vf1
    I_LD(c, 1, 14, 16);  // 002d64bc ld at,0x10(t6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[2])) * 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d64c0 vitof0.xyz vf2,vf2
    I_LD(c, 2, 14, 24);  // 002d64c4 ld v0,0x18(t6)
    I_PEXTLH(c, 1, 1, 0);  // 002d64c8 pextlh at,at,zero
    I_PEXTLH(c, 2, 2, 0);  // 002d64cc pextlh v0,v0,zero
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d64d0 vmulax.xyz ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d64d4 vmadday.xyz ACC,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d64d8 vmaddz.xyz vf1,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d64dc vmulax.xyz ACC,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d64e0 vmadday.xyz ACC,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 002d64e4 vmaddz.xyz vf2,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[6], r_); }  // 002d64e8 vsub.xyz vf6,vf1,vf11
    I_ADDI(c, 13, 13, 32);  // 002d64ec addi t5,t5,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d64f0 vsub.xyz vf7,vf12,vf1
    I_ADDI(c, 14, 14, 16);  // 002d64f4 addi t6,t6,0x10
    I_SQC2(c, 1, 13, 0);  // 002d64f8 sqc2 vf1,0x0(t5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d64fc vsub.xyz vf8,vf2,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d6500 vsub.xyz vf9,vf12,vf2
    I_SQC2(c, 2, 13, 16);  // 002d6504 sqc2 vf2,0x10(t5)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 002d6508 qmfc2 a2,vf6
    I_PSRAW(c, 1, 1, 16);  // 002d650c psraw at,at,0x10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d6510 qmfc2 a3,vf7
    I_PSRAW(c, 2, 2, 16);  // 002d6514 psraw v0,v0,0x10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d6518 qmfc2 t0,vf8
    I_PAND(c, 6, 6, 12);  // 002d651c pand a2,a2,t4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }  // 002d6520 qmfc2 t1,vf9
    I_PAND(c, 7, 7, 12);  // 002d6524 pand a3,a3,t4
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d6528 qmtc2 at,vf1
    I_PAND(c, 8, 8, 12);  // 002d652c pand t0,t0,t4
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d6530 qmtc2 v0,vf2
    I_PAND(c, 9, 9, 12);  // 002d6534 pand t1,t1,t4
    I_PSRLW(c, 6, 6, 31);  // 002d6538 psrlw a2,a2,0x1f
    I_PSRLW(c, 7, 7, 30);  // 002d653c psrlw a3,a3,0x1e
    I_PSRLW(c, 8, 8, 31);  // 002d6540 psrlw t0,t0,0x1f
    I_PSRLW(c, 9, 9, 30);  // 002d6544 psrlw t1,t1,0x1e
    I_POR(c, 6, 6, 7);  // 002d6548 por a2,a2,a3
    I_POR(c, 8, 8, 9);  // 002d654c por t0,t0,t1
    I_PPACH(c, 6, 0, 6);  // 002d6550 ppach a2,zero,a2
    I_PPACH(c, 8, 0, 8);  // 002d6554 ppach t0,zero,t0
    I_PPACB(c, 6, 0, 6);  // 002d6558 ppacb a2,zero,a2
    I_PPACB(c, 8, 0, 8);  // 002d655c ppacb t0,zero,t0
    I_SW(c, 6, 13, 12);  // 002d6560 sw a2,0xc(t5)
    I_ADDI(c, 15, 15, -16);  // 002d6564 addi t7,t7,-0x10
    br = B_GTZ(c, 15);  // 002d6568 bgtz t7,0x002d64b8 /002d656c sw t0,0x1c(t5)
    I_SW(c, 8, 13, 28);
    if (br) { goto L_002d64b8; }
    I_LW(c, 1, 20, 12);  // 002d6570 lw at,0xc(s4)
    I_LUI(c, 13, 0x7000u);  // 002d6574 lui t5,0x7000
    I_LW(c, 14, 20, 8);  // 002d6578 lw t6,0x8(s4)
    I_ADD(c, 15, 20, 11);  // 002d657c add t7,s4,t3
    I_ADD(c, 15, 15, 1);  // 002d6580 add t7,t7,at
    I_LUI(c, 11, 0x2u);  // 002d6584 lui t3,0x2
    I_LW(c, 5, 15, 0);  // 002d6588 lw a1,0x0(t7)
    I_ADD(c, 14, 14, 15);  // 002d658c add t6,t6,t7
    I_ORI(c, 11, 11, 0x202u);  // 002d6590 ori t3,t3,0x202
    I_ORI(c, 12, 0, 0x700u);  // 002d6594 ori t4,zero,0x700
    I_PCPYH(c, 12, 0, 12);  // 002d6598 pcpyh t4,t4
    I_PEXTLB(c, 5, 11, 5);  // 002d659c pextlb a1,t3,a1
    I_ORI(c, 13, 13, 0x2000u);  // 002d65a0 j 0x002d5dd8 /002d65a4 ori t5,t5,0x2000
    goto L_002d5dd8;
L_002d65a8:;
    I_LW(c, 2, 24, 44);  // 002d65a8 lw v0,0x2c(t8)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[13].u[0] = static_cast<uint32_t>(g.lo); s.vf[13].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[13].u[2] = static_cast<uint32_t>(g.hi); s.vf[13].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d65ac qmtc2 v0,vf13
L_002d65b0:;
    I_LW(c, 1, 20, 4);  // 002d65b0 lw at,0x4(s4)
    I_ANDI(c, 2, 19, 0x2u);  // 002d65b4 andi v0,s3,0x2
    br = B_GTZ(c, 2);  // 002d65b8 bgtz v0,0x002d62d8 /002d65bc addi t7,s4,0x10
    I_ADDI(c, 15, 20, 16);
    if (br) { goto L_002d62d8; }
    br = B_EQ(c, 1, 0);  // 002d65c0 beq at,zero,0x002d62d8 /002d65c4 andi t5,s3,0x4
    I_ANDI(c, 13, 19, 0x4u);
    if (br) { goto L_002d62d8; }
    I_ADDI(c, 14, 0, 0);  // 002d65c8 addi t6,zero,0x0
    I_SLTI(c, 13, 13, 1);  // 002d65cc slti t5,t5,0x1
    I_LW(c, 12, 24, 156);  // 002d65d0 lw t4,0x9c(t8)
    I_ADDI(c, 13, 13, 1);  // 002d65d4 addi t5,t5,0x1
L_002d65d8:;
    br = B_LTZ(c, 14);  // 002d65d8 bltz t6,0x002d62d8 /002d65dc andi at,t4,0x1
    I_ANDI(c, 1, 12, 0x1u);
    if (br) { goto L_002d62d8; }
    I_SRL(c, 12, 12, 1);  // 002d65e0 srl t4,t4,0x1
    I_LH(c, 14, 15, 2);  // 002d65e4 lh t6,0x2(t7)
    I_LB(c, 2, 15, 0);  // 002d65e8 lb v0,0x0(t7)
    I_ADDI(c, 15, 15, 32);  // 002d65ec addi t7,t7,0x20
    br = B_GTZ(c, 1);  // 002d65f0 bgtz at,0x002d65d8 /002d65f4 and at,t5,t6
    I_AND(c, 1, 13, 14);
    if (br) { goto L_002d65d8; }
    br = B_EQ(c, 1, 0);  // 002d65f8 beq at,zero,0x002d65d8 /002d65fc addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d65d8; }
    br = B_EQ(c, 2, 0);  // 002d6600 beq v0,zero,0x002d6740 /002d6604 addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d6740; }
    br = B_EQ(c, 2, 0);  // 002d6608 beq v0,zero,0x002d6708 /002d660c addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d6708; }
    br = B_EQ(c, 2, 0);  // 002d6610 beq v0,zero,0x002d66d8 /002d6614 addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d66d8; }
    I_LH(c, 1, 15, -28);  // 002d6618 lh at,-0x1c(t7)
    I_LH(c, 2, 15, -26);  // 002d661c lh v0,-0x1a(t7)
    I_SLL(c, 1, 1, 4);  // 002d6620 sll at,at,0x4
    I_SLL(c, 2, 2, 4);  // 002d6624 sll v0,v0,0x4
    I_ADD(c, 1, 16, 1);  // 002d6628 add at,s0,at
    I_ADD(c, 2, 16, 2);  // 002d662c add v0,s0,v0
    I_LQC2(c, 1, 1, 0);  // 002d6630 lqc2 vf1,0x0(at)
    I_LQC2(c, 2, 2, 0);  // 002d6634 lqc2 vf2,0x0(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d6638 vmulx.xyz vf1,vf1,vf13
    I_LQC2(c, 3, 15, -32);  // 002d663c lqc2 vf3,-0x20(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6640 vmulx.xyz vf2,vf2,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[3], r_); }  // 002d6644 vmulx.w vf3,vf3,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6648 vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d664c vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6650 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d6654 vmaddx.xyz vf1,vf15,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6658 vmulax.xyz ACC,vf16,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d665c vmadday.xyz ACC,vf17,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6660 vmaddaz.xyz ACC,vf18,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 002d6664 vmaddx.xyz vf2,vf15,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6668 vsub.xyz vf2,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }  // 002d666c vsub.xyz vf4,vf31,vf1
L_002d6670:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[6], r_); }  // 002d6670 vmul.xy vf6,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[7], r_); }  // 002d6674 vmul.xy vf7,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[6], r_); }  // 002d6678 vaddy.x vf6,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[7], r_); }  // 002d667c vaddy.x vf7,vf7,vf7
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[6].u[0], s.vf[7].u[0]); }  // 002d6680 vdiv Q,vf6x,vf7x
    ;  // 002d6684 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = (s.vf[7].u[0] & 0x7fffffffu); s.vf[7].u[0] = r0; }  // 002d6688 vabs.x vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[7], r_); }  // 002d668c vsub.x vf7,vf21,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d6690 qmfc2 a3,vf7
    I_DSLL32(c, 7, 7, 0);  // 002d6694 dsll32 a3,a3,0x0
    br = B_GEZ(c, 7);  // 002d6698 bgez a3,0x002d66c0 /002d669c nop
    ;
    if (br) { goto L_002d66c0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[6], r_); }  // 002d66a0 vaddq.x vf6,vf0,Q
    ;  // 002d66a4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[6].u[0], s.vf[0].u[0]); s.vf[6].u[0] = r0; }  // 002d66a8 vmax.x vf6,vf6,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[6].u[0], s.vf[21].u[0]); s.vf[6].u[0] = r0; }  // 002d66ac vmini.x vf6,vf6,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.acc, r_); }  // 002d66b0 vadda.xyz ACC,vf1,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d66b4 vmaddx.xyz vf1,vf2,vf6
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[3].u[0], s.vf[3].u[1], s.vf[3].u[2], s.vf[3].u[3]}; s.vf[1].u[3] = f[3]; }  // 002d66b8 j 0x002d6758 /002d66bc vmove.w vf1,vf3
    goto L_002d6758;
L_002d66c0:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d66c0 vadd.xyz vf2,vf2,vf1
    ;  // 002d66c4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmax_u(s.vf[1].u[2], s.vf[31].u[2]); s.vf[1].u[2] = r2; }  // 002d66c8 vmax.z vf1,vf1,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmin_u(s.vf[2].u[2], s.vf[1].u[2]); s.vf[1].u[2] = r2; }  // 002d66cc vmini.z vf1,vf2,vf1
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[3].u[0], s.vf[3].u[1], s.vf[3].u[2], s.vf[3].u[3]}; s.vf[1].u[3] = f[3]; }  // 002d66d0 j 0x002d6758 /002d66d4 vmove.w vf1,vf3
    goto L_002d6758;
L_002d66d8:;
    I_LQC2(c, 1, 15, -16);  // 002d66d8 lqc2 vf1,-0x10(t7)
    I_LQC2(c, 2, 15, -32);  // 002d66dc lqc2 vf2,-0x20(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 002d66e0 vmulx.xyzw vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vmul(a_, b_)); st4m<2>(s.vf[2], r_); }  // 002d66e4 vmulx.y vf2,vf2,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d66e8 vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d66ec vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d66f0 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d66f4 vmaddw.xyz vf1,vf15,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d66f8 vmuly.xyz vf2,vf18,vf2
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[3].u[3] = f[3]; }  // 002d66fc vmove.w vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }  // 002d6700 j 0x002d6670 /002d6704 vsub.xyz vf4,vf31,vf1
    goto L_002d6670;
L_002d6708:;
    I_LW(c, 1, 15, -28);  // 002d6708 lw at,-0x1c(t7)
    I_LQC2(c, 2, 15, -32);  // 002d670c lqc2 vf2,-0x20(t7)
    I_LQC2(c, 3, 15, -16);  // 002d6710 lqc2 vf3,-0x10(t7)
    I_SLL(c, 1, 1, 4);  // 002d6714 sll at,at,0x4
    I_ADD(c, 1, 1, 16);  // 002d6718 add at,at,s0
    I_LQC2(c, 1, 1, 0);  // 002d671c lqc2 vf1,0x0(at)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[2].u[0], s.vf[2].u[1], s.vf[2].u[2], s.vf[2].u[3]}; s.vf[1].u[3] = f[3]; }  // 002d6720 vmove.w vf1,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d6724 vadd.xyz vf1,vf1,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 002d6728 vmulx.xyzw vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d672c vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6730 vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6734 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d6738 j 0x002d6758 /002d673c vmaddx.xyz vf1,vf15,vf21
    goto L_002d6758;
L_002d6740:;
    I_LQC2(c, 1, 15, -16);  // 002d6740 lqc2 vf1,-0x10(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 002d6744 vmulx.xyzw vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d6748 vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d674c vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 002d6750 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 002d6754 vmaddx.xyz vf1,vf15,vf21
L_002d6758:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[31])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[4], r_); }  // 002d6758 vsub.z vf4,vf1,vf31
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[31].u[0], s.vf[31].u[1], s.vf[31].u[2], s.vf[31].u[3]}; s.vf[6].u[0] = f[0]; s.vf[6].u[1] = f[1]; }  // 002d675c vmove.xy vf6,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d6760 vaddw.x vf3,vf30,vf1
    ;  // 002d6764 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmin_u(s.vf[4].u[2], s.vf[30].u[2]); s.vf[4].u[2] = r2; }  // 002d6768 vmini.z vf4,vf4,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmax_u(s.vf[4].u[2], s.vf[0].u[2]); s.vf[4].u[2] = r2; }  // 002d676c vmax.z vf4,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[4])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[6], r_); }  // 002d6770 vadd.z vf6,vf31,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6774 vsub.xyz vf2,vf1,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d6778 vmul.x vf3,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d677c vmul.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d6780 vadday.x ACC,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[2], r_); }  // 002d6784 vmaddz.x vf2,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[5], r_); }  // 002d6788 vsub.x vf5,vf3,vf2
    { VUState& s = rc::vu0_sync(); vun::vsqrt(s, s.vf[2].u[0]); }  // 002d678c vsqrt Q,vf2x
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[5].u[1]) << 32) | s.vf[5].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[5].u[3]) << 32) | s.vf[5].u[2]; }  // 002d6790 qmfc2 at,vf5
    I_DSLL32(c, 1, 1, 0);  // 002d6794 dsll32 at,at,0x0
    br = B_LTZ(c, 1);  // 002d6798 bltz at,0x002d65d8 /002d679c nop
    ;
    if (br) { goto L_002d65d8; }
    rc::vu0_sync();  // 002d67a0 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[2], r_); }  // 002d67a4 vaddq.x vf2,vf0,Q
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[0].u[3], s.vf[2].u[0]); }  // 002d67a8 vdiv Q,vf0w,vf2x
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[2], r_); }  // 002d67ac vmul.x vf2,vf2,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[2].u[0], s.vf[1].u[3]); s.vf[3].u[0] = r0; }  // 002d67b0 vminiw.x vf3,vf2,vf1
    rc::vu0_sync();  // 002d67b4 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[2], r_); }  // 002d67b8 vaddq.x vf2,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d67bc vsub.xyz vf5,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d67c0 vmulx.xyz vf5,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d67c4 vmulx.xyz vf5,vf5,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d67c8 vadd.xyz vf1,vf1,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d67cc vsub.xyz vf2,vf1,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d67d0 vmul.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d67d4 vadday.x ACC,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[2], r_); }  // 002d67d8 vmaddz.x vf2,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d67dc vsub.x vf3,vf24,vf2
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 002d67e0 qmfc2 at,vf3
    I_DSLL32(c, 1, 1, 0);  // 002d67e4 dsll32 at,at,0x0
    br = B_LTZ(c, 1);  // 002d67e8 bltz at,0x002d65d8 /002d67ec nop
    ;
    if (br) { goto L_002d65d8; }
    I_ADDI(c, 21, 24, 0);  // 002d67f0 addi s5,t8,0x0
    I_ADDI(c, 22, 15, -32);  // 002d67f4 addi s6,t7,-0x20
    I_SUB(c, 22, 0, 22);  // 002d67f8 sub s6,zero,s6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[24], r_); }  // 002d67fc vmul.x vf24,vf2,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[25], r_); }  // 002d6800 vadd.xyz vf25,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[26], r_); }  // 002d6804 vadd.xyz vf26,vf0,vf5
    ;  // 002d6808 j 0x002d65d8 /002d680c nop
    goto L_002d65d8;
L_002d6810:;
    br = B_EQ(c, 22, 0);  // 002d6810 beq s6,zero,0x002d6890 /002d6814 addi v0,zero,0x0
    I_ADDI(c, 2, 0, 0);
    if (br) { goto L_002d6890; }
    ;  // 002d6818 nop 
    ;  // 002d681c nop 
    { VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[30].u[0], s.vf[24].u[0]); }  // 002d6820 vrsqrt Q,vf30,vf24
    I_ADDI(c, 2, 0, 1);  // 002d6824 addi v0,zero,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[25])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6828 vsub.xyz vf2,vf31,vf25
    I_LUI(c, 1, 0x3a80u);  // 002d682c lui at,0x3a80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d6830 qmtc2 at,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(ld4(s.vf[31])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[1], r_); }  // 002d6834 vsub.xyz vf1,vf25,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[25], r_); }  // 002d6838 vmulx.xyz vf25,vf25,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[27], r_); }  // 002d683c vmulx.xyz vf27,vf27,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[28], r_); }  // 002d6840 vmulx.xyz vf28,vf28,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[29], r_); }  // 002d6844 vmulx.xyz vf29,vf29,vf3
    c.set32(1, static_cast<int32_t>(hi(G.coll_out)));  // 002d6848 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.coll_out));  // 002d684c addiu at,at,-0x700
    I_SQC2(c, 25, 1, 32);  // 002d6850 sqc2 vf25,0x20(at)
    I_SQC2(c, 26, 1, 64);  // 002d6854 sqc2 vf26,0x40(at)
    I_SQC2(c, 27, 1, 80);  // 002d6858 sqc2 vf27,0x50(at)
    I_SQC2(c, 28, 1, 96);  // 002d685c sqc2 vf28,0x60(at)
    I_SQC2(c, 29, 1, 112);  // 002d6860 sqc2 vf29,0x70(at)
    ;  // 002d6864 nop 
    I_SW(c, 21, 1, 24);  // 002d6868 sw s5,0x18(at)
    I_SW(c, 22, 1, 28);  // 002d686c sw s6,0x1c(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmin_u(s.vf[1].u[2], s.vf[30].u[2]); s.vf[1].u[2] = r2; }  // 002d6870 vmini.z vf1,vf1,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmax_u(s.vf[1].u[2], s.vf[0].u[2]); s.vf[1].u[2] = r2; }  // 002d6874 vmax.z vf1,vf1,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[2], r_); }  // 002d6878 vadd.z vf2,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d687c vmulq.xyz vf2,vf2,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[2], r_); }  // 002d6880 vsub.z vf2,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6884 vmulx.xyz vf2,vf2,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[25])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d6888 vadd.xyz vf2,vf2,vf25
    I_SQC2(c, 2, 1, 48);  // 002d688c sqc2 vf2,0x30(at)
L_002d6890:;
    I_PCPYUD(c, 31, 31, 0);  // 002d6890 pcpyud ra,ra,zero
    I_PCPYUD(c, 23, 23, 0);  // 002d6894 pcpyud s7,s7,zero
    I_PCPYUD(c, 22, 22, 0);  // 002d6898 pcpyud s6,s6,zero
    I_PCPYUD(c, 21, 21, 0);  // 002d689c pcpyud s5,s5,zero
    I_PCPYUD(c, 20, 20, 0);  // 002d68a0 pcpyud s4,s4,zero
    I_PCPYUD(c, 19, 19, 0);  // 002d68a4 pcpyud s3,s3,zero
    I_PCPYUD(c, 18, 18, 0);  // 002d68a8 pcpyud s2,s2,zero
    I_PCPYUD(c, 17, 17, 0);  // 002d68ac pcpyud s1,s1,zero
    I_PCPYUD(c, 16, 16, 0);  // 002d68b0 jr ra /002d68b4 pcpyud s0,s0,zero
    return;
    // (not reached: the last block jumps back or returns)
}

// rac1's 0x1f3170: a sphere (a0, f12) against the collision mesh coll_mesh in 1/64 units: the chunks its bounding
// spheres select, their vertices' outcodes, each front-facing triangle's closest point inside the radius shrinking it.
// orig: L1:0x002d71e0
void sphere_mesh_collide(Ctx& c) {
    const ImageTable& t = image_row("sphere_mesh_collide");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_LW(c, 24, 28, static_cast<int32_t>(G.coll_mesh - t.gp));  // 002d71e0 lw t8,0x3190(gp)
    I_PCPYLD(c, 23, 23, 0);  // 002d71e4 pcpyld s7,s7,zero
    I_MFC1(c, 1, 12);  // 002d71e8 mfc1 at,f12
    I_PCPYLD(c, 22, 22, 0);  // 002d71ec pcpyld s6,s6,zero
    I_LQC2(c, 31, 4, 0);  // 002d71f0 lqc2 vf31,0x0(a0)
    I_PCPYLD(c, 16, 16, 0);  // 002d71f4 pcpyld s0,s0,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[30].u[0] = static_cast<uint32_t>(g.lo); s.vf[30].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[30].u[2] = static_cast<uint32_t>(g.hi); s.vf[30].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d71f8 qmtc2 at,vf30
    I_LUI(c, 16, 0x7000u);  // 002d71fc lui s0,0x7000
    br = B_EQ(c, 24, 0);  // 002d7200 beq t8,zero,0x002d7640 /002d7204 addi v0,zero,0x0
    I_ADDI(c, 2, 0, 0);
    if (br) { goto L_002d7640; }
    I_LW(c, 25, 24, 0);  // 002d7208 lw t9,0x0(t8)
    I_ADDI(c, 24, 24, 16);  // 002d720c addi t8,t8,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[21], r_); }  // 002d7210 vaddw.xyz vf21,vf0,vf0
    I_LUI(c, 1, 0x4280u);  // 002d7214 lui at,0x4280
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d7218 qmtc2 at,vf1
    I_LUI(c, 1, 0x3f7fu);  // 002d721c lui at,0x3f7f
    I_ADDI(c, 22, 0, 0);  // 002d7220 addi s6,zero,0x0
    I_ORI(c, 1, 1, 0xdf3bu);  // 002d7224 ori at,at,0xdf3b
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d7228 qmtc2 at,vf2
    ;  // 002d722c nop 
    I_LD(c, 2, 24, 0);  // 002d7230 ld v0,0x0(t8)
    I_ADDI(c, 1, 16, 0);  // 002d7234 addi at,s0,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[30], r_); }  // 002d7238 vmulx.x vf30,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[31], r_); }  // 002d723c vmulx.xyz vf31,vf31,vf1
    I_PEXTLH(c, 2, 0, 2);  // 002d7240 pextlh v0,zero,v0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d7244 qmtc2 v0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[30]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[19], r_); }  // 002d7248 vsubx.xyz vf19,vf31,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[30]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[20], r_); }  // 002d724c vaddx.xyz vf20,vf31,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * 1.0f); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 002d7250 vitof0.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[21], r_); }  // 002d7254 vmulx.w vf21,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(ld4(s.vf[30])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[24], r_); }  // 002d7258 vmul.x vf24,vf30,vf30
    ;  // 002d725c nop 
L_002d7260:;
    br = B_LEZ(c, 25);  // 002d7260 blez t9,0x002d72c0 /002d7264 vaddw.x vf3,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[3], r_); }
    if (br) { goto L_002d72c0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[31])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d7268 vsub.xyz vf2,vf1,vf31
    I_LD(c, 2, 24, 16);  // 002d726c ld v0,0x10(t8)
    I_ADDI(c, 24, 24, 16);  // 002d7270 addi t8,t8,0x10
    I_ADDI(c, 25, 25, -1);  // 002d7274 addi t9,t9,-0x1
    I_PEXTLH(c, 2, 0, 2);  // 002d7278 pextlh v0,zero,v0
    (void)rc::vu0_xfer(false);  // 002d727c qmtc2 zero,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[3], r_); }  // 002d7280 vmul.x vf3,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d7284 vmul.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d7288 qmtc2 v0,vf1
    ;  // 002d728c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.acc, r_); }  // 002d7290 vsubax.y ACC,vf2,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 002d7294 vmaddax.y ACC,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[2], r_); }  // 002d7298 vmaddz.y vf2,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * 1.0f); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 002d729c vitof0.xyzw vf1,vf1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d72a0 qmfc2 v0,vf2
    ;  // 002d72a4 nop 
    br = B_GTZ(c, 2);  // 002d72a8 bgtz v0,0x002d7260 /002d72ac addi v0,t8,-0x10
    I_ADDI(c, 2, 24, -16);
    if (br) { goto L_002d7260; }
    I_SW(c, 2, 1, 0);  // 002d72b0 sw v0,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 002d72b4 addi at,at,0x4
    ;  // 002d72b8 j 0x002d7260 /002d72bc nop
    goto L_002d7260;
L_002d72c0:;
    I_ANDI(c, 25, 1, 0xfffu);  // 002d72c0 andi t9,at,0xfff
    I_ADDI(c, 24, 16, 0);  // 002d72c4 addi t8,s0,0x0
    I_ADD(c, 25, 25, 24);  // 002d72c8 add t9,t9,t8
    ;  // 002d72cc nop 
L_002d72d0:;
    br = B_EQ(c, 24, 25);  // 002d72d0 beq t8,t9,0x002d75d0 /002d72d4 lw s7,0x0(t8)
    I_LW(c, 23, 24, 0);
    if (br) { goto L_002d75d0; }
    I_ADDI(c, 24, 24, 4);  // 002d72d8 addi t8,t8,0x4
    I_LUI(c, 8, 0x1u);  // 002d72dc lui t0,0x1
    I_ORI(c, 8, 8, 0x101u);  // 002d72e0 ori t0,t0,0x101
    ;  // 002d72e4 nop 
    I_LW(c, 14, 23, 12);  // 002d72e8 lw t6,0xc(s7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[19].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[19].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[19].u[2], 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d72ec vftoi0.xyz vf1,vf19
    I_LHU(c, 15, 23, 10);  // 002d72f0 lhu t7,0xa(s7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[20].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[20].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[20].u[2], 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d72f4 vftoi0.xyz vf2,vf20
    { const VUState& s = rc::vu0_xfer(false); c.gpr[11].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[11].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 002d72f8 qmfc2 t3,vf1
    I_PEXTLB(c, 8, 0, 8);  // 002d72fc pextlb t0,zero,t0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[12].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[12].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d7300 qmfc2 t4,vf2
    I_PEXTLH(c, 8, 0, 8);  // 002d7304 pextlh t0,zero,t0
    I_PPACH(c, 11, 0, 11);  // 002d7308 ppach t3,zero,t3
    I_PPACH(c, 12, 0, 12);  // 002d730c ppach t4,zero,t4
    I_PSLLW(c, 9, 8, 11);  // 002d7310 psllw t1,t0,0xb
    I_PSLLW(c, 10, 8, 15);  // 002d7314 psllw t2,t0,0xf
    I_PPACH(c, 10, 0, 10);  // 002d7318 ppach t2,zero,t2
    I_ADDI(c, 13, 16, 8160);  // 002d731c addi t5,s0,0x1fe0
    I_LD(c, 1, 14, 0);  // 002d7320 ld at,0x0(t6)
    I_LD(c, 2, 14, 8);  // 002d7324 ld v0,0x8(t6)
L_002d7328:;
    I_ADDI(c, 13, 13, 32);  // 002d7328 addi t5,t5,0x20
    I_ADDI(c, 14, 14, 16);  // 002d732c addi t6,t6,0x10
    I_PEXTLH(c, 3, 0, 1);  // 002d7330 pextlh v1,zero,at
    I_PEXTLH(c, 4, 0, 2);  // 002d7334 pextlh a0,zero,v0
    I_PSUBH(c, 5, 12, 1);  // 002d7338 psubh a1,t4,at
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d733c qmtc2 v1,vf1
    I_PSUBH(c, 6, 12, 2);  // 002d7340 psubh a2,t4,v0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d7344 qmtc2 a0,vf2
    I_PSUBH(c, 3, 1, 11);  // 002d7348 psubh v1,at,t3
    I_LD(c, 1, 14, 0);  // 002d734c ld at,0x0(t6)
    I_PSUBH(c, 4, 2, 11);  // 002d7350 psubh a0,v0,t3
    I_LD(c, 2, 14, 8);  // 002d7354 ld v0,0x8(t6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d7358 vitof0.xyz vf1,vf1
    I_AND(c, 3, 3, 10);  // 002d735c and v1,v1,t2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[2])) * 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d7360 vitof0.xyz vf2,vf2
    I_AND(c, 4, 4, 10);  // 002d7364 and a0,a0,t2
    I_AND(c, 5, 5, 10);  // 002d7368 and a1,a1,t2
    I_AND(c, 6, 6, 10);  // 002d736c and a2,a2,t2
    I_DSRL(c, 3, 3, 15);  // 002d7370 dsrl v1,v1,0xf
    I_DSRL(c, 4, 4, 15);  // 002d7374 dsrl a0,a0,0xf
    I_DSRL(c, 5, 5, 14);  // 002d7378 dsrl a1,a1,0xe
    I_DSRL(c, 6, 6, 14);  // 002d737c dsrl a2,a2,0xe
    I_OR(c, 3, 3, 5);  // 002d7380 or v1,v1,a1
    I_OR(c, 4, 4, 6);  // 002d7384 or a0,a0,a2
    I_SQC2(c, 1, 13, 0);  // 002d7388 sqc2 vf1,0x0(t5)
    I_PPACB(c, 3, 0, 3);  // 002d738c ppacb v1,zero,v1
    I_SQC2(c, 2, 13, 16);  // 002d7390 sqc2 vf2,0x10(t5)
    I_PPACB(c, 4, 0, 4);  // 002d7394 ppacb a0,zero,a0
    I_SW(c, 3, 13, 12);  // 002d7398 sw v1,0xc(t5)
    I_ADDI(c, 15, 15, -2);  // 002d739c addi t7,t7,-0x2
    br = B_GTZ(c, 15);  // 002d73a0 bgtz t7,0x002d7328 /002d73a4 sw a0,0x1c(t5)
    I_SW(c, 4, 13, 28);
    if (br) { goto L_002d7328; }
    I_LHU(c, 1, 23, 10);  // 002d73a8 lhu at,0xa(s7)
    I_ADDI(c, 13, 16, 8192);  // 002d73ac addi t5,s0,0x2000
    I_LW(c, 15, 23, 12);  // 002d73b0 lw t7,0xc(s7)
    I_LUI(c, 11, 0x2u);  // 002d73b4 lui t3,0x2
    I_LBU(c, 14, 23, 8);  // 002d73b8 lbu t6,0x8(s7)
    I_SLL(c, 1, 1, 3);  // 002d73bc sll at,at,0x3
    I_ORI(c, 11, 11, 0x202u);  // 002d73c0 ori t3,t3,0x202
    I_ORI(c, 12, 0, 0x700u);  // 002d73c4 ori t4,zero,0x700
    I_ADD(c, 15, 15, 1);  // 002d73c8 add t7,t7,at
    I_SLL(c, 14, 14, 2);  // 002d73cc sll t6,t6,0x2
    I_LW(c, 5, 15, 0);  // 002d73d0 lw a1,0x0(t7)
    I_ADD(c, 14, 14, 15);  // 002d73d4 add t6,t6,t7
    I_PCPYH(c, 12, 0, 12);  // 002d73d8 pcpyh t4,t4
    I_PEXTLB(c, 5, 11, 5);  // 002d73dc pextlb a1,t3,a1
L_002d73e0:;
    br = B_EQ(c, 15, 14);  // 002d73e0 beq t7,t6,0x002d75c8 /002d73e4 pextlh at,t4,a1
    I_PEXTLH(c, 1, 12, 5);
    if (br) { goto L_002d75c8; }
    I_PSLLW(c, 1, 1, 4);  // 002d73e8 psllw at,at,0x4
    (void)rc::vu0_xfer(false);  // 002d73ec qmtc2 zero,vf0
    I_LW(c, 6, 1, 12);  // 002d73f0 lw a2,0xc(at)
    I_DSRL32(c, 2, 1, 0);  // 002d73f4 dsrl32 v0,at,0x0
    I_LW(c, 7, 2, 12);  // 002d73f8 lw a3,0xc(v0)
    I_PCPYUD(c, 3, 1, 0);  // 002d73fc pcpyud v1,at,zero
    I_LW(c, 8, 3, 12);  // 002d7400 lw t0,0xc(v1)
    I_DSRL32(c, 4, 5, 16);  // 002d7404 dsrl32 a0,a1,0x10
    I_LW(c, 5, 15, 4);  // 002d7408 lw a1,0x4(t7)
    I_AND(c, 6, 6, 7);  // 002d740c and a2,a2,a3
    I_AND(c, 6, 6, 8);  // 002d7410 and a2,a2,t0
    I_ADDI(c, 15, 15, 4);  // 002d7414 addi t7,t7,0x4
    br = B_GTZ(c, 6);  // 002d7418 bgtz a2,0x002d73e0 /002d741c pextlb a1,t3,a1
    I_PEXTLB(c, 5, 11, 5);
    if (br) { goto L_002d73e0; }
    I_LQC2(c, 1, 1, 0);  // 002d7420 lqc2 vf1,0x0(at)
    I_LQC2(c, 2, 2, 0);  // 002d7424 lqc2 vf2,0x0(v0)
    I_LQC2(c, 3, 3, 0);  // 002d7428 lqc2 vf3,0x0(v1)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d742c vsub.xyz vf2,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[3], r_); }  // 002d7430 vsub.xyz vf3,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }  // 002d7434 vsub.xyz vf4,vf31,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d7438 vopmula.xyz ACC,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[6], r_); }  // 002d743c vopmsub.xyz vf6,vf2,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d7440 vmul.xyz vf7,vf4,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d7444 vmul.xyz vf8,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d7448 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[7], r_); }  // 002d744c vmaddz.x vf7,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d7450 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[8], r_); }  // 002d7454 vmaddz.x vf8,vf21,vf8
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[7].u[0], s.vf[8].u[0]); }  // 002d7458 vdiv Q,vf7x,vf8x
    ;  // 002d745c nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d7460 qmfc2 a3,vf7
    rc::vu0_sync();  // 002d7464 vnop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[5], r_); }  // 002d7468 vsub.xyz vf5,vf0,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.acc, r_); }  // 002d746c vadda.xyz ACC,vf4,vf0
    I_DSLL32(c, 7, 7, 0);  // 002d7470 dsll32 a3,a3,0x0
    ;  // 002d7474 nop 
    br = B_LTZ(c, 7);  // 002d7478 bltz a3,0x002d73e0 /002d747c nop
    ;
    if (br) { goto L_002d73e0; }
    rc::vu0_sync();  // 002d7480 vnop 
    rc::vu0_sync();  // 002d7484 vnop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d7488 vmulq.xyz vf7,vf6,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = vun::vq(s.q); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[4], r_); }  // 002d748c vmaddq.xyz vf4,vf5,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d7490 vmul.xyz vf7,vf7,vf7
    ;  // 002d7494 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d7498 vsub.xyz vf9,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d749c vsub.xyz vf10,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d74a0 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[5], r_); }  // 002d74a4 vmaddz.x vf5,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d74a8 vopmula.xyz ACC,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[2]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[7], r_); }  // 002d74ac vopmsub.xyz vf7,vf2,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d74b0 vopmula.xyz ACC,vf3,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[4]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[3]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[8], r_); }  // 002d74b4 vopmsub.xyz vf8,vf4,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[11], r_); }  // 002d74b8 vsub.x vf11,vf24,vf5
    ;  // 002d74bc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[10]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[9]), 0xd2)); const I4 r_ = fin_flags_keepw(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 002d74c0 vopmula.xyz ACC,vf10,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(_mm_shuffle_epi32(ld4(s.vf[9]), 0xc9)); const I4 b_ = cop4(_mm_shuffle_epi32(ld4(s.vf[10]), 0xd2)); const I4 c_ = cop4(ld4(s.acc)); const I4 r_ = fin_flags<7>(s, vsub(c_, vmul(a_, b_))); st4m<7>(s.vf[9], r_); }  // 002d74c4 vopmsub.xyz vf9,vf9,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d74c8 vmul.xyz vf7,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d74cc vmul.xyz vf8,vf8,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[11].u[1]) << 32) | s.vf[11].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[11].u[3]) << 32) | s.vf[11].u[2]; }  // 002d74d0 qmfc2 t0,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d74d4 vmul.xyz vf9,vf9,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d74d8 vaddax.y ACC,vf7,vf7
    I_DSLL32(c, 8, 8, 0);  // 002d74dc dsll32 t0,t0,0x0
    br = B_LTZ(c, 8);  // 002d74e0 bltz t0,0x002d73e0 /002d74e4 vmaddz.y vf7,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[7], r_); }
    if (br) { goto L_002d73e0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d74e8 vaddax.y ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[8], r_); }  // 002d74ec vmaddz.y vf8,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 002d74f0 vaddax.y ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[9], r_); }  // 002d74f4 vmaddz.y vf9,vf21,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d74f8 qmfc2 a3,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d74fc qmfc2 t0,vf8
    br = B_LTZ(c, 7);  // 002d7500 bltz a3,0x002d7538 /002d7504 qmfc2 t1,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }
    if (br) { goto L_002d7538; }
    br = B_LTZ(c, 8);  // 002d7508 bltz t0,0x002d7528 /002d750c nop
    ;
    if (br) { goto L_002d7528; }
    br = B_GEZ(c, 9);  // 002d7510 bgez t1,0x002d75a8 /002d7514 nop
    ;
    if (br) { goto L_002d75a8; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d7518 vadd.xyz vf7,vf2,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d751c vadd.xyz vf8,vf3,vf0
    ;  // 002d7520 j 0x002d7540 /002d7524 nop
    goto L_002d7540;
L_002d7528:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d7528 vadd.xyz vf7,vf3,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d752c vadd.xyz vf8,vf0,vf0
    ;  // 002d7530 j 0x002d7540 /002d7534 nop
    goto L_002d7540;
L_002d7538:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d7538 vadd.xyz vf7,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d753c vadd.xyz vf8,vf2,vf0
L_002d7540:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[9], r_); }  // 002d7540 vsub.xyz vf9,vf4,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d7544 vsub.xyz vf8,vf8,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[10], r_); }  // 002d7548 vmul.xyz vf10,vf9,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[11], r_); }  // 002d754c vmul.xyz vf11,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d7550 vadday.x ACC,vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[10], r_); }  // 002d7554 vmaddz.x vf10,vf21,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d7558 vadday.x ACC,vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[11], r_); }  // 002d755c vmaddz.x vf11,vf21,vf11
    { VUState& s = rc::vu0_sync(); vun::vdiv(s, s.vf[10].u[0], s.vf[11].u[0]); }  // 002d7560 vdiv Q,vf10x,vf11x
    rc::vu0_sync();  // 002d7564 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[10], r_); }  // 002d7568 vaddq.x vf10,vf0,Q
    ;  // 002d756c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[10].u[0], s.vf[0].u[0]); s.vf[10].u[0] = r0; }  // 002d7570 vmax.x vf10,vf10,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[10].u[0], s.vf[21].u[0]); s.vf[10].u[0] = r0; }  // 002d7574 vmini.x vf10,vf10,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.acc, r_); }  // 002d7578 vadda.xyz ACC,vf7,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[4], r_); }  // 002d757c vmaddx.xyz vf4,vf8,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d7580 vsub.xyz vf7,vf31,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[7], r_); }  // 002d7584 vsub.xyz vf7,vf4,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 002d7588 vmul.xyz vf8,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 002d758c vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[5], r_); }  // 002d7590 vmaddz.x vf5,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[8], r_); }  // 002d7594 vsub.x vf8,vf24,vf5
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d7598 qmfc2 t0,vf8
    I_DSLL32(c, 8, 8, 0);  // 002d759c dsll32 t0,t0,0x0
    br = B_LTZ(c, 8);  // 002d75a0 bltz t0,0x002d73e0 /002d75a4 nop
    ;
    if (br) { goto L_002d73e0; }
L_002d75a8:;
    I_ADDI(c, 22, 4, 4096);  // 002d75a8 addi s6,a0,0x1000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[24], r_); }  // 002d75ac vmulw.x vf24,vf5,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[26], r_); }  // 002d75b0 vadd.xyz vf26,vf6,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[25], r_); }  // 002d75b4 vadd.xyz vf25,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[27], r_); }  // 002d75b8 vadd.xyz vf27,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[28], r_); }  // 002d75bc vadd.xyz vf28,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[29], r_); }  // 002d75c0 j 0x002d73e0 /002d75c4 vadd.xyz vf29,vf3,vf1
    goto L_002d73e0;
L_002d75c8:;
    ;  // 002d75c8 j 0x002d72d0 /002d75cc nop
    goto L_002d72d0;
L_002d75d0:;
    br = B_EQ(c, 22, 0);  // 002d75d0 beq s6,zero,0x002d7640 /002d75d4 addi v0,zero,0x0
    I_ADDI(c, 2, 0, 0);
    if (br) { goto L_002d7640; }
    ;  // 002d75d8 nop 
    ;  // 002d75dc nop 
    { VUState& s = rc::vu0_sync(); vun::vrsqrt(s, s.vf[30].u[0], s.vf[24].u[0]); }  // 002d75e0 vrsqrt Q,vf30,vf24
    I_ADDI(c, 2, 0, 1);  // 002d75e4 addi v0,zero,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(ld4(s.vf[25])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d75e8 vsub.xyz vf2,vf31,vf25
    I_LUI(c, 1, 0x3c80u);  // 002d75ec lui at,0x3c80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d75f0 qmtc2 at,vf1
    ;  // 002d75f4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[25], r_); }  // 002d75f8 vmulx.xyz vf25,vf25,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[27], r_); }  // 002d75fc vmulx.xyz vf27,vf27,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[28], r_); }  // 002d7600 vmulx.xyz vf28,vf28,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[29], r_); }  // 002d7604 vmulx.xyz vf29,vf29,vf1
    c.set32(1, static_cast<int32_t>(hi(G.coll_out)));  // 002d7608 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.coll_out));  // 002d760c addiu at,at,-0x700
    I_SQC2(c, 25, 1, 32);  // 002d7610 sqc2 vf25,0x20(at)
    I_SQC2(c, 26, 1, 64);  // 002d7614 sqc2 vf26,0x40(at)
    I_SQC2(c, 27, 1, 80);  // 002d7618 sqc2 vf27,0x50(at)
    I_SQC2(c, 28, 1, 96);  // 002d761c sqc2 vf28,0x60(at)
    I_SQC2(c, 29, 1, 112);  // 002d7620 sqc2 vf29,0x70(at)
    ;  // 002d7624 nop 
    I_SW(c, 0, 1, 24);  // 002d7628 sw zero,0x18(at)
    I_SW(c, 22, 1, 28);  // 002d762c sw s6,0x1c(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d7630 vmulq.xyz vf2,vf2,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d7634 vmulx.xyz vf2,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[25])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[2], r_); }  // 002d7638 vadd.xyz vf2,vf2,vf25
    I_SQC2(c, 2, 1, 48);  // 002d763c sqc2 vf2,0x30(at)
L_002d7640:;
    I_PCPYUD(c, 23, 23, 0);  // 002d7640 pcpyud s7,s7,zero
    I_PCPYUD(c, 22, 22, 0);  // 002d7644 pcpyud s6,s6,zero
    I_PCPYUD(c, 16, 16, 0);  // 002d7648 jr ra /002d764c pcpyud s0,s0,zero
    return;
    // (not reached: the last block jumps back or returns)
}

void update_pose_register() {
    register_update_copies([](const ImageTable& t) { return t.f.moby_pose_masked; }, moby_pose_masked, "moby_pose_masked");
    register_update_copies([](const ImageTable& t) { return t.f.moby_pose_local; }, moby_pose_local, "moby_pose_local");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_pose; }, moby_chain_pose, "moby_chain_pose");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_points_pose; }, moby_chain_points_pose, "moby_chain_points_pose");
    register_update_copies([](const ImageTable& t) { return t.f.moby_grid_move; }, moby_grid_move, "moby_grid_move");
    register_update_copies([](const ImageTable& t) { return t.f.mobys_in_sphere; }, mobys_in_sphere, "mobys_in_sphere");
    register_update_copies([](const ImageTable& t) { return t.f.capsule_collide_v; }, capsule_collide_v, "capsule_collide_v");
    register_update_copies([](const ImageTable& t) { return t.f.sphere_mesh_collide; }, sphere_mesh_collide, "sphere_mesh_collide");
}

}  // namespace rac2::game
