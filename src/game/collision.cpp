// The level's collision tests (rac1-native's segment_collide_v 0x1efc70, sphere_collide_v 0x1f0d60 and the tree walk 0x1efbd0
// they share, its ovl/ovl_1e_1f.cpp): every image's copy replaced by one port through the images' table (image_table.h; found
// after the moby skinning, image_table.py's AT_OFFSET). docs/image-table.md, "The collision tests".
//
// Hand-written VU0 macro code with its own register conventions (the tree walk keeps its state in t8, v0, v1; the tests use the
// scratchpad, its DMA registers and VU0's registers across their blocks), kept instruction for instruction from RC2's generated
// code (tools/recomp/port_body.py): the same results bit for bit. rac1-native rewrote them as C++ with the VU's rounding; that is
// the next step for their time (docs/profiler.md, "Aranos's game thread": about 18 % of the game thread there).
#include "game/image_table.h"
#include "game/ports.h"
#include "game/world_pass.h"

#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>

namespace rac2::game {

using namespace rac2::rc;
using world::hi;
using world::lo;

// The collision grid's walk (rac1's 0x1efbd0): the cell of t8's grid at (v1, v0), two levels of halfword ranges; v0 the
// cell's list or 0 (at = 0 for an empty one).
// orig: L1:0x002d3be0
void coll_tree_walk(Ctx& c) {
    const ImageTable& t = image_row("coll_tree_walk");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_LHU(c, 4, 24, 0);  // 002d3be0 lhu a0,0x0(t8)
    I_LHU(c, 5, 24, 2);  // 002d3be4 lhu a1,0x2(t8)
    I_SUB(c, 3, 3, 4);  // 002d3be8 sub v1,v1,a0
    ;  // 002d3bec nop 
    br = B_LTZ(c, 3);  // 002d3bf0 bltz v1,0x002d3c78 /002d3bf4 sub a1,a1,v1
    I_SUB(c, 5, 5, 3);
    if (br) { goto L_002d3c78; }
    br = B_LEZ(c, 5);  // 002d3bf8 blez a1,0x002d3c78 /002d3bfc sll v1,v1,0x1
    I_SLL(c, 3, 3, 1);
    if (br) { goto L_002d3c78; }
    I_ADD(c, 3, 3, 24);  // 002d3c00 add v1,v1,t8
    I_LHU(c, 3, 3, 4);  // 002d3c04 lhu v1,0x4(v1)
    I_SLL(c, 3, 3, 2);  // 002d3c08 sll v1,v1,0x2
    ;  // 002d3c0c nop 
    br = B_EQ(c, 3, 0);  // 002d3c10 beq v1,zero,0x002d3c78 /002d3c14 add v1,v1,t8
    I_ADD(c, 3, 3, 24);
    if (br) { goto L_002d3c78; }
    I_LHU(c, 4, 3, 0);  // 002d3c18 lhu a0,0x0(v1)
    I_LHU(c, 5, 3, 2);  // 002d3c1c lhu a1,0x2(v1)
    I_SUB(c, 2, 2, 4);  // 002d3c20 sub v0,v0,a0
    ;  // 002d3c24 nop 
    br = B_LTZ(c, 2);  // 002d3c28 bltz v0,0x002d3c78 /002d3c2c sub a1,a1,v0
    I_SUB(c, 5, 5, 2);
    if (br) { goto L_002d3c78; }
    br = B_LEZ(c, 5);  // 002d3c30 blez a1,0x002d3c78 /002d3c34 sll v0,v0,0x2
    I_SLL(c, 2, 2, 2);
    if (br) { goto L_002d3c78; }
    I_ADD(c, 2, 2, 3);  // 002d3c38 add v0,v0,v1
    I_LW(c, 2, 2, 4);  // 002d3c3c lw v0,0x4(v0)
    br = B_EQ(c, 2, 0);  // 002d3c40 beq v0,zero,0x002d3c78 /002d3c44 add v0,v0,t8
    I_ADD(c, 2, 2, 24);
    if (br) { goto L_002d3c78; }
    I_LHU(c, 4, 2, 0);  // 002d3c48 lhu a0,0x0(v0)
    I_LHU(c, 5, 2, 2);  // 002d3c4c lhu a1,0x2(v0)
    I_SUB(c, 1, 1, 4);  // 002d3c50 sub at,at,a0
    ;  // 002d3c54 nop 
    br = B_LTZ(c, 1);  // 002d3c58 bltz at,0x002d3c78 /002d3c5c sub a1,a1,at
    I_SUB(c, 5, 5, 1);
    if (br) { goto L_002d3c78; }
    br = B_LEZ(c, 5);  // 002d3c60 blez a1,0x002d3c78 /002d3c64 sll at,at,0x2
    I_SLL(c, 1, 1, 2);
    if (br) { goto L_002d3c78; }
    I_ADD(c, 1, 1, 2);  // 002d3c68 add at,at,v0
    I_LW(c, 1, 1, 4);  // 002d3c6c lw at,0x4(at)
    ;  // 002d3c70 jr ra /002d3c74 nop
    return;
L_002d3c78:;
    I_ADDI(c, 1, 0, 0);  // 002d3c78 jr ra /002d3c7c addi at,zero,0x0
    return;
    // (not reached: the last block jumps back or returns)
}

// The segment test (rac1's segment_collide_v): the segment from a0 to a1 against the level's collision (coll_grid, by
// coll_tree_walk) and the mobys' (coll_moby_test, moby_list), through the scratchpad; the nearest hit in coll_out.
// orig: L1:0x002d3c80
void segment_collide_v(Ctx& c) {
    const ImageTable& t = image_row("segment_collide_v");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.segment_collide_v;
    bool br = false; (void)br;
    I_PCPYLD(c, 16, 16, 0);  // 002d3c80 pcpyld s0,s0,zero
    I_LQC2(c, 28, 4, 0);  // 002d3c84 lqc2 vf28,0x0(a0)
    I_PCPYLD(c, 17, 17, 0);  // 002d3c88 pcpyld s1,s1,zero
    I_LQC2(c, 29, 5, 0);  // 002d3c8c lqc2 vf29,0x0(a1)
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * cop(s.vf[0].u[0])); s.vf[28].u[3] = r3; status(s); }  // 002d3c90 vmulx.w vf28,vf0,vf0
    c.set32(15, static_cast<int32_t>(hi(G.coll_out)));  // 002d3c94 lui t7,0x1c
    I_ADDIU(c, 15, 15, lo(G.coll_out));  // 002d3c98 addiu t7,t7,-0x700
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * cop(s.vf[0].u[0])); s.vf[29].u[3] = r3; status(s); }  // 002d3c9c vmulx.w vf29,vf0,vf0
    I_LUI(c, 1, 0x4480u);  // 002d3ca0 lui at,0x4480
    ;  // 002d3ca4 nop 
    I_PCPYLD(c, 18, 18, 0);  // 002d3ca8 pcpyld s2,s2,zero
    I_LW(c, 13, 15, 16);  // 002d3cac lw t5,0x10(t7)
    I_PCPYLD(c, 19, 19, 0);  // 002d3cb0 pcpyld s3,s3,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d3cb4 qmtc2 at,vf1
    I_PCPYLD(c, 20, 20, 0);  // 002d3cb8 pcpyld s4,s4,zero
    (void)rc::vu0_xfer(false);  // 002d3cbc qmtc2 zero,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[28].u[0], s.vf[29].u[0]); const uint32_t r1 = fmin_u(s.vf[28].u[1], s.vf[29].u[1]); const uint32_t r2 = fmin_u(s.vf[28].u[2], s.vf[29].u[2]); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; }  // 002d3cc0 vmini.xyz vf3,vf28,vf29
    I_ADDI(c, 19, 6, 0);  // 002d3cc4 addi s3,a2,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[28].u[0], s.vf[29].u[0]); const uint32_t r1 = fmax_u(s.vf[28].u[1], s.vf[29].u[1]); const uint32_t r2 = fmax_u(s.vf[28].u[2], s.vf[29].u[2]); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; }  // 002d3cc8 vmax.xyz vf4,vf28,vf29
    I_ADDI(c, 18, 7, 0);  // 002d3ccc addi s2,a3,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[28].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[28].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[28].u[2]) * cop(s.vf[1].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[28].u[3]) * cop(s.vf[1].u[0])); s.vf[30].u[0] = r0; s.vf[30].u[1] = r1; s.vf[30].u[2] = r2; s.vf[30].u[3] = r3; status(s); }  // 002d3cd0 vmulx.xyzw vf30,vf28,vf1
    I_ADDI(c, 17, 8, 0);  // 002d3cd4 addi s1,t0,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[29].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[29].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[29].u[2]) * cop(s.vf[1].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[29].u[3]) * cop(s.vf[1].u[0])); s.vf[31].u[0] = r0; s.vf[31].u[1] = r1; s.vf[31].u[2] = r2; s.vf[31].u[3] = r3; status(s); }  // 002d3cd8 vmulx.xyzw vf31,vf29,vf1
    I_ADDI(c, 20, 0, 0);  // 002d3cdc addi s4,zero,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) - cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) - cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) - cop(s.vf[0].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d3ce0 vsub.xyz vf3,vf3,vf0
    I_LUI(c, 16, 0x7000u);  // 002d3ce4 lui s0,0x7000
    I_PCPYLD(c, 21, 21, 0);  // 002d3ce8 pcpyld s5,s5,zero
    (void)rc::vu0_xfer(false);  // 002d3cec qmtc2 zero,vf0
    I_PCPYLD(c, 22, 22, 0);  // 002d3cf0 pcpyld s6,s6,zero
    (void)rc::vu0_xfer(false);  // 002d3cf4 qmtc2 zero,vf0
    I_PCPYLD(c, 23, 23, 0);  // 002d3cf8 pcpyld s7,s7,zero
    (void)rc::vu0_xfer(false);  // 002d3cfc qmtc2 zero,vf0
    br = B_LTZ(c, 13);  // 002d3d00 bltz t5,0x002d4ba0 /002d3d04 pcpyld ra,ra,zero
    I_PCPYLD(c, 31, 31, 0);
    if (br) { goto L_002d4ba0; }
    rc::cop2(c, 0x48418800u);  // 002d3d08 cfc2 at,vc1
    I_ADDI(c, 13, 13, 1);  // 002d3d0c addi t5,t5,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) - cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) - cop(s.vf[1].u[0])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d3d10 vsubx.xyz vf4,vf4,vf1
    I_SW(c, 13, 15, 16);  // 002d3d14 sw t5,0x10(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[30].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[30].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[30].u[2], 1.0f); const uint32_t r3 = ftoi(s.vf[30].u[3], 1.0f); s.vf[28].u[0] = r0; s.vf[28].u[1] = r1; s.vf[28].u[2] = r2; s.vf[28].u[3] = r3; }  // 002d3d18 vftoi0.xyzw vf28,vf30
    I_ANDI(c, 1, 1, 0xe0u);  // 002d3d1c andi at,at,0xe0
    br = B_NE(c, 1, 0);  // 002d3d20 bne at,zero,0x002d4ba0 /002d3d24 dsll32 t5,t5,0x0
    I_DSLL32(c, 13, 13, 0);
    if (br) { goto L_002d4ba0; }
    I_LW(c, 24, 15, 0);  // 002d3d28 lw t8,0x0(t7)
    I_OR(c, 19, 19, 13);  // 002d3d2c or s3,s3,t5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[31].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[31].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[31].u[2], 1.0f); const uint32_t r3 = ftoi(s.vf[31].u[3], 1.0f); s.vf[29].u[0] = r0; s.vf[29].u[1] = r1; s.vf[29].u[2] = r2; s.vf[29].u[3] = r3; }  // 002d3d30 vftoi0.xyzw vf29,vf31
    I_LUI(c, 14, 0x1000u);  // 002d3d34 lui t6,0x1000
    ;  // 002d3d38 pref 0x0,0x0(t8)
    I_ORI(c, 2, 0, 0xe0u);  // 002d3d3c ori v0,zero,0xe0
    rc::cop2(c, 0x48418800u);  // 002d3d40 cfc2 at,vc1
    I_ANDI(c, 4, 19, 0x1u);  // 002d3d44 andi a0,s3,0x1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[12].lo = (static_cast<uint64_t>(s.vf[28].u[1]) << 32) | s.vf[28].u[0]; c.gpr[12].hi = (static_cast<uint64_t>(s.vf[28].u[3]) << 32) | s.vf[28].u[2]; }  // 002d3d48 qmfc2 t4,vf28
    I_ADDI(c, 22, 0, 0);  // 002d3d4c addi s6,zero,0x0
    I_ANDI(c, 1, 1, 0xe0u);  // 002d3d50 andi at,at,0xe0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[30].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[30].u[2])); macclr(s, 3); s.vf[13].u[0] = r0; s.vf[13].u[1] = r1; s.vf[13].u[2] = r2; status(s); }  // 002d3d54 vsub.xyz vf13,vf31,vf30
    br = B_NE(c, 1, 2);  // 002d3d58 bne at,v0,0x002d4ba0 /002d3d5c psrlw t4,t4,0xc
    I_PSRLW(c, 12, 12, 12);
    if (br) { goto L_002d4ba0; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[13].lo = (static_cast<uint64_t>(s.vf[29].u[1]) << 32) | s.vf[29].u[0]; c.gpr[13].hi = (static_cast<uint64_t>(s.vf[29].u[3]) << 32) | s.vf[29].u[2]; }  // 002d3d60 qmfc2 t5,vf29
    I_PPACH(c, 9, 0, 12);  // 002d3d64 ppach t1,zero,t4
    I_SW(c, 0, 16, 14336);  // 002d3d68 sw zero,0x3800(s0)
    I_PPACB(c, 9, 0, 9);  // 002d3d6c ppacb t1,zero,t1
    I_SW(c, 9, 16, 14340);  // 002d3d70 sw t1,0x3804(s0)
    I_PSRLW(c, 13, 13, 12);  // 002d3d74 psrlw t5,t5,0xc
    br = B_GTZ(c, 4);  // 002d3d78 bgtz a0,0x002d3dc0 /002d3d7c addi t0,s0,0x3ffc
    I_ADDI(c, 8, 16, 16380);
    if (br) { goto L_002d3dc0; }
    I_ANDI(c, 1, 12, 0xffffu);  // 002d3d80 andi at,t4,0xffff
    I_DSRL32(c, 2, 12, 0);  // 002d3d84 dsrl32 v0,t4,0x0
    setw(c, 31, F + 0x110u);  // 002d3d88 jal 0x002d3be0 /002d3d8c pcpyud v1,t4,zero
    I_PCPYUD(c, 3, 12, 0);
    rc::call(c, t.f.coll_tree_walk);
    br = B_EQ(c, 1, 0);  // 002d3d90 beq at,zero,0x002d3dc0 /002d3d94 sd zero,0x0(s0)
    I_SD(c, 0, 16, 0);
    if (br) { goto L_002d3dc0; }
    I_ANDI(c, 2, 1, 0xffu);  // 002d3d98 andi v0,at,0xff
    I_ORI(c, 14, 14, 0xd400u);  // 002d3d9c ori t6,t6,0xd400
    I_SW(c, 2, 14, 32);  // 002d3da0 sw v0,0x20(t6)
    I_SRL(c, 1, 1, 8);  // 002d3da4 srl at,at,0x8
    I_SW(c, 0, 14, 128);  // 002d3da8 sw zero,0x80(t6)
    I_ADD(c, 1, 1, 24);  // 002d3dac add at,at,t8
    I_SW(c, 1, 14, 16);  // 002d3db0 sw at,0x10(t6)
    I_ORI(c, 1, 0, 0x100u);  // 002d3db4 ori at,zero,0x100
    I_SW(c, 1, 14, 0);  // 002d3db8 sw at,0x0(t6)
    ;  // 002d3dbc nop 
L_002d3dc0:;
    I_PSUBW(c, 10, 12, 13);  // 002d3dc0 psubw t2,t4,t5
    I_PPACH(c, 10, 0, 10);  // 002d3dc4 ppach t2,zero,t2
    br = B_EQ(c, 10, 0);  // 002d3dc8 beq t2,zero,0x002d3f30 /002d3dcc ori t3,s0,0x3000
    I_ORI(c, 11, 16, 0x3000u);
    if (br) { goto L_002d3f30; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[30].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[30].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d3dd0 vsub.xyz vf1,vf31,vf30
    I_ADDI(c, 14, 0, 3);  // 002d3dd4 addi t6,zero,0x3
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[30].u[0], s.vf[30].u[1], s.vf[30].u[2], s.vf[30].u[3]}; s.vf[2].u[0] = f[0]; s.vf[2].u[1] = f[1]; s.vf[2].u[2] = f[2]; }  // 002d3dd8 vmove.xyz vf2,vf30
    I_ADDI(c, 15, 0, 0);  // 002d3ddc addi t7,zero,0x0
L_002d3de0:;
    ;  // 002d3de0 nop 
    ;  // 002d3de4 nop 
    rc::cop2(c, 0x4a6103bcu);  // 002d3de8 vdiv Q,vf0w,vf1x
    I_ADDI(c, 14, 14, -1);  // 002d3dec addi t6,t6,-0x1
    I_SRA(c, 1, 12, 0);  // 002d3df0 sra at,t4,0x0
    I_SRA(c, 2, 13, 0);  // 002d3df4 sra v0,t5,0x0
    I_ADDI(c, 4, 11, 0);  // 002d3df8 addi a0,t3,0x0
    I_SUB(c, 3, 2, 1);  // 002d3dfc sub v1,v0,at
    br = B_GEZ(c, 3);  // 002d3e00 bgez v1,0x002d3ed8 /002d3e04 addi v1,zero,0x1
    I_ADDI(c, 3, 0, 1);
    if (br) { goto L_002d3ed8; }
    I_ADDI(c, 1, 1, 1);  // 002d3e08 addi at,at,0x1
    I_ADDI(c, 2, 2, 1);  // 002d3e0c addi v0,v0,0x1
    I_ADDI(c, 3, 0, -1);  // 002d3e10 j 0x002d3ed8 /002d3e14 addi v1,zero,-0x1
    goto L_002d3ed8;
L_002d3e18:;
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[1].u[0] = f[1]; s.vf[1].u[1] = f[2]; s.vf[1].u[2] = f[3]; s.vf[1].u[3] = f[0]; }  // 002d3e18 vmr32.xyzw vf1,vf1
    I_SB(c, 3, 8, 0);  // 002d3e1c sb v1,0x0(t0)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[2].u[0], s.vf[2].u[1], s.vf[2].u[2], s.vf[2].u[3]}; s.vf[2].u[0] = f[1]; s.vf[2].u[1] = f[2]; s.vf[2].u[2] = f[3]; s.vf[2].u[3] = f[0]; }  // 002d3e20 vmr32.xyzw vf2,vf2
    I_ADDI(c, 8, 8, 1);  // 002d3e24 addi t0,t0,0x1
    I_PROT3W(c, 12, 0, 12);  // 002d3e28 prot3w t4,t4
    I_PROT3W(c, 13, 0, 13);  // 002d3e2c prot3w t5,t5
    br = B_NE(c, 14, 0);  // 002d3e30 bne t6,zero,0x002d3de0 /002d3e34 addi t3,t3,0x200
    I_ADDI(c, 11, 11, 512);
    if (br) { goto L_002d3de0; }
    I_ADDI(c, 10, 16, 14336);  // 002d3e38 addi t2,s0,0x3800
    I_LB(c, 6, 16, 16380);  // 002d3e3c lb a2,0x3ffc(s0)
    I_ADDI(c, 11, 16, 12288);  // 002d3e40 addi t3,s0,0x3000
    I_LB(c, 7, 16, 16381);  // 002d3e44 lb a3,0x3ffd(s0)
    I_ADDI(c, 12, 16, 12800);  // 002d3e48 addi t4,s0,0x3200
    I_LB(c, 8, 16, 16382);  // 002d3e4c lb t0,0x3ffe(s0)
    I_ADDI(c, 13, 16, 13312);  // 002d3e50 addi t5,s0,0x3400
    I_SLL(c, 7, 7, 8);  // 002d3e54 sll a3,a3,0x8
    I_SLL(c, 8, 8, 16);  // 002d3e58 sll t0,t0,0x10
    ;  // 002d3e5c nop 
L_002d3e60:;
    br = B_LEZ(c, 15);  // 002d3e60 blez t7,0x002d3f50 /002d3e64 lw at,0x0(t3)
    I_LW(c, 1, 11, 0);
    if (br) { goto L_002d3f50; }
    I_LW(c, 2, 12, 0);  // 002d3e68 lw v0,0x0(t4)
    I_ADDI(c, 10, 10, 8);  // 002d3e6c addi t2,t2,0x8
    I_LW(c, 3, 13, 0);  // 002d3e70 lw v1,0x0(t5)
    I_ADDI(c, 15, 15, -1);  // 002d3e74 addi t7,t7,-0x1
    I_SUB(c, 4, 2, 1);  // 002d3e78 sub a0,v0,at
    ;  // 002d3e7c nop 
    br = B_LTZ(c, 4);  // 002d3e80 bltz a0,0x002d3ea0 /002d3e84 sub a0,v1,at
    I_SUB(c, 4, 3, 1);
    if (br) { goto L_002d3ea0; }
    br = B_LTZ(c, 4);  // 002d3e88 bltz a0,0x002d3ec0 /002d3e8c sw at,0x0(t2)
    I_SW(c, 1, 10, 0);
    if (br) { goto L_002d3ec0; }
    I_ADD(c, 9, 9, 6);  // 002d3e90 add t1,t1,a2
    I_ADDI(c, 11, 11, 4);  // 002d3e94 addi t3,t3,0x4
    I_SW(c, 9, 10, 4);  // 002d3e98 j 0x002d3e60 /002d3e9c sw t1,0x4(t2)
    goto L_002d3e60;
L_002d3ea0:;
    I_SUB(c, 4, 3, 2);  // 002d3ea0 sub a0,v1,v0
    ;  // 002d3ea4 nop 
    br = B_LTZ(c, 4);  // 002d3ea8 bltz a0,0x002d3ec0 /002d3eac sw v0,0x0(t2)
    I_SW(c, 2, 10, 0);
    if (br) { goto L_002d3ec0; }
    I_ADD(c, 9, 9, 7);  // 002d3eb0 add t1,t1,a3
    I_ADDI(c, 12, 12, 4);  // 002d3eb4 addi t4,t4,0x4
    I_SW(c, 9, 10, 4);  // 002d3eb8 j 0x002d3e60 /002d3ebc sw t1,0x4(t2)
    goto L_002d3e60;
L_002d3ec0:;
    I_SW(c, 3, 10, 0);  // 002d3ec0 sw v1,0x0(t2)
    I_ADD(c, 9, 9, 8);  // 002d3ec4 add t1,t1,t0
    I_SW(c, 9, 10, 4);  // 002d3ec8 sw t1,0x4(t2)
    I_ADDI(c, 13, 13, 4);  // 002d3ecc addi t5,t5,0x4
    ;  // 002d3ed0 j 0x002d3e60 /002d3ed4 nop
    goto L_002d3e60;
L_002d3ed8:;
    br = B_EQ(c, 1, 2);  // 002d3ed8 beq at,v0,0x002d3f20 /002d3edc add at,at,v1
    I_ADD(c, 1, 1, 3);
    if (br) { goto L_002d3f20; }
L_002d3ee0:;
    I_SLL(c, 5, 1, 12);  // 002d3ee0 sll a1,at,0xc
    I_LUI(c, 6, 0x3f80u);  // 002d3ee4 lui a2,0x3f80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d3ee8 qmtc2 a1,vf3
    ;  // 002d3eec nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[3].u[0])) * 1.0f); s.vf[3].u[0] = r0; }  // 002d3ef0 vitof0.x vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) - cop(s.vf[2].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; status(s); }  // 002d3ef4 vsub.x vf3,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; status(s); }  // 002d3ef8 vmulq.x vf3,vf3,Q
    I_ADDI(c, 15, 15, 1);  // 002d3efc addi t7,t7,0x1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[5].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[5].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 002d3f00 qmfc2 a1,vf3
    I_PMINW(c, 5, 5, 6);  // 002d3f04 pminw a1,a1,a2
    I_PMAXW(c, 5, 5, 0);  // 002d3f08 pmaxw a1,a1,zero
    (void)rc::vu0_xfer(false);  // 002d3f0c qmtc2 zero,vf0
    I_SW(c, 5, 4, 0);  // 002d3f10 sw a1,0x0(a0)
    I_ADDI(c, 4, 4, 4);  // 002d3f14 addi a0,a0,0x4
    br = B_NE(c, 1, 2);  // 002d3f18 bne at,v0,0x002d3ee0 /002d3f1c add at,at,v1
    I_ADD(c, 1, 1, 3);
    if (br) { goto L_002d3ee0; }
