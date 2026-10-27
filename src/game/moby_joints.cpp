// The moby pass's joints (rac1-native's ovl/moby_joints.cpp and moby_skin.h): the pass's end calls moby_joints, which
// walks the ring of skinning records the draw loop wrote (moby_skin_all): per record its joints posed (moby_pose) on
// the scratchpad, then the moby's vertices skinned by the EE and VU0 into its VU1 chain (the skinning, L1 0x2d2818:
// src/game/moby_skin.cpp's sites). Every image's copy replaced through the images' table (image_table.h).
// docs/image-table.md, "The joints and the skip".
//
// The host's additions: the pose observer (moby_draw.h: the joints the skinning reads, per record) and the skip of the
// work only the GS path reads (the skinning, the texture slots) behind RAC2_MOBY_SKIP, as rac1's g_moby_mrp_skip.
#include "game/image_table.h"
#include "game/moby_draw.h"
#include "game/ports.h"

#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>

#include <runtime/mrp/moby_mrp.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::game {

MobyPoseObserver g_moby_pose_observer = nullptr;
MobySkip g_moby_skip;

namespace {
using namespace rac2::rc;
}  // namespace

// The pass's joints: the scratchpad's joint masks (0x3800, 0x800 bytes) from the level's, then the ring from its start
// (the draw loop's records) with the packet buffer's end as the joints' work buffer.
// orig: L1:0x00307920 (L22 0x3170c0, front 0x2a0180: every image's copy, image_table.h)
void moby_joints(Ctx& c) {
    const ImageTable& t = image_row("moby_joints");
    const uint32_t start = t.f.moby_joints;
    const uint32_t sp = c.r32(29) - 0x10u;
    const uint64_t ra = c.gpr[31].lo;
    c.set32(29, static_cast<int32_t>(sp));
    wr<uint64_t>(sp, ra);
    c.set32(4, 0);
    c.set32(31, static_cast<int32_t>(start + 0x10));
    rc::call(c, t.f.flush_cache);
    c.set32(5, static_cast<int32_t>(t.g.joint_masks));
    c.set32(4, static_cast<int32_t>(0x70003800u));
    c.set32(6, 0x800);
    c.set32(31, static_cast<int32_t>(start + 0x28));
    rc::call(c, t.f.copy_qwords);
    c.set32(4, rd<int32_t>(t.g.moby_records));
    c.set32(5, rd<int32_t>(t.g.packet_end));
    c.set32(31, static_cast<int32_t>(start + 0x38));
    rc::call(c, t.f.moby_skin_all);
    c.gpr[31].lo = ra;
    c.set32(29, static_cast<int32_t>(sp + 0x10u));
}

// The ring's records from a0 (to the one whose first word is 0), a1 the joints' work buffer: each one's joints posed,
// then skinned (the skinning returns the next record). The record and the work buffer kept in f0 / f1 across the calls,
// the saved registers at skin_regs (the pose and the skinning use them all); then a wait for the last fromSPR.
// orig: L1:0x0030da50 (L22 0x31d1f0, front 0x2a4d88)
void moby_skin_all(Ctx& c) {
    const ImageTable& t = image_row("moby_skin_all");
    const uint32_t start = t.f.moby_skin_all, regs = t.g.skin_regs;
    const uint32_t work = c.r32(5);
    uint32_t rec = c.r32(4);
    std::memcpy(&c.fpr[0], &rec, 4);
    std::memcpy(&c.fpr[1], &work, 4);
    static const int kSaved[12] = {16, 17, 18, 19, 20, 21, 22, 23, 28, 29, 30, 31};
    for (int i = 0; i < 12; ++i) wr<uint64_t>(regs + 8u * static_cast<uint32_t>(i), c.gpr[kSaved[i]].lo);
    c.set32(1, static_cast<int32_t>(regs));
    uint32_t first = rd<uint32_t>(rec);
    c.set32(1, static_cast<int32_t>(first));
    while (first != 0) {
        c.set32(5, static_cast<int32_t>(work));  // (mfc1 a1,f1)
        c.set32(31, static_cast<int32_t>(start + 0x58));
        rc::call(c, t.f.moby_pose);
        c.set32(4, static_cast<int32_t>(rec));  // (mfc1 a0,f0)
        rc::moby_pose(c);  // (fixes.py _moby_skin, as in the generated copies: the MRP's records)
        if (g_moby_pose_observer != nullptr) g_moby_pose_observer(rec);  // (host: the joints on the scratchpad)
        c.set32(5, static_cast<int32_t>(work));
        c.set32(31, static_cast<int32_t>(start + 0x68));
        // (a record with a shadow mesh -- its +0x14 / +0x16 --: its parts skipped, its shadow's chain data -- the shadow chunks drawn
        // from their records -- written by the MRP's reference, which also gives the next record: after the shadow's header)
        uint32_t next = g_moby_skip.skinning ? g_moby_skip.next(rec) : 0;
        const bool shadow = rd<uint32_t>(rec + 0x14) != 0;
        // (off by default: at 32:9 on level 4 the skipped hero's picture broke from vsync 4,500 -- docs/mrp-frame.md; RAC2_MOBY_SKIP_SHADOW=1
        // skips them too)
        static const bool skip_shadow = std::getenv("RAC2_MOBY_SKIP_SHADOW") != nullptr && std::atoi(std::getenv("RAC2_MOBY_SKIP_SHADOW")) != 0;
        if (shadow && !skip_shadow) next = 0;
        uint32_t shadow_next = 0;
        if (next != 0 && shadow && !mrp::moby_shadow_prepare(rec, mrp::moby_record_parts_end(rec), &shadow_next)) next = 0;
        if (next != 0 && shadow && shadow_next != next) {
            if (g_moby_skip.bad++ < 5) std::fprintf(stderr, "[moby-skip] a shadow mesh's next record: the draw loop's %08x, its header's %08x\n", next, shadow_next);
            next = 0;
        }
        if (next != 0 && !g_moby_skip.verify) {
            c.set32(2, static_cast<int32_t>(next));  // (host: the skinning skipped, the next record from the draw loop's)
            mrp::moby_skin_pads(rec);  // (host: but the chain's NOPs after the vertices written, as the skinning writes them)
            if (shadow) mrp::moby_shadow_commit();
        } else {
            rc::call(c, t.f.moby_skin);
            if (next != 0) g_moby_skip.checked(next, c.r32(2));
        }
        rc::moby_skinned(c);
        rec = c.r32(2);
        first = rd<uint32_t>(rec);
        c.set32(1, static_cast<int32_t>(first));
        c.set32(4, static_cast<int32_t>(rec));
        std::memcpy(&c.fpr[0], &rec, 4);
    }
    c.set32(1, static_cast<int32_t>(0x1000d000u));
    while ((rd<uint32_t>(0x1000d000u) & 0x100u) != 0) {  // (the last record's fromSPR)
    }
    c.set32(2, 0);
    c.set32(1, static_cast<int32_t>(regs));
    for (int i = 0; i < 12; ++i) c.gpr[kSaved[i]].lo = rd<uint64_t>(regs + 8u * static_cast<uint32_t>(i));
}

// A record's joints posed on the scratchpad (0x40 bytes a joint from 0x70000000), from its animation's frames and the
// work buffer. Hand-written VU0 assembly, kept instruction for instruction from RC2's generated code (each line's MIPS
// as its comment, its labels by address): it has no globals, its copies differ only in their jumps' targets.
// orig: L1:0x00309128 (L22 0x3188c8, front 0x2a1738)
void moby_pose(Ctx& c) {
    bool br = false; (void)br;
L_00309128:;
    I_ADDI(c, 7, 5, 0);  // 00309128 addi a3,a1,0x0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[28].u[0] = static_cast<uint32_t>(g.lo); s.vf[28].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[28].u[2] = static_cast<uint32_t>(g.hi); s.vf[28].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030912c qmtc2 a1,vf28
    I_LH(c, 10, 4, 16);  // 00309130 lh t2,0x10(a0)
    I_LW(c, 6, 4, 4);  // 00309134 lw a2,0x4(a0)
    br = B_EQ(c, 10, 0);  // 00309138 beq t2,zero,0x00309e0c /0030913c lui t3,0x3000
    I_LUI(c, 11, 0x3000u);
    if (br) { goto L_00309e0c; }
    I_OR(c, 12, 11, 10);  // 00309140 or t4,t3,t2
    I_ADDI(c, 7, 7, 8128);  // 00309144 addi a3,a3,0x1fc0
    I_SW(c, 12, 7, 0);  // 00309148 sw t4,0x0(a3)
    I_ADDI(c, 15, 4, 0);  // 0030914c addi t7,a0,0x0
    I_LW(c, 13, 15, 24);  // 00309150 lw t5,0x18(t7)
    I_PCEQW(c, 6, 6, 0);  // 00309154 pceqw a2,a2,zero
    I_LW(c, 9, 15, 36);  // 00309158 lw t1,0x24(t7)
    I_LUI(c, 14, 0x7000u);  // 0030915c lui t6,0x7000
    I_SW(c, 13, 7, 4);  // 00309160 sw t5,0x4(a3)
    I_LUI(c, 8, 0x1000u);  // 00309164 lui t0,0x1000
    I_ORI(c, 8, 8, 0xd400u);  // 00309168 ori t0,t0,0xd400
    I_NOR(c, 6, 6, 0);  // 0030916c nor a2,a2,zero
    I_LW(c, 25, 15, 8);  // 00309170 lw t9,0x8(t7)
    I_OR(c, 1, 11, 9);  // 00309174 or at,t3,t1
    I_LW(c, 24, 15, 12);  // 00309178 lw t8,0xc(t7)
    I_ORI(c, 6, 6, 0xffffu);  // 0030917c ori a2,a2,0xffff
    I_AND(c, 1, 1, 6);  // 00309180 and at,at,a2
    I_LW(c, 13, 15, 32);  // 00309184 lw t5,0x20(t7)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[18]; s.vf[29].u[0] = static_cast<uint32_t>(g.lo); s.vf[29].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[29].u[2] = static_cast<uint32_t>(g.hi); s.vf[29].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00309188 qmtc2 s2,vf29
    I_LH(c, 18, 15, 18);  // 0030918c lh s2,0x12(t7)
    I_SW(c, 1, 7, 16);  // 00309190 sw at,0x10(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) * cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) * cop(s.vf[0].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) * cop(s.vf[0].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * cop(s.vf[0].u[0])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 00309194 vmulx.xyzw vf1,vf0,vf0
    I_SW(c, 13, 7, 20);  // 00309198 sw t5,0x14(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) * cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) * cop(s.vf[0].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) * cop(s.vf[0].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * cop(s.vf[0].u[0])); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; s.vf[2].u[3] = r3; status(s); }  // 0030919c vmulx.xyzw vf2,vf0,vf0
    I_LW(c, 6, 15, 52);  // 003091a0 lw a2,0x34(t7)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[3].u[0] = f[1]; s.vf[3].u[1] = f[2]; s.vf[3].u[2] = f[3]; s.vf[3].u[3] = f[0]; }  // 003091a4 vmr32.xyzw vf3,vf0
    I_LW(c, 12, 15, 48);  // 003091a8 lw t4,0x30(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[3])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 003091ac vaddw.xyz vf4,vf0,vf0
    I_OR(c, 11, 0, 6);  // 003091b0 or t3,zero,a2
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) - cop(s.vf[0].u[3])); s.vf[4].u[3] = r3; status(s); }  // 003091b4 vsub.w vf4,vf0,vf0
    I_SW(c, 11, 7, 32);  // 003091b8 sw t3,0x20(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[0].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[1].u[0] = r0; status(s); }  // 003091bc vaddw.x vf1,vf1,vf0
    I_SW(c, 12, 7, 36);  // 003091c0 sw t4,0x24(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[0].u[3])); macclr(s, 2); macclr(s, 3); s.vf[2].u[1] = r1; status(s); }  // 003091c4 vaddw.y vf2,vf2,vf0
    ;  // 003091c8 sync 
    ;  // 003091cc nop 
    ;  // 003091d0 cache 0x1c,0x0(a3)
    ;  // 003091d4 sync 
    I_LQC2(c, 7, 15, 0);  // 003091d8 lqc2 vf7,0x0(t7)
    I_SLL(c, 1, 10, 4);  // 003091dc sll at,t2,0x4
    I_LW(c, 4, 15, 36);  // 003091e0 lw a0,0x24(t7)
    ;  // 003091e4 nop 
    I_LHU(c, 2, 15, 40);  // 003091e8 lhu v0,0x28(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[7].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 003091ec vsuby.x vf6,vf4,vf7
    I_LHU(c, 5, 15, 56);  // 003091f0 lhu a1,0x38(t7)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[7].u[0], s.vf[7].u[1], s.vf[7].u[2], s.vf[7].u[3]}; s.vf[7].u[0] = f[1]; s.vf[7].u[1] = f[2]; s.vf[7].u[2] = f[3]; s.vf[7].u[3] = f[0]; }  // 003091f4 vmr32.xyzw vf7,vf7
    I_LHU(c, 3, 15, 44);  // 003091f8 lhu v1,0x2c(t7)
    I_ADD(c, 1, 1, 14);  // 003091fc add at,at,t6
    I_LHU(c, 6, 15, 60);  // 00309200 lhu a2,0x3c(t7)
    I_ADDI(c, 1, 1, 8192);  // 00309204 addi at,at,0x2000
    I_ADDI(c, 13, 0, -1);  // 00309208 addi t5,zero,-0x1
    I_SLL(c, 4, 4, 4);  // 0030920c sll a0,a0,0x4
    I_SW(c, 13, 1, -4);  // 00309210 sw t5,-0x4(at)
    I_ADD(c, 4, 4, 1);  // 00309214 add a0,a0,at
    I_LW(c, 9, 15, 52);  // 00309218 lw t1,0x34(t7)
    I_ADD(c, 2, 2, 1);  // 0030921c add v0,v0,at
    I_SW(c, 13, 4, -4);  // 00309220 sw t5,-0x4(a0)
    I_ADD(c, 5, 5, 4);  // 00309224 add a1,a1,a0
    I_SLL(c, 9, 9, 4);  // 00309228 sll t1,t1,0x4
    I_ADD(c, 3, 3, 1);  // 0030922c add v1,v1,at
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[17]; s.vf[30].u[0] = static_cast<uint32_t>(g.lo); s.vf[30].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[30].u[2] = static_cast<uint32_t>(g.hi); s.vf[30].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00309230 qmtc2 s1,vf30
    I_ADD(c, 17, 9, 4);  // 00309234 add s1,t1,a0
    I_SW(c, 13, 17, -4);  // 00309238 sw t5,-0x4(s1)
    I_ADD(c, 6, 6, 4);  // 0030923c add a2,a2,a0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[13].lo = (static_cast<uint64_t>(s.vf[28].u[1]) << 32) | s.vf[28].u[0]; c.gpr[13].hi = (static_cast<uint64_t>(s.vf[28].u[3]) << 32) | s.vf[28].u[2]; }  // 00309240 qmfc2 t5,vf28
    ;  // 00309244 nop 
    I_SW(c, 7, 8, 48);  // 00309248 sw a3,0x30(t0)
    I_LW(c, 7, 15, 4);  // 0030924c lw a3,0x4(t7)
    I_ADDI(c, 13, 13, 16);  // 00309250 addi t5,t5,0x10
    I_ORI(c, 9, 0, 0x2000u);  // 00309254 ori t1,zero,0x2000
    I_SW(c, 9, 8, 128);  // 00309258 sw t1,0x80(t0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - cop(s.vf[0].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 0030925c vsubw.x vf5,vf0,vf0
    I_SQ(c, 0, 13, -16);  // 00309260 sq zero,-0x10(t5)
    ;  // 00309264 nop 
    I_ORI(c, 9, 0, 0x104u);  // 00309268 ori t1,zero,0x104
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[16]; s.vf[31].u[0] = static_cast<uint32_t>(g.lo); s.vf[31].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[31].u[2] = static_cast<uint32_t>(g.hi); s.vf[31].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030926c qmtc2 s0,vf31
    br = B_EQ(c, 7, 0);  // 00309270 beq a3,zero,0x00309744 /00309274 sw t1,0x0(t0)
    I_SW(c, 9, 8, 0);
    if (br) { goto L_00309744; }
    I_DADDU(c, 7, 10, 0);  // 00309278 move a3,t2
    I_ADDI(c, 9, 14, -64);  // 0030927c addi t1,t6,-0x40
    I_ADDI(c, 8, 13, -32);  // 00309280 addi t0,t5,-0x20
    ;  // 00309284 nop 
