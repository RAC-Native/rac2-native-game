// The game update's hand-written VU0 code (docs/native-update.md; the joint chains' pose itself, moby_pose_masked, is native C++:
// update_joints.cpp): the joints' poses a moby's joint chains read (the hero's
// and the enemies' hands, weapons and effects at their joints). Each is one port for every level's copy through the images' table (image_table.h), kept instruction for
// instruction from RC2's generated code by tools/recomp/port_body.py: the same
// statements, so the same results bit for bit, in one body instead of the recompiler's split functions and their tail calls
// through the dispatch; the scratchpad's DMA started by its registers as the original does. Their own calls go straight to
// the ports.
#include "game/image_table.h"
#include "game/ovl/update.h"
#include "game/ovl/world_pass.h"

#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

namespace rac2::game {

using namespace rac2::rc;
using world::hi;
using world::lo;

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

void update_pose_register() {
    register_update_copies([](const ImageTable& t) { return t.f.moby_pose_local; }, moby_pose_local, "moby_pose_local");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_pose; }, moby_chain_pose, "moby_chain_pose");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_points_pose; }, moby_chain_points_pose, "moby_chain_points_pose");
}

}  // namespace rac2::game