L_002d3f20:;
    I_LUI(c, 1, 0x5000u);  // 002d3f20 lui at,0x5000
    ;  // 002d3f24 nop 
    I_SW(c, 1, 4, 0);  // 002d3f28 j 0x002d3e18 /002d3f2c sw at,0x0(a0)
    goto L_002d3e18;
L_002d3f30:;
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[28].u[1]) << 32) | s.vf[28].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[28].u[3]) << 32) | s.vf[28].u[2]; }  // 002d3f30 qmfc2 at,vf28
    I_ADDI(c, 10, 16, 14336);  // 002d3f34 addi t2,s0,0x3800
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[29].u[1]) << 32) | s.vf[29].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[29].u[3]) << 32) | s.vf[29].u[2]; }  // 002d3f38 qmfc2 v0,vf29
    I_PSUBW(c, 1, 1, 2);  // 002d3f3c psubw at,at,v0
    I_PROT3W(c, 2, 0, 1);  // 002d3f40 prot3w v0,at
    I_OR(c, 1, 1, 2);  // 002d3f44 or at,at,v0
    br = B_EQ(c, 1, 0);  // 002d3f48 beq at,zero,0x002d4b80 /002d3f4c lui t6,0x1001
    I_LUI(c, 14, 0x1001u);
    if (br) { goto L_002d4b80; }
L_002d3f50:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[3])); macclr(s, 3); s.vf[12].u[0] = r0; s.vf[12].u[1] = r1; s.vf[12].u[2] = r2; status(s); }  // 002d3f50 vaddw.xyz vf12,vf0,vf0
    I_LUI(c, 1, 0x3f80u);  // 002d3f54 lui at,0x3f80
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[24].u[0] = r0; status(s); }  // 002d3f58 vaddw.x vf24,vf0,vf0
    I_SD(c, 1, 10, 8);  // 002d3f5c sd at,0x8(t2)
    I_ANDI(c, 1, 19, 0x1u);  // 002d3f60 andi at,s3,0x1
    I_ADDI(c, 25, 16, 14336);  // 002d3f64 addi t9,s0,0x3800
    br = B_NE(c, 1, 0);  // 002d3f68 bne at,zero,0x002d43e8 /002d3f6c addi s7,s0,0x1000
    I_ADDI(c, 23, 16, 4096);
    if (br) { goto L_002d43e8; }
L_002d3f70:;
    I_LUI(c, 1, 0x3f80u);  // 002d3f70 lui at,0x3f80
    I_LW(c, 10, 25, 0);  // 002d3f74 lw t2,0x0(t9)
    br = B_EQ(c, 1, 10);  // 002d3f78 beq at,t2,0x002d43e8 /002d3f7c lw t3,0x8(t9)
    I_LW(c, 11, 25, 8);
    if (br) { goto L_002d43e8; }
    br = B_NE(c, 22, 0);  // 002d3f80 bne s6,zero,0x002d43b0 /002d3f84 lw t4,0x4(t9)
    I_LW(c, 12, 25, 4);
    if (br) { goto L_002d43b0; }
L_002d3f88:;
    I_LW(c, 3, 25, 12);  // 002d3f88 lw v1,0xc(t9)
    ;  // 002d3f8c nop 
    I_XORI(c, 23, 23, 0x1000u);  // 002d3f90 xori s7,s7,0x1000
    I_LUI(c, 14, 0x1000u);  // 002d3f94 lui t6,0x1000
    I_ORI(c, 14, 14, 0xd400u);  // 002d3f98 ori t6,t6,0xd400
    I_ADDI(c, 25, 25, 8);  // 002d3f9c addi t9,t9,0x8
L_002d3fa0:;
    I_LW(c, 2, 14, 0);  // 002d3fa0 lw v0,0x0(t6)
    I_ANDI(c, 2, 2, 0x100u);  // 002d3fa4 andi v0,v0,0x100
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[10]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d3fa8 qmtc2 t2,vf10
    ;  // 002d3fac nop 
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[11]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d3fb0 qmtc2 t3,vf11
    ;  // 002d3fb4 nop 
    br = B_NE(c, 2, 0);  // 002d3fb8 bne v0,zero,0x002d3fa0 /002d3fbc nop
    ;
    if (br) { goto L_002d3fa0; }
    br = B_EQ(c, 1, 11);  // 002d3fc0 beq at,t3,0x002d4008 /002d3fc4 andi at,v1,0xff
    I_ANDI(c, 1, 3, 0xffu);
    if (br) { goto L_002d4008; }
    I_SRL(c, 2, 3, 8);  // 002d3fc8 srl v0,v1,0x8
    I_SRL(c, 3, 3, 16);  // 002d3fcc srl v1,v1,0x10
    setw(c, 31, F + 0x358u);  // 002d3fd0 jal 0x002d3be0 /002d3fd4 andi v0,v0,0xff
    I_ANDI(c, 2, 2, 0xffu);
    rc::call(c, t.f.coll_tree_walk);
    I_ANDI(c, 2, 1, 0xffu);  // 002d3fd8 andi v0,at,0xff
    I_XORI(c, 3, 23, 0x1000u);  // 002d3fdc xori v1,s7,0x1000
    br = B_EQ(c, 1, 0);  // 002d3fe0 beq at,zero,0x002d4008 /002d3fe4 sd zero,0x0(v1)
    I_SD(c, 0, 3, 0);
    if (br) { goto L_002d4008; }
    I_SW(c, 2, 14, 32);  // 002d3fe8 sw v0,0x20(t6)
    I_SRL(c, 1, 1, 8);  // 002d3fec srl at,at,0x8
    I_SW(c, 3, 14, 128);  // 002d3ff0 sw v1,0x80(t6)
    I_ADD(c, 1, 1, 24);  // 002d3ff4 add at,at,t8
    I_SW(c, 1, 14, 16);  // 002d3ff8 sw at,0x10(t6)
    I_ORI(c, 1, 0, 0x100u);  // 002d3ffc ori at,zero,0x100
    I_SW(c, 1, 14, 0);  // 002d4000 sw at,0x0(t6)
    ;  // 002d4004 nop 
L_002d4008:;
    I_LBU(c, 15, 23, 2);  // 002d4008 lbu t7,0x2(s7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[13].u[0]) * cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) * cop(s.vf[10].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[13].u[2]) * cop(s.vf[10].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d400c vmulax.xyz ACC,vf13,vf10
    I_ADDI(c, 14, 23, 4);  // 002d4010 addi t6,s7,0x4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[30].u[0]) * cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[30].u[1]) * cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[30].u[2]) * cop(s.vf[0].u[3])); macclr(s, 3); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; status(s); }  // 002d4014 vmaddw.xyz vf10,vf30,vf0
    br = B_EQ(c, 15, 0);  // 002d4018 beq t7,zero,0x002d3f70 /002d401c vmulax.xyz ACC,vf13,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[13].u[0]) * cop(s.vf[11].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) * cop(s.vf[11].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[13].u[2]) * cop(s.vf[11].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }
    if (br) { goto L_002d3f70; }
    ;  // 002d4020 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[30].u[0]) * cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[30].u[1]) * cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[30].u[2]) * cop(s.vf[0].u[3])); macclr(s, 3); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; status(s); }  // 002d4024 vmaddw.xyz vf11,vf30,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[10].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[10].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[10].u[2], 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d4028 vftoi0.xyz vf1,vf10
    I_LUI(c, 8, 0x1u);  // 002d402c lui t0,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[11].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[11].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[11].u[2], 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d4030 vftoi0.xyz vf2,vf11
    I_ORI(c, 8, 8, 0x101u);  // 002d4034 ori t0,t0,0x101
    I_PEXTLB(c, 8, 0, 8);  // 002d4038 pextlb t0,zero,t0
    I_PEXTLH(c, 8, 0, 8);  // 002d403c pextlh t0,zero,t0
    I_PSLLW(c, 9, 8, 11);  // 002d4040 psllw t1,t0,0xb
    I_PSLLW(c, 10, 8, 15);  // 002d4044 psllw t2,t0,0xf
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 002d4048 qmfc2 at,vf1
    I_PEXTLB(c, 3, 0, 12);  // 002d404c pextlb v1,zero,t4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d4050 qmfc2 v0,vf2
    I_PEXTLH(c, 3, 0, 3);  // 002d4054 pextlh v1,zero,v1
    I_PSLLW(c, 3, 3, 12);  // 002d4058 psllw v1,v1,0xc
    I_PADDW(c, 3, 3, 9);  // 002d405c paddw v1,v1,t1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[16].u[0] = static_cast<uint32_t>(g.lo); s.vf[16].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[16].u[2] = static_cast<uint32_t>(g.hi); s.vf[16].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4060 qmtc2 v1,vf16
    I_PPACH(c, 10, 0, 10);  // 002d4064 ppach t2,zero,t2
    I_PSUBW(c, 1, 1, 3);  // 002d4068 psubw at,at,v1
    I_PSUBW(c, 2, 2, 3);  // 002d406c psubw v0,v0,v1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[16].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[16].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[16].u[2])) * 1.0f); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; }  // 002d4070 vitof0.xyz vf16,vf16
    I_ADDI(c, 13, 16, 8160);  // 002d4074 addi t5,s0,0x1fe0
    I_PMINW(c, 11, 1, 2);  // 002d4078 pminw t3,at,v0
    I_PMAXW(c, 12, 1, 2);  // 002d407c pmaxw t4,at,v0
    I_PSUBW(c, 11, 11, 8);  // 002d4080 psubw t3,t3,t0
    I_PADDW(c, 12, 12, 8);  // 002d4084 paddw t4,t4,t0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[30].u[0]) - cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[30].u[1]) - cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[30].u[2]) - cop(s.vf[16].u[2])); macclr(s, 3); s.vf[14].u[0] = r0; s.vf[14].u[1] = r1; s.vf[14].u[2] = r2; status(s); }  // 002d4088 vsub.xyz vf14,vf30,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[16].u[2])); macclr(s, 3); s.vf[15].u[0] = r0; s.vf[15].u[1] = r1; s.vf[15].u[2] = r2; status(s); }  // 002d408c vsub.xyz vf15,vf31,vf16
    I_PPACH(c, 11, 0, 11);  // 002d4090 ppach t3,zero,t3
    I_PPACH(c, 12, 0, 12);  // 002d4094 ppach t4,zero,t4
    I_LW(c, 1, 14, 0);  // 002d4098 lw at,0x0(t6)
    I_LUI(c, 7, 0xfu);  // 002d409c lui a3,0xf
    I_LW(c, 2, 14, 4);  // 002d40a0 lw v0,0x4(t6)
    I_ORI(c, 7, 7, 0xfc00u);  // 002d40a4 ori a3,a3,0xfc00
L_002d40a8:;
    I_ADDI(c, 13, 13, 32);  // 002d40a8 addi t5,t5,0x20
    I_ADDI(c, 14, 14, 8);  // 002d40ac addi t6,t6,0x8
    I_ANDI(c, 3, 1, 0x3ffu);  // 002d40b0 andi v1,at,0x3ff
    I_ANDI(c, 5, 2, 0x3ffu);  // 002d40b4 andi a1,v0,0x3ff
    I_AND(c, 4, 1, 7);  // 002d40b8 and a0,at,a3
    I_AND(c, 6, 2, 7);  // 002d40bc and a2,v0,a3
    I_SLL(c, 3, 3, 6);  // 002d40c0 sll v1,v1,0x6
    I_SLL(c, 5, 5, 6);  // 002d40c4 sll a1,a1,0x6
    I_DSLL(c, 4, 4, 12);  // 002d40c8 dsll a0,a0,0xc
    I_DSLL(c, 6, 6, 12);  // 002d40cc dsll a2,a2,0xc
    I_SRL(c, 1, 1, 20);  // 002d40d0 srl at,at,0x14
    I_SRL(c, 2, 2, 20);  // 002d40d4 srl v0,v0,0x14
    I_DSLL32(c, 1, 1, 4);  // 002d40d8 dsll32 at,at,0x4
    I_DSLL32(c, 2, 2, 4);  // 002d40dc dsll32 v0,v0,0x4
    I_OR(c, 3, 3, 4);  // 002d40e0 or v1,v1,a0
    I_OR(c, 5, 5, 6);  // 002d40e4 or a1,a1,a2
    I_OR(c, 1, 1, 3);  // 002d40e8 or at,at,v1
    I_OR(c, 2, 2, 5);  // 002d40ec or v0,v0,a1
    I_PEXTLH(c, 3, 1, 0);  // 002d40f0 pextlh v1,at,zero
    I_PEXTLH(c, 4, 2, 0);  // 002d40f4 pextlh a0,v0,zero
    I_PSRAW(c, 3, 3, 16);  // 002d40f8 psraw v1,v1,0x10
    I_PSRAW(c, 4, 4, 16);  // 002d40fc psraw a0,a0,0x10
    I_PSUBH(c, 5, 12, 1);  // 002d4100 psubh a1,t4,at
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4104 qmtc2 v1,vf1
    I_PSUBH(c, 6, 12, 2);  // 002d4108 psubh a2,t4,v0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d410c qmtc2 a0,vf2
    I_PSUBH(c, 3, 1, 11);  // 002d4110 psubh v1,at,t3
    I_LW(c, 1, 14, 0);  // 002d4114 lw at,0x0(t6)
    I_PSUBH(c, 4, 2, 11);  // 002d4118 psubh a0,v0,t3
    I_LW(c, 2, 14, 4);  // 002d411c lw v0,0x4(t6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d4120 vitof0.xyz vf1,vf1
    I_AND(c, 3, 3, 10);  // 002d4124 and v1,v1,t2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[2])) * 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d4128 vitof0.xyz vf2,vf2
    I_AND(c, 4, 4, 10);  // 002d412c and a0,a0,t2
    I_AND(c, 5, 5, 10);  // 002d4130 and a1,a1,t2
    I_AND(c, 6, 6, 10);  // 002d4134 and a2,a2,t2
    I_DSRL(c, 3, 3, 15);  // 002d4138 dsrl v1,v1,0xf
    I_DSRL(c, 4, 4, 15);  // 002d413c dsrl a0,a0,0xf
    I_DSRL(c, 5, 5, 14);  // 002d4140 dsrl a1,a1,0xe
    I_DSRL(c, 6, 6, 14);  // 002d4144 dsrl a2,a2,0xe
    I_OR(c, 3, 3, 5);  // 002d4148 or v1,v1,a1
    I_OR(c, 4, 4, 6);  // 002d414c or a0,a0,a2
    I_SQC2(c, 1, 13, 0);  // 002d4150 sqc2 vf1,0x0(t5)
    I_PPACB(c, 3, 0, 3);  // 002d4154 ppacb v1,zero,v1
    I_SQC2(c, 2, 13, 16);  // 002d4158 sqc2 vf2,0x10(t5)
    I_PPACB(c, 4, 0, 4);  // 002d415c ppacb a0,zero,a0
    I_SW(c, 3, 13, 12);  // 002d4160 sw v1,0xc(t5)
    I_ADDI(c, 15, 15, -2);  // 002d4164 addi t7,t7,-0x2
    br = B_GTZ(c, 15);  // 002d4168 bgtz t7,0x002d40a8 /002d416c sw a0,0x1c(t5)
    I_SW(c, 4, 13, 28);
    if (br) { goto L_002d40a8; }
    I_LBU(c, 1, 23, 2);  // 002d4170 lbu at,0x2(s7)
    I_ADDI(c, 13, 16, 8192);  // 002d4174 addi t5,s0,0x2000
    I_LBU(c, 14, 23, 0);  // 002d4178 lbu t6,0x0(s7)
    I_ADDI(c, 15, 23, 4);  // 002d417c addi t7,s7,0x4
    I_SLL(c, 1, 1, 2);  // 002d4180 sll at,at,0x2
    I_LUI(c, 11, 0x2u);  // 002d4184 lui t3,0x2
    I_ADD(c, 15, 15, 1);  // 002d4188 add t7,t7,at
    I_SLL(c, 14, 14, 2);  // 002d418c sll t6,t6,0x2
    I_LW(c, 5, 15, 0);  // 002d4190 lw a1,0x0(t7)
    I_ADD(c, 14, 14, 15);  // 002d4194 add t6,t6,t7
    I_ORI(c, 11, 11, 0x202u);  // 002d4198 ori t3,t3,0x202
    I_ORI(c, 12, 0, 0x700u);  // 002d419c ori t4,zero,0x700
    I_PCPYH(c, 12, 0, 12);  // 002d41a0 pcpyh t4,t4
    I_PEXTLB(c, 5, 11, 5);  // 002d41a4 pextlb a1,t3,a1
    I_ADDI(c, 10, 15, 0);  // 002d41a8 addi t2,t7,0x0
    ;  // 002d41ac nop 
L_002d41b0:;
    br = B_EQ(c, 15, 14);  // 002d41b0 beq t7,t6,0x002d4358 /002d41b4 pextlh at,t4,a1
    I_PEXTLH(c, 1, 12, 5);
    if (br) { goto L_002d4358; }
    I_PSLLW(c, 1, 1, 4);  // 002d41b8 psllw at,at,0x4
    (void)rc::vu0_xfer(false);  // 002d41bc qmtc2 zero,vf0
    I_LW(c, 6, 1, 12);  // 002d41c0 lw a2,0xc(at)
    I_DSRL32(c, 2, 1, 0);  // 002d41c4 dsrl32 v0,at,0x0
    I_LW(c, 7, 2, 12);  // 002d41c8 lw a3,0xc(v0)
    I_PCPYUD(c, 3, 1, 0);  // 002d41cc pcpyud v1,at,zero
    I_LW(c, 8, 3, 12);  // 002d41d0 lw t0,0xc(v1)
    I_DSRL32(c, 4, 5, 16);  // 002d41d4 dsrl32 a0,a1,0x10
    I_LW(c, 5, 15, 4);  // 002d41d8 lw a1,0x4(t7)
    I_AND(c, 6, 6, 7);  // 002d41dc and a2,a2,a3
    I_AND(c, 6, 6, 8);  // 002d41e0 and a2,a2,t0
    I_ADDI(c, 15, 15, 4);  // 002d41e4 addi t7,t7,0x4
    br = B_GTZ(c, 6);  // 002d41e8 bgtz a2,0x002d41b0 /002d41ec pextlb a1,t3,a1
    I_PEXTLB(c, 5, 11, 5);
    if (br) { goto L_002d41b0; }
    I_LQC2(c, 1, 1, 0);  // 002d41f0 lqc2 vf1,0x0(at)
    I_ANDI(c, 6, 19, 0x80u);  // 002d41f4 andi a2,s3,0x80
    I_LQC2(c, 2, 2, 0);  // 002d41f8 lqc2 vf2,0x0(v0)
    I_AND(c, 6, 6, 4);  // 002d41fc and a2,a2,a0
    br = B_GTZ(c, 6);  // 002d4200 bgtz a2,0x002d41b0 /002d4204 lqc2 vf3,0x0(v1)
    I_LQC2(c, 3, 3, 0);
    if (br) { goto L_002d41b0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4208 vsub.xyz vf2,vf2,vf1
    I_ANDI(c, 6, 19, 0x20u);  // 002d420c andi a2,s3,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d4210 vsub.xyz vf3,vf3,vf1
    I_SLTI(c, 6, 6, 1);  // 002d4214 slti a2,a2,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[14].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[14].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[14].u[2])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d4218 vsub.xyz vf4,vf1,vf14
    I_SRL(c, 7, 19, 8);  // 002d421c srl a3,s3,0x8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[15].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[15].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[15].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d4220 vsub.xyz vf5,vf1,vf15
    I_XOR(c, 7, 7, 4);  // 002d4224 xor a3,a3,a0
    rc::cop2(c, 0x4bc21afeu);  // 002d4228 vopmula.xyz ACC,vf3,vf2
    I_ANDI(c, 7, 7, 0x1fu);  // 002d422c andi a3,a3,0x1f
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[2].u[1]) * cop(s.vf[3].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[2].u[2]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[2].u[0]) * cop(s.vf[3].u[1])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d4230 vopmsub.xyz vf6,vf2,vf3
    I_OR(c, 6, 6, 7);  // 002d4234 or a2,a2,a3
    br = B_EQ(c, 6, 0);  // 002d4238 beq a2,zero,0x002d41b0 /002d423c vmul.xyz vf9,vf13,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[13].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[13].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }
    if (br) { goto L_002d41b0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d4240 vmul.xyz vf7,vf4,vf6
    ;  // 002d4244 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d4248 vmul.xyz vf8,vf5,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[14].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[14].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[14].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; status(s); }  // 002d424c vsub.xyz vf10,vf14,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) + cop(s.vf[9].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4250 vadday.x ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[9].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; status(s); }  // 002d4254 vmaddz.x vf9,vf12,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) + cop(s.vf[7].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4258 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[7].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; status(s); }  // 002d425c vmaddz.x vf7,vf12,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) + cop(s.vf[8].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4260 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[8].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; status(s); }  // 002d4264 vmaddz.x vf8,vf12,vf8
    rc::cop2(c, 0x4a093bbcu);  // 002d4268 vdiv Q,vf7x,vf9x
    I_ANDI(c, 9, 19, 0x10u);  // 002d426c andi t1,s3,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) * cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) * cop(s.vf[0].u[3])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d4270 vmulaw.xyz ACC,vf10,vf0
    rc::vu0_sync();  // 002d4274 vnop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d4278 qmfc2 a3,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d427c qmfc2 t0,vf8
    I_DSLL32(c, 7, 7, 0);  // 002d4280 dsll32 a3,a3,0x0
    I_DSLL32(c, 8, 8, 0);  // 002d4284 dsll32 t0,t0,0x0
    br = B_GTZ(c, 9);  // 002d4288 bgtz t1,0x002d42a0 /002d428c xor a2,a3,t0
    I_XOR(c, 6, 7, 8);
    if (br) { goto L_002d42a0; }
    br = B_GEZ(c, 7);  // 002d4290 bgez a3,0x002d41b0 /002d4294 nop
    ;
    if (br) { goto L_002d41b0; }
    br = B_LEZ(c, 8);  // 002d4298 blez t0,0x002d41b0 /002d429c nop
    ;
    if (br) { goto L_002d41b0; }
L_002d42a0:;
    br = B_GEZ(c, 6);  // 002d42a0 bgez a2,0x002d41b0 /002d42a4 nop
    ;
    if (br) { goto L_002d41b0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * copf(s.q)); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d42a8 vmaddq.xyz vf4,vf13,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[16].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d42ac vadd.xyz vf1,vf1,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) - cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) - cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) - cop(s.vf[2].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d42b0 vsub.xyz vf9,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) - cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) - cop(s.vf[2].u[2])); macclr(s, 3); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; status(s); }  // 002d42b4 vsub.xyz vf10,vf4,vf2
    rc::cop2(c, 0x4bc222feu);  // 002d42b8 vopmula.xyz ACC,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[2].u[1]) * cop(s.vf[4].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[2].u[2]) * cop(s.vf[4].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[2].u[0]) * cop(s.vf[4].u[1])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d42bc vopmsub.xyz vf7,vf2,vf4
    rc::cop2(c, 0x4bc41afeu);  // 002d42c0 vopmula.xyz ACC,vf3,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[4].u[1]) * cop(s.vf[3].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[4].u[2]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[4].u[0]) * cop(s.vf[3].u[1])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d42c4 vopmsub.xyz vf8,vf4,vf3
    rc::cop2(c, 0x4bc952feu);  // 002d42c8 vopmula.xyz ACC,vf10,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[9].u[1]) * cop(s.vf[10].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[9].u[2]) * cop(s.vf[10].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[9].u[0]) * cop(s.vf[10].u[1])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d42cc vopmsub.xyz vf9,vf9,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[7].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[7].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d42d0 vmul.xyz vf7,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d42d4 vmul.xyz vf8,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d42d8 vmul.xyz vf9,vf9,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[24].u[0]) - copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[10].u[0] = r0; status(s); }  // 002d42dc vsubq.x vf10,vf24,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) + cop(s.vf[7].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d42e0 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[7].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; status(s); }  // 002d42e4 vmaddz.x vf7,vf12,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) + cop(s.vf[8].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d42e8 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[8].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; status(s); }  // 002d42ec vmaddz.x vf8,vf12,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) + cop(s.vf[9].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d42f0 vadday.x ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[9].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; status(s); }  // 002d42f4 vmaddz.x vf9,vf12,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d42f8 qmfc2 a3,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d42fc qmfc2 t0,vf8
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }  // 002d4300 qmfc2 t1,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[10].u[1]) << 32) | s.vf[10].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[10].u[3]) << 32) | s.vf[10].u[2]; }  // 002d4304 qmfc2 a2,vf10
    I_DSLL32(c, 7, 7, 0);  // 002d4308 dsll32 a3,a3,0x0
    I_DSLL32(c, 8, 8, 0);  // 002d430c dsll32 t0,t0,0x0
    br = B_LTZ(c, 7);  // 002d4310 bltz a3,0x002d41b0 /002d4314 dsll32 t1,t1,0x0
    I_DSLL32(c, 9, 9, 0);
    if (br) { goto L_002d41b0; }
    br = B_LTZ(c, 8);  // 002d4318 bltz t0,0x002d41b0 /002d431c dsll32 a2,a2,0x0
    I_DSLL32(c, 6, 6, 0);
    if (br) { goto L_002d41b0; }
    br = B_LTZ(c, 9);  // 002d4320 bltz t1,0x002d41b0 /002d4324 nop
    ;
    if (br) { goto L_002d41b0; }
    br = B_LEZ(c, 6);  // 002d4328 blez a2,0x002d41b0 /002d432c nop
    ;
    if (br) { goto L_002d41b0; }
    I_ADDI(c, 22, 4, 4096);  // 002d4330 addi s6,a0,0x1000
    I_ADDI(c, 21, 24, 0);  // 002d4334 addi s5,t8,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[24].u[0] = r0; status(s); }  // 002d4338 vaddq.x vf24,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) + cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) + cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) + cop(s.vf[1].u[2])); macclr(s, 3); s.vf[25].u[0] = r0; s.vf[25].u[1] = r1; s.vf[25].u[2] = r2; status(s); }  // 002d433c vadd.xyz vf25,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[6].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[6].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[26].u[0] = r0; s.vf[26].u[1] = r1; s.vf[26].u[2] = r2; status(s); }  // 002d4340 vadd.xyz vf26,vf6,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[1].u[2])); macclr(s, 3); s.vf[27].u[0] = r0; s.vf[27].u[1] = r1; s.vf[27].u[2] = r2; status(s); }  // 002d4344 vadd.xyz vf27,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) + cop(s.vf[1].u[2])); macclr(s, 3); s.vf[28].u[0] = r0; s.vf[28].u[1] = r1; s.vf[28].u[2] = r2; status(s); }  // 002d4348 vadd.xyz vf28,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) + cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) + cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) + cop(s.vf[1].u[2])); macclr(s, 3); s.vf[29].u[0] = r0; s.vf[29].u[1] = r1; s.vf[29].u[2] = r2; status(s); }  // 002d434c vadd.xyz vf29,vf3,vf1
    ;  // 002d4350 j 0x002d41b0 /002d4354 nop
    goto L_002d41b0;