L_00309288:;
    I_ADDI(c, 9, 9, 64);  // 00309288 addi t1,t1,0x40
    I_SQC2(c, 4, 9, 0);  // 0030928c sqc2 vf4,0x0(t1)
    I_ADDI(c, 8, 8, 32);  // 00309290 addi t0,t0,0x20
    I_SQC2(c, 4, 9, 16);  // 00309294 sqc2 vf4,0x10(t1)
    I_ADDI(c, 7, 7, -1);  // 00309298 addi a3,a3,-0x1
    I_SQC2(c, 4, 8, 0);  // 0030929c sqc2 vf4,0x0(t0)
    br = B_GTZ(c, 7);  // 003092a0 bgtz a3,0x00309288 /003092a4 sqc2 vf4,0x10(t0)
    I_SQC2(c, 4, 8, 16);
    if (br) { goto L_00309288; }
L_003092a8:;
    I_LW(c, 7, 1, -4);  // 003092a8 lw a3,-0x4(at)
    I_ADDI(c, 8, 0, -1);  // 003092ac addi t0,zero,-0x1
    ;  // 003092b0 nop 
    ;  // 003092b4 nop 
    ;  // 003092b8 nop 
    br = B_EQ(c, 7, 8);  // 003092bc beq a3,t0,0x003092a8 /003092c0 nop
    ;
    if (br) { goto L_003092a8; }
    I_DADDU(c, 7, 10, 0);  // 003092c4 move a3,t2
    I_ORI(c, 8, 14, 0x2000u);  // 003092c8 ori t0,t6,0x2000
    I_ADDI(c, 9, 14, -256);  // 003092cc addi t1,t6,-0x100
    ;  // 003092d0 nop 
L_003092d4:;
    I_LQC2(c, 16, 8, 0);  // 003092d4 lqc2 vf16,0x0(t0)
    I_ADDI(c, 9, 9, 256);  // 003092d8 addi t1,t1,0x100
    I_LQC2(c, 17, 8, 16);  // 003092dc lqc2 vf17,0x10(t0)
    I_ADDI(c, 7, 7, -4);  // 003092e0 addi a3,a3,-0x4
    I_LQC2(c, 18, 8, 32);  // 003092e4 lqc2 vf18,0x20(t0)
    I_LQC2(c, 19, 8, 48);  // 003092e8 lqc2 vf19,0x30(t0)
    I_SQC2(c, 16, 9, 32);  // 003092ec sqc2 vf16,0x20(t1)
    I_SQC2(c, 17, 9, 96);  // 003092f0 sqc2 vf17,0x60(t1)
    I_SQC2(c, 18, 9, 160);  // 003092f4 sqc2 vf18,0xa0(t1)
    I_SQC2(c, 19, 9, 224);  // 003092f8 sqc2 vf19,0xe0(t1)
    I_SQC2(c, 16, 9, 48);  // 003092fc sqc2 vf16,0x30(t1)
    I_SQC2(c, 17, 9, 112);  // 00309300 sqc2 vf17,0x70(t1)
    I_SQC2(c, 18, 9, 176);  // 00309304 sqc2 vf18,0xb0(t1)
    I_SQC2(c, 19, 9, 240);  // 00309308 sqc2 vf19,0xf0(t1)
    I_SW(c, 0, 9, 60);  // 0030930c sw zero,0x3c(t1)
    I_SW(c, 0, 9, 124);  // 00309310 sw zero,0x7c(t1)
    I_ADDI(c, 8, 8, 64);  // 00309314 addi t0,t0,0x40
    I_SW(c, 0, 9, 188);  // 00309318 sw zero,0xbc(t1)
    br = B_GTZ(c, 7);  // 0030931c bgtz a3,0x003092d4 /00309320 sw zero,0xfc(t1)
    I_SW(c, 0, 9, 252);
    if (br) { goto L_003092d4; }
L_00309324:;
    I_LW(c, 7, 4, -4);  // 00309324 lw a3,-0x4(a0)
    I_ADDI(c, 8, 0, -1);  // 00309328 addi t0,zero,-0x1
    ;  // 0030932c nop 
    ;  // 00309330 nop 
    ;  // 00309334 nop 
    br = B_EQ(c, 7, 8);  // 00309338 beq a3,t0,0x00309324 /0030933c nop
    ;
    if (br) { goto L_00309324; }
    I_ADDI(c, 16, 13, -16);  // 00309340 addi s0,t5,-0x10
    I_ADDI(c, 11, 13, -28);  // 00309344 addi t3,t5,-0x1c
L_00309348:;
    br = B_EQ(c, 2, 3);  // 00309348 beq v0,v1,0x003093a0 /0030934c ld a3,0x0(v0)
    I_LD(c, 7, 2, 0);
    if (br) { goto L_003093a0; }
    I_LBU(c, 9, 2, 6);  // 00309350 lbu t1,0x6(v0)
    I_ADDI(c, 2, 2, 8);  // 00309354 addi v0,v0,0x8
    I_PEXTLH(c, 8, 7, 0);  // 00309358 pextlh t0,a3,zero
    I_PSRLW(c, 8, 8, 13);  // 0030935c psrlw t0,t0,0xd
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00309360 qmtc2 t0,vf8
    I_SLL(c, 12, 9, 6);  // 00309364 sll t4,t1,0x6
    I_SLL(c, 9, 9, 5);  // 00309368 sll t1,t1,0x5
    I_ADD(c, 12, 12, 14);  // 0030936c add t4,t4,t6
    br = B_LTZ(c, 7);  // 00309370 bltz a3,0x00309390 /00309374 vitof15.xyz vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; }
    if (br) { goto L_00309390; }
    I_ADD(c, 9, 9, 13);  // 00309378 add t1,t1,t5
    ;  // 0030937c nop 
    I_SW(c, 9, 16, 12);  // 00309380 sw t1,0xc(s0)
    I_DADDU(c, 16, 9, 0);  // 00309384 move s0,t1
    I_SQC2(c, 8, 9, 0);  // 00309388 j 0x00309348 /0030938c sqc2 vf8,0x0(t1)
    goto L_00309348;
L_00309390:;
    I_SW(c, 12, 11, 12);  // 00309390 sw t4,0xc(t3)
    I_DADDU(c, 11, 12, 0);  // 00309394 move t3,t4
    I_SQC2(c, 8, 12, 0);  // 00309398 j 0x00309348 /0030939c sqc2 vf8,0x0(t4)
    goto L_00309348;
L_003093a0:;
    I_LH(c, 2, 15, 46);  // 003093a0 lh v0,0x2e(t7)
    I_ADDI(c, 12, 13, -72);  // 003093a4 addi t4,t5,-0x48
L_003093a8:;
    br = B_EQ(c, 2, 0);  // 003093a8 beq v0,zero,0x00309400 /003093ac ld a3,0x0(v1)
    I_LD(c, 7, 3, 0);
    if (br) { goto L_00309400; }
    I_LB(c, 8, 3, 6);  // 003093b0 lb t0,0x6(v1)
    I_ADDI(c, 2, 2, -1);  // 003093b4 addi v0,v0,-0x1
    I_PEXTLH(c, 7, 7, 0);  // 003093b8 pextlh a3,a3,zero
    I_PSRAW(c, 7, 7, 16);  // 003093bc psraw a3,a3,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003093c0 qmtc2 a3,vf8
    I_SLL(c, 8, 8, 6);  // 003093c4 sll t0,t0,0x6
    I_ADDI(c, 3, 3, 8);  // 003093c8 addi v1,v1,0x8
    ;  // 003093cc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * 1.0f); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; }  // 003093d0 vitof0.xyz vf8,vf8
    I_ADD(c, 8, 8, 14);  // 003093d4 add t0,t0,t6
    I_LW(c, 7, 8, 44);  // 003093d8 lw a3,0x2c(t0)
    ;  // 003093dc nop 
    I_SW(c, 8, 12, 60);  // 003093e0 sw t0,0x3c(t4)
    I_DADDU(c, 12, 8, 0);  // 003093e4 move t4,t0
    I_SW(c, 0, 8, 60);  // 003093e8 sw zero,0x3c(t0)
    ;  // 003093ec nop 
    I_SQC2(c, 8, 8, 32);  // 003093f0 sqc2 vf8,0x20(t0)
    ;  // 003093f4 nop 
    I_SW(c, 7, 8, 44);  // 003093f8 j 0x003093a8 /003093fc sw a3,0x2c(t0)
    goto L_003093a8;
L_00309400:;
    I_LW(c, 7, 17, -4);  // 00309400 lw a3,-0x4(s1)
    I_ADDI(c, 8, 0, -1);  // 00309404 addi t0,zero,-0x1
    ;  // 00309408 nop 
    ;  // 0030940c nop 
    ;  // 00309410 nop 
    br = B_EQ(c, 7, 8);  // 00309414 beq a3,t0,0x00309400 /00309418 nop
    ;
    if (br) { goto L_00309400; }
