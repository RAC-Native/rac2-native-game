// The game update's hand-written VU0 code (docs/native-update.md; the joint chains' pose itself, moby_pose_masked, is native C++:
// update_joints.cpp): the joints' poses a moby's joint chains read (the hero's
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

void update_pose_register() {
    register_update_copies([](const ImageTable& t) { return t.f.moby_pose_local; }, moby_pose_local, "moby_pose_local");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_pose; }, moby_chain_pose, "moby_chain_pose");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_points_pose; }, moby_chain_points_pose, "moby_chain_points_pose");
    register_update_copies([](const ImageTable& t) { return t.f.moby_grid_move; }, moby_grid_move, "moby_grid_move");
    register_update_copies([](const ImageTable& t) { return t.f.mobys_in_sphere; }, mobys_in_sphere, "mobys_in_sphere");
    register_update_copies([](const ImageTable& t) { return t.f.capsule_collide_v; }, capsule_collide_v, "capsule_collide_v");
    register_update_copies([](const ImageTable& t) { return t.f.sphere_mesh_collide; }, sphere_mesh_collide, "sphere_mesh_collide");
}

}  // namespace rac2::game