L_002d4358:;
    br = B_NE(c, 20, 0);  // 002d4358 bne s4,zero,0x002d4798 /002d435c nop
    ;
    if (br) { goto L_002d4798; }
    br = B_EQ(c, 10, 0);  // 002d4360 beq t2,zero,0x002d3f70 /002d4364 lbu v1,0x3(s7)
    I_LBU(c, 3, 23, 3);
    if (br) { goto L_002d3f70; }
    I_ADDI(c, 1, 10, 0);  // 002d4368 addi at,t2,0x0
    I_ADDI(c, 2, 15, 0);  // 002d436c addi v0,t7,0x0
    br = B_EQ(c, 3, 0);  // 002d4370 beq v1,zero,0x002d3f70 /002d4374 sll t6,v1,0x2
    I_SLL(c, 14, 3, 2);
    if (br) { goto L_002d3f70; }
L_002d4378:;
    I_LBU(c, 4, 1, 2);  // 002d4378 lbu a0,0x2(at)
    I_ADDI(c, 3, 3, -1);  // 002d437c addi v1,v1,-0x1
    I_LBU(c, 5, 2, 0);  // 002d4380 lbu a1,0x0(v0)
    I_ADDI(c, 2, 2, 1);  // 002d4384 addi v0,v0,0x1
    I_SB(c, 4, 1, 1);  // 002d4388 sb a0,0x1(at)
    I_SB(c, 5, 1, 2);  // 002d438c sb a1,0x2(at)
    br = B_NE(c, 3, 0);  // 002d4390 bne v1,zero,0x002d4378 /002d4394 addi at,at,0x4
    I_ADDI(c, 1, 1, 4);
    if (br) { goto L_002d4378; }
    I_LW(c, 5, 10, 0);  // 002d4398 lw a1,0x0(t2)
    I_ADDI(c, 15, 10, 0);  // 002d439c addi t7,t2,0x0
    I_ADD(c, 14, 14, 15);  // 002d43a0 add t6,t6,t7
    I_ADDI(c, 10, 0, 0);  // 002d43a4 addi t2,zero,0x0
    I_PEXTLB(c, 5, 11, 5);  // 002d43a8 j 0x002d41b0 /002d43ac pextlb a1,t3,a1
    goto L_002d41b0;
L_002d43b0:;
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[24].u[1]) << 32) | s.vf[24].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[24].u[3]) << 32) | s.vf[24].u[2]; }  // 002d43b0 qmfc2 v0,vf24
    I_DSLL32(c, 3, 10, 0);  // 002d43b4 dsll32 v1,t2,0x0
    I_DSLL32(c, 2, 2, 0);  // 002d43b8 dsll32 v0,v0,0x0
    I_DSUB(c, 2, 2, 3);  // 002d43bc dsub v0,v0,v1
    br = B_GTZ(c, 2);  // 002d43c0 bgtz v0,0x002d3f88 /002d43c4 lui t6,0x1001
    I_LUI(c, 14, 0x1001u);
    if (br) { goto L_002d3f88; }
L_002d43c8:;
    I_LW(c, 2, 14, -11264);  // 002d43c8 lw v0,-0x2c00(t6)
    I_ANDI(c, 2, 2, 0x100u);  // 002d43cc andi v0,v0,0x100
    ;  // 002d43d0 nop 
    ;  // 002d43d4 nop 
    ;  // 002d43d8 nop 
    ;  // 002d43dc nop 
    br = B_NE(c, 2, 0);  // 002d43e0 bne v0,zero,0x002d43c8 /002d43e4 nop
    ;
    if (br) { goto L_002d43c8; }
L_002d43e8:;
    I_LW(c, 15, 28, static_cast<int32_t>(G.moby_list - t.gp));  // 002d43e8 lw t7,0x356c(gp)
    ;  // 002d43ec nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[13].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) * cop(s.vf[13].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[13].u[2]) * cop(s.vf[13].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d43f0 vmul.xyz vf3,vf13,vf13
    I_LHU(c, 3, 16, 14340);  // 002d43f4 lhu v1,0x3804(s0)
    I_ADDI(c, 1, 16, 14344);  // 002d43f8 addi at,s0,0x3808
    I_ADDI(c, 2, 16, 14340);  // 002d43fc addi v0,s0,0x3804
    I_PEXTLB(c, 3, 0, 3);  // 002d4400 pextlb v1,zero,v1
    I_ADDI(c, 21, 0, 0);  // 002d4404 addi s5,zero,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) + cop(s.vf[3].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4408 vadday.x ACC,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[3].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; status(s); }  // 002d440c vmaddz.x vf3,vf12,vf3
    I_PSRAH(c, 3, 3, 2);  // 002d4410 psrah v1,v1,0x2
    I_LW(c, 5, 1, 0);  // 002d4414 lw a1,0x0(at)
    rc::cop2(c, 0x4a6303bcu);  // 002d4418 vdiv Q,vf0w,vf3x
    I_SW(c, 3, 16, 14336);  // 002d441c sw v1,0x3800(s0)
L_002d4420:;
    I_LHU(c, 4, 1, 4);  // 002d4420 lhu a0,0x4(at)
    I_LUI(c, 6, 0x3f80u);  // 002d4424 lui a2,0x3f80
    br = B_EQ(c, 5, 6);  // 002d4428 beq a1,a2,0x002d4450 /002d442c addi at,at,0x8
    I_ADDI(c, 1, 1, 8);
    if (br) { goto L_002d4450; }
    I_PEXTLB(c, 4, 0, 4);  // 002d4430 pextlb a0,zero,a0
    I_PSRAH(c, 4, 4, 2);  // 002d4434 psrah a0,a0,0x2
    br = B_EQ(c, 3, 4);  // 002d4438 beq v1,a0,0x002d4420 /002d443c lw a1,0x0(at)
    I_LW(c, 5, 1, 0);
    if (br) { goto L_002d4420; }
    I_SW(c, 4, 2, 0);  // 002d4440 sw a0,0x0(v0)
    I_OR(c, 3, 4, 0);  // 002d4444 move v1,a0
    I_ADDI(c, 2, 2, 4);  // 002d4448 j 0x002d4420 /002d444c addi v0,v0,0x4
    goto L_002d4420;
L_002d4450:;
    rc::cop2(c, 0x4a0003bfu);  // 002d4450 vwaitq 
    I_ADDI(c, 25, 16, 14332);  // 002d4454 addi t9,s0,0x37fc
    I_ADDI(c, 1, 0, -1);  // 002d4458 addi at,zero,-0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[13].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[13].u[2]) * copf(s.q)); macclr(s, 3); s.vf[21].u[0] = r0; s.vf[21].u[1] = r1; s.vf[21].u[2] = r2; status(s); }  // 002d445c vmulq.xyz vf21,vf13,Q
    I_SW(c, 1, 2, 0);  // 002d4460 sw at,0x0(v0)
    I_PCPYLD(c, 15, 15, 0);  // 002d4464 pcpyld t7,t7,zero
L_002d4468:;
    I_LW(c, 3, 25, 4);  // 002d4468 lw v1,0x4(t9)
    c.set32(23, static_cast<int32_t>(hi(G.coll_grid)));  // 002d446c lui s7,0x1e
    I_ADDIU(c, 23, 23, lo(G.coll_grid));  // 002d4470 addiu s7,s7,-0x10a0
    I_ADDI(c, 25, 25, 4);  // 002d4474 addi t9,t9,0x4
    I_SRL(c, 2, 3, 8);  // 002d4478 srl v0,v1,0x8
    I_ANDI(c, 1, 3, 0xffffu);  // 002d447c andi at,v1,0xffff
    I_ADD(c, 2, 2, 23);  // 002d4480 add v0,v0,s7
    I_SLL(c, 1, 1, 2);  // 002d4484 sll at,at,0x2
    br = B_LTZ(c, 3);  // 002d4488 bltz v1,0x002d4ba0 /002d448c add v1,v0,at
    I_ADD(c, 3, 2, 1);
    if (br) { goto L_002d4ba0; }
    I_LHU(c, 1, 3, 0);  // 002d4490 lhu at,0x0(v1)
    I_ADDI(c, 23, 23, 16384);  // 002d4494 addi s7,s7,0x4000
    I_LBU(c, 2, 3, 2);  // 002d4498 lbu v0,0x2(v1)
    I_SLL(c, 1, 1, 5);  // 002d449c sll at,at,0x5
    I_SLL(c, 2, 2, 1);  // 002d44a0 sll v0,v0,0x1
    I_ADD(c, 23, 23, 1);  // 002d44a4 add s7,s7,at
    I_ADD(c, 2, 2, 23);  // 002d44a8 add v0,v0,s7
    I_SW(c, 2, 25, 0);  // 002d44ac sw v0,0x0(t9)
L_002d44b0:;
    I_LHU(c, 24, 23, 0);  // 002d44b0 lhu t8,0x0(s7)
    I_PCPYUD(c, 2, 15, 0);  // 002d44b4 pcpyud v0,t7,zero
    I_LW(c, 1, 25, 0);  // 002d44b8 lw at,0x0(t9)
    I_SLL(c, 24, 24, 8);  // 002d44bc sll t8,t8,0x8
    br = B_EQ(c, 23, 1);  // 002d44c0 beq s7,at,0x002d4468 /002d44c4 add t8,t8,v0
    I_ADD(c, 24, 24, 2);
    if (br) { goto L_002d4468; }
    I_LQC2(c, 1, 24, 0);  // 002d44c8 lqc2 vf1,0x0(t8)
    I_ADDI(c, 23, 23, 2);  // 002d44cc addi s7,s7,0x2
    br = B_EQ(c, 24, 18);  // 002d44d0 beq t8,s2,0x002d44b0 /002d44d4 andi at,s3,0x9
    I_ANDI(c, 1, 19, 0x9u);
    if (br) { goto L_002d44b0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[30].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[30].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d44d8 vsub.xyz vf2,vf1,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[1].u[3]) * cop(s.vf[1].u[3])); s.vf[3].u[3] = r3; status(s); }  // 002d44dc vmul.w vf3,vf1,vf1
    I_LHU(c, 2, 24, 52);  // 002d44e0 lhu v0,0x34(t8)
    I_SLTI(c, 1, 1, 1);  // 002d44e4 slti at,at,0x1
    I_LW(c, 20, 24, 152);  // 002d44e8 lw s4,0x98(t8)
    ;  // 002d44ec nop 
    I_ANDI(c, 2, 2, 0x4000u);  // 002d44f0 andi v0,v0,0x4000
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[21].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[21].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[21].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d44f4 vmul.xyz vf2,vf2,vf21
    I_OR(c, 1, 1, 2);  // 002d44f8 or at,at,v0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[2].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d44fc vadday.x ACC,vf2,vf2
    br = B_EQ(c, 1, 0);  // 002d4500 beq at,zero,0x002d44b0 /002d4504 vmaddz.x vf2,vf12,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[2].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[2].u[0] = r0; status(s); }
    if (br) { goto L_002d44b0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[2].u[0], s.vf[0].u[0]); s.vf[2].u[0] = r0; }  // 002d4508 vmax.x vf2,vf2,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[2].u[0], s.vf[24].u[0]); s.vf[2].u[0] = r0; }  // 002d450c vmini.x vf2,vf2,vf24
    rc::cop2(c, 0x4bc0f2bcu);  // 002d4510 vadda.xyz ACC,vf30,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[2].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4514 vmaddx.xyz vf2,vf13,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4518 vsub.xyz vf2,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d451c vmul.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[3].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4520 vsubaw.x ACC,vf2,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[2].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4524 vmadday.x ACC,vf12,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[2].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[2].u[0] = r0; status(s); }  // 002d4528 vmaddz.x vf2,vf12,vf2
    I_ANDI(c, 5, 19, 0x4u);  // 002d452c andi a1,s3,0x4
    I_SLTI(c, 5, 5, 1);  // 002d4530 slti a1,a1,0x1
    c.set32(10, static_cast<int32_t>(hi(G.coll_out)));  // 002d4534 lui t2,0x1c
    I_ADDIU(c, 10, 10, lo(G.coll_out));  // 002d4538 addiu t2,t2,-0x700
    I_SLL(c, 5, 5, 1);  // 002d453c sll a1,a1,0x1
    br = B_EQ(c, 20, 0);  // 002d4540 beq s4,zero,0x002d44b0 /002d4544 add a1,a1,s4
    I_ADD(c, 5, 5, 20);
    if (br) { goto L_002d44b0; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d4548 qmfc2 at,vf2
    ;  // 002d454c nop 
    I_DSRL32(c, 7, 19, 0);  // 002d4550 dsrl32 a3,s3,0x0
    I_LW(c, 3, 24, 160);  // 002d4554 lw v1,0xa0(t8)
    I_DSLL32(c, 1, 1, 0);  // 002d4558 dsll32 at,at,0x0
    ;  // 002d455c nop 
    br = B_GTZ(c, 1);  // 002d4560 bgtz at,0x002d44b0 /002d4564 nop
    ;
    if (br) { goto L_002d44b0; }
    I_SW(c, 7, 24, 160);  // 002d4568 sw a3,0xa0(t8)
    ;  // 002d456c nop 
    br = B_EQ(c, 3, 7);  // 002d4570 beq v1,a3,0x002d44b0 /002d4574 lhu a1,0x0(a1)
    I_LHU(c, 5, 5, 0);
    if (br) { goto L_002d44b0; }
    I_LW(c, 2, 20, 12);  // 002d4578 lw v0,0xc(s4)
    I_ANDI(c, 1, 19, 0x2u);  // 002d457c andi at,s3,0x2
    br = B_EQ(c, 5, 0);  // 002d4580 beq a1,zero,0x002d4608 /002d4584 slti at,at,0x1
    I_SLTI(c, 1, 1, 1);
    if (br) { goto L_002d4608; }
    br = B_EQ(c, 1, 2);  // 002d4588 beq at,v0,0x002d44b0 /002d458c lw v1,0xac(t8)
    I_LW(c, 3, 24, 172);
    if (br) { goto L_002d44b0; }
    I_LW(c, 1, 10, 8);  // 002d4590 lw at,0x8(t2)
    I_ADDI(c, 2, 0, 8);  // 002d4594 addi v0,zero,0x8
    I_LW(c, 16, 10, 4);  // 002d4598 lw s0,0x4(t2)
    ;  // 002d459c nop 
L_002d45a0:;
    I_LW(c, 6, 1, 0);  // 002d45a0 lw a2,0x0(at)
    I_ADDI(c, 1, 1, 8);  // 002d45a4 addi at,at,0x8
    I_ADDI(c, 2, 2, -1);  // 002d45a8 addi v0,v0,-0x1
    ;  // 002d45ac nop 
    br = B_EQ(c, 6, 3);  // 002d45b0 beq a2,v1,0x002d4608 /002d45b4 nop
    ;
    if (br) { goto L_002d4608; }
    br = B_GTZ(c, 2);  // 002d45b8 bgtz v0,0x002d45a0 /002d45bc addi s0,s0,0x800
    I_ADDI(c, 16, 16, 2048);
    if (br) { goto L_002d45a0; }
    I_LW(c, 2, 10, 12);  // 002d45c0 lw v0,0xc(t2)
    I_LW(c, 6, 10, 4);  // 002d45c4 lw a2,0x4(t2)
    I_ADDI(c, 1, 2, 1);  // 002d45c8 addi at,v0,0x1
    I_LW(c, 4, 10, 8);  // 002d45cc lw a0,0x8(t2)
    I_ANDI(c, 1, 1, 0x7u);  // 002d45d0 andi at,at,0x7
    I_SW(c, 1, 10, 12);  // 002d45d4 sw at,0xc(t2)
    I_SLL(c, 1, 2, 3);  // 002d45d8 sll at,v0,0x3
    I_SLL(c, 2, 2, 11);  // 002d45dc sll v0,v0,0xb
    I_ADD(c, 4, 4, 1);  // 002d45e0 add a0,a0,at
    I_ADD(c, 6, 6, 2);  // 002d45e4 add a2,a2,v0
    I_SW(c, 3, 4, 0);  // 002d45e8 sw v1,0x0(a0)
    I_SW(c, 7, 4, 4);  // 002d45ec sw a3,0x4(a0)
    setw(c, 31, F + 0x978u);  // 002d45f0 jal 0x0030b358 /002d45f4 addi a0,t8,0x0
    I_ADDI(c, 4, 24, 0);
    rc::call(c, t.f.coll_moby_test);
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[30].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[30].u[2])); macclr(s, 3); s.vf[13].u[0] = r0; s.vf[13].u[1] = r1; s.vf[13].u[2] = r2; status(s); }  // 002d45f8 vsub.xyz vf13,vf31,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[3])); macclr(s, 3); s.vf[12].u[0] = r0; s.vf[12].u[1] = r1; s.vf[12].u[2] = r2; status(s); }  // 002d45fc vaddw.xyz vf12,vf0,vf0
    I_LUI(c, 16, 0x7000u);  // 002d4600 lui s0,0x7000
    ;  // 002d4604 nop 
L_002d4608:;
    I_LQC2(c, 16, 24, 16);  // 002d4608 lqc2 vf16,0x10(t8)
    I_LQC2(c, 17, 24, 192);  // 002d460c lqc2 vf17,0xc0(t8)
    I_LQC2(c, 18, 24, 208);  // 002d4610 lqc2 vf18,0xd0(t8)
    I_LQC2(c, 19, 24, 224);  // 002d4614 lqc2 vf19,0xe0(t8)
    I_LW(c, 2, 24, 44);  // 002d4618 lw v0,0x2c(t8)
    ;  // 002d461c nop 
    I_LW(c, 15, 20, 12);  // 002d4620 lw t7,0xc(s4)
    I_LUI(c, 1, 0x4480u);  // 002d4624 lui at,0x4480
    I_LW(c, 3, 24, 156);  // 002d4628 lw v1,0x9c(t8)
    ;  // 002d462c nop 
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4630 qmtc2 at,vf1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[22].u[0] = static_cast<uint32_t>(g.lo); s.vf[22].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[22].u[2] = static_cast<uint32_t>(g.hi); s.vf[22].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4634 qmtc2 v0,vf22
    br = B_EQ(c, 15, 0);  // 002d4638 beq t7,zero,0x002d4798 /002d463c vmulx.xyz vf16,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; status(s); }
    if (br) { goto L_002d4798; }
    br = B_LTZ(c, 3);  // 002d4640 bltz v1,0x002d4798 /002d4644 nop
    ;
    if (br) { goto L_002d4798; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[30].u[0]) - cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[30].u[1]) - cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[30].u[2]) - cop(s.vf[16].u[2])); macclr(s, 3); s.vf[14].u[0] = r0; s.vf[14].u[1] = r1; s.vf[14].u[2] = r2; status(s); }  // 002d4648 vsub.xyz vf14,vf30,vf16
    I_LUI(c, 13, 0x7000u);  // 002d464c lui t5,0x7000
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[16].u[2])); macclr(s, 3); s.vf[15].u[0] = r0; s.vf[15].u[1] = r1; s.vf[15].u[2] = r2; status(s); }  // 002d4650 vsub.xyz vf15,vf31,vf16
    I_ORI(c, 13, 13, 0x1fe0u);  // 002d4654 ori t5,t5,0x1fe0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) * cop(s.vf[22].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) * cop(s.vf[22].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[17].u[2]) * cop(s.vf[22].u[0])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d4658 vmulx.xyz vf3,vf17,vf22
    I_LW(c, 11, 20, 4);  // 002d465c lw t3,0x4(s4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[18].u[0]) * cop(s.vf[22].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[18].u[1]) * cop(s.vf[22].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[18].u[2]) * cop(s.vf[22].u[0])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d4660 vmulx.xyz vf4,vf18,vf22
    I_LUI(c, 12, 0x80u);  // 002d4664 lui t4,0x80
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[19].u[0]) * cop(s.vf[22].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[19].u[1]) * cop(s.vf[22].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[19].u[2]) * cop(s.vf[22].u[0])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d4668 vmulx.xyz vf5,vf19,vf22
    I_ORI(c, 12, 12, 0x8080u);  // 002d466c ori t4,t4,0x8080
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[14].u[0], s.vf[15].u[0]); const uint32_t r1 = fmin_u(s.vf[14].u[1], s.vf[15].u[1]); const uint32_t r2 = fmin_u(s.vf[14].u[2], s.vf[15].u[2]); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; }  // 002d4670 vmini.xyz vf10,vf14,vf15
    I_ADDI(c, 11, 11, 16);  // 002d4674 addi t3,t3,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[14].u[0], s.vf[15].u[0]); const uint32_t r1 = fmax_u(s.vf[14].u[1], s.vf[15].u[1]); const uint32_t r2 = fmax_u(s.vf[14].u[2], s.vf[15].u[2]); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; }  // 002d4678 vmax.xyz vf11,vf14,vf15
    I_ADD(c, 14, 20, 11);  // 002d467c add t6,s4,t3
    I_PEXTLB(c, 12, 12, 0);  // 002d4680 pextlb t4,t4,zero
    I_PEXTLH(c, 12, 12, 0);  // 002d4684 pextlh t4,t4,zero
    I_LD(c, 1, 14, 0);  // 002d4688 ld at,0x0(t6)
    I_LD(c, 2, 14, 8);  // 002d468c ld v0,0x8(t6)
    I_PEXTLH(c, 1, 1, 0);  // 002d4690 pextlh at,at,zero
    I_PEXTLH(c, 2, 2, 0);  // 002d4694 pextlh v0,v0,zero
    I_PSRAW(c, 1, 1, 16);  // 002d4698 psraw at,at,0x10
    I_PSRAW(c, 2, 2, 16);  // 002d469c psraw v0,v0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d46a0 qmtc2 at,vf1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d46a4 qmtc2 v0,vf2