L_0030941c:;
    br = B_EQ(c, 5, 6);  // 0030941c beq a1,a2,0x00309494 /00309420 ld a3,0x0(a1)
    I_LD(c, 7, 5, 0);
    if (br) { goto L_00309494; }
    I_LBU(c, 9, 5, 6);  // 00309424 lbu t1,0x6(a1)
    I_ADDI(c, 5, 5, 8);  // 00309428 addi a1,a1,0x8
    I_PEXTLH(c, 8, 7, 0);  // 0030942c pextlh t0,a3,zero
    I_PSRLW(c, 8, 8, 13);  // 00309430 psrlw t0,t0,0xd
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00309434 qmtc2 t0,vf8
    I_SLL(c, 3, 9, 6);  // 00309438 sll v1,t1,0x6
    I_SLL(c, 9, 9, 5);  // 0030943c sll t1,t1,0x5
    I_ADD(c, 3, 3, 14);  // 00309440 add v1,v1,t6
    br = B_LTZ(c, 7);  // 00309444 bltz a3,0x00309474 /00309448 vitof15.xyz vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; }
    if (br) { goto L_00309474; }
    I_ADD(c, 9, 9, 13);  // 0030944c add t1,t1,t5
    ;  // 00309450 nop 
    I_LW(c, 8, 9, 28);  // 00309454 lw t0,0x1c(t1)
    ;  // 00309458 nop 
    br = B_NE(c, 8, 0);  // 0030945c bne t0,zero,0x0030941c /00309460 sqc2 vf8,0x10(t1)
    I_SQC2(c, 8, 9, 16);
    if (br) { goto L_0030941c; }
    I_SW(c, 9, 16, 12);  // 00309464 sw t1,0xc(s0)
    I_DADDU(c, 16, 9, 0);  // 00309468 move s0,t1
    ;  // 0030946c j 0x0030941c /00309470 nop
    goto L_0030941c;
L_00309474:;
    I_LW(c, 8, 3, 12);  // 00309474 lw t0,0xc(v1)
    ;  // 00309478 nop 
    br = B_NE(c, 8, 0);  // 0030947c bne t0,zero,0x0030941c /00309480 sqc2 vf8,0x10(v1)
    I_SQC2(c, 8, 3, 16);
    if (br) { goto L_0030941c; }
    I_SW(c, 3, 11, 12);  // 00309484 sw v1,0xc(t3)
    I_DADDU(c, 11, 3, 0);  // 00309488 move t3,v1
    ;  // 0030948c j 0x0030941c /00309490 nop
    goto L_0030941c;
L_00309494:;
    I_SW(c, 0, 11, 12);  // 00309494 sw zero,0xc(t3)
    I_SW(c, 0, 16, 12);  // 00309498 sw zero,0xc(s0)
    I_LH(c, 2, 15, 62);  // 0030949c lh v0,0x3e(t7)
    ;  // 003094a0 nop 
L_003094a4:;
    br = B_EQ(c, 2, 0);  // 003094a4 beq v0,zero,0x00309514 /003094a8 ld a3,0x0(a2)
    I_LD(c, 7, 6, 0);
    if (br) { goto L_00309514; }
    I_LB(c, 8, 6, 6);  // 003094ac lb t0,0x6(a2)
    I_ADDI(c, 2, 2, -1);  // 003094b0 addi v0,v0,-0x1
    I_PEXTLH(c, 7, 7, 0);  // 003094b4 pextlh a3,a3,zero
    I_PSRAW(c, 7, 7, 16);  // 003094b8 psraw a3,a3,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003094bc qmtc2 a3,vf8
    I_SLL(c, 8, 8, 6);  // 003094c0 sll t0,t0,0x6
    I_ADDI(c, 6, 6, 8);  // 003094c4 addi a2,a2,0x8
    ;  // 003094c8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * 1.0f); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; }  // 003094cc vitof0.xyz vf8,vf8
    I_ADD(c, 8, 8, 14);  // 003094d0 add t0,t0,t6
    I_LW(c, 3, 8, 60);  // 003094d4 lw v1,0x3c(t0)
    ;  // 003094d8 nop 
    ;  // 003094dc nop 
    ;  // 003094e0 nop 
    ;  // 003094e4 nop 
    ;  // 003094e8 nop 
    ;  // 003094ec nop 
    ;  // 003094f0 nop 
    I_SQC2(c, 8, 8, 48);  // 003094f4 sqc2 vf8,0x30(t0)
    ;  // 003094f8 nop 
    br = B_NE(c, 3, 0);  // 003094fc bne v1,zero,0x003094a4 /00309500 sw v1,0x3c(t0)
    I_SW(c, 3, 8, 60);
    if (br) { goto L_003094a4; }
    I_SW(c, 8, 12, 60);  // 00309504 sw t0,0x3c(t4)
    I_DADDU(c, 12, 8, 0);  // 00309508 move t4,t0
    I_SW(c, 0, 8, 60);  // 0030950c j 0x003094a4 /00309510 sw zero,0x3c(t0)
    goto L_003094a4;
L_00309514:;
    I_LW(c, 3, 13, -16);  // 00309514 lw v1,-0x10(t5)
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[10].u[3] = f[3]; }  // 00309518 vmove.w vf10,vf0
L_0030951c:;
    br = B_EQ(c, 3, 0);  // 0030951c beq v1,zero,0x00309544 /00309520 move v0,v1
    I_DADDU(c, 2, 3, 0);
    if (br) { goto L_00309544; }
    I_LQC2(c, 8, 2, 0);  // 00309524 lqc2 vf8,0x0(v0)
    I_LQC2(c, 9, 2, 16);  // 00309528 lqc2 vf9,0x10(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[6].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[6].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 0030952c vmulax.xyz ACC,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[9].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[9].u[1]) * cop(s.vf[7].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[9].u[2]) * cop(s.vf[7].u[0])); macclr(s, 3); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; status(s); }  // 00309530 vmaddx.xyz vf10,vf9,vf7
    I_LW(c, 3, 2, 12);  // 00309534 lw v1,0xc(v0)
    rc::vu0_sync();  // 00309538 vnop 
    I_SQC2(c, 10, 2, 16);  // 0030953c j 0x0030951c /00309540 sqc2 vf10,0x10(v0)
    goto L_0030951c;
L_00309544:;
    I_LW(c, 2, 13, -12);  // 00309544 lw v0,-0xc(t5)
    ;  // 00309548 nop 
L_0030954c:;
    br = B_EQ(c, 2, 0);  // 0030954c beq v0,zero,0x0030957c /00309550 nop
    ;
    if (br) { goto L_0030957c; }
    I_LQC2(c, 8, 2, 32);  // 00309554 lqc2 vf8,0x20(v0)
    I_LQC2(c, 9, 2, 48);  // 00309558 lqc2 vf9,0x30(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[6].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[6].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 0030955c vmulax.xyz ACC,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[9].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[9].u[1]) * cop(s.vf[7].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[9].u[2]) * cop(s.vf[7].u[0])); macclr(s, 3); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; status(s); }  // 00309560 vmaddx.xyz vf10,vf9,vf7
    I_LW(c, 3, 2, 44);  // 00309564 lw v1,0x2c(v0)
    ;  // 00309568 nop 
    I_SQC2(c, 10, 2, 32);  // 0030956c sqc2 vf10,0x20(v0)
    I_SW(c, 3, 2, 44);  // 00309570 sw v1,0x2c(v0)
    I_LW(c, 2, 2, 60);  // 00309574 j 0x0030954c /00309578 lw v0,0x3c(v0)
    goto L_0030954c;
L_0030957c:;
    I_ANDI(c, 7, 18, 0x400u);  // 0030957c andi a3,s2,0x400
    ;  // 00309580 nop 
    br = B_NE(c, 7, 0);  // 00309584 bne a3,zero,0x003096ac /00309588 nop
    ;
    if (br) { goto L_003096ac; }
    I_DADDU(c, 2, 10, 0);  // 0030958c move v0,t2
    I_ADDI(c, 12, 14, -128);  // 00309590 addi t4,t6,-0x80
L_00309594:;
    br = B_LEZ(c, 2);  // 00309594 blez v0,0x003098e0 /00309598 lq a3,0x0(at)
    I_LQ(c, 7, 1, 0);
    if (br) { goto L_003098e0; }
    I_ADDI(c, 2, 2, -2);  // 0030959c addi v0,v0,-0x2
    I_LQ(c, 8, 4, 0);  // 003095a0 lq t0,0x0(a0)
    I_PEXTLH(c, 5, 7, 0);  // 003095a4 pextlh a1,a3,zero
    (void)rc::vu0_xfer(false);  // 003095a8 qmtc2 zero,vf0
    I_PSRAW(c, 5, 5, 16);  // 003095ac psraw a1,a1,0x10
    (void)rc::vu0_xfer(false);  // 003095b0 qmtc2 zero,vf0
    I_PEXTLH(c, 6, 8, 0);  // 003095b4 pextlh a2,t0,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003095b8 qmtc2 a1,vf8
    I_PSRAW(c, 6, 6, 16);  // 003095bc psraw a2,a2,0x10
    (void)rc::vu0_xfer(false);  // 003095c0 qmtc2 zero,vf0
    I_PEXTUH(c, 7, 7, 0);  // 003095c4 pextuh a3,a3,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[6]; s.vf[9].u[0] = static_cast<uint32_t>(g.lo); s.vf[9].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[9].u[2] = static_cast<uint32_t>(g.hi); s.vf[9].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003095c8 qmtc2 a2,vf9
    I_PSRAW(c, 7, 7, 16);  // 003095cc psraw a3,a3,0x10
    I_PEXTUH(c, 8, 8, 0);  // 003095d0 pextuh t0,t0,zero
    I_PSRAW(c, 8, 8, 16);  // 003095d4 psraw t0,t0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003095d8 qmtc2 a3,vf10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003095dc qmtc2 t0,vf11
    ;  // 003095e0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[3])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; }  // 003095e4 vitof15.xyzw vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[3])) * (1.0f / 32768.0f)); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; }  // 003095e8 vitof15.xyzw vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[3])) * (1.0f / 32768.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; }  // 003095ec vitof15.xyzw vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[3])) * (1.0f / 32768.0f)); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; }  // 003095f0 vitof15.xyzw vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[9].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[9].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[8].u[3]) * cop(s.vf[9].u[3])); s.vf[12].u[0] = r0; s.vf[12].u[1] = r1; s.vf[12].u[2] = r2; s.vf[12].u[3] = r3; status(s); }  // 003095f4 vmul.xyzw vf12,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[11].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) * cop(s.vf[11].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) * cop(s.vf[11].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) * cop(s.vf[11].u[3])); s.vf[13].u[0] = r0; s.vf[13].u[1] = r1; s.vf[13].u[2] = r2; s.vf[13].u[3] = r3; status(s); }  // 003095f8 vmul.xyzw vf13,vf10,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[5].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[5].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[9].u[3]) * cop(s.vf[5].u[0])); s.vf[14].u[0] = r0; s.vf[14].u[1] = r1; s.vf[14].u[2] = r2; s.vf[14].u[3] = r3; status(s); }  // 003095fc vmulx.xyzw vf14,vf9,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) * cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) * cop(s.vf[5].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) * cop(s.vf[5].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[11].u[3]) * cop(s.vf[5].u[0])); s.vf[15].u[0] = r0; s.vf[15].u[1] = r1; s.vf[15].u[2] = r2; s.vf[15].u[3] = r3; status(s); }  // 00309600 vmulx.xyzw vf15,vf11,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[6].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[6].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[8].u[3]) * cop(s.vf[6].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309604 vmulax.xyzw ACC,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[9].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[9].u[1]) * cop(s.vf[7].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[9].u[2]) * cop(s.vf[7].u[0])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[9].u[3]) * cop(s.vf[7].u[0])); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; status(s); }  // 00309608 vmaddx.xyzw vf8,vf9,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[7].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[7].u[0])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[14].u[3]) * cop(s.vf[7].u[0])); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; status(s); }  // 0030960c vmaddx.xyzw vf9,vf14,vf7
    I_ADDI(c, 1, 1, 16);  // 00309610 addi at,at,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) + cop(s.vf[12].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 00309614 vaddax.y ACC,vf12,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[12].u[2])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 00309618 vmaddaz.y ACC,vf4,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[12].u[3])); macclr(s, 2); macclr(s, 3); s.vf[12].u[1] = r1; status(s); }  // 0030961c vmaddw.y vf12,vf4,vf12
    I_ADDI(c, 4, 4, 16);  // 00309620 addi a0,a0,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) + cop(s.vf[13].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 00309624 vaddax.y ACC,vf13,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[13].u[2])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 00309628 vmaddaz.y ACC,vf4,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[13].u[3])); macclr(s, 2); macclr(s, 3); s.vf[13].u[1] = r1; status(s); }  // 0030962c vmaddw.y vf13,vf4,vf13
    ;  // 00309630 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) * cop(s.vf[6].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) * cop(s.vf[6].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) * cop(s.vf[6].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309634 vmulax.xyzw ACC,vf10,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[12].u[1]) << 32) | s.vf[12].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[12].u[3]) << 32) | s.vf[12].u[2]; }  // 00309638 qmfc2 a3,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[11].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[11].u[1]) * cop(s.vf[7].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[11].u[2]) * cop(s.vf[7].u[0])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[11].u[3]) * cop(s.vf[7].u[0])); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; status(s); }  // 0030963c vmaddx.xyzw vf10,vf11,vf7
    I_ADDI(c, 12, 12, 128);  // 00309640 addi t4,t4,0x80
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[15].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[15].u[1]) * cop(s.vf[7].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[15].u[2]) * cop(s.vf[7].u[0])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[15].u[3]) * cop(s.vf[7].u[0])); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; status(s); }  // 00309644 vmaddx.xyzw vf11,vf15,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[13].u[1]) << 32) | s.vf[13].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[13].u[3]) << 32) | s.vf[13].u[2]; }  // 00309648 qmfc2 t0,vf13
    if (B_GEZ(c, 7)) {  // 0030964c bgezl a3,0x0030965c /00309650 vmul.xyzw vf9,vf8,vf8
      { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[8].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[8].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[8].u[3]) * cop(s.vf[8].u[3])); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; status(s); }
      goto L_0030965c;
    }
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[9].u[0], s.vf[9].u[1], s.vf[9].u[2], s.vf[9].u[3]}; s.vf[8].u[0] = f[0]; s.vf[8].u[1] = f[1]; s.vf[8].u[2] = f[2]; s.vf[8].u[3] = f[3]; }  // 00309654 vmove.xyzw vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[9].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[9].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[9].u[3]) * cop(s.vf[9].u[3])); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; status(s); }  // 00309658 vmul.xyzw vf9,vf9,vf9
L_0030965c:;
    if (B_GEZ(c, 8)) {  // 0030965c bgezl t0,0x0030966c /00309660 vmul.xyzw vf11,vf10,vf10
      { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) * cop(s.vf[10].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) * cop(s.vf[10].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) * cop(s.vf[10].u[3])); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; status(s); }
      goto L_0030966c;
    }
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[11].u[0], s.vf[11].u[1], s.vf[11].u[2], s.vf[11].u[3]}; s.vf[10].u[0] = f[0]; s.vf[10].u[1] = f[1]; s.vf[10].u[2] = f[2]; s.vf[10].u[3] = f[3]; }  // 00309664 vmove.xyzw vf10,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) * cop(s.vf[11].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) * cop(s.vf[11].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) * cop(s.vf[11].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[11].u[3]) * cop(s.vf[11].u[3])); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; status(s); }  // 00309668 vmul.xyzw vf11,vf11,vf11
L_0030966c:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) + cop(s.vf[9].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 0030966c vadday.x ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[9].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 00309670 vmaddaz.x ACC,vf4,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[9].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; status(s); }  // 00309674 vmaddw.x vf9,vf4,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) + cop(s.vf[11].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 00309678 vadday.x ACC,vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[11].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 0030967c vmaddaz.x ACC,vf4,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[11].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[11].u[0] = r0; status(s); }  // 00309680 vmaddw.x vf11,vf4,vf11
    rc::cop2(c, 0x4a6903beu);  // 00309684 vrsqrt Q,vf0,vf9
    rc::cop2(c, 0x4a0003bfu);  // 00309688 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * copf(s.q)); const uint32_t r3 = macw(s, 3, cop(s.vf[8].u[3]) * copf(s.q)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; status(s); }  // 0030968c vmulq.xyzw vf8,vf8,Q
    rc::cop2(c, 0x4a6b03beu);  // 00309690 vrsqrt Q,vf0,vf11
    rc::cop2(c, 0x4a0003bfu);  // 00309694 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) * copf(s.q)); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) * copf(s.q)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; status(s); }  // 00309698 vmulq.xyzw vf10,vf10,Q
    I_SQC2(c, 8, 12, 0);  // 0030969c sqc2 vf8,0x0(t4)
    ;  // 003096a0 nop 
    I_SQC2(c, 10, 12, 64);  // 003096a4 j 0x00309594 /003096a8 sqc2 vf10,0x40(t4)
    goto L_00309594;
