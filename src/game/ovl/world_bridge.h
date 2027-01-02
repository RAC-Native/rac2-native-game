#pragma once
#include "translated_calls.h"
#include "update.h"
#include <game/image_table.h>
#include <rac/moby/layout.h>
#include <rac/moby/world.h>

namespace rac2::game::world_bridge {

using Object = rac2::moby::Moby<rac2::moby::Rac2>;

// Offsets of the return PCs after the original math calls. Preserve the
// VU state of those routines until callers no longer depend on it.
struct Math {
    TranslatedCalls& calls;
    const ImageTable& t;
    uint32_t copy_pc, mul_pc, scale_pc, rotate_pc, add_pc;
    void basis(uint32_t src) { calls.call(t.f.mat4_from_rows3, copy_pc, {calls.sp, src}); }
    void multiply(uint32_t dst) { calls.call(t.f.mat4_mul, mul_pc, {dst, calls.sp, dst}); }
    uint32_t translation(uint32_t dst) { return dst + 48; }
    void scale(uint32_t dst, uint32_t src, float k) {
        calls.cpu.fpr[12] = k;
        calls.call(t.f.vec3_scale, scale_pc, {dst, src});
    }
    void rotate(uint32_t dst, uint32_t src) { calls.call(t.f.mat4_apply, rotate_pc, {dst, dst, src}); }
    void add(uint32_t dst, uint32_t src) { calls.call(t.f.vec3_add, add_pc, {dst, dst, src}); }
};

template <bool point> void single(rc::Ctx& c) {
    const auto& t = image_row(point ? "moby_chain_point" : "moby_chain_world_one");
    const Object m(c.r32(4));
    const auto dst = c.r32(6);
    TranslatedCalls calls(c, point ? t.f.moby_chain_local : t.f.moby_chain_world);
    TranslatedCalls::Frame frame(calls, 128, 80, point ? 2 : 3);
    ee_write(calls.sp + 112, c.fpr[20]);
    ee_write(calls.sp + 64, c.r32(5));
    auto evaluate = [&] {
        calls.call(t.f.moby_chain_pose, point ? 0x40 : 0x44, {m.address(), 1, calls.sp + 64, point ? calls.sp : dst});
        return calls.sp + 48;
    };
    if constexpr (point) {
        Math ops{calls, t, 0, 0, 0x50, 0x60, 0x70};
        rac2::moby::moby_chain_point(m, ops, evaluate, dst);
    } else {
        Math ops{calls, t, 0x64, 0x74, 0x58, 0, 0x84};
        rac2::moby::moby_chain_world_one(m, ops, evaluate, dst);
    }
}

template <bool points> void list(rc::Ctx& c) {
    const auto& t = image_row(points ? "moby_joint_positions" : "moby_chain_world");
    const Object m(c.r32(4));
    const auto n = c.r32(5), ids = c.r32(6), dst = c.r32(7);
    TranslatedCalls calls(c, points ? t.f.moby_chain_points : t.f.moby_chains_world);
    TranslatedCalls::Frame frame(calls, points ? 48 : 128, points ? 0 : 64, points ? 3 : 5);
    ee_write(calls.sp + (points ? 32 : 112), c.fpr[20]);
    auto evaluate = [&] {
        calls.call(points ? t.f.moby_chain_points_pose : t.f.moby_chain_pose, points ? 0x38 : 0x60,
                   {m.address(), n, ids, dst});
    };
    if constexpr (points) {
        Math ops{calls, t, 0, 0, 0x58, 0x68, 0x7c};
        rac2::moby::moby_joint_positions(m, int32_t(n), ops, evaluate, [=](int i) { return dst + 16u * i; });
        if (int32_t(n) > 0) c.set32(4, dst + 16 * n);
    } else {
        Math ops{calls, t, 0x4c, 0x80, 0x94, 0, 0xa8};
        rac2::moby::moby_chain_world(m, int32_t(n), ops, evaluate, [=](int i) { return dst + 64u * i; });
        if (int32_t(n) > 0) c.set32(6, dst + 64 * n);
    }
}

inline void install() {
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_world; }, single<false>, "moby_chain_world_one");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_local; }, single<true>, "moby_chain_point");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chain_points; }, list<true>, "moby_joint_positions");
    register_update_copies([](const ImageTable& t) { return t.f.moby_chains_world; }, list<false>, "moby_chain_world");
}

}  // namespace rac2::game::world_bridge