L_002d46a8:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d46a8 vitof0.xyz vf1,vf1
    I_LD(c, 1, 14, 16);  // 002d46ac ld at,0x10(t6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[2])) * 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d46b0 vitof0.xyz vf2,vf2
    I_LD(c, 2, 14, 24);  // 002d46b4 ld v0,0x18(t6)
    I_PEXTLH(c, 1, 1, 0);  // 002d46b8 pextlh at,at,zero
    I_PEXTLH(c, 2, 2, 0);  // 002d46bc pextlh v0,v0,zero
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d46c0 vmulax.xyz ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[4].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d46c4 vmadday.xyz ACC,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[5].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[5].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[5].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d46c8 vmaddz.xyz vf1,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[2].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d46cc vmulax.xyz ACC,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[4].u[2]) * cop(s.vf[2].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d46d0 vmadday.xyz ACC,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[5].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[5].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[5].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d46d4 vmaddz.xyz vf2,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[10].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[10].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d46d8 vsub.xyz vf6,vf1,vf10
    I_ADDI(c, 13, 13, 32);  // 002d46dc addi t5,t5,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d46e0 vsub.xyz vf7,vf11,vf1
    I_ADDI(c, 14, 14, 16);  // 002d46e4 addi t6,t6,0x10
    I_SQC2(c, 1, 13, 0);  // 002d46e8 sqc2 vf1,0x0(t5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[10].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) - cop(s.vf[10].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d46ec vsub.xyz vf8,vf2,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) - cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) - cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) - cop(s.vf[2].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d46f0 vsub.xyz vf9,vf11,vf2
    I_SQC2(c, 2, 13, 16);  // 002d46f4 sqc2 vf2,0x10(t5)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 002d46f8 qmfc2 a2,vf6
    I_PSRAW(c, 1, 1, 16);  // 002d46fc psraw at,at,0x10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d4700 qmfc2 a3,vf7
    I_PSRAW(c, 2, 2, 16);  // 002d4704 psraw v0,v0,0x10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d4708 qmfc2 t0,vf8
    I_PAND(c, 6, 6, 12);  // 002d470c pand a2,a2,t4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }  // 002d4710 qmfc2 t1,vf9
    I_PAND(c, 7, 7, 12);  // 002d4714 pand a3,a3,t4
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4718 qmtc2 at,vf1
    I_PAND(c, 8, 8, 12);  // 002d471c pand t0,t0,t4
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4720 qmtc2 v0,vf2
    I_PAND(c, 9, 9, 12);  // 002d4724 pand t1,t1,t4
    I_PSRLW(c, 6, 6, 31);  // 002d4728 psrlw a2,a2,0x1f
    I_PSRLW(c, 7, 7, 30);  // 002d472c psrlw a3,a3,0x1e
    I_PSRLW(c, 8, 8, 31);  // 002d4730 psrlw t0,t0,0x1f
    I_PSRLW(c, 9, 9, 30);  // 002d4734 psrlw t1,t1,0x1e
    I_POR(c, 6, 6, 7);  // 002d4738 por a2,a2,a3
    I_POR(c, 8, 8, 9);  // 002d473c por t0,t0,t1
    I_PPACH(c, 6, 0, 6);  // 002d4740 ppach a2,zero,a2
    I_PPACH(c, 8, 0, 8);  // 002d4744 ppach t0,zero,t0
    I_PPACB(c, 6, 0, 6);  // 002d4748 ppacb a2,zero,a2
    I_PPACB(c, 8, 0, 8);  // 002d474c ppacb t0,zero,t0
    I_SW(c, 6, 13, 12);  // 002d4750 sw a2,0xc(t5)
    I_ADDI(c, 15, 15, -16);  // 002d4754 addi t7,t7,-0x10
    br = B_GTZ(c, 15);  // 002d4758 bgtz t7,0x002d46a8 /002d475c sw t0,0x1c(t5)
    I_SW(c, 8, 13, 28);
    if (br) { goto L_002d46a8; }
    I_LW(c, 1, 20, 12);  // 002d4760 lw at,0xc(s4)
    I_LUI(c, 13, 0x7000u);  // 002d4764 lui t5,0x7000
    I_LW(c, 14, 20, 8);  // 002d4768 lw t6,0x8(s4)
    I_ADD(c, 15, 20, 11);  // 002d476c add t7,s4,t3
    I_ADD(c, 15, 15, 1);  // 002d4770 add t7,t7,at
    I_LUI(c, 11, 0x2u);  // 002d4774 lui t3,0x2
    I_LW(c, 5, 15, 0);  // 002d4778 lw a1,0x0(t7)
    I_ADD(c, 14, 14, 15);  // 002d477c add t6,t6,t7
    I_ORI(c, 11, 11, 0x202u);  // 002d4780 ori t3,t3,0x202
    I_ORI(c, 12, 0, 0x700u);  // 002d4784 ori t4,zero,0x700
    I_PCPYH(c, 12, 0, 12);  // 002d4788 pcpyh t4,t4
    I_PEXTLB(c, 5, 11, 5);  // 002d478c pextlb a1,t3,a1
    I_ORI(c, 13, 13, 0x2000u);  // 002d4790 j 0x002d41b0 /002d4794 ori t5,t5,0x2000
    goto L_002d41b0;
L_002d4798:;
    I_LW(c, 1, 20, 4);  // 002d4798 lw at,0x4(s4)
    I_ANDI(c, 2, 19, 0x2u);  // 002d479c andi v0,s3,0x2
    br = B_GTZ(c, 2);  // 002d47a0 bgtz v0,0x002d44b0 /002d47a4 addi t7,s4,0x10
    I_ADDI(c, 15, 20, 16);
    if (br) { goto L_002d44b0; }
    br = B_EQ(c, 1, 0);  // 002d47a8 beq at,zero,0x002d44b0 /002d47ac addi t6,zero,0x0
    I_ADDI(c, 14, 0, 0);
    if (br) { goto L_002d44b0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) - cop(s.vf[0].u[3])); s.vf[12].u[3] = r3; status(s); }  // 002d47b0 vsub.w vf12,vf0,vf0
    I_ANDI(c, 13, 19, 0x4u);  // 002d47b4 andi t5,s3,0x4
    I_SLTI(c, 13, 13, 1);  // 002d47b8 slti t5,t5,0x1
    I_LW(c, 12, 24, 156);  // 002d47bc lw t4,0x9c(t8)
    I_ADDI(c, 13, 13, 1);  // 002d47c0 addi t5,t5,0x1
    ;  // 002d47c4 nop 
L_002d47c8:;
    br = B_LTZ(c, 14);  // 002d47c8 bltz t6,0x002d44b0 /002d47cc andi at,t4,0x1
    I_ANDI(c, 1, 12, 0x1u);
    if (br) { goto L_002d44b0; }
    I_SRL(c, 12, 12, 1);  // 002d47d0 srl t4,t4,0x1
    I_LH(c, 14, 15, 2);  // 002d47d4 lh t6,0x2(t7)
    I_LB(c, 2, 15, 0);  // 002d47d8 lb v0,0x0(t7)
    I_ADDI(c, 15, 15, 32);  // 002d47dc addi t7,t7,0x20
    br = B_GTZ(c, 1);  // 002d47e0 bgtz at,0x002d47c8 /002d47e4 and at,t5,t6
    I_AND(c, 1, 13, 14);
    if (br) { goto L_002d47c8; }
    br = B_EQ(c, 1, 0);  // 002d47e8 beq at,zero,0x002d47c8 /002d47ec addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d47c8; }
    br = B_EQ(c, 2, 0);  // 002d47f0 beq v0,zero,0x002d4a68 /002d47f4 addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d4a68; }
    br = B_EQ(c, 2, 0);  // 002d47f8 beq v0,zero,0x002d4a30 /002d47fc addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d4a30; }
    br = B_EQ(c, 2, 0);  // 002d4800 beq v0,zero,0x002d4a00 /002d4804 addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d4a00; }
    I_LH(c, 1, 15, -28);  // 002d4808 lh at,-0x1c(t7)
    I_LH(c, 2, 15, -26);  // 002d480c lh v0,-0x1a(t7)
    I_SLL(c, 1, 1, 4);  // 002d4810 sll at,at,0x4
    I_SLL(c, 2, 2, 4);  // 002d4814 sll v0,v0,0x4
    I_ADD(c, 1, 16, 1);  // 002d4818 add at,s0,at
    I_ADD(c, 2, 16, 2);  // 002d481c add v0,s0,v0
    I_LQC2(c, 1, 1, 0);  // 002d4820 lqc2 vf1,0x0(at)
    I_LQC2(c, 2, 2, 0);  // 002d4824 lqc2 vf2,0x0(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[22].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[22].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[22].u[0])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4828 vmulx.xyz vf1,vf1,vf22
    I_LQC2(c, 10, 15, -32);  // 002d482c lqc2 vf10,-0x20(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[22].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[22].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[22].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4830 vmulx.xyz vf2,vf2,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) * cop(s.vf[22].u[0])); s.vf[10].u[3] = r3; status(s); }  // 002d4834 vmulx.w vf10,vf10,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[17].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d4838 vmulax.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[18].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[18].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[18].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d483c vmadday.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[19].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[19].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[19].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4840 vmaddz.xyz vf1,vf19,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[10].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[10].u[0] = r0; status(s); }  // 002d4844 vaddw.x vf10,vf0,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[17].u[2]) * cop(s.vf[2].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d4848 vmulax.xyz ACC,vf17,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[18].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[18].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[18].u[2]) * cop(s.vf[2].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d484c vmadday.xyz ACC,vf18,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[19].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[19].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[19].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4850 vmaddz.xyz vf2,vf19,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[10].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[10].u[0] = r0; status(s); }  // 002d4854 vmul.x vf10,vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4858 vsub.xyz vf2,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[16].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d485c vadd.xyz vf1,vf1,vf16
L_002d4860:;
    rc::cop2(c, 0x4bcd12feu);  // 002d4860 vopmula.xyz ACC,vf2,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[13].u[1]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[13].u[2]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[13].u[0]) * cop(s.vf[2].u[1])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d4864 vopmsub.xyz vf3,vf13,vf2
    rc::cop2(c, 0x4bc26afeu);  // 002d4868 vopmula.xyz ACC,vf13,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[2].u[1]) * cop(s.vf[13].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[2].u[2]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[2].u[0]) * cop(s.vf[13].u[1])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d486c vopmsub.xyz vf4,vf2,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[3].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d4870 vmul.xyz vf9,vf3,vf3
    ;  // 002d4874 nop 
    rc::cop2(c, 0x4bc36afeu);  // 002d4878 vopmula.xyz ACC,vf13,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[3].u[1]) * cop(s.vf[13].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[3].u[2]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[3].u[0]) * cop(s.vf[13].u[1])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d487c vopmsub.xyz vf7,vf3,vf13
    rc::cop2(c, 0x4bc412feu);  // 002d4880 vopmula.xyz ACC,vf2,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[4].u[1]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[4].u[2]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[4].u[0]) * cop(s.vf[2].u[1])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d4884 vopmsub.xyz vf8,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) - cop(s.vf[12].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) - cop(s.vf[12].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) - cop(s.vf[12].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d4888 vsub.xyz vf5,vf9,vf12
    rc::vu0_sync();  // 002d488c vnop 
    rc::vu0_sync();  // 002d4890 vnop 
    rc::vu0_sync();  // 002d4894 vnop 
    rc::vu0_sync();  // 002d4898 vnop 
    rc::cop2(c, 0x48418800u);  // 002d489c cfc2 at,vc1
    I_ANDI(c, 1, 1, 0xe0u);  // 002d48a0 andi at,at,0xe0
    I_ORI(c, 2, 0, 0xe0u);  // 002d48a4 ori v0,zero,0xe0
    br = B_EQ(c, 1, 2);  // 002d48a8 beq at,v0,0x002d49c0 /002d48ac vmove.xyz vf6,vf30
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[30].u[0], s.vf[30].u[1], s.vf[30].u[2], s.vf[30].u[3]}; s.vf[6].u[0] = f[0]; s.vf[6].u[1] = f[1]; s.vf[6].u[2] = f[2]; }
    if (br) { goto L_002d49c0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[30].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[30].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[30].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d48b0 vsub.xyz vf5,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[30].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[30].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d48b4 vsub.xyz vf6,vf1,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) + cop(s.vf[9].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d48b8 vadday.x ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[9].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; status(s); }  // 002d48bc vmaddz.x vf9,vf12,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) * cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[7].u[1]) * cop(s.vf[5].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[7].u[2]) * cop(s.vf[5].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d48c0 vmul.xyz vf7,vf7,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d48c4 vmul.xyz vf8,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) + cop(s.vf[7].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d48c8 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[7].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; status(s); }  // 002d48cc vmaddz.x vf7,vf12,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) + cop(s.vf[8].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d48d0 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[8].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; status(s); }  // 002d48d4 vmaddz.x vf8,vf12,vf8
    rc::cop2(c, 0x4a093bbcu);  // 002d48d8 vdiv Q,vf7x,vf9x
    rc::cop2(c, 0x4a0003bfu);  // 002d48dc vwaitq 
    rc::cop2(c, 0x4bc00abcu);  // 002d48e0 vadda.xyz ACC,vf1,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[2].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[2].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[2].u[2]) * copf(s.q)); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d48e4 vmaddq.xyz vf3,vf2,Q
    rc::cop2(c, 0x4a0943bcu);  // 002d48e8 vdiv Q,vf8x,vf9x
    rc::cop2(c, 0x4a0003bfu);  // 002d48ec vwaitq 
    rc::cop2(c, 0x4bc0f2bcu);  // 002d48f0 vadda.xyz ACC,vf30,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * copf(s.q)); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d48f4 vmaddq.xyz vf4,vf13,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d48f8 vmul.xyz vf6,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[13].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) * cop(s.vf[13].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[13].u[2]) * cop(s.vf[13].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d48fc vmul.xyz vf7,vf13,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) - cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) - cop(s.vf[3].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d4900 vsub.xyz vf5,vf4,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[10].u[0])); macclr(s, 2); macclr(s, 3); s.vf[10].u[1] = r1; status(s); }  // 002d4904 vsubx.y vf10,vf0,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) + cop(s.vf[6].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4908 vadday.x ACC,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[6].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d490c vmaddz.x vf6,vf12,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[5].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[5].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d4910 vmul.xyz vf5,vf5,vf5
    ;  // 002d4914 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) + cop(s.vf[7].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4918 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[7].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; status(s); }  // 002d491c vmaddz.x vf7,vf12,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) + cop(s.vf[5].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 002d4920 vaddax.y ACC,vf10,vf5
    rc::cop2(c, 0x4a8562bdu);  // 002d4924 vmadda.y ACC,vf12,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[12].u[1]) * cop(s.vf[5].u[2])); macclr(s, 2); macclr(s, 3); s.vf[5].u[1] = r1; status(s); }  // 002d4928 vmaddz.y vf5,vf12,vf5
    ;  // 002d492c nop 
    rc::cop2(c, 0x4a6603beu);  // 002d4930 vrsqrt Q,vf0,vf6
    ;  // 002d4934 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[5].u[1]) << 32) | s.vf[5].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[5].u[3]) << 32) | s.vf[5].u[2]; }  // 002d4938 qmfc2 at,vf5
    ;  // 002d493c nop 
    br = B_GEZ(c, 1);  // 002d4940 bgez at,0x002d47c8 /002d4944 vsub.y vf5,vf0,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[5].u[1])); macclr(s, 2); macclr(s, 3); s.vf[5].u[1] = r1; status(s); }
    if (br) { goto L_002d47c8; }
    rc::cop2(c, 0x4a0003bfu);  // 002d4948 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * copf(s.q)); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d494c vmulq.xyz vf6,vf2,Q
    rc::cop2(c, 0x4a6703beu);  // 002d4950 vrsqrt Q,vf0,vf7
    rc::cop2(c, 0x4a0003bfu);  // 002d4954 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[13].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[13].u[2]) * copf(s.q)); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d4958 vmulq.xyz vf7,vf13,Q
    ;  // 002d495c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[6].u[1]) * cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[6].u[2]) * cop(s.vf[7].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d4960 vmul.xyz vf6,vf6,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) + cop(s.vf[6].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4964 vadday.x ACC,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[6].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d4968 vmaddz.x vf6,vf12,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) * cop(s.vf[6].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d496c vmul.x vf6,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) - cop(s.vf[6].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d4970 vsub.x vf6,vf12,vf6
    rc::cop2(c, 0x4a262bbcu);  // 002d4974 vdiv Q,vf5y,vf6x
    rc::cop2(c, 0x4a0003bfu);  // 002d4978 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d497c vaddq.x vf6,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[6].u[0], s.vf[0].u[0]); s.vf[6].u[0] = r0; }  // 002d4980 vmax.x vf6,vf6,vf0
    ;  // 002d4984 nop 
    rc::cop2(c, 0x4a0603bdu);  // 002d4988 vsqrt Q,vf6x
    rc::cop2(c, 0x4a0003bfu);  // 002d498c vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[7].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[7].u[2]) * copf(s.q)); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d4990 vmulq.xyz vf7,vf7,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) - cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) - cop(s.vf[7].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d4994 vsub.xyz vf6,vf4,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) - cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[6].u[1]) - cop(s.vf[30].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[6].u[2]) - cop(s.vf[30].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d4998 vsub.xyz vf3,vf6,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[13].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[13].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d499c vmul.xyz vf3,vf3,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) + cop(s.vf[3].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d49a0 vadday.x ACC,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[3].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; status(s); }  // 002d49a4 vmaddz.x vf3,vf12,vf3
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 002d49a8 qmfc2 at,vf3
    I_DSLL32(c, 1, 1, 0);  // 002d49ac dsll32 at,at,0x0
    br = B_GEZ(c, 1);  // 002d49b0 bgez at,0x002d49c0 /002d49b4 nop
    ;
    if (br) { goto L_002d49c0; }
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[30].u[0], s.vf[30].u[1], s.vf[30].u[2], s.vf[30].u[3]}; s.vf[6].u[0] = f[0]; s.vf[6].u[1] = f[1]; s.vf[6].u[2] = f[2]; }  // 002d49b8 vmove.xyz vf6,vf30
    ;  // 002d49bc nop 
L_002d49c0:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[6].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[6].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d49c0 vsub.xyz vf3,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d49c4 vmul.xyz vf4,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d49c8 vmul.xyz vf5,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) + cop(s.vf[4].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d49cc vadday.x ACC,vf4,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[4].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[4].u[0] = r0; status(s); }  // 002d49d0 vmaddz.x vf4,vf12,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) + cop(s.vf[5].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d49d4 vadday.x ACC,vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[5].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 002d49d8 vmaddz.x vf5,vf12,vf5
    rc::cop2(c, 0x4a0523bcu);  // 002d49dc vdiv Q,vf4x,vf5x
    rc::cop2(c, 0x4a0003bfu);  // 002d49e0 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[4].u[0] = r0; status(s); }  // 002d49e4 vaddq.x vf4,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[4].u[0], s.vf[0].u[0]); s.vf[4].u[0] = r0; }  // 002d49e8 vmax.x vf4,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[4].u[0], s.vf[12].u[0]); s.vf[4].u[0] = r0; }  // 002d49ec vmini.x vf4,vf4,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[4].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[4].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[4].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d49f0 vmulx.xyz vf2,vf2,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[2].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d49f4 vadd.xyz vf1,vf1,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) + cop(s.vf[0].u[0])); s.vf[1].u[3] = r3; status(s); }  // 002d49f8 j 0x002d4a80 /002d49fc vaddx.w vf1,vf10,vf0
    goto L_002d4a80;
L_002d4a00:;
    I_LQC2(c, 1, 15, -16);  // 002d4a00 lqc2 vf1,-0x10(t7)
    I_LQC2(c, 2, 15, -32);  // 002d4a04 lqc2 vf2,-0x20(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[22].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[22].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[22].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[1].u[3]) * cop(s.vf[22].u[0])); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; status(s); }  // 002d4a08 vmulx.xyzw vf10,vf1,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[22].u[0])); macclr(s, 2); macclr(s, 3); s.vf[2].u[1] = r1; status(s); }  // 002d4a0c vmulx.y vf2,vf2,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) * cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) * cop(s.vf[10].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[17].u[2]) * cop(s.vf[10].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d4a10 vmulax.xyz ACC,vf17,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[18].u[0]) * cop(s.vf[10].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[18].u[1]) * cop(s.vf[10].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[18].u[2]) * cop(s.vf[10].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d4a14 vmadday.xyz ACC,vf18,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[19].u[0]) * cop(s.vf[10].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[19].u[1]) * cop(s.vf[10].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[19].u[2]) * cop(s.vf[10].u[2])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d4a18 vmaddaz.xyz ACC,vf19,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[16].u[0]) * cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[16].u[1]) * cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[16].u[2]) * cop(s.vf[0].u[3])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4a1c vmaddw.xyz vf1,vf16,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[10].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[10].u[0] = r0; status(s); }  // 002d4a20 vaddw.x vf10,vf0,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[19].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.vf[19].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[19].u[2]) * cop(s.vf[2].u[1])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4a24 vmuly.xyz vf2,vf19,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[10].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[10].u[0] = r0; status(s); }  // 002d4a28 j 0x002d4860 /002d4a2c vmul.x vf10,vf10,vf10
    goto L_002d4860;
L_002d4a30:;
    I_LW(c, 1, 15, -28);  // 002d4a30 lw at,-0x1c(t7)
    I_LQC2(c, 2, 15, -32);  // 002d4a34 lqc2 vf2,-0x20(t7)
    I_LQC2(c, 3, 15, -16);  // 002d4a38 lqc2 vf3,-0x10(t7)
    I_SLL(c, 1, 1, 4);  // 002d4a3c sll at,at,0x4
    I_ADD(c, 1, 16, 1);  // 002d4a40 add at,s0,at
    I_LQC2(c, 1, 1, 0);  // 002d4a44 lqc2 vf1,0x0(at)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[2].u[0], s.vf[2].u[1], s.vf[2].u[2], s.vf[2].u[3]}; s.vf[1].u[3] = f[3]; }  // 002d4a48 vmove.w vf1,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[3].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4a4c vadd.xyz vf1,vf1,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[22].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[22].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[22].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[1].u[3]) * cop(s.vf[22].u[0])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 002d4a50 vmulx.xyzw vf1,vf1,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[17].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d4a54 vmulax.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[18].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[18].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[18].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d4a58 vmadday.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[19].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[19].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[19].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4a5c vmaddz.xyz vf1,vf19,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[16].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4a60 j 0x002d4a80 /002d4a64 vadd.xyz vf1,vf1,vf16
    goto L_002d4a80;
L_002d4a68:;
    I_LQC2(c, 1, 15, -16);  // 002d4a68 lqc2 vf1,-0x10(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[22].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[22].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[22].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[1].u[3]) * cop(s.vf[22].u[0])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 002d4a6c vmulx.xyzw vf1,vf1,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[17].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d4a70 vmulax.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[18].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[18].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[18].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d4a74 vmadday.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[19].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[19].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[19].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4a78 vmaddz.xyz vf1,vf19,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[16].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4a7c vadd.xyz vf1,vf1,vf16