L_003096ac:;
    I_DADDU(c, 2, 10, 0);  // 003096ac move v0,t2
    I_ADDI(c, 12, 14, -128);  // 003096b0 addi t4,t6,-0x80
L_003096b4:;
    br = B_LEZ(c, 2);  // 003096b4 blez v0,0x0030973c /003096b8 lq a3,0x0(at)
    I_LQ(c, 7, 1, 0);
    if (br) { goto L_0030973c; }
    I_ADDI(c, 2, 2, -2);  // 003096bc addi v0,v0,-0x2
    I_LQ(c, 8, 4, 0);  // 003096c0 lq t0,0x0(a0)
    I_PEXTLH(c, 5, 7, 0);  // 003096c4 pextlh a1,a3,zero
    (void)rc::vu0_xfer(false);  // 003096c8 qmtc2 zero,vf0
    I_PSRAW(c, 5, 5, 16);  // 003096cc psraw a1,a1,0x10
    (void)rc::vu0_xfer(false);  // 003096d0 qmtc2 zero,vf0
    I_PEXTLH(c, 6, 8, 0);  // 003096d4 pextlh a2,t0,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003096d8 qmtc2 a1,vf8
    I_PSRAW(c, 6, 6, 16);  // 003096dc psraw a2,a2,0x10
    (void)rc::vu0_xfer(false);  // 003096e0 qmtc2 zero,vf0
    I_PEXTUH(c, 7, 7, 0);  // 003096e4 pextuh a3,a3,zero
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[6]; s.vf[9].u[0] = static_cast<uint32_t>(g.lo); s.vf[9].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[9].u[2] = static_cast<uint32_t>(g.hi); s.vf[9].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003096e8 qmtc2 a2,vf9
    I_PSRAW(c, 7, 7, 16);  // 003096ec psraw a3,a3,0x10
    I_PEXTUH(c, 8, 8, 0);  // 003096f0 pextuh t0,t0,zero
    I_PSRAW(c, 8, 8, 16);  // 003096f4 psraw t0,t0,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003096f8 qmtc2 a3,vf10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003096fc qmtc2 t0,vf11
    ;  // 00309700 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[3])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; }  // 00309704 vitof15.xyzw vf8,vf8
    I_ADDI(c, 12, 12, 128);  // 00309708 addi t4,t4,0x80
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[3])) * (1.0f / 32768.0f)); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; }  // 0030970c vitof15.xyzw vf9,vf9
    I_ADDI(c, 1, 1, 16);  // 00309710 addi at,at,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[3])) * (1.0f / 32768.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; }  // 00309714 vitof15.xyzw vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[3])) * (1.0f / 32768.0f)); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; }  // 00309718 vitof15.xyzw vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[6].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[6].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[8].u[3]) * cop(s.vf[6].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030971c vmulax.xyzw ACC,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[9].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[9].u[1]) * cop(s.vf[7].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[9].u[2]) * cop(s.vf[7].u[0])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[9].u[3]) * cop(s.vf[7].u[0])); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; status(s); }  // 00309720 vmaddx.xyzw vf8,vf9,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) * cop(s.vf[6].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) * cop(s.vf[6].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) * cop(s.vf[6].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309724 vmulax.xyzw ACC,vf10,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[11].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[11].u[1]) * cop(s.vf[7].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[11].u[2]) * cop(s.vf[7].u[0])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[11].u[3]) * cop(s.vf[7].u[0])); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; status(s); }  // 00309728 vmaddx.xyzw vf10,vf11,vf7
    I_SQC2(c, 8, 12, 0);  // 0030972c sqc2 vf8,0x0(t4)
    I_ADDI(c, 4, 4, 16);  // 00309730 addi a0,a0,0x10
    I_SQC2(c, 10, 12, 64);  // 00309734 j 0x003096b4 /00309738 sqc2 vf10,0x40(t4)
    goto L_003096b4;
L_0030973c:;
    ;  // 0030973c j 0x003098e0 /00309740 nop
    goto L_003098e0;
L_00309744:;
    I_DADDU(c, 7, 10, 0);  // 00309744 move a3,t2
    I_ADDI(c, 9, 14, -64);  // 00309748 addi t1,t6,-0x40
    I_ADDI(c, 8, 13, -32);  // 0030974c addi t0,t5,-0x20
    ;  // 00309750 nop 
L_00309754:;
    I_ADDI(c, 9, 9, 64);  // 00309754 addi t1,t1,0x40
    I_ADDI(c, 8, 8, 32);  // 00309758 addi t0,t0,0x20
    I_SQC2(c, 4, 9, 16);  // 0030975c sqc2 vf4,0x10(t1)
    I_ADDI(c, 7, 7, -1);  // 00309760 addi a3,a3,-0x1
    ;  // 00309764 nop 
    br = B_GTZ(c, 7);  // 00309768 bgtz a3,0x00309754 /0030976c sqc2 vf4,0x0(t0)
    I_SQC2(c, 4, 8, 0);
    if (br) { goto L_00309754; }
L_00309770:;
    I_LW(c, 7, 1, -4);  // 00309770 lw a3,-0x4(at)
    I_ADDI(c, 8, 0, -1);  // 00309774 addi t0,zero,-0x1
    ;  // 00309778 nop 
    ;  // 0030977c nop 
    ;  // 00309780 nop 
    br = B_EQ(c, 7, 8);  // 00309784 beq a3,t0,0x00309770 /00309788 nop
    ;
    if (br) { goto L_00309770; }
    I_DADDU(c, 7, 10, 0);  // 0030978c move a3,t2
    I_ORI(c, 8, 14, 0x2000u);  // 00309790 ori t0,t6,0x2000
    I_ADDI(c, 9, 14, -256);  // 00309794 addi t1,t6,-0x100
    ;  // 00309798 nop 
L_0030979c:;
    I_LQC2(c, 16, 8, 0);  // 0030979c lqc2 vf16,0x0(t0)
    I_ADDI(c, 9, 9, 256);  // 003097a0 addi t1,t1,0x100
    I_LQC2(c, 17, 8, 16);  // 003097a4 lqc2 vf17,0x10(t0)
    I_ADDI(c, 7, 7, -4);  // 003097a8 addi a3,a3,-0x4
    I_LQC2(c, 18, 8, 32);  // 003097ac lqc2 vf18,0x20(t0)
    I_LQC2(c, 19, 8, 48);  // 003097b0 lqc2 vf19,0x30(t0)
    I_SQC2(c, 16, 9, 32);  // 003097b4 sqc2 vf16,0x20(t1)
    I_SQC2(c, 17, 9, 96);  // 003097b8 sqc2 vf17,0x60(t1)
    I_SQC2(c, 18, 9, 160);  // 003097bc sqc2 vf18,0xa0(t1)
    I_ADDI(c, 8, 8, 64);  // 003097c0 addi t0,t0,0x40
    br = B_GTZ(c, 7);  // 003097c4 bgtz a3,0x0030979c /003097c8 sqc2 vf19,0xe0(t1)
    I_SQC2(c, 19, 9, 224);
    if (br) { goto L_0030979c; }
L_003097cc:;
    I_LW(c, 7, 4, -4);  // 003097cc lw a3,-0x4(a0)
    I_ADDI(c, 8, 0, -1);  // 003097d0 addi t0,zero,-0x1
    ;  // 003097d4 nop 
    ;  // 003097d8 nop 
    ;  // 003097dc nop 
    br = B_EQ(c, 7, 8);  // 003097e0 beq a3,t0,0x003097cc /003097e4 nop
    ;
    if (br) { goto L_003097cc; }
    I_ADDI(c, 16, 13, -16);  // 003097e8 addi s0,t5,-0x10
    ;  // 003097ec nop 
L_003097f0:;
    br = B_EQ(c, 2, 3);  // 003097f0 beq v0,v1,0x00309840 /003097f4 ld a3,0x0(v0)
    I_LD(c, 7, 2, 0);
    if (br) { goto L_00309840; }
    I_LBU(c, 9, 2, 6);  // 003097f8 lbu t1,0x6(v0)
    I_ADDI(c, 2, 2, 8);  // 003097fc addi v0,v0,0x8
    I_PEXTLH(c, 8, 7, 0);  // 00309800 pextlh t0,a3,zero
    I_PSRLW(c, 8, 8, 13);  // 00309804 psrlw t0,t0,0xd
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00309808 qmtc2 t0,vf8
    I_SLL(c, 12, 9, 6);  // 0030980c sll t4,t1,0x6
    I_SLL(c, 9, 9, 5);  // 00309810 sll t1,t1,0x5
    I_ADD(c, 12, 12, 14);  // 00309814 add t4,t4,t6
    br = B_LTZ(c, 7);  // 00309818 bltz a3,0x00309838 /0030981c vitof15.xyz vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; }
    if (br) { goto L_00309838; }
    I_ADD(c, 9, 9, 13);  // 00309820 add t1,t1,t5
    ;  // 00309824 nop 
    I_SW(c, 9, 16, 12);  // 00309828 sw t1,0xc(s0)
    I_DADDU(c, 16, 9, 0);  // 0030982c move s0,t1
    I_SQC2(c, 8, 9, 0);  // 00309830 j 0x003097f0 /00309834 sqc2 vf8,0x0(t1)
    goto L_003097f0;
