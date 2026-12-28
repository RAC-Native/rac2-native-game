// Bridge between the update register file and the two joint-chain outputs.
#include "game/ovl/update.h"
#include <rac/moby/chains.h>
#include <rac/moby/layout.h>
#include <runtime/recomp/rc_ops.h>

namespace rac2::game {
namespace {

template <rac2::moby::ChainOutput output> void chain_pose(rc::Ctx& c, const char* name) {
    const auto mask = rac2::moby::JointMask(image_row(name).g.joint_mask);
    const auto count = int32_t(c.r32(5));
    const auto object = rac2::moby::Moby<rac2::moby::Rac2>(c.r32(4));
    const auto result = rac2::moby::moby_chain_matrices<output>(object, count, c.r32(6), c.r32(7), mask,
        [&](auto, auto, rac2::moby::ChainSelection selected) {
            c.set32(5, mask.address());
            c.set32(6, selected.empty ? -1 : 0);
            c.set32(7, selected.last);
            c.set32(8, mask.address() + selected.last);
            c.set32(24, selected.table);
            // The component maximum also affects the high half.
            rc::I_PMAXW(c, 14, 14, 7);
            moby_pose_masked(c);
        });
    c.set32(1, uint32_t(count) - result.count);
    c.set32(2, result.destination);
    c.set32(3, mask.address() + 0x80 + result.count);
    c.set32(4, result.source);
    constexpr int rows = output == rac2::moby::ChainOutput::Position ? 1 : 4;
    for (int i = 0; i < rows; ++i) c.gpr[5 + i] = rc::rd128((result.destination & ~15u) + i * 16);
    c.set32(14, 0x70000000);
    c.set32(15, mask.address());
    // The originals save their arguments in the low halves of s4..s7
    // and restore the caller's low halves from the high halves.
    for (int i = 20; i < 24; ++i) c.gpr[i].hi = 0;
    c.gpr[31].hi = 0;
}

}  // namespace

// orig: L1:0x0030c158
void moby_chain_pose(rc::Ctx& c) {
    chain_pose<rac2::moby::ChainOutput::Matrix>(c, "moby_chain_pose");
}

// orig: L1:0x0030c000
void moby_chain_points_pose(rc::Ctx& c) {
    chain_pose<rac2::moby::ChainOutput::Position>(c, "moby_chain_points_pose");
}

void update_pose_register() {
    register_update_copies([](const ImageTable& t) { return t.f.coll_moby_test; }, moby_pose_matrices, "moby_pose_matrices");
    // Distances from the matrix evaluator in all 27 level images.
    register_update_copies([](const ImageTable& t) -> uint32_t {
        return t.g.anim_slot_roots ? t.f.coll_moby_test - 0x858 : 0;
    }, moby_pose_blend, "moby_pose_blend");
    register_update_copies([](const ImageTable& t) -> uint32_t {
        return t.g.anim_slot_roots ? t.f.coll_moby_test - 0x1518 : 0;
    }, moby_pose_capture, "moby_pose_capture");
    register_update_copies([](const ImageTable& t) { return t.f.moby_pose_local; }, moby_pose_local, "moby_pose_local");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_pose; }, moby_chain_pose, "moby_chain_pose");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_points_pose; }, moby_chain_points_pose, "moby_chain_points_pose");
}

}  // namespace rac2::game