L_002d4a80:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[30].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[30].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4a80 vsub.xyz vf2,vf31,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[30].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[30].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d4a84 vsub.xyz vf3,vf1,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d4a88 vmul.xyz vf5,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d4a8c vmul.xyz vf6,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[3].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d4a90 vmul.xyz vf7,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[1].u[3]) * cop(s.vf[1].u[3])); s.vf[8].u[3] = r3; status(s); }  // 002d4a94 vmul.w vf8,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) + cop(s.vf[5].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4a98 vadday.x ACC,vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[5].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 002d4a9c vmaddz.x vf5,vf12,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) + cop(s.vf[6].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4aa0 vadday.x ACC,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[6].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d4aa4 vmaddz.x vf6,vf12,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) + cop(s.vf[7].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4aa8 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[7].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; status(s); }  // 002d4aac vmaddz.x vf7,vf12,vf7
    rc::cop2(c, 0x4a0533bcu);  // 002d4ab0 vdiv Q,vf6x,vf5x
    rc::cop2(c, 0x4a0003bfu);  // 002d4ab4 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; status(s); }  // 002d4ab8 vaddq.x vf9,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[9].u[0], s.vf[0].u[0]); s.vf[9].u[0] = r0; }  // 002d4abc vmax.x vf9,vf9,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[9].u[0], s.vf[12].u[0]); s.vf[9].u[0] = r0; }  // 002d4ac0 vmini.x vf9,vf9,vf12
    rc::cop2(c, 0x4bc0f2bcu);  // 002d4ac4 vadda.xyz ACC,vf30,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[2].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[2].u[1]) * cop(s.vf[9].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[2].u[2]) * cop(s.vf[9].u[0])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d4ac8 vmaddx.xyz vf9,vf2,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d4acc vsub.xyz vf9,vf9,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[9].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[9].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d4ad0 vmul.xyz vf9,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) - cop(s.vf[8].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4ad4 vsubaw.x ACC,vf9,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[9].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d4ad8 vmadday.x ACC,vf12,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[12].u[0]) * cop(s.vf[9].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; status(s); }  // 002d4adc vmaddz.x vf9,vf12,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }  // 002d4ae0 qmfc2 at,vf9
    I_DSLL32(c, 1, 1, 0);  // 002d4ae4 dsll32 at,at,0x0
    br = B_GTZ(c, 1);  // 002d4ae8 bgtz at,0x002d47c8 /002d4aec nop
    ;
    if (br) { goto L_002d47c8; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) + cop(s.vf[6].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d4af0 vadd.x vf6,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) - cop(s.vf[8].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; status(s); }  // 002d4af4 vsubw.x vf7,vf7,vf8
    I_LUI(c, 1, 0x4080u);  // 002d4af8 lui at,0x4080
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4afc qmtc2 at,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) * cop(s.vf[6].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; status(s); }  // 002d4b00 vmul.x vf9,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[5].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[10].u[0] = r0; status(s); }  // 002d4b04 vmul.x vf10,vf10,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[7].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[10].u[0] = r0; status(s); }  // 002d4b08 vmul.x vf10,vf10,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) - cop(s.vf[10].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; status(s); }  // 002d4b0c vsub.x vf9,vf9,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[9].u[0], s.vf[0].u[0]); s.vf[9].u[0] = r0; }  // 002d4b10 vmax.x vf9,vf9,vf0
    ;  // 002d4b14 nop 
    rc::cop2(c, 0x4a0903bdu);  // 002d4b18 vsqrt Q,vf9x
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - cop(s.vf[6].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d4b1c vsub.x vf6,vf0,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) + cop(s.vf[5].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 002d4b20 vadd.x vf5,vf5,vf5
    rc::cop2(c, 0x4a0003bfu);  // 002d4b24 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) + copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d4b28 vaddq.x vf6,vf6,Q
    rc::cop2(c, 0x4a0533bcu);  // 002d4b2c vdiv Q,vf6x,vf5x
    rc::cop2(c, 0x4a0003bfu);  // 002d4b30 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 002d4b34 vsubq.x vf5,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[5].u[0], s.vf[0].u[0]); s.vf[5].u[0] = r0; }  // 002d4b38 vmax.x vf5,vf5,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[5].u[0], s.vf[12].u[0]); s.vf[5].u[0] = r0; }  // 002d4b3c vmini.x vf5,vf5,vf12
    rc::cop2(c, 0x4bc0f2bcu);  // 002d4b40 vadda.xyz ACC,vf30,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[2].u[0]) * cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[2].u[1]) * cop(s.vf[5].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[2].u[2]) * cop(s.vf[5].u[0])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d4b44 vmaddx.xyz vf6,vf2,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[6].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[6].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d4b48 vsub.xyz vf7,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[24].u[0]) - cop(s.vf[5].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; status(s); }  // 002d4b4c vsub.x vf8,vf24,vf5
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d4b50 qmfc2 at,vf8
    I_DSLL32(c, 1, 1, 0);  // 002d4b54 dsll32 at,at,0x0
    br = B_LEZ(c, 1);  // 002d4b58 blez at,0x002d47c8 /002d4b5c nop
    ;
    if (br) { goto L_002d47c8; }
    I_ADDI(c, 21, 24, 0);  // 002d4b60 addi s5,t8,0x0
    I_ADDI(c, 22, 15, -32);  // 002d4b64 addi s6,t7,-0x20
    I_SUB(c, 22, 0, 22);  // 002d4b68 sub s6,zero,s6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[5].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[24].u[0] = r0; status(s); }  // 002d4b6c vadd.x vf24,vf0,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[6].u[2])); macclr(s, 3); s.vf[25].u[0] = r0; s.vf[25].u[1] = r1; s.vf[25].u[2] = r2; status(s); }  // 002d4b70 vadd.xyz vf25,vf0,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[7].u[2])); macclr(s, 3); s.vf[26].u[0] = r0; s.vf[26].u[1] = r1; s.vf[26].u[2] = r2; status(s); }  // 002d4b74 vadd.xyz vf26,vf0,vf7
    ;  // 002d4b78 j 0x002d47c8 /002d4b7c nop
    goto L_002d47c8;
L_002d4b80:;
    I_LW(c, 1, 14, -11264);  // 002d4b80 lw at,-0x2c00(t6)
    ;  // 002d4b84 nop 
    I_ANDI(c, 1, 1, 0x100u);  // 002d4b88 andi at,at,0x100
    ;  // 002d4b8c nop 
    ;  // 002d4b90 nop 
    ;  // 002d4b94 nop 
    br = B_NE(c, 1, 0);  // 002d4b98 bne at,zero,0x002d4b80 /002d4b9c nop
    ;
    if (br) { goto L_002d4b80; }
L_002d4ba0:;
    br = B_EQ(c, 22, 0);  // 002d4ba0 beq s6,zero,0x002d4c80 /002d4ba4 addi v0,zero,0x0
    I_ADDI(c, 2, 0, 0);
    if (br) { goto L_002d4c80; }
    I_ADDI(c, 2, 0, 1);  // 002d4ba8 addi v0,zero,0x1
    c.set32(10, static_cast<int32_t>(hi(G.coll_out)));  // 002d4bac lui t2,0x1c
    I_ADDIU(c, 10, 10, lo(G.coll_out));  // 002d4bb0 addiu t2,t2,-0x700
    I_LUI(c, 3, 0x3a80u);  // 002d4bb4 lui v1,0x3a80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4bb8 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[25].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[25].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[25].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[25].u[0] = r0; s.vf[25].u[1] = r1; s.vf[25].u[2] = r2; status(s); }  // 002d4bbc vmulx.xyz vf25,vf25,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[27].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[27].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[27].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[27].u[0] = r0; s.vf[27].u[1] = r1; s.vf[27].u[2] = r2; status(s); }  // 002d4bc0 vmulx.xyz vf27,vf27,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[28].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[28].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[28].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[28].u[0] = r0; s.vf[28].u[1] = r1; s.vf[28].u[2] = r2; status(s); }  // 002d4bc4 vmulx.xyz vf28,vf28,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[29].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[29].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[29].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[29].u[0] = r0; s.vf[29].u[1] = r1; s.vf[29].u[2] = r2; status(s); }  // 002d4bc8 vmulx.xyz vf29,vf29,vf1
    I_SQC2(c, 25, 10, 32);  // 002d4bcc sqc2 vf25,0x20(t2)
    I_SQC2(c, 26, 10, 64);  // 002d4bd0 sqc2 vf26,0x40(t2)
    I_SQC2(c, 27, 10, 80);  // 002d4bd4 sqc2 vf27,0x50(t2)
    I_SQC2(c, 28, 10, 96);  // 002d4bd8 sqc2 vf28,0x60(t2)
    I_SQC2(c, 29, 10, 112);  // 002d4bdc sqc2 vf29,0x70(t2)
    I_SW(c, 21, 10, 24);  // 002d4be0 sw s5,0x18(t2)
    I_SW(c, 22, 10, 28);  // 002d4be4 sw s6,0x1c(t2)
    br = B_EQ(c, 21, 0);  // 002d4be8 beq s5,zero,0x002d4c80 /002d4bec lw v1,0x14(t2)
    I_LW(c, 3, 10, 20);
    if (br) { goto L_002d4c80; }
    br = B_EQ(c, 17, 0);  // 002d4bf0 beq s1,zero,0x002d4c80 /002d4bf4 lhu at,0x34(s5)
    I_LHU(c, 1, 21, 52);
    if (br) { goto L_002d4c80; }
    I_ADDI(c, 4, 3, 1);  // 002d4bf8 addi a0,v1,0x1
    I_SLL(c, 5, 3, 6);  // 002d4bfc sll a1,v1,0x6
    I_ANDI(c, 1, 1, 0x4000u);  // 002d4c00 andi at,at,0x4000
    I_LB(c, 6, 21, 168);  // 002d4c04 lb a2,0xa8(s5)
    br = B_EQ(c, 1, 0);  // 002d4c08 beq at,zero,0x002d4c80 /002d4c0c andi a0,a0,0x3f
    I_ANDI(c, 4, 4, 0x3fu);
    if (br) { goto L_002d4c80; }
    I_ORI(c, 8, 0, 0x0u);  // 002d4c10 ori t0,zero,0x0
    ;  // 002d4c14 nop 
    br = B_GEZ(c, 6);  // 002d4c18 bgez a2,0x002d4ca8 /002d4c1c sll a2,a2,0x6
    I_SLL(c, 6, 6, 6);
    if (br) { goto L_002d4ca8; }
L_002d4c20:;
    I_SW(c, 4, 10, 20);  // 002d4c20 sw a0,0x14(t2)
    c.set32(4, static_cast<int32_t>(hi(G.coll_hits)));  // 002d4c24 lui a0,0x1c
    I_ADDIU(c, 4, 4, lo(G.coll_hits));  // 002d4c28 addiu a0,a0,0x3b80
    I_SB(c, 3, 21, 168);  // 002d4c2c sb v1,0xa8(s5)
    I_ADD(c, 3, 4, 5);  // 002d4c30 add v1,a0,a1
    I_LQ(c, 4, 17, 0);  // 002d4c34 lq a0,0x0(s1)
    I_LQ(c, 5, 17, 16);  // 002d4c38 lq a1,0x10(s1)
    I_LD(c, 6, 17, 32);  // 002d4c3c ld a2,0x20(s1)
    I_LW(c, 7, 17, 20);  // 002d4c40 lw a3,0x14(s1)
    I_SQC2(c, 25, 3, 0);  // 002d4c44 sqc2 vf25,0x0(v1)
    I_SQ(c, 4, 3, 16);  // 002d4c48 sq a0,0x10(v1)
    I_SQ(c, 5, 3, 32);  // 002d4c4c sq a1,0x20(v1)
    I_SD(c, 6, 3, 48);  // 002d4c50 sd a2,0x30(v1)
    I_OR(c, 7, 7, 8);  // 002d4c54 or a3,a3,t0
    I_SW(c, 7, 3, 36);  // 002d4c58 sw a3,0x24(v1)
    ;  // 002d4c5c nop 
    I_SW(c, 21, 3, 56);  // 002d4c60 sw s5,0x38(v1)
    I_LW(c, 20, 21, 152);  // 002d4c64 lw s4,0x98(s5)
    br = B_GEZ(c, 22);  // 002d4c68 bgez s6,0x002d4c78 /002d4c6c addi at,zero,-0x20
    I_ADDI(c, 1, 0, -32);
    if (br) { goto L_002d4c78; }
    I_SUB(c, 22, 0, 22);  // 002d4c70 sub s6,zero,s6
    I_SUB(c, 1, 22, 20);  // 002d4c74 sub at,s6,s4
L_002d4c78:;
    I_SRA(c, 1, 1, 5);  // 002d4c78 sra at,at,0x5
    I_SW(c, 1, 3, 60);  // 002d4c7c sw at,0x3c(v1)
L_002d4c80:;
    I_PCPYUD(c, 31, 31, 0);  // 002d4c80 pcpyud ra,ra,zero
    I_PCPYUD(c, 23, 23, 0);  // 002d4c84 pcpyud s7,s7,zero
    I_PCPYUD(c, 22, 22, 0);  // 002d4c88 pcpyud s6,s6,zero
    I_PCPYUD(c, 21, 21, 0);  // 002d4c8c pcpyud s5,s5,zero
    I_PCPYUD(c, 20, 20, 0);  // 002d4c90 pcpyud s4,s4,zero
    I_PCPYUD(c, 19, 19, 0);  // 002d4c94 pcpyud s3,s3,zero
    I_PCPYUD(c, 18, 18, 0);  // 002d4c98 pcpyud s2,s2,zero
    I_PCPYUD(c, 17, 17, 0);  // 002d4c9c pcpyud s1,s1,zero
    I_PCPYUD(c, 16, 16, 0);  // 002d4ca0 jr ra /002d4ca4 pcpyud s0,s0,zero
    return;
L_002d4ca8:;
    c.set32(7, static_cast<int32_t>(hi(G.coll_hits)));  // 002d4ca8 lui a3,0x1c
    I_ADDIU(c, 7, 7, lo(G.coll_hits));  // 002d4cac addiu a3,a3,0x3b80
    I_ADD(c, 6, 6, 7);  // 002d4cb0 add a2,a2,a3
    I_LW(c, 7, 6, 56);  // 002d4cb4 lw a3,0x38(a2)
    br = B_NE(c, 7, 21);  // 002d4cb8 bne a3,s5,0x002d4c20 /002d4cbc lw a3,0x2c(a2)
    I_LW(c, 7, 6, 44);
    if (br) { goto L_002d4c20; }
    I_LW(c, 8, 17, 28);  // 002d4cc0 lw t0,0x1c(s1)
    I_SUB(c, 7, 7, 8);  // 002d4cc4 sub a3,a3,t0
    br = B_LTZ(c, 7);  // 002d4cc8 bltz a3,0x002d4c20 /002d4ccc lw t0,0x24(a2)
    I_LW(c, 8, 6, 36);
    if (br) { goto L_002d4c20; }
    I_LW(c, 7, 17, 20);  // 002d4cd0 lw a3,0x14(s1)
    I_OR(c, 7, 7, 8);  // 002d4cd4 or a3,a3,t0
    I_SW(c, 7, 6, 36);  // 002d4cd8 j 0x002d4c80 /002d4cdc sw a3,0x24(a2)
    goto L_002d4c80;
    // (not reached: the last block jumps back or returns)
}

// The sphere test (rac1's sphere_collide_v): a sphere against the level's collision and the mobys', as the segment's; the
// hits in coll_out.
// orig: L1:0x002d4ce0
void sphere_collide_v(Ctx& c) {
    const ImageTable& t = image_row("sphere_collide_v");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.sphere_collide_v;
    bool br = false; (void)br;
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * cop(s.vf[0].u[0])); s.vf[19].u[3] = r3; status(s); }  // 002d4ce0 vmulx.w vf19,vf0,vf0
    c.set32(15, static_cast<int32_t>(hi(G.coll_out)));  // 002d4ce4 lui t7,0x1c
    I_ADDIU(c, 15, 15, lo(G.coll_out));  // 002d4ce8 addiu t7,t7,-0x700
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * cop(s.vf[0].u[0])); s.vf[20].u[3] = r3; status(s); }  // 002d4cec vmulx.w vf20,vf0,vf0
    I_LUI(c, 1, 0x4480u);  // 002d4cf0 lui at,0x4480
    I_LUI(c, 2, 0x4120u);  // 002d4cf4 lui v0,0x4120
    I_PCPYLD(c, 16, 16, 0);  // 002d4cf8 pcpyld s0,s0,zero
    I_LQC2(c, 31, 4, 0);  // 002d4cfc lqc2 vf31,0x0(a0)
    I_PCPYLD(c, 17, 17, 0);  // 002d4d00 pcpyld s1,s1,zero
    I_MFC1(c, 3, 12);  // 002d4d04 mfc1 v1,f12
    I_PCPYLD(c, 18, 18, 0);  // 002d4d08 pcpyld s2,s2,zero
    I_LW(c, 17, 15, 16);  // 002d4d0c lw s1,0x10(t7)
    I_PMINW(c, 3, 3, 2);  // 002d4d10 pminw v1,v1,v0
    (void)rc::vu0_xfer(false);  // 002d4d14 qmtc2 zero,vf0
    I_PCPYLD(c, 19, 19, 0);  // 002d4d18 pcpyld s3,s3,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[30].u[0] = static_cast<uint32_t>(g.lo); s.vf[30].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[30].u[2] = static_cast<uint32_t>(g.hi); s.vf[30].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4d1c qmtc2 v1,vf30
    I_PCPYLD(c, 20, 20, 0);  // 002d4d20 pcpyld s4,s4,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4d24 qmtc2 at,vf1
    I_PCPYLD(c, 21, 21, 0);  // 002d4d28 pcpyld s5,s5,zero
    (void)rc::vu0_xfer(false);  // 002d4d2c qmtc2 zero,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[30].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[30].u[0])); macclr(s, 3); s.vf[19].u[0] = r0; s.vf[19].u[1] = r1; s.vf[19].u[2] = r2; status(s); }  // 002d4d30 vsubx.xyz vf19,vf31,vf30
    I_ADDI(c, 19, 5, 0);  // 002d4d34 addi s3,a1,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) + cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) + cop(s.vf[30].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) + cop(s.vf[30].u[0])); macclr(s, 3); s.vf[20].u[0] = r0; s.vf[20].u[1] = r1; s.vf[20].u[2] = r2; status(s); }  // 002d4d38 vaddx.xyz vf20,vf31,vf30
    I_ADDI(c, 18, 6, 0);  // 002d4d3c addi s2,a2,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[31].u[0] = r0; s.vf[31].u[1] = r1; s.vf[31].u[2] = r2; status(s); }  // 002d4d40 vmulx.xyz vf31,vf31,vf1
    I_LUI(c, 1, 0x3f7fu);  // 002d4d44 lui at,0x3f7f
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[30].u[0]) * cop(s.vf[1].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[30].u[0] = r0; status(s); }  // 002d4d48 vmul.x vf30,vf30,vf1
    I_ORI(c, 1, 1, 0xdf3bu);  // 002d4d4c ori at,at,0xdf3b
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[19].u[0]) - cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[19].u[1]) - cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[19].u[2]) - cop(s.vf[0].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d4d50 vsub.xyz vf3,vf19,vf0
    I_LUI(c, 16, 0x7000u);  // 002d4d54 lui s0,0x7000
    I_PCPYLD(c, 22, 22, 0);  // 002d4d58 pcpyld s6,s6,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[21].u[0] = static_cast<uint32_t>(g.lo); s.vf[21].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[21].u[2] = static_cast<uint32_t>(g.hi); s.vf[21].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4d5c qmtc2 at,vf21
    I_PCPYLD(c, 23, 23, 0);  // 002d4d60 pcpyld s7,s7,zero
    (void)rc::vu0_xfer(false);  // 002d4d64 qmtc2 zero,vf0
    br = B_LTZ(c, 17);  // 002d4d68 bltz s1,0x002d58c0 /002d4d6c pcpyld ra,ra,zero
    I_PCPYLD(c, 31, 31, 0);
    if (br) { goto L_002d58c0; }
    I_ADDI(c, 20, 0, 0);  // 002d4d70 addi s4,zero,0x0
    I_ADDI(c, 22, 0, 0);  // 002d4d74 addi s6,zero,0x0
    rc::cop2(c, 0x48418800u);  // 002d4d78 cfc2 at,vc1
    I_ADDI(c, 17, 17, 1);  // 002d4d7c addi s1,s1,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[30].u[0]) * cop(s.vf[30].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[24].u[0] = r0; status(s); }  // 002d4d80 vmul.x vf24,vf30,vf30
    I_SW(c, 17, 15, 16);  // 002d4d84 sw s1,0x10(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[20].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[20].u[1]) - cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[20].u[2]) - cop(s.vf[1].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4d88 vsubx.xyz vf2,vf20,vf1
    I_ANDI(c, 1, 1, 0xe0u);  // 002d4d8c andi at,at,0xe0
    br = B_NE(c, 1, 0);  // 002d4d90 bne at,zero,0x002d58c0 /002d4d94 vftoi0.xyzw vf3,vf19
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[19].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[19].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[19].u[2], 1.0f); const uint32_t r3 = ftoi(s.vf[19].u[3], 1.0f); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; s.vf[3].u[3] = r3; }
    if (br) { goto L_002d58c0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[20].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[20].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[20].u[2], 1.0f); const uint32_t r3 = ftoi(s.vf[20].u[3], 1.0f); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; s.vf[4].u[3] = r3; }  // 002d4d98 vftoi0.xyzw vf4,vf20
    I_LW(c, 24, 15, 0);  // 002d4d9c lw t8,0x0(t7)
    I_ADDI(c, 14, 0, 0);  // 002d4da0 addi t6,zero,0x0
    I_ADDI(c, 15, 16, 14336);  // 002d4da4 addi t7,s0,0x3800
    br = B_LEZ(c, 3);  // 002d4da8 blez v1,0x002d58c0 /002d4dac pref 0x0,0x0(t8)
    ;
    if (br) { goto L_002d58c0; }
    rc::cop2(c, 0x48418800u);  // 002d4db0 cfc2 at,vc1
    I_ORI(c, 2, 0, 0xe0u);  // 002d4db4 ori v0,zero,0xe0
    I_ANDI(c, 1, 1, 0xe0u);  // 002d4db8 andi at,at,0xe0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[12].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[12].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 002d4dbc qmfc2 t4,vf3
    br = B_NE(c, 1, 2);  // 002d4dc0 bne at,v0,0x002d58c0 /002d4dc4 qmfc2 t5,vf4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[13].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[13].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }
    if (br) { goto L_002d58c0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[19].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[19].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[19].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[19].u[0] = r0; s.vf[19].u[1] = r1; s.vf[19].u[2] = r2; status(s); }  // 002d4dc8 vmulx.xyz vf19,vf19,vf1
    c.set32(1, static_cast<int32_t>(hi(G.coll_sphere_buf)));  // 002d4dcc lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.coll_sphere_buf));  // 002d4dd0 addiu at,at,0x4b80
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[20].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[20].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[20].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[20].u[0] = r0; s.vf[20].u[1] = r1; s.vf[20].u[2] = r2; status(s); }  // 002d4dd4 vmulx.xyz vf20,vf20,vf1
    I_PCPYLD(c, 24, 1, 24);  // 002d4dd8 pcpyld t8,at,t8
    (void)rc::vu0_xfer(false);  // 002d4ddc qmtc2 zero,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[24].u[0])); macclr(s, 2); macclr(s, 3); s.vf[14].u[1] = r1; status(s); }  // 002d4de0 vsubx.y vf14,vf0,vf24
    I_LUI(c, 1, 0x4500u);  // 002d4de4 lui at,0x4500
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * cop(s.vf[21].u[0])); s.vf[21].u[3] = r3; status(s); }  // 002d4de8 vmulx.w vf21,vf0,vf21
    I_LUI(c, 2, 0x4580u);  // 002d4dec lui v0,0x4580
    I_PSRLW(c, 12, 12, 2);  // 002d4df0 psrlw t4,t4,0x2
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[12].u[0] = static_cast<uint32_t>(g.lo); s.vf[12].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[12].u[2] = static_cast<uint32_t>(g.hi); s.vf[12].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4df4 qmtc2 at,vf12
    I_PSRLW(c, 13, 13, 2);  // 002d4df8 psrlw t5,t5,0x2
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[13].u[0] = static_cast<uint32_t>(g.lo); s.vf[13].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[13].u[2] = static_cast<uint32_t>(g.hi); s.vf[13].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4dfc qmtc2 v0,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[24].u[0]) * cop(s.vf[21].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[24].u[0] = r0; status(s); }  // 002d4e00 vmulw.x vf24,vf24,vf21
    I_ANDI(c, 1, 19, 0x1u);  // 002d4e04 andi at,s3,0x1
    br = B_GTZ(c, 1);  // 002d4e08 bgtz at,0x002d5358 /002d4e0c vaddw.xyz vf21,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[3])); macclr(s, 3); s.vf[21].u[0] = r0; s.vf[21].u[1] = r1; s.vf[21].u[2] = r2; status(s); }
    if (br) { goto L_002d5358; }
    I_PSLLW(c, 2, 12, 12);  // 002d4e10 psllw v0,t4,0xc
    I_SD(c, 0, 16, 0);  // 002d4e14 sd zero,0x0(s0)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4e18 qmtc2 v0,vf10
    I_PCPYUD(c, 8, 12, 0);  // 002d4e1c pcpyud t0,t4,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d4e20 qmtc2 v0,vf11
    I_PCPYUD(c, 11, 13, 0);  // 002d4e24 pcpyud t3,t5,zero
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * 1.0f); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; }  // 002d4e28 vitof0.xyz vf10,vf10
    I_DSRL32(c, 10, 13, 0);  // 002d4e2c dsrl32 t2,t5,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[2])) * 1.0f); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; }  // 002d4e30 vitof0.xyz vf11,vf11
    I_SRL(c, 9, 13, 0);  // 002d4e34 srl t1,t5,0x0