L_00309838:;
    I_SQC2(c, 8, 12, 16);  // 00309838 j 0x003097f0 /0030983c sqc2 vf8,0x10(t4)
    goto L_003097f0;
L_00309840:;
    I_SW(c, 0, 16, 12);  // 00309840 sw zero,0xc(s0)
    ;  // 00309844 nop 
    I_LH(c, 2, 15, 46);  // 00309848 lh v0,0x2e(t7)
    ;  // 0030984c nop 
L_00309850:;
    br = B_EQ(c, 2, 0);  // 00309850 beq v0,zero,0x00309898 /00309854 ld a3,0x0(v1)
    I_LD(c, 7, 3, 0);
    if (br) { goto L_00309898; }
    I_LB(c, 8, 3, 6);  // 00309858 lb t0,0x6(v1)
    I_ADDI(c, 2, 2, -1);  // 0030985c addi v0,v0,-0x1
    I_PEXTLH(c, 7, 7, 0);  // 00309860 pextlh a3,a3,zero
    I_PSRAW(c, 7, 7, 16);  // 00309864 psraw a3,a3,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00309868 qmtc2 a3,vf8
    I_SLL(c, 8, 8, 6);  // 0030986c sll t0,t0,0x6
    I_ADDI(c, 3, 3, 8);  // 00309870 addi v1,v1,0x8
    ;  // 00309874 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * 1.0f); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; }  // 00309878 vitof0.xyz vf8,vf8
    I_ADD(c, 8, 8, 14);  // 0030987c add t0,t0,t6
    I_LW(c, 7, 8, 44);  // 00309880 lw a3,0x2c(t0)
    ;  // 00309884 nop 
    I_SQC2(c, 8, 8, 32);  // 00309888 sqc2 vf8,0x20(t0)
    ;  // 0030988c nop 
    I_SW(c, 7, 8, 44);  // 00309890 j 0x00309850 /00309894 sw a3,0x2c(t0)
    goto L_00309850;
L_00309898:;
    I_DADDU(c, 2, 10, 0);  // 00309898 move v0,t2
    I_ADDI(c, 12, 14, -64);  // 0030989c addi t4,t6,-0x40
    I_LD(c, 7, 1, 0);  // 003098a0 ld a3,0x0(at)
    I_ADDI(c, 1, 1, 8);  // 003098a4 addi at,at,0x8
    I_PEXTLH(c, 5, 7, 0);  // 003098a8 pextlh a1,a3,zero
    I_PSRAW(c, 5, 5, 16);  // 003098ac psraw a1,a1,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003098b0 qmtc2 a1,vf8
    rc::vu0_sync();  // 003098b4 vnop 
L_003098b8:;
    I_LD(c, 7, 1, 0);  // 003098b8 ld a3,0x0(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[0])) * (1.0f / 32768.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[1])) * (1.0f / 32768.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[2])) * (1.0f / 32768.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[8].u[3])) * (1.0f / 32768.0f)); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; }  // 003098bc vitof15.xyzw vf9,vf8
    I_ADDI(c, 2, 2, -1);  // 003098c0 addi v0,v0,-0x1
    I_ADDI(c, 1, 1, 8);  // 003098c4 addi at,at,0x8
    I_PEXTLH(c, 5, 7, 0);  // 003098c8 pextlh a1,a3,zero
    I_PSRAW(c, 5, 5, 16);  // 003098cc psraw a1,a1,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003098d0 qmtc2 a1,vf8
    I_ADDI(c, 12, 12, 64);  // 003098d4 addi t4,t4,0x40
    br = B_GTZ(c, 2);  // 003098d8 bgtz v0,0x003098b8 /003098dc sqc2 vf9,0x0(t4)
    I_SQC2(c, 9, 12, 0);
    if (br) { goto L_003098b8; }
L_003098e0:;
    br = B_EQ(c, 25, 0);  // 003098e0 beq t9,zero,0x00309a24 /003098e4 lui at,0x1000
    I_LUI(c, 1, 0x1000u);
    if (br) { goto L_00309a24; }
    I_LHU(c, 8, 25, 2);  // 003098e8 lhu t0,0x2(t9)
    I_ORI(c, 1, 1, 0xd400u);  // 003098ec ori at,at,0xd400
    I_LW(c, 9, 25, 16);  // 003098f0 lw t1,0x10(t9)
    I_ADD(c, 2, 8, 8);  // 003098f4 add v0,t0,t0
    I_SW(c, 9, 1, 16);  // 003098f8 sw t1,0x10(at)
    I_ADD(c, 8, 8, 2);  // 003098fc add t0,t0,v0
    I_SW(c, 8, 1, 32);  // 00309900 sw t0,0x20(at)
    I_ADDI(c, 2, 0, 8192);  // 00309904 addi v0,zero,0x2000
    I_SW(c, 2, 1, 128);  // 00309908 sw v0,0x80(at)
    I_ADDI(c, 2, 0, 256);  // 0030990c addi v0,zero,0x100
    I_SW(c, 2, 1, 0);  // 00309910 sw v0,0x0(at)
    I_SLL(c, 8, 8, 4);  // 00309914 sll t0,t0,0x4
    I_LW(c, 2, 25, 8);  // 00309918 lw v0,0x8(t9)
    I_LUI(c, 12, 0x7000u);  // 0030991c lui t4,0x7000
    I_ADDI(c, 9, 12, 8192);  // 00309920 addi t1,t4,0x2000
    I_ADD(c, 8, 8, 9);  // 00309924 add t0,t0,t1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[21].u[0] = static_cast<uint32_t>(g.lo); s.vf[21].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[21].u[2] = static_cast<uint32_t>(g.hi); s.vf[21].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00309928 qmtc2 v0,vf21
    I_LW(c, 25, 25, 28);  // 0030992c lw t9,0x1c(t9)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[21].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[20].u[0] = r0; status(s); }  // 00309930 vsub.x vf20,vf4,vf21
    ;  // 00309934 nop 
L_00309938:;
    I_LW(c, 2, 1, 0);  // 00309938 lw v0,0x0(at)
    I_ANDI(c, 2, 2, 0x100u);  // 0030993c andi v0,v0,0x100
    ;  // 00309940 nop 
    ;  // 00309944 nop 
    ;  // 00309948 nop 
    br = B_NE(c, 2, 0);  // 0030994c bne v0,zero,0x00309938 /00309950 nop
    ;
    if (br) { goto L_00309938; }
L_00309954:;
    I_LW(c, 1, 9, 44);  // 00309954 lw at,0x2c(t1)
    I_ADDI(c, 9, 9, 48);  // 00309958 addi t1,t1,0x30
    I_LQC2(c, 13, 9, -48);  // 0030995c lqc2 vf13,-0x30(t1)
    I_LQC2(c, 14, 9, -32);  // 00309960 lqc2 vf14,-0x20(t1)
    I_LQC2(c, 15, 9, -16);  // 00309964 lqc2 vf15,-0x10(t1)
    I_LQC2(c, 10, 1, 0);  // 00309968 lqc2 vf10,0x0(at)
    I_LQC2(c, 11, 1, 16);  // 0030996c lqc2 vf11,0x10(at)
    I_LQC2(c, 12, 1, 32);  // 00309970 lqc2 vf12,0x20(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[20].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) * cop(s.vf[20].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) * cop(s.vf[20].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) * cop(s.vf[20].u[0])); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; status(s); }  // 00309974 vmulx.xyzw vf10,vf10,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[13].u[0]) * cop(s.vf[21].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) * cop(s.vf[21].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[13].u[2]) * cop(s.vf[21].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[13].u[3]) * cop(s.vf[21].u[0])); s.vf[13].u[0] = r0; s.vf[13].u[1] = r1; s.vf[13].u[2] = r2; s.vf[13].u[3] = r3; status(s); }  // 00309978 vmulx.xyzw vf13,vf13,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) * cop(s.vf[20].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) * cop(s.vf[20].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) * cop(s.vf[20].u[0])); macclr(s, 3); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; status(s); }  // 0030997c vmulx.xyz vf11,vf11,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[14].u[0]) * cop(s.vf[21].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[14].u[1]) * cop(s.vf[21].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[14].u[2]) * cop(s.vf[21].u[0])); macclr(s, 3); s.vf[14].u[0] = r0; s.vf[14].u[1] = r1; s.vf[14].u[2] = r2; status(s); }  // 00309980 vmulx.xyz vf14,vf14,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[20].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[20].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[20].u[0])); macclr(s, 3); s.vf[12].u[0] = r0; s.vf[12].u[1] = r1; s.vf[12].u[2] = r2; status(s); }  // 00309984 vmulx.xyz vf12,vf12,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[15].u[0]) * cop(s.vf[21].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[15].u[1]) * cop(s.vf[21].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[15].u[2]) * cop(s.vf[21].u[0])); macclr(s, 3); s.vf[15].u[0] = r0; s.vf[15].u[1] = r1; s.vf[15].u[2] = r2; status(s); }  // 00309988 vmulx.xyz vf15,vf15,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) + cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) + cop(s.vf[13].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) + cop(s.vf[13].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) + cop(s.vf[13].u[3])); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; s.vf[16].u[3] = r3; status(s); }  // 0030998c vadd.xyzw vf16,vf10,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) * cop(s.vf[13].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) * cop(s.vf[13].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) * cop(s.vf[13].u[3])); s.vf[18].u[0] = r0; s.vf[18].u[1] = r1; s.vf[18].u[2] = r2; s.vf[18].u[3] = r3; status(s); }  // 00309990 vmul.xyzw vf18,vf10,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) + cop(s.vf[14].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) + cop(s.vf[14].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) + cop(s.vf[14].u[2])); macclr(s, 3); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; status(s); }  // 00309994 vadd.xyz vf11,vf11,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) + cop(s.vf[15].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) + cop(s.vf[15].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) + cop(s.vf[15].u[2])); macclr(s, 3); s.vf[12].u[0] = r0; s.vf[12].u[1] = r1; s.vf[12].u[2] = r2; status(s); }  // 00309998 vadd.xyz vf12,vf12,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[16].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[16].u[3]) * cop(s.vf[16].u[3])); s.vf[17].u[0] = r0; s.vf[17].u[1] = r1; s.vf[17].u[2] = r2; s.vf[17].u[3] = r3; status(s); }  // 0030999c vmul.xyzw vf17,vf16,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[18].u[1]) + cop(s.vf[18].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 003099a0 vaddax.y ACC,vf18,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[18].u[2])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 003099a4 vmaddaz.y ACC,vf4,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[18].u[3])); macclr(s, 2); macclr(s, 3); s.vf[18].u[1] = r1; status(s); }  // 003099a8 vmaddw.y vf18,vf4,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) + cop(s.vf[17].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 003099ac vadday.x ACC,vf17,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[17].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 003099b0 vmaddaz.x ACC,vf4,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[17].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[17].u[0] = r0; status(s); }  // 003099b4 vmaddw.x vf17,vf4,vf17
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[18].u[1]) << 32) | s.vf[18].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[18].u[3]) << 32) | s.vf[18].u[2]; }  // 003099b8 qmfc2 v0,vf18
    br = B_GEZ(c, 2);  // 003099bc bgez v0,0x003099dc /003099c0 nop
    ;
    if (br) { goto L_003099dc; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) - cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) - cop(s.vf[13].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) - cop(s.vf[13].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) - cop(s.vf[13].u[3])); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; s.vf[16].u[3] = r3; status(s); }  // 003099c4 vsub.xyzw vf16,vf10,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[16].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[16].u[3]) * cop(s.vf[16].u[3])); s.vf[17].u[0] = r0; s.vf[17].u[1] = r1; s.vf[17].u[2] = r2; s.vf[17].u[3] = r3; status(s); }  // 003099c8 vmul.xyzw vf17,vf16,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) + cop(s.vf[17].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 003099cc vadday.x ACC,vf17,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[17].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 003099d0 vmaddaz.x ACC,vf4,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[17].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[17].u[0] = r0; status(s); }  // 003099d4 vmaddw.x vf17,vf4,vf17
    ;  // 003099d8 nop 
L_003099dc:;
    ;  // 003099dc nop 
    ;  // 003099e0 nop 
    rc::cop2(c, 0x4a7103beu);  // 003099e4 vrsqrt Q,vf0,vf17
    ;  // 003099e8 nop 
    I_SQC2(c, 11, 1, 16);  // 003099ec sqc2 vf11,0x10(at)
    I_SQC2(c, 12, 1, 32);  // 003099f0 sqc2 vf12,0x20(at)
    I_LW(c, 2, 1, 28);  // 003099f4 lw v0,0x1c(at)
    I_LW(c, 3, 9, -20);  // 003099f8 lw v1,-0x14(t1)
    br = B_NE(c, 2, 0);  // 003099fc bne v0,zero,0x00309a0c /00309a00 nop
    ;
    if (br) { goto L_00309a0c; }
    I_SW(c, 3, 1, 28);  // 00309a04 sw v1,0x1c(at)
    ;  // 00309a08 nop 
