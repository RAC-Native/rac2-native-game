// Local poses on the scratchpad. The masked evaluator shares its joint
// math with the engine and keeps the update's own DMA registers.
#include <rac/moby/layout.h>
#include <rac/moby/masked.h>
#include <rac/moby/matrices.h>
#include <rac/moby/blend.h>
#include <rac/moby/capture.h>
#include "game/image_table.h"
#include "game/ovl/update.h"

#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu_native.h>

#include <cstdint>

namespace rac2::game {

namespace {

using rc::rd;
using rc::wr;
constexpr uint32_t SPR = 0x70000000u;
constexpr uint32_t kTOSPR = 0x1000d400u;
constexpr uint32_t kFROM = 0x1000d000u;

struct PoseTransfer {
    void chain(uint32_t tags) const {
        wr<uint32_t>(kTOSPR + 0x30, tags);
        wr<uint32_t>(kTOSPR + 0x80, SPR | 0x2000u);
        wr<uint32_t>(kTOSPR, 0x104);
    }
    void operator()(uint32_t off, uint32_t from, uint32_t count) const {
        load(off == 0x3000 || off == 0x3600 ? SPR | off : off, from, count);
    }
    static void load(uint32_t off, uint32_t from, uint32_t count) {
        wr<uint32_t>(kTOSPR + 0x10, from);
        wr<uint32_t>(kTOSPR + 0x20, count);
        wr<uint32_t>(kTOSPR + 0x80, off);
        wr<uint32_t>(kTOSPR, 0x100);
        while ((rd<uint32_t>(kTOSPR) & 0x100u) != 0) {}
    }
};

void store_pose(uint32_t dst, uint32_t off, uint32_t n) {
    wr<uint32_t>(kFROM + 0x80, off);
    wr<uint32_t>(kFROM + 0x20, n);
    wr<uint32_t>(kFROM + 0x10, dst);
    wr<uint32_t>(0x1000e010, 0x100);
    wr<uint32_t>(kFROM, 0x100);
}
}  // namespace

// orig: L1:0x0030c2c0
void moby_pose_masked(rc::Ctx& c) {
    const auto tags = image_row("moby_pose_masked").g.joint_tags;
    rac2::moby::moby_pose_matrices_masked(rac2::moby::Moby<rac2::moby::Rac2>(c.r32(4)), c.r32(5), tags, PoseTransfer{});
}

// orig: L1:0x0030cd20
void moby_pose_local(rc::Ctx& c) {
    rac2::moby::moby_pose_eval(rac2::moby::Moby<rac2::moby::Rac2>(c.r32(4)), PoseTransfer{});
    // The following cross product stores the whole of vf3.
    VUState& vu = rc::vu0_sync();
    for (int i = 0; i < 3; ++i) {
        vu.vf[1 + i] = {};
        vu.vf[1 + i].u[i] = 0x3f800000;
    }
    c.gpr[31].hi = 0;
}

// orig: L1:0x00309e40
void moby_pose_capture(rc::Ctx& c) {
    const auto slots = image_row("moby_pose_capture").g.anim_slot_roots - 0x8000;
    rac2::moby::moby_pose_capture(rac2::moby::Moby<rac2::moby::Rac2>(c.r32(4)), c.r32(5), slots,
                                  PoseTransfer{}, store_pose);
    c.gpr[31].hi = 0;
}

// orig: L1:0x0030ab00
void moby_pose_blend(rc::Ctx& c) {
    rac2::moby::moby_pose_blend(rac2::moby::AnimationRecord(c.r32(4)), PoseTransfer{}, store_pose);
    c.gpr[31].hi = 0;
}

// orig: L1:0x0030b358. The collision caller consumes a3.
void moby_pose_matrices(rc::Ctx& c) {
    const uint64_t saved[4] = {c.gpr[24].lo, c.gpr[24].hi, c.gpr[25].lo, c.gpr[25].hi};
    const auto object = rac2::moby::Moby<rac2::moby::Rac2>(c.r32(4));
    const auto result = rac2::moby::moby_pose_matrices(object, int32_t(c.r32(5)), int32_t(c.r32(6)), saved, PoseTransfer::load);
    c.set32(7, int32_t(result));
}

}  // namespace rac2::game