L_002d4e38:;
    I_DSRL32(c, 7, 12, 0);  // 002d4e38 dsrl32 a3,t4,0x0
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[11].u[0], s.vf[11].u[1], s.vf[11].u[2], s.vf[11].u[3]}; s.vf[10].u[1] = f[1]; }  // 002d4e3c vmove.y vf10,vf11
L_002d4e40:;
    I_SRL(c, 6, 12, 0);  // 002d4e40 srl a2,t4,0x0
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[11].u[0], s.vf[11].u[1], s.vf[11].u[2], s.vf[11].u[3]}; s.vf[10].u[0] = f[0]; }  // 002d4e44 vmove.x vf10,vf11
L_002d4e48:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) + cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) + cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) + cop(s.vf[13].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4e48 vaddx.xyz vf2,vf10,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[10].u[0], s.vf[31].u[0]); const uint32_t r1 = fmax_u(s.vf[10].u[1], s.vf[31].u[1]); const uint32_t r2 = fmax_u(s.vf[10].u[2], s.vf[31].u[2]); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d4e4c vmax.xyz vf1,vf10,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[1].u[0], s.vf[2].u[0]); const uint32_t r1 = fmin_u(s.vf[1].u[1], s.vf[2].u[1]); const uint32_t r2 = fmin_u(s.vf[1].u[2], s.vf[2].u[2]); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d4e50 vmini.xyz vf1,vf1,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) + cop(s.vf[12].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) + cop(s.vf[12].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) + cop(s.vf[12].u[0])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d4e54 vaddx.xyz vf3,vf10,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[31].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[31].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[31].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4e58 vsub.xyz vf1,vf1,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4e5c vmul.xyz vf1,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[14].u[1]) + cop(s.vf[1].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 002d4e60 vaddax.y ACC,vf14,vf1
    rc::cop2(c, 0x4a81aabdu);  // 002d4e64 vmadda.y ACC,vf21,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[21].u[1]) * cop(s.vf[1].u[2])); macclr(s, 2); macclr(s, 3); s.vf[1].u[1] = r1; status(s); }  // 002d4e68 vmaddz.y vf1,vf21,vf1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 002d4e6c qmfc2 a0,vf1
    I_ADDI(c, 1, 6, 0);  // 002d4e70 addi at,a2,0x0
    I_ADDI(c, 2, 7, 0);  // 002d4e74 addi v0,a3,0x0
    br = B_GEZ(c, 4);  // 002d4e78 bgez a0,0x002d4ec8 /002d4e7c addi v1,t0,0x0
    I_ADDI(c, 3, 8, 0);
    if (br) { goto L_002d4ec8; }
    setw(c, 31, F + 0x1a8u);  // 002d4e80 jal 0x002d3be0 /002d4e84 sqc2 vf3,0x0(t7)
    I_SQC2(c, 3, 15, 0);
    rc::call(c, t.f.coll_tree_walk);
    br = B_EQ(c, 1, 0);  // 002d4e88 beq at,zero,0x002d4ec8 /002d4e8c sw at,0xc(t7)
    I_SW(c, 1, 15, 12);
    if (br) { goto L_002d4ec8; }
    br = B_NE(c, 14, 0);  // 002d4e90 bne t6,zero,0x002d4ec8 /002d4e94 addi t7,t7,0x10
    I_ADDI(c, 15, 15, 16);
    if (br) { goto L_002d4ec8; }
    I_LUI(c, 14, 0x1000u);  // 002d4e98 lui t6,0x1000
    ;  // 002d4e9c nop 
    I_ANDI(c, 2, 1, 0xffu);  // 002d4ea0 andi v0,at,0xff
    I_ORI(c, 14, 14, 0xd400u);  // 002d4ea4 ori t6,t6,0xd400
    I_SW(c, 2, 14, 32);  // 002d4ea8 sw v0,0x20(t6)
    I_SRL(c, 1, 1, 8);  // 002d4eac srl at,at,0x8
    I_SW(c, 0, 14, 128);  // 002d4eb0 sw zero,0x80(t6)
    I_ADD(c, 1, 1, 24);  // 002d4eb4 add at,at,t8
    I_SW(c, 1, 14, 16);  // 002d4eb8 sw at,0x10(t6)
    I_ORI(c, 1, 0, 0x100u);  // 002d4ebc ori at,zero,0x100
    I_SW(c, 1, 14, 0);  // 002d4ec0 sw at,0x0(t6)
    ;  // 002d4ec4 nop 
L_002d4ec8:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) + cop(s.vf[13].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[10].u[0] = r0; status(s); }  // 002d4ec8 vadd.x vf10,vf10,vf13
    ;  // 002d4ecc nop 
    br = B_NE(c, 6, 9);  // 002d4ed0 bne a2,t1,0x002d4e48 /002d4ed4 addi a2,a2,0x1
    I_ADDI(c, 6, 6, 1);
    if (br) { goto L_002d4e48; }
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) + cop(s.vf[13].u[0])); macclr(s, 2); macclr(s, 3); s.vf[10].u[1] = r1; status(s); }  // 002d4ed8 vaddx.y vf10,vf10,vf13
    ;  // 002d4edc nop 
    br = B_NE(c, 7, 10);  // 002d4ee0 bne a3,t2,0x002d4e40 /002d4ee4 addi a3,a3,0x1
    I_ADDI(c, 7, 7, 1);
    if (br) { goto L_002d4e40; }
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) + cop(s.vf[13].u[0])); macclr(s, 3); s.vf[10].u[2] = r2; status(s); }  // 002d4ee8 vaddx.z vf10,vf10,vf13
    ;  // 002d4eec nop 
    br = B_NE(c, 8, 11);  // 002d4ef0 bne t0,t3,0x002d4e38 /002d4ef4 addi t0,t0,0x1
    I_ADDI(c, 8, 8, 1);
    if (br) { goto L_002d4e38; }
    I_ADDI(c, 25, 16, 14336);  // 002d4ef8 addi t9,s0,0x3800
    I_ADDI(c, 23, 16, 4096);  // 002d4efc addi s7,s0,0x1000
    I_SW(c, 0, 15, 12);  // 002d4f00 sw zero,0xc(t7)
    ;  // 002d4f04 nop 
L_002d4f08:;
    I_LW(c, 2, 25, 12);  // 002d4f08 lw v0,0xc(t9)
    I_LUI(c, 14, 0x1000u);  // 002d4f0c lui t6,0x1000
    I_LW(c, 1, 25, 28);  // 002d4f10 lw at,0x1c(t9)
    I_ORI(c, 14, 14, 0xd400u);  // 002d4f14 ori t6,t6,0xd400
    br = B_EQ(c, 2, 0);  // 002d4f18 beq v0,zero,0x002d5358 /002d4f1c lqc2 vf23,0x0(t9)
    I_LQC2(c, 23, 25, 0);
    if (br) { goto L_002d5358; }
    I_XORI(c, 23, 23, 0x1000u);  // 002d4f20 xori s7,s7,0x1000
    I_ADDI(c, 25, 25, 16);  // 002d4f24 addi t9,t9,0x10
L_002d4f28:;
    I_LW(c, 2, 14, 0);  // 002d4f28 lw v0,0x0(t6)
    I_ANDI(c, 2, 2, 0x100u);  // 002d4f2c andi v0,v0,0x100
    rc::vu0_sync();  // 002d4f30 vnop 
    ;  // 002d4f34 nop 
    rc::vu0_sync();  // 002d4f38 vnop 
    ;  // 002d4f3c nop 
    br = B_NE(c, 2, 0);  // 002d4f40 bne v0,zero,0x002d4f28 /002d4f44 nop
    ;
    if (br) { goto L_002d4f28; }
    br = B_EQ(c, 1, 0);  // 002d4f48 beq at,zero,0x002d4f78 /002d4f4c xori v1,s7,0x1000
    I_XORI(c, 3, 23, 0x1000u);
    if (br) { goto L_002d4f78; }
    I_ANDI(c, 2, 1, 0xffu);  // 002d4f50 andi v0,at,0xff
    I_SD(c, 0, 3, 0);  // 002d4f54 sd zero,0x0(v1)
    I_SW(c, 2, 14, 32);  // 002d4f58 sw v0,0x20(t6)
    I_SRL(c, 1, 1, 8);  // 002d4f5c srl at,at,0x8
    I_SW(c, 3, 14, 128);  // 002d4f60 sw v1,0x80(t6)
    I_ADD(c, 1, 1, 24);  // 002d4f64 add at,at,t8
    I_SW(c, 1, 14, 16);  // 002d4f68 sw at,0x10(t6)
    I_ORI(c, 1, 0, 0x100u);  // 002d4f6c ori at,zero,0x100
    I_SW(c, 1, 14, 0);  // 002d4f70 sw at,0x0(t6)
    ;  // 002d4f74 nop 
L_002d4f78:;
    I_LBU(c, 15, 23, 2);  // 002d4f78 lbu t7,0x2(s7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[19].u[0]) - cop(s.vf[23].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[19].u[1]) - cop(s.vf[23].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[19].u[2]) - cop(s.vf[23].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d4f7c vsub.xyz vf1,vf19,vf23
    I_ADDI(c, 14, 23, 4);  // 002d4f80 addi t6,s7,0x4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[20].u[0]) - cop(s.vf[23].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[20].u[1]) - cop(s.vf[23].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[20].u[2]) - cop(s.vf[23].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d4f84 vsub.xyz vf2,vf20,vf23
    br = B_EQ(c, 15, 0);  // 002d4f88 beq t7,zero,0x002d4f08 /002d4f8c vsub.xyz vf22,vf31,vf23
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[23].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[23].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[23].u[2])); macclr(s, 3); s.vf[22].u[0] = r0; s.vf[22].u[1] = r1; s.vf[22].u[2] = r2; status(s); }
    if (br) { goto L_002d4f08; }
    I_LUI(c, 8, 0x1u);  // 002d4f90 lui t0,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[1].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[1].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[1].u[2], 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d4f94 vftoi0.xyz vf1,vf1
    I_ORI(c, 8, 8, 0x101u);  // 002d4f98 ori t0,t0,0x101
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[2].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[2].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[2].u[2], 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d4f9c vftoi0.xyz vf2,vf2
    { const VUState& s = rc::vu0_xfer(false); c.gpr[11].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[11].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 002d4fa0 qmfc2 t3,vf1
    I_PEXTLB(c, 8, 0, 8);  // 002d4fa4 pextlb t0,zero,t0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[12].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[12].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d4fa8 qmfc2 t4,vf2
    I_PEXTLH(c, 8, 0, 8);  // 002d4fac pextlh t0,zero,t0
    I_PPACH(c, 11, 0, 11);  // 002d4fb0 ppach t3,zero,t3
    I_PPACH(c, 12, 0, 12);  // 002d4fb4 ppach t4,zero,t4
    I_PSLLW(c, 9, 8, 11);  // 002d4fb8 psllw t1,t0,0xb
    I_PSLLW(c, 10, 8, 15);  // 002d4fbc psllw t2,t0,0xf
    I_PPACH(c, 10, 0, 10);  // 002d4fc0 ppach t2,zero,t2
    I_ADDI(c, 13, 16, 8160);  // 002d4fc4 addi t5,s0,0x1fe0
    I_LW(c, 1, 14, 0);  // 002d4fc8 lw at,0x0(t6)
    I_LUI(c, 7, 0xfu);  // 002d4fcc lui a3,0xf
    I_LW(c, 2, 14, 4);  // 002d4fd0 lw v0,0x4(t6)
    I_ORI(c, 7, 7, 0xfc00u);  // 002d4fd4 ori a3,a3,0xfc00
L_002d4fd8:;
    I_ADDI(c, 13, 13, 32);  // 002d4fd8 addi t5,t5,0x20
    I_ADDI(c, 14, 14, 8);  // 002d4fdc addi t6,t6,0x8
    I_ANDI(c, 3, 1, 0x3ffu);  // 002d4fe0 andi v1,at,0x3ff
    I_ANDI(c, 5, 2, 0x3ffu);  // 002d4fe4 andi a1,v0,0x3ff
    I_AND(c, 4, 1, 7);  // 002d4fe8 and a0,at,a3
    I_AND(c, 6, 2, 7);  // 002d4fec and a2,v0,a3
    I_SLL(c, 3, 3, 6);  // 002d4ff0 sll v1,v1,0x6
    I_SLL(c, 5, 5, 6);  // 002d4ff4 sll a1,a1,0x6
    I_DSLL(c, 4, 4, 12);  // 002d4ff8 dsll a0,a0,0xc
    I_DSLL(c, 6, 6, 12);  // 002d4ffc dsll a2,a2,0xc
    I_SRL(c, 1, 1, 20);  // 002d5000 srl at,at,0x14
    I_SRL(c, 2, 2, 20);  // 002d5004 srl v0,v0,0x14
    I_DSLL32(c, 1, 1, 4);  // 002d5008 dsll32 at,at,0x4
    I_DSLL32(c, 2, 2, 4);  // 002d500c dsll32 v0,v0,0x4
    I_OR(c, 3, 3, 4);  // 002d5010 or v1,v1,a0
    I_OR(c, 5, 5, 6);  // 002d5014 or a1,a1,a2
    I_OR(c, 1, 1, 3);  // 002d5018 or at,at,v1
    I_OR(c, 2, 2, 5);  // 002d501c or v0,v0,a1
    I_PEXTLH(c, 3, 1, 0);  // 002d5020 pextlh v1,at,zero
    I_PEXTLH(c, 4, 2, 0);  // 002d5024 pextlh a0,v0,zero
    I_PSRAW(c, 3, 3, 16);  // 002d5028 psraw v1,v1,0x10
    I_PSRAW(c, 4, 4, 16);  // 002d502c psraw a0,a0,0x10
    I_PSUBH(c, 5, 12, 1);  // 002d5030 psubh a1,t4,at
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5034 qmtc2 v1,vf1
    I_PSUBH(c, 6, 12, 2);  // 002d5038 psubh a2,t4,v0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d503c qmtc2 a0,vf2
    I_PSUBH(c, 3, 1, 11);  // 002d5040 psubh v1,at,t3
    I_LW(c, 1, 14, 0);  // 002d5044 lw at,0x0(t6)
    I_PSUBH(c, 4, 2, 11);  // 002d5048 psubh a0,v0,t3
    I_LW(c, 2, 14, 4);  // 002d504c lw v0,0x4(t6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d5050 vitof0.xyz vf1,vf1
    I_AND(c, 3, 3, 10);  // 002d5054 and v1,v1,t2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[2])) * 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d5058 vitof0.xyz vf2,vf2
    I_AND(c, 4, 4, 10);  // 002d505c and a0,a0,t2
    I_AND(c, 5, 5, 10);  // 002d5060 and a1,a1,t2
    I_AND(c, 6, 6, 10);  // 002d5064 and a2,a2,t2
    I_DSRL(c, 3, 3, 15);  // 002d5068 dsrl v1,v1,0xf
    I_DSRL(c, 4, 4, 15);  // 002d506c dsrl a0,a0,0xf
    I_DSRL(c, 5, 5, 14);  // 002d5070 dsrl a1,a1,0xe
    I_DSRL(c, 6, 6, 14);  // 002d5074 dsrl a2,a2,0xe
    I_OR(c, 3, 3, 5);  // 002d5078 or v1,v1,a1
    I_OR(c, 4, 4, 6);  // 002d507c or a0,a0,a2
    I_SQC2(c, 1, 13, 0);  // 002d5080 sqc2 vf1,0x0(t5)
    I_PPACB(c, 3, 0, 3);  // 002d5084 ppacb v1,zero,v1
    I_SQC2(c, 2, 13, 16);  // 002d5088 sqc2 vf2,0x10(t5)
    I_PPACB(c, 4, 0, 4);  // 002d508c ppacb a0,zero,a0
    I_SW(c, 3, 13, 12);  // 002d5090 sw v1,0xc(t5)
    I_ADDI(c, 15, 15, -2);  // 002d5094 addi t7,t7,-0x2
    br = B_GTZ(c, 15);  // 002d5098 bgtz t7,0x002d4fd8 /002d509c sw a0,0x1c(t5)
    I_SW(c, 4, 13, 28);
    if (br) { goto L_002d4fd8; }
    I_LBU(c, 1, 23, 2);  // 002d50a0 lbu at,0x2(s7)
    I_ADDI(c, 13, 16, 8192);  // 002d50a4 addi t5,s0,0x2000
    I_LBU(c, 14, 23, 0);  // 002d50a8 lbu t6,0x0(s7)
    I_ADDI(c, 15, 23, 4);  // 002d50ac addi t7,s7,0x4
    I_SLL(c, 1, 1, 2);  // 002d50b0 sll at,at,0x2
    I_LUI(c, 11, 0x2u);  // 002d50b4 lui t3,0x2
    I_ADD(c, 15, 15, 1);  // 002d50b8 add t7,t7,at
    I_SLL(c, 14, 14, 2);  // 002d50bc sll t6,t6,0x2
    I_LW(c, 5, 15, 0);  // 002d50c0 lw a1,0x0(t7)
    I_ADD(c, 14, 14, 15);  // 002d50c4 add t6,t6,t7
    I_ORI(c, 11, 11, 0x202u);  // 002d50c8 ori t3,t3,0x202
    I_ORI(c, 12, 0, 0x700u);  // 002d50cc ori t4,zero,0x700
    I_PCPYH(c, 12, 0, 12);  // 002d50d0 pcpyh t4,t4
    I_PEXTLB(c, 5, 11, 5);  // 002d50d4 pextlb a1,t3,a1
    I_ADDI(c, 10, 15, 0);  // 002d50d8 addi t2,t7,0x0
    ;  // 002d50dc nop 
L_002d50e0:;
    br = B_EQ(c, 15, 14);  // 002d50e0 beq t7,t6,0x002d5300 /002d50e4 pextlh at,t4,a1
    I_PEXTLH(c, 1, 12, 5);
    if (br) { goto L_002d5300; }
    I_PSLLW(c, 1, 1, 4);  // 002d50e8 psllw at,at,0x4
    (void)rc::vu0_xfer(false);  // 002d50ec qmtc2 zero,vf0
    I_LW(c, 6, 1, 12);  // 002d50f0 lw a2,0xc(at)
    I_DSRL32(c, 2, 1, 0);  // 002d50f4 dsrl32 v0,at,0x0
    I_LW(c, 7, 2, 12);  // 002d50f8 lw a3,0xc(v0)
    I_PCPYUD(c, 3, 1, 0);  // 002d50fc pcpyud v1,at,zero
    I_LW(c, 8, 3, 12);  // 002d5100 lw t0,0xc(v1)
    I_DSRL32(c, 4, 5, 16);  // 002d5104 dsrl32 a0,a1,0x10
    I_LW(c, 5, 15, 4);  // 002d5108 lw a1,0x4(t7)
    I_AND(c, 6, 6, 7);  // 002d510c and a2,a2,a3
    I_AND(c, 6, 6, 8);  // 002d5110 and a2,a2,t0
    I_ADDI(c, 15, 15, 4);  // 002d5114 addi t7,t7,0x4
    br = B_GTZ(c, 6);  // 002d5118 bgtz a2,0x002d50e0 /002d511c pextlb a1,t3,a1
    I_PEXTLB(c, 5, 11, 5);
    if (br) { goto L_002d50e0; }
    I_LQC2(c, 1, 1, 0);  // 002d5120 lqc2 vf1,0x0(at)
    I_ANDI(c, 6, 19, 0x80u);  // 002d5124 andi a2,s3,0x80
    I_LQC2(c, 2, 2, 0);  // 002d5128 lqc2 vf2,0x0(v0)
    I_AND(c, 6, 6, 4);  // 002d512c and a2,a2,a0
    br = B_GTZ(c, 6);  // 002d5130 bgtz a2,0x002d50e0 /002d5134 lqc2 vf3,0x0(v1)
    I_LQC2(c, 3, 3, 0);
    if (br) { goto L_002d50e0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d5138 vsub.xyz vf2,vf2,vf1
    I_ANDI(c, 6, 19, 0x20u);  // 002d513c andi a2,s3,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d5140 vsub.xyz vf3,vf3,vf1
    I_SLTI(c, 6, 6, 1);  // 002d5144 slti a2,a2,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[22].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[22].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[22].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d5148 vsub.xyz vf4,vf22,vf1
    I_SRL(c, 7, 19, 8);  // 002d514c srl a3,s3,0x8
    rc::cop2(c, 0x4bc21afeu);  // 002d5150 vopmula.xyz ACC,vf3,vf2
    I_XOR(c, 7, 7, 4);  // 002d5154 xor a3,a3,a0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[2].u[1]) * cop(s.vf[3].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[2].u[2]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[2].u[0]) * cop(s.vf[3].u[1])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d5158 vopmsub.xyz vf6,vf2,vf3
    I_ANDI(c, 7, 7, 0x1fu);  // 002d515c andi a3,a3,0x1f
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d5160 vmul.xyz vf7,vf4,vf6
    I_OR(c, 6, 6, 7);  // 002d5164 or a2,a2,a3
    br = B_EQ(c, 6, 0);  // 002d5168 beq a2,zero,0x002d50e0 /002d516c vmul.xyz vf8,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[6].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[6].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }
    if (br) { goto L_002d50e0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) + cop(s.vf[7].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d5170 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[7].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; status(s); }  // 002d5174 vmaddz.x vf7,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) + cop(s.vf[8].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d5178 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[8].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; status(s); }  // 002d517c vmaddz.x vf8,vf21,vf8
    rc::cop2(c, 0x4a083bbcu);  // 002d5180 vdiv Q,vf7x,vf8x
    I_ANDI(c, 6, 19, 0x10u);  // 002d5184 andi a2,s3,0x10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d5188 qmfc2 a3,vf7
    rc::vu0_sync();  // 002d518c vnop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) - cop(s.vf[6].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d5190 vsub.xyz vf5,vf0,vf6
    rc::cop2(c, 0x4bc022bcu);  // 002d5194 vadda.xyz ACC,vf4,vf0
    br = B_GTZ(c, 6);  // 002d5198 bgtz a2,0x002d51a8 /002d519c dsll32 a3,a3,0x0
    I_DSLL32(c, 7, 7, 0);
    if (br) { goto L_002d51a8; }
    br = B_LTZ(c, 7);  // 002d51a0 bltz a3,0x002d50e0 /002d51a4 nop
    ;
    if (br) { goto L_002d50e0; }
L_002d51a8:;
    rc::vu0_sync();  // 002d51a8 vnop 
    rc::vu0_sync();  // 002d51ac vnop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[6].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[6].u[2]) * copf(s.q)); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d51b0 vmulq.xyz vf7,vf6,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[5].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[5].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[5].u[2]) * copf(s.q)); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d51b4 vmaddq.xyz vf4,vf5,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[7].u[1]) * cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[7].u[2]) * cop(s.vf[7].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d51b8 vmul.xyz vf7,vf7,vf7
    ;  // 002d51bc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) - cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) - cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) - cop(s.vf[2].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d51c0 vsub.xyz vf9,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) - cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) - cop(s.vf[2].u[2])); macclr(s, 3); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; status(s); }  // 002d51c4 vsub.xyz vf10,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) + cop(s.vf[7].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d51c8 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[7].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 002d51cc vmaddz.x vf5,vf21,vf7
    rc::cop2(c, 0x4bc222feu);  // 002d51d0 vopmula.xyz ACC,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[2].u[1]) * cop(s.vf[4].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[2].u[2]) * cop(s.vf[4].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[2].u[0]) * cop(s.vf[4].u[1])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d51d4 vopmsub.xyz vf7,vf2,vf4
    rc::cop2(c, 0x4bc41afeu);  // 002d51d8 vopmula.xyz ACC,vf3,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[4].u[1]) * cop(s.vf[3].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[4].u[2]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[4].u[0]) * cop(s.vf[3].u[1])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d51dc vopmsub.xyz vf8,vf4,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[24].u[0]) - cop(s.vf[5].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[11].u[0] = r0; status(s); }  // 002d51e0 vsub.x vf11,vf24,vf5
    ;  // 002d51e4 nop 
    rc::cop2(c, 0x4bc952feu);  // 002d51e8 vopmula.xyz ACC,vf10,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[9].u[1]) * cop(s.vf[10].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[9].u[2]) * cop(s.vf[10].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[9].u[0]) * cop(s.vf[10].u[1])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d51ec vopmsub.xyz vf9,vf9,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[7].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[7].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d51f0 vmul.xyz vf7,vf7,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d51f4 vmul.xyz vf8,vf8,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[11].u[1]) << 32) | s.vf[11].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[11].u[3]) << 32) | s.vf[11].u[2]; }  // 002d51f8 qmfc2 t0,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[6].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d51fc vmul.xyz vf9,vf9,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[7].u[1]) + cop(s.vf[7].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 002d5200 vaddax.y ACC,vf7,vf7
    I_DSLL32(c, 8, 8, 0);  // 002d5204 dsll32 t0,t0,0x0
    br = B_LTZ(c, 8);  // 002d5208 bltz t0,0x002d50e0 /002d520c vmaddz.y vf7,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[21].u[1]) * cop(s.vf[7].u[2])); macclr(s, 2); macclr(s, 3); s.vf[7].u[1] = r1; status(s); }
    if (br) { goto L_002d50e0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) + cop(s.vf[8].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 002d5210 vaddax.y ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[21].u[1]) * cop(s.vf[8].u[2])); macclr(s, 2); macclr(s, 3); s.vf[8].u[1] = r1; status(s); }  // 002d5214 vmaddz.y vf8,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) + cop(s.vf[9].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 002d5218 vaddax.y ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[21].u[1]) * cop(s.vf[9].u[2])); macclr(s, 2); macclr(s, 3); s.vf[9].u[1] = r1; status(s); }  // 002d521c vmaddz.y vf9,vf21,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d5220 qmfc2 a3,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d5224 qmfc2 t0,vf8
    br = B_LTZ(c, 7);  // 002d5228 bltz a3,0x002d5260 /002d522c qmfc2 t1,vf9
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }
    if (br) { goto L_002d5260; }
    br = B_LTZ(c, 8);  // 002d5230 bltz t0,0x002d5250 /002d5234 nop
    ;
    if (br) { goto L_002d5250; }
    br = B_GEZ(c, 9);  // 002d5238 bgez t1,0x002d52d0 /002d523c nop
    ;
    if (br) { goto L_002d52d0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d5240 vadd.xyz vf7,vf2,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d5244 vadd.xyz vf8,vf3,vf0
    ;  // 002d5248 j 0x002d5268 /002d524c nop
    goto L_002d5268;
L_002d5250:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d5250 vadd.xyz vf7,vf3,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d5254 vadd.xyz vf8,vf0,vf0
    ;  // 002d5258 j 0x002d5268 /002d525c nop
    goto L_002d5268;
L_002d5260:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d5260 vadd.xyz vf7,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d5264 vadd.xyz vf8,vf2,vf0
L_002d5268:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) - cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) - cop(s.vf[7].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d5268 vsub.xyz vf9,vf4,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) - cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) - cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) - cop(s.vf[7].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d526c vsub.xyz vf8,vf8,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[8].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[8].u[2])); macclr(s, 3); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; status(s); }  // 002d5270 vmul.xyz vf10,vf9,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[8].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[8].u[2])); macclr(s, 3); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; status(s); }  // 002d5274 vmul.xyz vf11,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) + cop(s.vf[10].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d5278 vadday.x ACC,vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[10].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[10].u[0] = r0; status(s); }  // 002d527c vmaddz.x vf10,vf21,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) + cop(s.vf[11].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d5280 vadday.x ACC,vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[11].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[11].u[0] = r0; status(s); }  // 002d5284 vmaddz.x vf11,vf21,vf11
    rc::cop2(c, 0x4a0b53bcu);  // 002d5288 vdiv Q,vf10x,vf11x
    rc::cop2(c, 0x4a0003bfu);  // 002d528c vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[10].u[0] = r0; status(s); }  // 002d5290 vaddq.x vf10,vf0,Q
    ;  // 002d5294 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[10].u[0], s.vf[0].u[0]); s.vf[10].u[0] = r0; }  // 002d5298 vmax.x vf10,vf10,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[10].u[0], s.vf[21].u[0]); s.vf[10].u[0] = r0; }  // 002d529c vmini.x vf10,vf10,vf21
    rc::cop2(c, 0x4bc03abcu);  // 002d52a0 vadda.xyz ACC,vf7,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[8].u[0]) * cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[8].u[1]) * cop(s.vf[10].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[8].u[2]) * cop(s.vf[10].u[0])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d52a4 vmaddx.xyz vf4,vf8,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[22].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[22].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[22].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d52a8 vsub.xyz vf7,vf22,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) - cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) - cop(s.vf[7].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d52ac vsub.xyz vf7,vf4,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[7].u[1]) * cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[7].u[2]) * cop(s.vf[7].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d52b0 vmul.xyz vf8,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) + cop(s.vf[8].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d52b4 vadday.x ACC,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[8].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 002d52b8 vmaddz.x vf5,vf21,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[24].u[0]) - cop(s.vf[5].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; status(s); }  // 002d52bc vsub.x vf8,vf24,vf5
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d52c0 qmfc2 t0,vf8
    I_DSLL32(c, 8, 8, 0);  // 002d52c4 dsll32 t0,t0,0x0
    br = B_LTZ(c, 8);  // 002d52c8 bltz t0,0x002d50e0 /002d52cc nop
    ;
    if (br) { goto L_002d50e0; }