L_00309a0c:;
    rc::cop2(c, 0x4a0003bfu);  // 00309a0c vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * copf(s.q)); const uint32_t r3 = macw(s, 3, cop(s.vf[16].u[3]) * copf(s.q)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; status(s); }  // 00309a10 vmulq.xyzw vf10,vf16,Q
    br = B_NE(c, 9, 8);  // 00309a14 bne t1,t0,0x00309954 /00309a18 sqc2 vf10,0x0(at)
    I_SQC2(c, 10, 1, 0);
    if (br) { goto L_00309954; }
    br = B_NE(c, 25, 0);  // 00309a1c bne t9,zero,0x003098e0 /00309a20 nop
    ;
    if (br) { goto L_003098e0; }
L_00309a24:;
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[19].u[0] = f[0]; s.vf[19].u[1] = f[1]; s.vf[19].u[2] = f[2]; s.vf[19].u[3] = f[3]; }  // 00309a24 vmove.xyzw vf19,vf0
    ;  // 00309a28 nop 
L_00309a2c:;
    br = B_EQ(c, 24, 0);  // 00309a2c beq t8,zero,0x00309b34 /00309a30 addi v1,t8,0x0
    I_ADDI(c, 3, 24, 0);
    if (br) { goto L_00309b34; }
    I_LW(c, 1, 3, 4);  // 00309a34 lw at,0x4(v1)
    I_LBU(c, 2, 3, 3);  // 00309a38 lbu v0,0x3(v1)
    I_LQC2(c, 8, 1, 0);  // 00309a3c lqc2 vf8,0x0(at)
    I_LQC2(c, 10, 1, 16);  // 00309a40 lqc2 vf10,0x10(at)
    I_LQC2(c, 12, 1, 32);  // 00309a44 lqc2 vf12,0x20(at)
    I_LQC2(c, 9, 3, 16);  // 00309a48 lqc2 vf9,0x10(v1)
    I_LQC2(c, 11, 3, 32);  // 00309a4c lqc2 vf11,0x20(v1)
    I_LQC2(c, 13, 3, 48);  // 00309a50 lqc2 vf13,0x30(v1)
    br = B_NE(c, 2, 0);  // 00309a54 bne v0,zero,0x00309a94 /00309a58 lw t8,0x8(v1)
    I_LW(c, 24, 3, 8);
    if (br) { goto L_00309a94; }
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[9].u[3]) * cop(s.vf[8].u[3])); s.vf[14].u[3] = r3; status(s); }  // 00309a5c vmul.w vf14,vf9,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[8].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[8].u[2])); macclr(s, 3); s.vf[15].u[0] = r0; s.vf[15].u[1] = r1; s.vf[15].u[2] = r2; status(s); }  // 00309a60 vmul.xyz vf15,vf9,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[8].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[8].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[8].u[3])); macclr(s, 3); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; status(s); }  // 00309a64 vmulw.xyz vf16,vf9,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[9].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[9].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[9].u[3])); macclr(s, 3); s.vf[17].u[0] = r0; s.vf[17].u[1] = r1; s.vf[17].u[2] = r2; status(s); }  // 00309a68 vmulw.xyz vf17,vf8,vf9
    rc::cop2(c, 0x4bc942feu);  // 00309a6c vopmula.xyz ACC,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) - cop(s.vf[9].u[1]) * cop(s.vf[8].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[9].u[2]) * cop(s.vf[8].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) - cop(s.vf[9].u[0]) * cop(s.vf[8].u[1])); macclr(s, 3); s.vf[18].u[0] = r0; s.vf[18].u[1] = r1; s.vf[18].u[2] = r2; status(s); }  // 00309a70 vopmsub.xyz vf18,vf9,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[15].u[0]) + cop(s.vf[15].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 00309a74 vadday.x ACC,vf15,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[15].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[15].u[0] = r0; status(s); }  // 00309a78 vmaddz.x vf15,vf4,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) + cop(s.vf[17].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) + cop(s.vf[17].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) + cop(s.vf[17].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 00309a7c vadd.xyz vf8,vf16,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) + cop(s.vf[18].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) + cop(s.vf[18].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) + cop(s.vf[18].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 00309a80 vadd.xyz vf8,vf8,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[14].u[3]) - cop(s.vf[15].u[0])); s.vf[8].u[3] = r3; status(s); }  // 00309a84 vsubx.w vf8,vf14,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[11].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) * cop(s.vf[11].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) * cop(s.vf[11].u[2])); macclr(s, 3); s.vf[19].u[0] = r0; s.vf[19].u[1] = r1; s.vf[19].u[2] = r2; status(s); }  // 00309a88 vmul.xyz vf19,vf10,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) + cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) + cop(s.vf[13].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) + cop(s.vf[13].u[2])); macclr(s, 3); s.vf[12].u[0] = r0; s.vf[12].u[1] = r1; s.vf[12].u[2] = r2; status(s); }  // 00309a8c j 0x00309b24 /00309a90 vadd.xyz vf12,vf12,vf13
    goto L_00309b24;
L_00309a94:;
    I_LW(c, 3, 3, 12);  // 00309a94 lw v1,0xc(v1)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[20].u[0] = static_cast<uint32_t>(g.lo); s.vf[20].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[20].u[2] = static_cast<uint32_t>(g.hi); s.vf[20].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00309a98 qmtc2 v1,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) - cop(s.vf[20].u[0])); s.vf[20].u[3] = r3; status(s); }  // 00309a9c vsubx.w vf20,vf0,vf20
    ;  // 00309aa0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[20].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[20].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[20].u[3])); const uint32_t r3 = macw(s, 3, cop(s.vf[8].u[3]) * cop(s.vf[20].u[3])); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; status(s); }  // 00309aa4 vmulw.xyzw vf8,vf8,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[20].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[20].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[20].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[9].u[3]) * cop(s.vf[20].u[0])); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; status(s); }  // 00309aa8 vmulx.xyzw vf9,vf9,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) * cop(s.vf[20].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) * cop(s.vf[20].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) * cop(s.vf[20].u[3])); macclr(s, 3); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; status(s); }  // 00309aac vmulw.xyz vf10,vf10,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) * cop(s.vf[20].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) * cop(s.vf[20].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) * cop(s.vf[20].u[0])); macclr(s, 3); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; status(s); }  // 00309ab0 vmulx.xyz vf11,vf11,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[20].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[20].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[20].u[3])); macclr(s, 3); s.vf[12].u[0] = r0; s.vf[12].u[1] = r1; s.vf[12].u[2] = r2; status(s); }  // 00309ab4 vmulw.xyz vf12,vf12,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[13].u[0]) * cop(s.vf[20].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) * cop(s.vf[20].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[13].u[2]) * cop(s.vf[20].u[0])); macclr(s, 3); s.vf[13].u[0] = r0; s.vf[13].u[1] = r1; s.vf[13].u[2] = r2; status(s); }  // 00309ab8 vmulx.xyz vf13,vf13,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) + cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) + cop(s.vf[9].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) + cop(s.vf[9].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[8].u[3]) + cop(s.vf[9].u[3])); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; s.vf[16].u[3] = r3; status(s); }  // 00309abc vadd.xyzw vf16,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[9].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[9].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[8].u[3]) * cop(s.vf[9].u[3])); s.vf[18].u[0] = r0; s.vf[18].u[1] = r1; s.vf[18].u[2] = r2; s.vf[18].u[3] = r3; status(s); }  // 00309ac0 vmul.xyzw vf18,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) + cop(s.vf[11].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) + cop(s.vf[11].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) + cop(s.vf[11].u[2])); macclr(s, 3); s.vf[19].u[0] = r0; s.vf[19].u[1] = r1; s.vf[19].u[2] = r2; status(s); }  // 00309ac4 vadd.xyz vf19,vf10,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) + cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) + cop(s.vf[13].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) + cop(s.vf[13].u[2])); macclr(s, 3); s.vf[12].u[0] = r0; s.vf[12].u[1] = r1; s.vf[12].u[2] = r2; status(s); }  // 00309ac8 vadd.xyz vf12,vf12,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[16].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[16].u[3]) * cop(s.vf[16].u[3])); s.vf[17].u[0] = r0; s.vf[17].u[1] = r1; s.vf[17].u[2] = r2; s.vf[17].u[3] = r3; status(s); }  // 00309acc vmul.xyzw vf17,vf16,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[18].u[1]) + cop(s.vf[18].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 00309ad0 vaddax.y ACC,vf18,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[18].u[2])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 00309ad4 vmaddaz.y ACC,vf4,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[4].u[1]) * cop(s.vf[18].u[3])); macclr(s, 2); macclr(s, 3); s.vf[18].u[1] = r1; status(s); }  // 00309ad8 vmaddw.y vf18,vf4,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) + cop(s.vf[17].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 00309adc vadday.x ACC,vf17,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[17].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 00309ae0 vmaddaz.x ACC,vf4,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[17].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[17].u[0] = r0; status(s); }  // 00309ae4 vmaddw.x vf17,vf4,vf17
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[18].u[1]) << 32) | s.vf[18].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[18].u[3]) << 32) | s.vf[18].u[2]; }  // 00309ae8 qmfc2 v0,vf18
    br = B_GEZ(c, 2);  // 00309aec bgez v0,0x00309b0c /00309af0 nop
    ;
    if (br) { goto L_00309b0c; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) - cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) - cop(s.vf[9].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) - cop(s.vf[9].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[8].u[3]) - cop(s.vf[9].u[3])); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; s.vf[16].u[3] = r3; status(s); }  // 00309af4 vsub.xyzw vf16,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[16].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[16].u[3]) * cop(s.vf[16].u[3])); s.vf[17].u[0] = r0; s.vf[17].u[1] = r1; s.vf[17].u[2] = r2; s.vf[17].u[3] = r3; status(s); }  // 00309af8 vmul.xyzw vf17,vf16,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) + cop(s.vf[17].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 00309afc vadday.x ACC,vf17,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[17].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 00309b00 vmaddaz.x ACC,vf4,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[4].u[0]) * cop(s.vf[17].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[17].u[0] = r0; status(s); }  // 00309b04 vmaddw.x vf17,vf4,vf17
    ;  // 00309b08 nop 
L_00309b0c:;
    ;  // 00309b0c nop 
    ;  // 00309b10 nop 
    rc::cop2(c, 0x4a7103beu);  // 00309b14 vrsqrt Q,vf0,vf17
    ;  // 00309b18 nop 
    rc::cop2(c, 0x4a0003bfu);  // 00309b1c vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * copf(s.q)); const uint32_t r3 = macw(s, 3, cop(s.vf[16].u[3]) * copf(s.q)); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; status(s); }  // 00309b20 vmulq.xyzw vf8,vf16,Q
L_00309b24:;
    I_SQC2(c, 8, 1, 0);  // 00309b24 sqc2 vf8,0x0(at)
    I_SQC2(c, 19, 1, 16);  // 00309b28 sqc2 vf19,0x10(at)
    br = B_NE(c, 24, 0);  // 00309b2c bne t8,zero,0x00309a2c /00309b30 sqc2 vf12,0x20(at)
    I_SQC2(c, 12, 1, 32);
    if (br) { goto L_00309a2c; }
L_00309b34:;
    I_LW(c, 2, 15, 28);  // 00309b34 lw v0,0x1c(t7)
    I_LUI(c, 3, 0x1000u);  // 00309b38 lui v1,0x1000
    I_ORI(c, 1, 0, 0x1c00u);  // 00309b3c ori at,zero,0x1c00
    I_ORI(c, 3, 3, 0xd400u);  // 00309b40 ori v1,v1,0xd400
    I_SW(c, 1, 3, 128);  // 00309b44 sw at,0x80(v1)
    I_SLL(c, 5, 10, 6);  // 00309b48 sll a1,t2,0x6
    I_SLL(c, 4, 10, 2);  // 00309b4c sll a0,t2,0x2
    I_ADD(c, 5, 5, 14);  // 00309b50 add a1,a1,t6
    I_SW(c, 2, 3, 16);  // 00309b54 sw v0,0x10(v1)
    I_ADDI(c, 5, 5, 7164);  // 00309b58 addi a1,a1,0x1bfc
    I_SW(c, 4, 3, 32);  // 00309b5c sw a0,0x20(v1)
    I_ADDI(c, 6, 0, -1);  // 00309b60 addi a2,zero,-0x1
    I_SW(c, 6, 5, 0);  // 00309b64 sw a2,0x0(a1)
    I_ORI(c, 1, 1, 0x100u);  // 00309b68 ori at,at,0x100
    I_SW(c, 1, 3, 0);  // 00309b6c sw at,0x0(v1)
    ;  // 00309b70 nop 
    I_SLL(c, 12, 10, 6);  // 00309b74 sll t4,t2,0x6
    I_DADDU(c, 7, 14, 0);  // 00309b78 move a3,t6
    I_ADD(c, 12, 12, 14);  // 00309b7c add t4,t4,t6
    ;  // 00309b80 nop 
