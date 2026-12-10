// The game update's hand-written VU0 code (docs/native-update.md; the joint chains' pose itself, moby_pose_masked, is native C++:
// update_joints.cpp): the joints' poses a moby's joint chains read (the hero's
// and the enemies' hands, weapons and effects at their joints), the grid's filing of a moved moby and its query of the mobys
// near a point. Each is one port for every level's copy through the images' table (image_table.h), kept instruction for
// instruction from RC2's generated code by tools/recomp/port_body.py, as the collision tests are (collision.cpp): the same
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