L_002d52d0:;
    I_ADDI(c, 21, 24, 0);  // 002d52d0 addi s5,t8,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[23].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[23].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[23].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d52d4 vadd.xyz vf1,vf1,vf23
    I_ADDI(c, 22, 4, 4096);  // 002d52d8 addi s6,a0,0x1000
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[21].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[24].u[0] = r0; status(s); }  // 002d52dc vmulw.x vf24,vf5,vf21
    I_ANDI(c, 1, 19, 0x40u);  // 002d52e0 andi at,s3,0x40
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[6].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[6].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[26].u[0] = r0; s.vf[26].u[1] = r1; s.vf[26].u[2] = r2; status(s); }  // 002d52e4 vadd.xyz vf26,vf6,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[1].u[2])); macclr(s, 3); s.vf[27].u[0] = r0; s.vf[27].u[1] = r1; s.vf[27].u[2] = r2; status(s); }  // 002d52e8 vadd.xyz vf27,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) + cop(s.vf[1].u[2])); macclr(s, 3); s.vf[28].u[0] = r0; s.vf[28].u[1] = r1; s.vf[28].u[2] = r2; status(s); }  // 002d52ec vadd.xyz vf28,vf2,vf1
    br = B_NE(c, 1, 0);  // 002d52f0 bne at,zero,0x002d5960 /002d52f4 vadd.xyz vf29,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) + cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) + cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) + cop(s.vf[1].u[2])); macclr(s, 3); s.vf[29].u[0] = r0; s.vf[29].u[1] = r1; s.vf[29].u[2] = r2; status(s); }
    if (br) { goto L_002d5960; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) + cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) + cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) + cop(s.vf[1].u[2])); macclr(s, 3); s.vf[25].u[0] = r0; s.vf[25].u[1] = r1; s.vf[25].u[2] = r2; status(s); }  // 002d52f8 j 0x002d50e0 /002d52fc vadd.xyz vf25,vf4,vf1
    goto L_002d50e0;
L_002d5300:;
    br = B_NE(c, 20, 0);  // 002d5300 bne s4,zero,0x002d56a0 /002d5304 nop
    ;
    if (br) { goto L_002d56a0; }
    br = B_EQ(c, 10, 0);  // 002d5308 beq t2,zero,0x002d4f08 /002d530c lbu v1,0x3(s7)
    I_LBU(c, 3, 23, 3);
    if (br) { goto L_002d4f08; }
    I_ADDI(c, 1, 10, 0);  // 002d5310 addi at,t2,0x0
    I_ADDI(c, 2, 15, 0);  // 002d5314 addi v0,t7,0x0
    br = B_EQ(c, 3, 0);  // 002d5318 beq v1,zero,0x002d4f08 /002d531c sll t6,v1,0x2
    I_SLL(c, 14, 3, 2);
    if (br) { goto L_002d4f08; }
L_002d5320:;
    I_LBU(c, 4, 1, 2);  // 002d5320 lbu a0,0x2(at)
    I_ADDI(c, 3, 3, -1);  // 002d5324 addi v1,v1,-0x1
    I_LBU(c, 5, 2, 0);  // 002d5328 lbu a1,0x0(v0)
    I_ADDI(c, 2, 2, 1);  // 002d532c addi v0,v0,0x1
    I_SB(c, 4, 1, 1);  // 002d5330 sb a0,0x1(at)
    I_SB(c, 5, 1, 2);  // 002d5334 sb a1,0x2(at)
    br = B_NE(c, 3, 0);  // 002d5338 bne v1,zero,0x002d5320 /002d533c addi at,at,0x4
    I_ADDI(c, 1, 1, 4);
    if (br) { goto L_002d5320; }
    I_LW(c, 5, 10, 0);  // 002d5340 lw a1,0x0(t2)
    I_ADDI(c, 15, 10, 0);  // 002d5344 addi t7,t2,0x0
    I_ADD(c, 14, 14, 15);  // 002d5348 add t6,t6,t7
    I_ADDI(c, 10, 0, 0);  // 002d534c addi t2,zero,0x0
    I_PEXTLB(c, 5, 11, 5);  // 002d5350 j 0x002d50e0 /002d5354 pextlb a1,t3,a1
    goto L_002d50e0;
L_002d5358:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[19].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[19].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[19].u[2], 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d5358 vftoi0.xyz vf1,vf19
    I_LW(c, 15, 28, static_cast<int32_t>(G.moby_list - t.gp));  // 002d535c lw t7,0x356c(gp)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[20].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[20].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[20].u[2], 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d5360 vftoi0.xyz vf2,vf20
    I_ADDI(c, 21, 0, 0);  // 002d5364 addi s5,zero,0x0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 002d5368 qmfc2 a0,vf1
    ;  // 002d536c nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d5370 qmfc2 a2,vf2
    I_PCPYLD(c, 15, 15, 0);  // 002d5374 pcpyld t7,t7,zero
    I_SRL(c, 3, 4, 14);  // 002d5378 srl v1,a0,0xe
    I_DSRL32(c, 4, 4, 14);  // 002d537c dsrl32 a0,a0,0xe
    I_SRL(c, 5, 6, 14);  // 002d5380 srl a1,a2,0xe
    I_DSRL32(c, 6, 6, 14);  // 002d5384 dsrl32 a2,a2,0xe
    I_ADDI(c, 25, 16, 14336);  // 002d5388 addi t9,s0,0x3800
    c.set32(7, static_cast<int32_t>(hi(G.coll_grid)));  // 002d538c lui a3,0x1e
    I_ADDIU(c, 7, 7, lo(G.coll_grid));  // 002d5390 addiu a3,a3,-0x10a0
    I_ADDI(c, 2, 4, 0);  // 002d5394 addi v0,a0,0x0
L_002d5398:;
    I_ADDI(c, 1, 3, 0);  // 002d5398 addi at,v1,0x0
    ;  // 002d539c nop 
L_002d53a0:;
    I_SLL(c, 8, 1, 2);  // 002d53a0 sll t0,at,0x2
    I_SLL(c, 9, 2, 8);  // 002d53a4 sll t1,v0,0x8
    I_ADD(c, 8, 8, 9);  // 002d53a8 add t0,t0,t1
    I_ADD(c, 8, 8, 7);  // 002d53ac add t0,t0,a3
    I_LHU(c, 9, 8, 0);  // 002d53b0 lhu t1,0x0(t0)
    I_ADDI(c, 10, 7, 16384);  // 002d53b4 addi t2,a3,0x4000
    I_LBU(c, 8, 8, 2);  // 002d53b8 lbu t0,0x2(t0)
    I_SLL(c, 9, 9, 5);  // 002d53bc sll t1,t1,0x5
    I_SLL(c, 8, 8, 1);  // 002d53c0 sll t0,t0,0x1
    I_ADD(c, 9, 9, 10);  // 002d53c4 add t1,t1,t2
    I_SW(c, 9, 25, 0);  // 002d53c8 sw t1,0x0(t9)
    I_ADD(c, 8, 8, 9);  // 002d53cc add t0,t0,t1
    I_SW(c, 8, 25, 4);  // 002d53d0 sw t0,0x4(t9)
    I_ADDI(c, 25, 25, 8);  // 002d53d4 addi t9,t9,0x8
    br = B_NE(c, 1, 5);  // 002d53d8 bne at,a1,0x002d53a0 /002d53dc addi at,at,0x1
    I_ADDI(c, 1, 1, 1);
    if (br) { goto L_002d53a0; }
    br = B_NE(c, 2, 6);  // 002d53e0 bne v0,a2,0x002d5398 /002d53e4 addi v0,v0,0x1
    I_ADDI(c, 2, 2, 1);
    if (br) { goto L_002d5398; }
    I_SD(c, 0, 25, 0);  // 002d53e8 sd zero,0x0(t9)
    I_ADDI(c, 25, 16, 14328);  // 002d53ec addi t9,s0,0x37f8
L_002d53f0:;
    I_LW(c, 23, 25, 8);  // 002d53f0 lw s7,0x8(t9)
    I_ADDI(c, 25, 25, 8);  // 002d53f4 addi t9,t9,0x8
    br = B_EQ(c, 23, 0);  // 002d53f8 beq s7,zero,0x002d58c0 /002d53fc nop
    ;
    if (br) { goto L_002d58c0; }
L_002d5400:;
    I_LHU(c, 24, 23, 0);  // 002d5400 lhu t8,0x0(s7)
    I_PCPYUD(c, 2, 15, 0);  // 002d5404 pcpyud v0,t7,zero
    I_LW(c, 1, 25, 4);  // 002d5408 lw at,0x4(t9)
    I_SLL(c, 24, 24, 8);  // 002d540c sll t8,t8,0x8
    br = B_EQ(c, 23, 1);  // 002d5410 beq s7,at,0x002d53f0 /002d5414 add t8,t8,v0
    I_ADD(c, 24, 24, 2);
    if (br) { goto L_002d53f0; }
    I_LQC2(c, 1, 24, 0);  // 002d5418 lqc2 vf1,0x0(t8)
    I_ADDI(c, 23, 23, 2);  // 002d541c addi s7,s7,0x2
    br = B_EQ(c, 24, 18);  // 002d5420 beq t8,s2,0x002d5400 /002d5424 nop
    ;
    if (br) { goto L_002d5400; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[30].u[0]) + cop(s.vf[1].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; status(s); }  // 002d5428 vaddw.x vf3,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[31].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[31].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[31].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d542c vsub.xyz vf2,vf1,vf31
    I_LW(c, 20, 24, 152);  // 002d5430 lw s4,0x98(t8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[3].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; status(s); }  // 002d5434 vmul.x vf3,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d5438 vmul.xyz vf2,vf2,vf2
    I_ANDI(c, 5, 19, 0x4u);  // 002d543c andi a1,s3,0x4
    I_SLTI(c, 5, 5, 1);  // 002d5440 slti a1,a1,0x1
    c.set32(10, static_cast<int32_t>(hi(G.coll_out)));  // 002d5444 lui t2,0x1c
    I_ADDIU(c, 10, 10, lo(G.coll_out));  // 002d5448 addiu t2,t2,-0x700
    I_SLL(c, 5, 5, 1);  // 002d544c sll a1,a1,0x1
    rc::cop2(c, 0x4b0312fcu);  // 002d5450 vsuba.x ACC,vf2,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[2].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d5454 vmadday.x ACC,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[2].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[2].u[0] = r0; status(s); }  // 002d5458 vmaddz.x vf2,vf21,vf2
    I_LW(c, 3, 24, 160);  // 002d545c lw v1,0xa0(t8)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 002d5460 qmfc2 at,vf2
    I_ADD(c, 5, 5, 20);  // 002d5464 add a1,a1,s4
    br = B_EQ(c, 3, 17);  // 002d5468 beq v1,s1,0x002d5400 /002d546c nop
    ;
    if (br) { goto L_002d5400; }
    br = B_EQ(c, 20, 0);  // 002d5470 beq s4,zero,0x002d5400 /002d5474 dsll32 at,at,0x0
    I_DSLL32(c, 1, 1, 0);
    if (br) { goto L_002d5400; }
    br = B_GTZ(c, 1);  // 002d5478 bgtz at,0x002d5400 /002d547c andi at,s3,0x2
    I_ANDI(c, 1, 19, 0x2u);
    if (br) { goto L_002d5400; }
    I_LHU(c, 5, 5, 0);  // 002d5480 lhu a1,0x0(a1)
    ;  // 002d5484 nop 
    I_LW(c, 2, 20, 12);  // 002d5488 lw v0,0xc(s4)
    I_SLTI(c, 1, 1, 1);  // 002d548c slti at,at,0x1
    br = B_EQ(c, 5, 0);  // 002d5490 beq a1,zero,0x002d5510 /002d5494 sw s1,0xa0(t8)
    I_SW(c, 17, 24, 160);
    if (br) { goto L_002d5510; }
    br = B_EQ(c, 1, 2);  // 002d5498 beq at,v0,0x002d5400 /002d549c lw v1,0xac(t8)
    I_LW(c, 3, 24, 172);
    if (br) { goto L_002d5400; }
    I_LW(c, 1, 10, 8);  // 002d54a0 lw at,0x8(t2)
    I_ADDI(c, 2, 0, 8);  // 002d54a4 addi v0,zero,0x8
    I_LW(c, 16, 10, 4);  // 002d54a8 lw s0,0x4(t2)
    ;  // 002d54ac nop 
L_002d54b0:;
    I_LW(c, 6, 1, 0);  // 002d54b0 lw a2,0x0(at)
    I_ADDI(c, 1, 1, 8);  // 002d54b4 addi at,at,0x8
    I_ADDI(c, 2, 2, -1);  // 002d54b8 addi v0,v0,-0x1
    ;  // 002d54bc nop 
    br = B_EQ(c, 6, 3);  // 002d54c0 beq a2,v1,0x002d5510 /002d54c4 nop
    ;
    if (br) { goto L_002d5510; }
    br = B_GTZ(c, 2);  // 002d54c8 bgtz v0,0x002d54b0 /002d54cc addi s0,s0,0x800
    I_ADDI(c, 16, 16, 2048);
    if (br) { goto L_002d54b0; }
    I_LW(c, 2, 10, 12);  // 002d54d0 lw v0,0xc(t2)
    I_LW(c, 6, 10, 4);  // 002d54d4 lw a2,0x4(t2)
    I_ADDI(c, 1, 2, 1);  // 002d54d8 addi at,v0,0x1
    I_LW(c, 4, 10, 8);  // 002d54dc lw a0,0x8(t2)
    I_ANDI(c, 1, 1, 0x7u);  // 002d54e0 andi at,at,0x7
    I_SW(c, 1, 10, 12);  // 002d54e4 sw at,0xc(t2)
    I_SLL(c, 1, 2, 3);  // 002d54e8 sll at,v0,0x3
    I_SLL(c, 2, 2, 11);  // 002d54ec sll v0,v0,0xb
    I_ADD(c, 4, 4, 1);  // 002d54f0 add a0,a0,at
    I_ADD(c, 6, 6, 2);  // 002d54f4 add a2,a2,v0
    I_SW(c, 3, 4, 0);  // 002d54f8 sw v1,0x0(a0)
    I_SW(c, 7, 4, 4);  // 002d54fc sw a3,0x4(a0)
    setw(c, 31, F + 0x828u);  // 002d5500 jal 0x0030b358 /002d5504 addi a0,t8,0x0
    I_ADDI(c, 4, 24, 0);
    rc::call(c, t.f.coll_moby_test);
    I_LUI(c, 16, 0x7000u);  // 002d5508 lui s0,0x7000
    ;  // 002d550c nop 
L_002d5510:;
    I_LQC2(c, 15, 24, 16);  // 002d5510 lqc2 vf15,0x10(t8)
    I_LQC2(c, 16, 24, 192);  // 002d5514 lqc2 vf16,0xc0(t8)
    I_LQC2(c, 17, 24, 208);  // 002d5518 lqc2 vf17,0xd0(t8)
    I_LQC2(c, 18, 24, 224);  // 002d551c lqc2 vf18,0xe0(t8)
    I_LW(c, 2, 24, 44);  // 002d5520 lw v0,0x2c(t8)
    ;  // 002d5524 nop 
    I_LW(c, 15, 20, 12);  // 002d5528 lw t7,0xc(s4)
    I_LUI(c, 1, 0x4480u);  // 002d552c lui at,0x4480
    I_LW(c, 3, 24, 156);  // 002d5530 lw v1,0x9c(t8)
    ;  // 002d5534 nop 
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5538 qmtc2 at,vf1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[13].u[0] = static_cast<uint32_t>(g.lo); s.vf[13].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[13].u[2] = static_cast<uint32_t>(g.hi); s.vf[13].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d553c qmtc2 v0,vf13
    br = B_EQ(c, 15, 0);  // 002d5540 beq t7,zero,0x002d56a0 /002d5544 vmulx.xyz vf15,vf15,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[15].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[15].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[15].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[15].u[0] = r0; s.vf[15].u[1] = r1; s.vf[15].u[2] = r2; status(s); }
    if (br) { goto L_002d56a0; }
    br = B_LTZ(c, 3);  // 002d5548 bltz v1,0x002d56a0 /002d554c nop
    ;
    if (br) { goto L_002d56a0; }
    I_LUI(c, 13, 0x7000u);  // 002d5550 lui t5,0x7000
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[13].u[0])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d5554 vmulx.xyz vf3,vf16,vf13
    I_ORI(c, 13, 13, 0x1fe0u);  // 002d5558 ori t5,t5,0x1fe0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[17].u[2]) * cop(s.vf[13].u[0])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d555c vmulx.xyz vf4,vf17,vf13
    I_LW(c, 11, 20, 4);  // 002d5560 lw t3,0x4(s4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[18].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[18].u[1]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[18].u[2]) * cop(s.vf[13].u[0])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d5564 vmulx.xyz vf5,vf18,vf13
    I_LUI(c, 12, 0x80u);  // 002d5568 lui t4,0x80
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[15].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[15].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[15].u[2])); macclr(s, 3); s.vf[22].u[0] = r0; s.vf[22].u[1] = r1; s.vf[22].u[2] = r2; status(s); }  // 002d556c vsub.xyz vf22,vf31,vf15
    I_ORI(c, 12, 12, 0x8080u);  // 002d5570 ori t4,t4,0x8080
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[15].u[0], s.vf[15].u[1], s.vf[15].u[2], s.vf[15].u[3]}; s.vf[23].u[0] = f[0]; s.vf[23].u[1] = f[1]; s.vf[23].u[2] = f[2]; }  // 002d5574 vmove.xyz vf23,vf15
    I_PEXTLB(c, 12, 12, 0);  // 002d5578 pextlb t4,t4,zero
    I_PEXTLH(c, 12, 12, 0);  // 002d557c pextlh t4,t4,zero
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[22].u[0]) - cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[22].u[1]) - cop(s.vf[30].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[22].u[2]) - cop(s.vf[30].u[0])); macclr(s, 3); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; status(s); }  // 002d5580 vsubx.xyz vf11,vf22,vf30
    I_ADDI(c, 11, 11, 16);  // 002d5584 addi t3,t3,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[22].u[0]) + cop(s.vf[30].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[22].u[1]) + cop(s.vf[30].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[22].u[2]) + cop(s.vf[30].u[0])); macclr(s, 3); s.vf[12].u[0] = r0; s.vf[12].u[1] = r1; s.vf[12].u[2] = r2; status(s); }  // 002d5588 vaddx.xyz vf12,vf22,vf30
    I_ADD(c, 14, 20, 11);  // 002d558c add t6,s4,t3
    I_LD(c, 1, 14, 0);  // 002d5590 ld at,0x0(t6)
    I_LD(c, 2, 14, 8);  // 002d5594 ld v0,0x8(t6)
    I_PEXTLH(c, 1, 1, 0);  // 002d5598 pextlh at,at,zero
    I_PEXTLH(c, 2, 2, 0);  // 002d559c pextlh v0,v0,zero
    I_PSRAW(c, 1, 1, 16);  // 002d55a0 psraw at,at,0x10
    I_PSRAW(c, 2, 2, 16);  // 002d55a4 psraw v0,v0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d55a8 qmtc2 at,vf1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d55ac qmtc2 v0,vf2