L_00309b84:;
    I_LQC2(c, 10, 7, 0);  // 00309b84 lqc2 vf10,0x0(a3)
    ;  // 00309b88 nop 
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[16].u[0] = f[0]; s.vf[16].u[1] = f[1]; s.vf[16].u[2] = f[2]; s.vf[16].u[3] = f[3]; }  // 00309b8c vmove.xyzw vf16,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[10].u[0]) + cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[10].u[1]) + cop(s.vf[10].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[10].u[2]) + cop(s.vf[10].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[10].u[3]) + cop(s.vf[10].u[3])); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; status(s); }  // 00309b90 vadd.xyzw vf11,vf10,vf10
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[2].u[0], s.vf[2].u[1], s.vf[2].u[2], s.vf[2].u[3]}; s.vf[17].u[0] = f[0]; s.vf[17].u[1] = f[1]; s.vf[17].u[2] = f[2]; s.vf[17].u[3] = f[3]; }  // 00309b94 vmove.xyzw vf17,vf2
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[3].u[0], s.vf[3].u[1], s.vf[3].u[2], s.vf[3].u[3]}; s.vf[18].u[0] = f[0]; s.vf[18].u[1] = f[1]; s.vf[18].u[2] = f[2]; s.vf[18].u[3] = f[3]; }  // 00309b98 vmove.xyzw vf18,vf3
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[19].u[0] = f[0]; s.vf[19].u[1] = f[1]; s.vf[19].u[2] = f[2]; s.vf[19].u[3] = f[3]; }  // 00309b9c vmove.xyzw vf19,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) * cop(s.vf[10].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) * cop(s.vf[10].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) * cop(s.vf[10].u[3])); macclr(s, 3); s.vf[12].u[0] = r0; s.vf[12].u[1] = r1; s.vf[12].u[2] = r2; status(s); }  // 00309ba0 vmulw.xyz vf12,vf11,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) * cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) * cop(s.vf[10].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) * cop(s.vf[10].u[0])); macclr(s, 3); s.vf[13].u[0] = r0; s.vf[13].u[1] = r1; s.vf[13].u[2] = r2; status(s); }  // 00309ba4 vmulx.xyz vf13,vf11,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) * cop(s.vf[10].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) * cop(s.vf[10].u[1])); macclr(s, 3); s.vf[14].u[1] = r1; s.vf[14].u[2] = r2; status(s); }  // 00309ba8 vmuly.yz vf14,vf11,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[11].u[2]) * cop(s.vf[10].u[2])); macclr(s, 3); s.vf[15].u[2] = r2; status(s); }  // 00309bac vmulz.z vf15,vf11,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[12].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[17].u[0] = r0; status(s); }  // 00309bb0 vaddz.x vf17,vf0,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - cop(s.vf[12].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[18].u[0] = r0; status(s); }  // 00309bb4 vsuby.x vf18,vf0,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[12].u[0])); macclr(s, 2); macclr(s, 3); s.vf[18].u[1] = r1; status(s); }  // 00309bb8 vaddx.y vf18,vf0,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) - cop(s.vf[14].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[16].u[0] = r0; status(s); }  // 00309bbc vsuby.x vf16,vf16,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) - cop(s.vf[13].u[0])); macclr(s, 2); macclr(s, 3); s.vf[17].u[1] = r1; status(s); }  // 00309bc0 vsubx.y vf17,vf17,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[18].u[2]) - cop(s.vf[13].u[0])); macclr(s, 3); s.vf[18].u[2] = r2; status(s); }  // 00309bc4 vsubx.z vf18,vf18,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[13].u[1]) - cop(s.vf[12].u[2])); macclr(s, 2); macclr(s, 3); s.vf[16].u[1] = r1; status(s); }  // 00309bc8 vsubz.y vf16,vf13,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[13].u[2]) + cop(s.vf[12].u[1])); macclr(s, 3); s.vf[16].u[2] = r2; status(s); }  // 00309bcc vaddy.z vf16,vf13,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[14].u[2]) - cop(s.vf[12].u[0])); macclr(s, 3); s.vf[17].u[2] = r2; status(s); }  // 00309bd0 vsubx.z vf17,vf14,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) + cop(s.vf[13].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[17].u[0] = r0; status(s); }  // 00309bd4 vaddy.x vf17,vf17,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[18].u[0]) + cop(s.vf[13].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[18].u[0] = r0; status(s); }  // 00309bd8 vaddz.x vf18,vf18,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[18].u[1]) + cop(s.vf[14].u[2])); macclr(s, 2); macclr(s, 3); s.vf[18].u[1] = r1; status(s); }  // 00309bdc vaddz.y vf18,vf18,vf14
    I_ADDI(c, 7, 7, 64);  // 00309be0 addi a3,a3,0x40
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) - cop(s.vf[15].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[16].u[0] = r0; status(s); }  // 00309be4 vsubz.x vf16,vf16,vf15
    I_LW(c, 8, 7, -36);  // 00309be8 lw t0,-0x24(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) - cop(s.vf[15].u[2])); macclr(s, 2); macclr(s, 3); s.vf[17].u[1] = r1; status(s); }  // 00309bec vsubz.y vf17,vf17,vf15
    I_LW(c, 9, 7, -20);  // 00309bf0 lw t1,-0x14(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[18].u[2]) - cop(s.vf[14].u[1])); macclr(s, 3); s.vf[18].u[2] = r2; status(s); }  // 00309bf4 vsuby.z vf18,vf18,vf14
    I_LQC2(c, 8, 7, -48);  // 00309bf8 lqc2 vf8,-0x30(a3)
    ;  // 00309bfc nop 
    br = B_EQ(c, 8, 0);  // 00309c00 beq t0,zero,0x00309c18 /00309c04 lqc2 vf9,-0x20(a3)
    I_LQC2(c, 9, 7, -32);
    if (br) { goto L_00309c18; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[8].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[8].u[0])); macclr(s, 3); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; status(s); }  // 00309c08 vmulx.xyz vf16,vf16,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) * cop(s.vf[8].u[1])); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) * cop(s.vf[8].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[17].u[2]) * cop(s.vf[8].u[1])); macclr(s, 3); s.vf[17].u[0] = r0; s.vf[17].u[1] = r1; s.vf[17].u[2] = r2; status(s); }  // 00309c0c vmuly.xyz vf17,vf17,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[18].u[0]) * cop(s.vf[8].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[18].u[1]) * cop(s.vf[8].u[2])); const uint32_t r2 = macw(s, 2, cop(s.vf[18].u[2]) * cop(s.vf[8].u[2])); macclr(s, 3); s.vf[18].u[0] = r0; s.vf[18].u[1] = r1; s.vf[18].u[2] = r2; status(s); }  // 00309c10 vmulz.xyz vf18,vf18,vf8
    ;  // 00309c14 nop 
L_00309c18:;
    br = B_NE(c, 9, 0);  // 00309c18 bne t1,zero,0x00309c30 /00309c1c vmove.xyzw vf12,vf1
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[12].u[0] = f[0]; s.vf[12].u[1] = f[1]; s.vf[12].u[2] = f[2]; s.vf[12].u[3] = f[3]; }
    if (br) { goto L_00309c30; }
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[2].u[0], s.vf[2].u[1], s.vf[2].u[2], s.vf[2].u[3]}; s.vf[13].u[0] = f[0]; s.vf[13].u[1] = f[1]; s.vf[13].u[2] = f[2]; s.vf[13].u[3] = f[3]; }  // 00309c20 vmove.xyzw vf13,vf2
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[3].u[0], s.vf[3].u[1], s.vf[3].u[2], s.vf[3].u[3]}; s.vf[14].u[0] = f[0]; s.vf[14].u[1] = f[1]; s.vf[14].u[2] = f[2]; s.vf[14].u[3] = f[3]; }  // 00309c24 vmove.xyzw vf14,vf3
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[15].u[0] = f[0]; s.vf[15].u[1] = f[1]; s.vf[15].u[2] = f[2]; s.vf[15].u[3] = f[3]; }  // 00309c28 j 0x00309c40 /00309c2c vmove.xyzw vf15,vf0
    goto L_00309c40;
L_00309c30:;
    I_LQC2(c, 12, 9, 0);  // 00309c30 lqc2 vf12,0x0(t1)
    I_LQC2(c, 13, 9, 16);  // 00309c34 lqc2 vf13,0x10(t1)
    I_LQC2(c, 14, 9, 32);  // 00309c38 lqc2 vf14,0x20(t1)
    I_LQC2(c, 15, 9, 48);  // 00309c3c lqc2 vf15,0x30(t1)
L_00309c40:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[19].u[0]) + cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[19].u[1]) + cop(s.vf[9].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[19].u[2]) + cop(s.vf[9].u[2])); macclr(s, 3); s.vf[19].u[0] = r0; s.vf[19].u[1] = r1; s.vf[19].u[2] = r2; status(s); }  // 00309c40 vadd.xyz vf19,vf19,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[16].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[16].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[12].u[3]) * cop(s.vf[16].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309c44 vmulax.xyzw ACC,vf12,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[16].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[16].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[13].u[3]) * cop(s.vf[16].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309c48 vmadday.xyzw ACC,vf13,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[16].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[16].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[16].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[14].u[3]) * cop(s.vf[16].u[2])); s.vf[20].u[0] = r0; s.vf[20].u[1] = r1; s.vf[20].u[2] = r2; s.vf[20].u[3] = r3; status(s); }  // 00309c4c vmaddz.xyzw vf20,vf14,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[17].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[17].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[17].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[12].u[3]) * cop(s.vf[17].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309c50 vmulax.xyzw ACC,vf12,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[17].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[17].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[17].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[13].u[3]) * cop(s.vf[17].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309c54 vmadday.xyzw ACC,vf13,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[17].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[17].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[17].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[14].u[3]) * cop(s.vf[17].u[2])); s.vf[21].u[0] = r0; s.vf[21].u[1] = r1; s.vf[21].u[2] = r2; s.vf[21].u[3] = r3; status(s); }  // 00309c58 vmaddz.xyzw vf21,vf14,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[18].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[18].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[18].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[12].u[3]) * cop(s.vf[18].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309c5c vmulax.xyzw ACC,vf12,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[18].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[18].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[18].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[13].u[3]) * cop(s.vf[18].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309c60 vmadday.xyzw ACC,vf13,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[18].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[18].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[18].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[14].u[3]) * cop(s.vf[18].u[2])); s.vf[22].u[0] = r0; s.vf[22].u[1] = r1; s.vf[22].u[2] = r2; s.vf[22].u[3] = r3; status(s); }  // 00309c64 vmaddz.xyzw vf22,vf14,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[19].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[19].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[19].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[12].u[3]) * cop(s.vf[19].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309c68 vmulax.xyzw ACC,vf12,vf19
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[19].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[19].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[19].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[13].u[3]) * cop(s.vf[19].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309c6c vmadday.xyzw ACC,vf13,vf19
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[19].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[19].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[19].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[14].u[3]) * cop(s.vf[19].u[2])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309c70 vmaddaz.xyzw ACC,vf14,vf19
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[15].u[0]) * cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[15].u[1]) * cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[15].u[2]) * cop(s.vf[0].u[3])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[15].u[3]) * cop(s.vf[0].u[3])); s.vf[23].u[0] = r0; s.vf[23].u[1] = r1; s.vf[23].u[2] = r2; s.vf[23].u[3] = r3; status(s); }  // 00309c74 vmaddw.xyzw vf23,vf15,vf0
    I_SQC2(c, 20, 7, -64);  // 00309c78 sqc2 vf20,-0x40(a3)
    I_SQC2(c, 21, 7, -48);  // 00309c7c sqc2 vf21,-0x30(a3)
    I_SQC2(c, 22, 7, -32);  // 00309c80 sqc2 vf22,-0x20(a3)
    ;  // 00309c84 nop 
    br = B_NE(c, 7, 12);  // 00309c88 bne a3,t4,0x00309b84 /00309c8c sqc2 vf23,-0x10(a3)
    I_SQC2(c, 23, 7, -16);
    if (br) { goto L_00309b84; }
    I_LW(c, 1, 15, 4);  // 00309c90 lw at,0x4(t7)
    ;  // 00309c94 nop 
    I_LW(c, 12, 13, -4);  // 00309c98 lw t4,-0x4(t5)
    ;  // 00309c9c nop 
    ;  // 00309ca0 nop 
    ;  // 00309ca4 nop 
    br = B_EQ(c, 1, 0);  // 00309ca8 beq at,zero,0x00309d0c /00309cac sub t1,t4,t5
    I_SUB(c, 9, 12, 13);
    if (br) { goto L_00309d0c; }
