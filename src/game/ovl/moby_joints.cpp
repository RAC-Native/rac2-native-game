// The moby pass's joints (rac1-native's ovl/moby_joints.cpp and moby_skin.h): the pass's end calls moby_joints, which
// walks the ring of skinning records the draw loop wrote (moby_skin_all): per record its joints posed (moby_pose) on
// the scratchpad, then the moby's vertices skinned by the EE and VU0 into its VU1 chain (the skinning, L1 0x2d2818:
// src/game/ovl/moby_skin.cpp's sites). Every image's copy replaced through the images' table (image_table.h).
// docs/image-table.md, "The joints and the skip".
//
// The host's additions: the pose observer (moby_draw.h: the joints the skinning reads, per record) and the skip of the
// work only the GS path reads (the skinning, the texture slots) behind RAC2_MOBY_SKIP, as rac1's g_moby_mrp_skip.
#include "game/image_table.h"
#include "game/ovl/moby_draw.h"
#include "game/ports.h"

#include <rac/anim/pose.h>
#include <runtime/recomp/rc_ops.h>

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
        // (skipped too by default -- the hero's among them --; RAC2_MOBY_SKIP_SHADOW=0 skins them: docs/mrp-frame.md)
        static const bool skip_shadow = std::getenv("RAC2_MOBY_SKIP_SHADOW") == nullptr || std::atoi(std::getenv("RAC2_MOBY_SKIP_SHADOW")) != 0;
        if (shadow && !skip_shadow) next = 0;
        uint32_t shadow_next = 0;
        if (next != 0 && shadow && !mrp::moby_shadow_prepare(rec, mrp::moby_record_parts_end(rec), &shadow_next)) {
            next = 0;
            ++g_moby_skip.kept_shadow;
        }
        if (next != 0 && shadow && shadow_next != next) {
            if (g_moby_skip.bad++ < 5) std::fprintf(stderr, "[moby-skip] a shadow mesh's next record: the draw loop's %08x, its header's %08x\n", next, shadow_next);
            next = 0;
        }
        if (next != 0 && !g_moby_skip.verify) {
            c.set32(2, static_cast<int32_t>(next));  // (host: the skinning skipped, the next record from the draw loop's)
            mrp::moby_skin_pads(rec);  // (host: but the chain's NOPs after the vertices written, as the skinning writes them)
            if (shadow) mrp::moby_shadow_commit();
            ++g_moby_skip.skipped;
            if (shadow) ++g_moby_skip.shadows;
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

// A record's joints posed on the scratchpad (0x40 bytes a joint from 0x70000000), where the skinning reads them: the engine's pose
// (rac/anim/pose.h, engine docs/shared-anim.md: the same routine in R&C 1, 2 and 3, its matrices the original's bits). Its copies
// differed only in their jumps' targets. Gone with the original: its working records in the scratchpad and the work buffer (a1),
// VU0's registers, the transfers -- the skinning loads its own over them first.
// orig: L1:0x00309128 (L22 0x3188c8, front 0x2a1738)
void moby_pose(Ctx& c) {
    RAC_PS2_NS::anim::pose_joints(c.r32(4), reinterpret_cast<RAC_PS2_NS::math::Mat4*>(ee_detail::g_spr));
}

void moby_joints_register() {
    register_copies([](const ImageTable& t) { return t.f.moby_joints; }, moby_joints, "moby_joints");
    register_copies([](const ImageTable& t) { return t.f.moby_skin_all; }, moby_skin_all, "moby_skin_all");
    register_copies([](const ImageTable& t) { return t.f.moby_pose; }, moby_pose, "moby_pose");
}

}  // namespace rac2::game