L_002d55b0:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 002d55b0 vitof0.xyz vf1,vf1
    I_LD(c, 1, 14, 16);  // 002d55b4 ld at,0x10(t6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[2].u[2])) * 1.0f); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; }  // 002d55b8 vitof0.xyz vf2,vf2
    I_LD(c, 2, 14, 24);  // 002d55bc ld v0,0x18(t6)
    I_PEXTLH(c, 1, 1, 0);  // 002d55c0 pextlh at,at,zero
    I_PEXTLH(c, 2, 2, 0);  // 002d55c4 pextlh v0,v0,zero
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d55c8 vmulax.xyz ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[4].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d55cc vmadday.xyz ACC,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[5].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[5].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[5].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d55d0 vmaddz.xyz vf1,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[2].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d55d4 vmulax.xyz ACC,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[4].u[2]) * cop(s.vf[2].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d55d8 vmadday.xyz ACC,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[5].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[5].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[5].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d55dc vmaddz.xyz vf2,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[11].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[11].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[11].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d55e0 vsub.xyz vf6,vf1,vf11
    I_ADDI(c, 13, 13, 32);  // 002d55e4 addi t5,t5,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d55e8 vsub.xyz vf7,vf12,vf1
    I_ADDI(c, 14, 14, 16);  // 002d55ec addi t6,t6,0x10
    I_SQC2(c, 1, 13, 0);  // 002d55f0 sqc2 vf1,0x0(t5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[11].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[11].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) - cop(s.vf[11].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 002d55f4 vsub.xyz vf8,vf2,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) - cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) - cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) - cop(s.vf[2].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 002d55f8 vsub.xyz vf9,vf12,vf2
    I_SQC2(c, 2, 13, 16);  // 002d55fc sqc2 vf2,0x10(t5)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 002d5600 qmfc2 a2,vf6
    I_PSRAW(c, 1, 1, 16);  // 002d5604 psraw at,at,0x10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 002d5608 qmfc2 a3,vf7
    I_PSRAW(c, 2, 2, 16);  // 002d560c psraw v0,v0,0x10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 002d5610 qmfc2 t0,vf8
    I_PAND(c, 6, 6, 12);  // 002d5614 pand a2,a2,t4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[9].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[9].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }  // 002d5618 qmfc2 t1,vf9
    I_PAND(c, 7, 7, 12);  // 002d561c pand a3,a3,t4
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5620 qmtc2 at,vf1
    I_PAND(c, 8, 8, 12);  // 002d5624 pand t0,t0,t4
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d5628 qmtc2 v0,vf2
    I_PAND(c, 9, 9, 12);  // 002d562c pand t1,t1,t4
    I_PSRLW(c, 6, 6, 31);  // 002d5630 psrlw a2,a2,0x1f
    I_PSRLW(c, 7, 7, 30);  // 002d5634 psrlw a3,a3,0x1e
    I_PSRLW(c, 8, 8, 31);  // 002d5638 psrlw t0,t0,0x1f
    I_PSRLW(c, 9, 9, 30);  // 002d563c psrlw t1,t1,0x1e
    I_POR(c, 6, 6, 7);  // 002d5640 por a2,a2,a3
    I_POR(c, 8, 8, 9);  // 002d5644 por t0,t0,t1
    I_PPACH(c, 6, 0, 6);  // 002d5648 ppach a2,zero,a2
    I_PPACH(c, 8, 0, 8);  // 002d564c ppach t0,zero,t0
    I_PPACB(c, 6, 0, 6);  // 002d5650 ppacb a2,zero,a2
    I_PPACB(c, 8, 0, 8);  // 002d5654 ppacb t0,zero,t0
    I_SW(c, 6, 13, 12);  // 002d5658 sw a2,0xc(t5)
    I_ADDI(c, 15, 15, -16);  // 002d565c addi t7,t7,-0x10
    br = B_GTZ(c, 15);  // 002d5660 bgtz t7,0x002d55b0 /002d5664 sw t0,0x1c(t5)
    I_SW(c, 8, 13, 28);
    if (br) { goto L_002d55b0; }
    I_LW(c, 1, 20, 12);  // 002d5668 lw at,0xc(s4)
    I_LUI(c, 13, 0x7000u);  // 002d566c lui t5,0x7000
    I_LW(c, 14, 20, 8);  // 002d5670 lw t6,0x8(s4)
    I_ADD(c, 15, 20, 11);  // 002d5674 add t7,s4,t3
    I_ADD(c, 15, 15, 1);  // 002d5678 add t7,t7,at
    I_LUI(c, 11, 0x2u);  // 002d567c lui t3,0x2
    I_LW(c, 5, 15, 0);  // 002d5680 lw a1,0x0(t7)
    I_ADD(c, 14, 14, 15);  // 002d5684 add t6,t6,t7
    I_ORI(c, 11, 11, 0x202u);  // 002d5688 ori t3,t3,0x202
    I_ORI(c, 12, 0, 0x700u);  // 002d568c ori t4,zero,0x700
    I_PCPYH(c, 12, 0, 12);  // 002d5690 pcpyh t4,t4
    I_PEXTLB(c, 5, 11, 5);  // 002d5694 pextlb a1,t3,a1
    I_ORI(c, 13, 13, 0x2000u);  // 002d5698 j 0x002d50e0 /002d569c ori t5,t5,0x2000
    goto L_002d50e0;
L_002d56a0:;
    I_LW(c, 1, 20, 4);  // 002d56a0 lw at,0x4(s4)
    I_ANDI(c, 2, 19, 0x2u);  // 002d56a4 andi v0,s3,0x2
    br = B_GTZ(c, 2);  // 002d56a8 bgtz v0,0x002d5400 /002d56ac addi t7,s4,0x10
    I_ADDI(c, 15, 20, 16);
    if (br) { goto L_002d5400; }
    br = B_EQ(c, 1, 0);  // 002d56b0 beq at,zero,0x002d5400 /002d56b4 andi t5,s3,0x4
    I_ANDI(c, 13, 19, 0x4u);
    if (br) { goto L_002d5400; }
    I_ADDI(c, 14, 0, 0);  // 002d56b8 addi t6,zero,0x0
    I_SLTI(c, 13, 13, 1);  // 002d56bc slti t5,t5,0x1
    I_LW(c, 12, 24, 156);  // 002d56c0 lw t4,0x9c(t8)
    I_ADDI(c, 13, 13, 1);  // 002d56c4 addi t5,t5,0x1
L_002d56c8:;
    br = B_LTZ(c, 14);  // 002d56c8 bltz t6,0x002d5400 /002d56cc andi at,t4,0x1
    I_ANDI(c, 1, 12, 0x1u);
    if (br) { goto L_002d5400; }
    I_SRL(c, 12, 12, 1);  // 002d56d0 srl t4,t4,0x1
    I_LH(c, 14, 15, 2);  // 002d56d4 lh t6,0x2(t7)
    I_LB(c, 2, 15, 0);  // 002d56d8 lb v0,0x0(t7)
    I_ADDI(c, 15, 15, 32);  // 002d56dc addi t7,t7,0x20
    br = B_GTZ(c, 1);  // 002d56e0 bgtz at,0x002d56c8 /002d56e4 and at,t5,t6
    I_AND(c, 1, 13, 14);
    if (br) { goto L_002d56c8; }
    br = B_EQ(c, 1, 0);  // 002d56e8 beq at,zero,0x002d56c8 /002d56ec addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d56c8; }
    br = B_EQ(c, 2, 0);  // 002d56f0 beq v0,zero,0x002d5808 /002d56f4 addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d5808; }
    br = B_EQ(c, 2, 0);  // 002d56f8 beq v0,zero,0x002d57d0 /002d56fc addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d57d0; }
    br = B_EQ(c, 2, 0);  // 002d5700 beq v0,zero,0x002d57a0 /002d5704 addi v0,v0,-0x1
    I_ADDI(c, 2, 2, -1);
    if (br) { goto L_002d57a0; }
    I_LH(c, 1, 15, -28);  // 002d5708 lh at,-0x1c(t7)
    I_LH(c, 2, 15, -26);  // 002d570c lh v0,-0x1a(t7)
    I_SLL(c, 1, 1, 4);  // 002d5710 sll at,at,0x4
    I_SLL(c, 2, 2, 4);  // 002d5714 sll v0,v0,0x4
    I_ADD(c, 1, 1, 16);  // 002d5718 add at,at,s0
    I_ADD(c, 2, 2, 16);  // 002d571c add v0,v0,s0
    I_LQC2(c, 1, 1, 0);  // 002d5720 lqc2 vf1,0x0(at)
    I_LQC2(c, 2, 2, 0);  // 002d5724 lqc2 vf2,0x0(v0)
    I_LQC2(c, 3, 15, -32);  // 002d5728 lqc2 vf3,-0x20(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[13].u[0])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d572c vmulx.xyz vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[13].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d5730 vmulx.xyz vf2,vf2,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[3].u[3]) * cop(s.vf[13].u[0])); s.vf[3].u[3] = r3; status(s); }  // 002d5734 vmulx.w vf3,vf3,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d5738 vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[17].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[17].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[17].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d573c vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[18].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[18].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[18].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d5740 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[15].u[0]) * cop(s.vf[21].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[15].u[1]) * cop(s.vf[21].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[15].u[2]) * cop(s.vf[21].u[0])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d5744 vmaddx.xyz vf1,vf15,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[2].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d5748 vmulax.xyz ACC,vf16,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[17].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[17].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[17].u[2]) * cop(s.vf[2].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d574c vmadday.xyz ACC,vf17,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[18].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[18].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[18].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d5750 vmaddaz.xyz ACC,vf18,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[15].u[0]) * cop(s.vf[21].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[15].u[1]) * cop(s.vf[21].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[15].u[2]) * cop(s.vf[21].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d5754 vmaddx.xyz vf2,vf15,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d5758 vsub.xyz vf2,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d575c vsub.xyz vf4,vf31,vf1
L_002d5760:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 002d5760 vmul.xyz vf6,vf4,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 002d5764 vmul.xyz vf7,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) + cop(s.vf[6].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d5768 vadday.x ACC,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[6].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d576c vmaddz.x vf6,vf21,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) + cop(s.vf[7].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d5770 vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[7].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; status(s); }  // 002d5774 vmaddz.x vf7,vf21,vf7
    rc::cop2(c, 0x4a0733bcu);  // 002d5778 vdiv Q,vf6x,vf7x
    rc::cop2(c, 0x4a0003bfu);  // 002d577c vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 002d5780 vaddq.x vf6,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[6].u[0], s.vf[0].u[0]); s.vf[6].u[0] = r0; }  // 002d5784 vmax.x vf6,vf6,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[6].u[0], s.vf[21].u[0]); s.vf[6].u[0] = r0; }  // 002d5788 vmini.x vf6,vf6,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[6].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[6].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d578c vmulx.xyz vf2,vf2,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[2].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d5790 vadd.xyz vf1,vf1,vf2
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[3].u[0], s.vf[3].u[1], s.vf[3].u[2], s.vf[3].u[3]}; s.vf[1].u[3] = f[3]; }  // 002d5794 vmove.w vf1,vf3
    ;  // 002d5798 j 0x002d5820 /002d579c nop
    goto L_002d5820;
L_002d57a0:;
    I_LQC2(c, 1, 15, -16);  // 002d57a0 lqc2 vf1,-0x10(t7)
    I_LQC2(c, 2, 15, -32);  // 002d57a4 lqc2 vf2,-0x20(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[13].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[1].u[3]) * cop(s.vf[13].u[0])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 002d57a8 vmulx.xyzw vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[13].u[0])); macclr(s, 2); macclr(s, 3); s.vf[2].u[1] = r1; status(s); }  // 002d57ac vmulx.y vf2,vf2,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d57b0 vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[17].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[17].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[17].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d57b4 vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[18].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[18].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[18].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d57b8 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[15].u[0]) * cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[15].u[1]) * cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[15].u[2]) * cop(s.vf[0].u[3])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d57bc vmaddw.xyz vf1,vf15,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[18].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.vf[18].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[18].u[2]) * cop(s.vf[2].u[1])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d57c0 vmuly.xyz vf2,vf18,vf2
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[3].u[3] = f[3]; }  // 002d57c4 vmove.w vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 002d57c8 j 0x002d5760 /002d57cc vsub.xyz vf4,vf31,vf1
    goto L_002d5760;
L_002d57d0:;
    I_LW(c, 1, 15, -28);  // 002d57d0 lw at,-0x1c(t7)
    I_LQC2(c, 2, 15, -32);  // 002d57d4 lqc2 vf2,-0x20(t7)
    I_LQC2(c, 3, 15, -16);  // 002d57d8 lqc2 vf3,-0x10(t7)
    I_SLL(c, 1, 1, 4);  // 002d57dc sll at,at,0x4
    I_ADD(c, 1, 1, 16);  // 002d57e0 add at,at,s0
    I_LQC2(c, 1, 1, 0);  // 002d57e4 lqc2 vf1,0x0(at)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[2].u[0], s.vf[2].u[1], s.vf[2].u[2], s.vf[2].u[3]}; s.vf[1].u[3] = f[3]; }  // 002d57e8 vmove.w vf1,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[3].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d57ec vadd.xyz vf1,vf1,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[13].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[1].u[3]) * cop(s.vf[13].u[0])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 002d57f0 vmulx.xyzw vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d57f4 vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[17].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[17].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[17].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d57f8 vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[18].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[18].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[18].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d57fc vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[15].u[0]) * cop(s.vf[21].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[15].u[1]) * cop(s.vf[21].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[15].u[2]) * cop(s.vf[21].u[0])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d5800 j 0x002d5820 /002d5804 vmaddx.xyz vf1,vf15,vf21
    goto L_002d5820;
L_002d5808:;
    I_LQC2(c, 1, 15, -16);  // 002d5808 lqc2 vf1,-0x10(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[13].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[1].u[3]) * cop(s.vf[13].u[0])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 002d580c vmulx.xyzw vf1,vf1,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d5810 vmulax.xyz ACC,vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[17].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[17].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[17].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d5814 vmadday.xyz ACC,vf17,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[18].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[18].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[18].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 002d5818 vmaddaz.xyz ACC,vf18,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[15].u[0]) * cop(s.vf[21].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[15].u[1]) * cop(s.vf[21].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[15].u[2]) * cop(s.vf[21].u[0])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d581c vmaddx.xyz vf1,vf15,vf21
L_002d5820:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[30].u[0]) + cop(s.vf[1].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; status(s); }  // 002d5820 vaddw.x vf3,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[31].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[31].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[31].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d5824 vsub.xyz vf2,vf1,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[3].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; status(s); }  // 002d5828 vmul.x vf3,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d582c vmul.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[2].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d5830 vadday.x ACC,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[2].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[2].u[0] = r0; status(s); }  // 002d5834 vmaddz.x vf2,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) - cop(s.vf[2].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 002d5838 vsub.x vf5,vf3,vf2
    rc::cop2(c, 0x4a0203bdu);  // 002d583c vsqrt Q,vf2x
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[5].u[1]) << 32) | s.vf[5].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[5].u[3]) << 32) | s.vf[5].u[2]; }  // 002d5840 qmfc2 at,vf5
    I_DSLL32(c, 1, 1, 0);  // 002d5844 dsll32 at,at,0x0
    br = B_LTZ(c, 1);  // 002d5848 bltz at,0x002d56c8 /002d584c nop
    ;
    if (br) { goto L_002d56c8; }
    rc::cop2(c, 0x4a0003bfu);  // 002d5850 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[2].u[0] = r0; status(s); }  // 002d5854 vaddq.x vf2,vf0,Q
    rc::cop2(c, 0x4a6203bcu);  // 002d5858 vdiv Q,vf0w,vf2x
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[21].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[2].u[0] = r0; status(s); }  // 002d585c vmul.x vf2,vf2,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[2].u[0], s.vf[1].u[3]); s.vf[3].u[0] = r0; }  // 002d5860 vminiw.x vf3,vf2,vf1
    rc::cop2(c, 0x4a0003bfu);  // 002d5864 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + copf(s.q)); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[2].u[0] = r0; status(s); }  // 002d5868 vaddq.x vf2,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d586c vsub.xyz vf5,vf31,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[2].u[0])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d5870 vmulx.xyz vf5,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[3].u[0])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 002d5874 vmulx.xyz vf5,vf5,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[5].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[5].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d5878 vadd.xyz vf1,vf1,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[31].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[31].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[31].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d587c vsub.xyz vf2,vf1,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d5880 vmul.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[2].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 002d5884 vadday.x ACC,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[2].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[2].u[0] = r0; status(s); }  // 002d5888 vmaddz.x vf2,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[24].u[0]) - cop(s.vf[2].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; status(s); }  // 002d588c vsub.x vf3,vf24,vf2
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 002d5890 qmfc2 at,vf3
    I_DSLL32(c, 1, 1, 0);  // 002d5894 dsll32 at,at,0x0
    br = B_LTZ(c, 1);  // 002d5898 bltz at,0x002d56c8 /002d589c nop
    ;
    if (br) { goto L_002d56c8; }
    I_ADDI(c, 21, 24, 0);  // 002d58a0 addi s5,t8,0x0
    I_ADDI(c, 22, 15, -32);  // 002d58a4 addi s6,t7,-0x20
    I_SUB(c, 22, 0, 22);  // 002d58a8 sub s6,zero,s6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[21].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[24].u[0] = r0; status(s); }  // 002d58ac vmul.x vf24,vf2,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[1].u[2])); macclr(s, 3); s.vf[25].u[0] = r0; s.vf[25].u[1] = r1; s.vf[25].u[2] = r2; status(s); }  // 002d58b0 vadd.xyz vf25,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[5].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[5].u[2])); macclr(s, 3); s.vf[26].u[0] = r0; s.vf[26].u[1] = r1; s.vf[26].u[2] = r2; status(s); }  // 002d58b4 vadd.xyz vf26,vf0,vf5
    ;  // 002d58b8 j 0x002d56c8 /002d58bc nop
    goto L_002d56c8;
L_002d58c0:;
    br = B_EQ(c, 22, 0);  // 002d58c0 beq s6,zero,0x002d5938 /002d58c4 addi v0,zero,0x0
    I_ADDI(c, 2, 0, 0);
    if (br) { goto L_002d5938; }
    ;  // 002d58c8 nop 
    ;  // 002d58cc nop 
    rc::cop2(c, 0x4a18f3beu);  // 002d58d0 vrsqrt Q,vf30,vf24
    I_ADDI(c, 2, 0, 1);  // 002d58d4 addi v0,zero,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[31].u[0]) - cop(s.vf[25].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[31].u[1]) - cop(s.vf[25].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[31].u[2]) - cop(s.vf[25].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d58d8 vsub.xyz vf2,vf31,vf25
    I_LUI(c, 1, 0x3a80u);  // 002d58dc lui at,0x3a80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d58e0 qmtc2 at,vf1
    I_ANDI(c, 3, 19, 0x40u);  // 002d58e4 andi v1,s3,0x40
    br = B_NE(c, 3, 0);  // 002d58e8 bne v1,zero,0x002d59b0 /002d58ec vmulx.xyz vf25,vf25,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[25].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[25].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[25].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[25].u[0] = r0; s.vf[25].u[1] = r1; s.vf[25].u[2] = r2; status(s); }
    if (br) { goto L_002d59b0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[27].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[27].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[27].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[27].u[0] = r0; s.vf[27].u[1] = r1; s.vf[27].u[2] = r2; status(s); }  // 002d58f0 vmulx.xyz vf27,vf27,vf1
    ;  // 002d58f4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[28].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[28].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[28].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[28].u[0] = r0; s.vf[28].u[1] = r1; s.vf[28].u[2] = r2; status(s); }  // 002d58f8 vmulx.xyz vf28,vf28,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[29].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[29].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[29].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[29].u[0] = r0; s.vf[29].u[1] = r1; s.vf[29].u[2] = r2; status(s); }  // 002d58fc vmulx.xyz vf29,vf29,vf1
    c.set32(1, static_cast<int32_t>(hi(G.coll_out)));  // 002d5900 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.coll_out));  // 002d5904 addiu at,at,-0x700
    I_SQC2(c, 25, 1, 32);  // 002d5908 sqc2 vf25,0x20(at)
    I_SQC2(c, 26, 1, 64);  // 002d590c sqc2 vf26,0x40(at)
    I_SQC2(c, 27, 1, 80);  // 002d5910 sqc2 vf27,0x50(at)
    I_SQC2(c, 28, 1, 96);  // 002d5914 sqc2 vf28,0x60(at)
    I_SQC2(c, 29, 1, 112);  // 002d5918 sqc2 vf29,0x70(at)
    ;  // 002d591c nop 
    I_SW(c, 21, 1, 24);  // 002d5920 sw s5,0x18(at)
    I_SW(c, 22, 1, 28);  // 002d5924 sw s6,0x1c(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * copf(s.q)); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d5928 vmulq.xyz vf2,vf2,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d592c vmulx.xyz vf2,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[25].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[25].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) + cop(s.vf[25].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d5930 vadd.xyz vf2,vf2,vf25
    I_SQC2(c, 2, 1, 48);  // 002d5934 sqc2 vf2,0x30(at)
L_002d5938:;
    I_PCPYUD(c, 31, 31, 0);  // 002d5938 pcpyud ra,ra,zero
    I_PCPYUD(c, 23, 23, 0);  // 002d593c pcpyud s7,s7,zero
    I_PCPYUD(c, 22, 22, 0);  // 002d5940 pcpyud s6,s6,zero
    I_PCPYUD(c, 21, 21, 0);  // 002d5944 pcpyud s5,s5,zero
    I_PCPYUD(c, 20, 20, 0);  // 002d5948 pcpyud s4,s4,zero
    I_PCPYUD(c, 19, 19, 0);  // 002d594c pcpyud s3,s3,zero
    I_PCPYUD(c, 18, 18, 0);  // 002d5950 pcpyud s2,s2,zero
    I_PCPYUD(c, 17, 17, 0);  // 002d5954 pcpyud s1,s1,zero
    I_PCPYUD(c, 16, 16, 0);  // 002d5958 jr ra /002d595c pcpyud s0,s0,zero
    return;
L_002d5960:;
    I_LUI(c, 2, 0x3a80u);  // 002d5960 lui v0,0x3a80
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[30].u[0]) * cop(s.vf[30].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[24].u[0] = r0; status(s); }  // 002d5964 vmul.x vf24,vf30,vf30
    I_PCPYUD(c, 1, 24, 0);  // 002d5968 pcpyud at,t8,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 002d596c qmtc2 v0,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[27].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[27].u[1]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[27].u[2]) * cop(s.vf[3].u[0])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 002d5970 vmulx.xyz vf1,vf27,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[28].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[28].u[1]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[28].u[2]) * cop(s.vf[3].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 002d5974 vmulx.xyz vf2,vf28,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[29].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[29].u[1]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[29].u[2]) * cop(s.vf[3].u[0])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 002d5978 vmulx.xyz vf3,vf29,vf3
    ;  // 002d597c nop 
    I_SQC2(c, 1, 1, 0);  // 002d5980 sqc2 vf1,0x0(at)
    c.set32(2, static_cast<int32_t>(hi(G.coll_sphere_buf)));  // 002d5984 lui v0,0x1c
    I_ADDIU(c, 2, 2, lo(G.coll_sphere_buf));  // 002d5988 addiu v0,v0,0x4b80
    I_SQC2(c, 2, 1, 16);  // 002d598c sqc2 vf2,0x10(at)
    I_SQC2(c, 3, 1, 32);  // 002d5990 sqc2 vf3,0x20(at)
    I_ADDI(c, 2, 2, 4032);  // 002d5994 addi v0,v0,0xfc0
    I_SQC2(c, 26, 1, 48);  // 002d5998 sqc2 vf26,0x30(at)
    I_ADDI(c, 1, 1, 64);  // 002d599c addi at,at,0x40
    I_PMINW(c, 1, 1, 2);  // 002d59a0 pminw at,at,v0
    (void)rc::vu0_xfer(false);  // 002d59a4 qmtc2 zero,vf0
    I_PCPYLD(c, 24, 1, 24);  // 002d59a8 j 0x002d50e0 /002d59ac pcpyld t8,at,t8
    goto L_002d50e0;
L_002d59b0:;
    I_PCPYUD(c, 1, 24, 0);  // 002d59b0 pcpyud at,t8,zero
    (void)rc::vu0_xfer(false);  // 002d59b4 qmtc2 zero,vf0
    c.set32(2, static_cast<int32_t>(hi(G.coll_sphere_buf)));  // 002d59b8 lui v0,0x1c
    I_ADDIU(c, 2, 2, lo(G.coll_sphere_buf));  // 002d59bc addiu v0,v0,0x4b80
    I_SUB(c, 2, 1, 2);  // 002d59c0 sub v0,at,v0
    ;  // 002d59c4 nop 
    I_SRL(c, 2, 2, 6);  // 002d59c8 j 0x002d5938 /002d59cc srl v0,v0,0x6
    goto L_002d5938;
    // (not reached: the last block jumps back or returns)
}

void collision_register() {
    register_copies([](const ImageTable& t) { return t.f.coll_tree_walk; }, coll_tree_walk, "coll_tree_walk");
    register_copies([](const ImageTable& t) { return t.f.segment_collide_v; }, segment_collide_v, "segment_collide_v");
    register_copies([](const ImageTable& t) { return t.f.sphere_collide_v; }, sphere_collide_v, "sphere_collide_v");
}

}  // namespace rac2::game