L_00309cb0:;
    br = B_EQ(c, 12, 0);  // 00309cb0 beq t4,zero,0x00309d04 /00309cb4 sll t3,t1,0x1
    I_SLL(c, 11, 9, 1);
    if (br) { goto L_00309d04; }
    I_LQC2(c, 1, 12, 0);  // 00309cb8 lqc2 vf1,0x0(t4)
    I_ADD(c, 11, 11, 14);  // 00309cbc add t3,t3,t6
    I_LQC2(c, 8, 12, 16);  // 00309cc0 lqc2 vf8,0x10(t4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[6].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[6].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 00309cc4 vmulax.xyz ACC,vf1,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[8].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[8].u[1]) * cop(s.vf[7].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[8].u[2]) * cop(s.vf[7].u[0])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 00309cc8 vmaddx.xyz vf1,vf8,vf7
    I_LQC2(c, 2, 11, 0);  // 00309ccc lqc2 vf2,0x0(t3)
    I_LQC2(c, 3, 11, 16);  // 00309cd0 lqc2 vf3,0x10(t3)
    I_LQC2(c, 4, 11, 32);  // 00309cd4 lqc2 vf4,0x20(t3)
    ;  // 00309cd8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 00309cdc vmulx.xyz vf2,vf2,vf1
    I_LW(c, 12, 12, 12);  // 00309ce0 lw t4,0xc(t4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 00309ce4 vmuly.xyz vf3,vf3,vf1
    ;  // 00309ce8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 00309cec vmulz.xyz vf4,vf4,vf1
    I_SUB(c, 9, 12, 13);  // 00309cf0 sub t1,t4,t5
    I_SQC2(c, 2, 11, 0);  // 00309cf4 sqc2 vf2,0x0(t3)
    I_SQC2(c, 3, 11, 16);  // 00309cf8 sqc2 vf3,0x10(t3)
    I_SQC2(c, 4, 11, 32);  // 00309cfc j 0x00309cb0 /00309d00 sqc2 vf4,0x20(t3)
    goto L_00309cb0;
L_00309d04:;
    ;  // 00309d04 j 0x00309d54 /00309d08 nop
    goto L_00309d54;
L_00309d0c:;
    br = B_EQ(c, 12, 0);  // 00309d0c beq t4,zero,0x00309d54 /00309d10 sll t3,t1,0x1
    I_SLL(c, 11, 9, 1);
    if (br) { goto L_00309d54; }
    I_LQC2(c, 1, 12, 0);  // 00309d14 lqc2 vf1,0x0(t4)
    I_ADD(c, 11, 11, 14);  // 00309d18 add t3,t3,t6
    I_LQC2(c, 2, 11, 0);  // 00309d1c lqc2 vf2,0x0(t3)
    I_LQC2(c, 3, 11, 16);  // 00309d20 lqc2 vf3,0x10(t3)
    I_LQC2(c, 4, 11, 32);  // 00309d24 lqc2 vf4,0x20(t3)
    ;  // 00309d28 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 00309d2c vmulx.xyz vf2,vf2,vf1
    I_LW(c, 12, 12, 12);  // 00309d30 lw t4,0xc(t4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[1].u[1])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 00309d34 vmuly.xyz vf3,vf3,vf1
    ;  // 00309d38 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 00309d3c vmulz.xyz vf4,vf4,vf1
    I_SUB(c, 9, 12, 13);  // 00309d40 sub t1,t4,t5
    I_SQC2(c, 2, 11, 0);  // 00309d44 sqc2 vf2,0x0(t3)
    I_SQC2(c, 3, 11, 16);  // 00309d48 sqc2 vf3,0x10(t3)
    I_SQC2(c, 4, 11, 32);  // 00309d4c j 0x00309d0c /00309d50 sqc2 vf4,0x20(t3)
    goto L_00309d0c;
L_00309d54:;
    I_LW(c, 7, 5, 0);  // 00309d54 lw a3,0x0(a1)
    I_ADDI(c, 8, 0, -1);  // 00309d58 addi t0,zero,-0x1
    ;  // 00309d5c nop 
    ;  // 00309d60 nop 
    ;  // 00309d64 nop 
    br = B_EQ(c, 7, 8);  // 00309d68 beq a3,t0,0x00309d54 /00309d6c nop
    ;
    if (br) { goto L_00309d54; }
    I_LUI(c, 14, 0x7000u);  // 00309d70 lui t6,0x7000
    I_SLL(c, 12, 10, 6);  // 00309d74 sll t4,t2,0x6
    I_ADD(c, 12, 12, 14);  // 00309d78 add t4,t4,t6
    I_ORI(c, 13, 14, 0x1c00u);  // 00309d7c ori t5,t6,0x1c00
L_00309d80:;
    I_LQC2(c, 15, 13, 48);  // 00309d80 lqc2 vf15,0x30(t5)
    I_LQC2(c, 14, 13, 32);  // 00309d84 lqc2 vf14,0x20(t5)
    I_LQC2(c, 13, 13, 16);  // 00309d88 lqc2 vf13,0x10(t5)
    I_LQC2(c, 12, 13, 0);  // 00309d8c lqc2 vf12,0x0(t5)
    I_LQC2(c, 20, 14, 0);  // 00309d90 lqc2 vf20,0x0(t6)
    I_LQC2(c, 21, 14, 16);  // 00309d94 lqc2 vf21,0x10(t6)
    I_LQC2(c, 22, 14, 32);  // 00309d98 lqc2 vf22,0x20(t6)
    I_LQC2(c, 23, 14, 48);  // 00309d9c lqc2 vf23,0x30(t6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[20].u[0]) * cop(s.vf[15].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[20].u[1]) * cop(s.vf[15].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[20].u[2]) * cop(s.vf[15].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[20].u[3]) * cop(s.vf[15].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309da0 vmulax.xyzw ACC,vf20,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[15].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[21].u[1]) * cop(s.vf[15].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[21].u[2]) * cop(s.vf[15].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[21].u[3]) * cop(s.vf[15].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309da4 vmadday.xyzw ACC,vf21,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[22].u[0]) * cop(s.vf[15].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[22].u[1]) * cop(s.vf[15].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[22].u[2]) * cop(s.vf[15].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[22].u[3]) * cop(s.vf[15].u[2])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309da8 vmaddaz.xyzw ACC,vf22,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[23].u[0]) * cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[23].u[1]) * cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[23].u[2]) * cop(s.vf[0].u[3])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[23].u[3]) * cop(s.vf[0].u[3])); s.vf[19].u[0] = r0; s.vf[19].u[1] = r1; s.vf[19].u[2] = r2; s.vf[19].u[3] = r3; status(s); }  // 00309dac vmaddw.xyzw vf19,vf23,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[20].u[0]) * cop(s.vf[12].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[20].u[1]) * cop(s.vf[12].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[20].u[2]) * cop(s.vf[12].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[20].u[3]) * cop(s.vf[12].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309db0 vmulax.xyzw ACC,vf20,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[12].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[21].u[1]) * cop(s.vf[12].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[21].u[2]) * cop(s.vf[12].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[21].u[3]) * cop(s.vf[12].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309db4 vmadday.xyzw ACC,vf21,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[22].u[0]) * cop(s.vf[12].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[22].u[1]) * cop(s.vf[12].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[22].u[2]) * cop(s.vf[12].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[22].u[3]) * cop(s.vf[12].u[2])); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; s.vf[16].u[3] = r3; status(s); }  // 00309db8 vmaddz.xyzw vf16,vf22,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[20].u[0]) * cop(s.vf[13].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[20].u[1]) * cop(s.vf[13].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[20].u[2]) * cop(s.vf[13].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[20].u[3]) * cop(s.vf[13].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309dbc vmulax.xyzw ACC,vf20,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[13].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[21].u[1]) * cop(s.vf[13].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[21].u[2]) * cop(s.vf[13].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[21].u[3]) * cop(s.vf[13].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309dc0 vmadday.xyzw ACC,vf21,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[22].u[0]) * cop(s.vf[13].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[22].u[1]) * cop(s.vf[13].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[22].u[2]) * cop(s.vf[13].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[22].u[3]) * cop(s.vf[13].u[2])); s.vf[17].u[0] = r0; s.vf[17].u[1] = r1; s.vf[17].u[2] = r2; s.vf[17].u[3] = r3; status(s); }  // 00309dc4 vmaddz.xyzw vf17,vf22,vf13
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[20].u[0]) * cop(s.vf[14].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[20].u[1]) * cop(s.vf[14].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[20].u[2]) * cop(s.vf[14].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[20].u[3]) * cop(s.vf[14].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309dc8 vmulax.xyzw ACC,vf20,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[21].u[0]) * cop(s.vf[14].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[21].u[1]) * cop(s.vf[14].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[21].u[2]) * cop(s.vf[14].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[21].u[3]) * cop(s.vf[14].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 00309dcc vmadday.xyzw ACC,vf21,vf14
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[22].u[0]) * cop(s.vf[14].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[22].u[1]) * cop(s.vf[14].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[22].u[2]) * cop(s.vf[14].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[22].u[3]) * cop(s.vf[14].u[2])); s.vf[18].u[0] = r0; s.vf[18].u[1] = r1; s.vf[18].u[2] = r2; s.vf[18].u[3] = r3; status(s); }  // 00309dd0 vmaddz.xyzw vf18,vf22,vf14
    I_SQC2(c, 16, 14, 0);  // 00309dd4 sqc2 vf16,0x0(t6)
    I_SQC2(c, 17, 14, 16);  // 00309dd8 sqc2 vf17,0x10(t6)
    I_SQC2(c, 18, 14, 32);  // 00309ddc sqc2 vf18,0x20(t6)
    I_ADDI(c, 13, 13, 64);  // 00309de0 addi t5,t5,0x40
    I_SQC2(c, 19, 14, 48);  // 00309de4 sqc2 vf19,0x30(t6)
    I_ADDI(c, 14, 14, 64);  // 00309de8 addi t6,t6,0x40
    br = B_NE(c, 12, 14);  // 00309dec bne t4,t6,0x00309d80 /00309df0 nop
    ;
    if (br) { goto L_00309d80; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[18].lo = (static_cast<uint64_t>(s.vf[29].u[1]) << 32) | s.vf[29].u[0]; c.gpr[18].hi = (static_cast<uint64_t>(s.vf[29].u[3]) << 32) | s.vf[29].u[2]; }  // 00309df4 qmfc2 s2,vf29
    ;  // 00309df8 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[17].lo = (static_cast<uint64_t>(s.vf[30].u[1]) << 32) | s.vf[30].u[0]; c.gpr[17].hi = (static_cast<uint64_t>(s.vf[30].u[3]) << 32) | s.vf[30].u[2]; }  // 00309dfc qmfc2 s1,vf30
    ;  // 00309e00 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[16].lo = (static_cast<uint64_t>(s.vf[31].u[1]) << 32) | s.vf[31].u[0]; c.gpr[16].hi = (static_cast<uint64_t>(s.vf[31].u[3]) << 32) | s.vf[31].u[2]; }  // 00309e04 jr ra /00309e08 qmfc2 s0,vf31
    return;
L_00309e0c:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) * cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) * cop(s.vf[0].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) * cop(s.vf[0].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * cop(s.vf[0].u[0])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 00309e0c vmulx.xyzw vf1,vf0,vf0
    I_LUI(c, 14, 0x7000u);  // 00309e10 lui t6,0x7000
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) * cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) * cop(s.vf[0].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) * cop(s.vf[0].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * cop(s.vf[0].u[0])); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; s.vf[2].u[3] = r3; status(s); }  // 00309e14 vmulx.xyzw vf2,vf0,vf0
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[3].u[0] = f[1]; s.vf[3].u[1] = f[2]; s.vf[3].u[2] = f[3]; s.vf[3].u[3] = f[0]; }  // 00309e18 vmr32.xyzw vf3,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[0].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[1].u[0] = r0; status(s); }  // 00309e1c vaddw.x vf1,vf1,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[0].u[3])); macclr(s, 2); macclr(s, 3); s.vf[2].u[1] = r1; status(s); }  // 00309e20 vaddw.y vf2,vf2,vf0
    I_SQC2(c, 1, 14, 0);  // 00309e24 sqc2 vf1,0x0(t6)
    ;  // 00309e28 nop 
    I_SQC2(c, 2, 14, 16);  // 00309e2c sqc2 vf2,0x10(t6)
    I_SQC2(c, 3, 14, 32);  // 00309e30 sqc2 vf3,0x20(t6)
    I_SQC2(c, 0, 14, 48);  // 00309e34 jr ra /00309e38 sqc2 vf0,0x30(t6)
    return;
    ;  // 00309e3c nop 
    // (not reached: both paths return)

}

void moby_joints_register() {
    register_copies([](const ImageTable& t) { return t.f.moby_joints; }, moby_joints, "moby_joints");
    register_copies([](const ImageTable& t) { return t.f.moby_skin_all; }, moby_skin_all, "moby_skin_all");
    register_copies([](const ImageTable& t) { return t.f.moby_pose; }, moby_pose, "moby_pose");
}

}  // namespace rac2::game
