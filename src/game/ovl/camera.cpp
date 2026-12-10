// Ported overlay code: the camera system (rac1-native's src/game/ovl/camera.cpp at dad0add0; docs/native.md stage C).
//
// RC2's camera code is rac1's, linked again into every image (front, level00 .. level26) at its own addresses: one port
// serves every copy through the images' table (image_table.h; tools/recomp/image_table.py finds each function by its
// code, BY_CODE). The cameras: records 0xa0 bytes each, the row of the type table +0x8c (0x14 a row: id, then the accept
// / init / update / exit functions; L1 0x2a5e00, rac1 0x1ea880), the camera block (L1 0x1b9380, rac1 0x166c80) with the
// transition at +0x290; the end-of-update callbacks queued (L1 0x1b1ec0, count 0x1b1f00). cameras.h names them.
//
// Each function keeps rac1's name, signature and body (the port table in docs/native.md says from where); what RAC2 does
// otherwise is in its hooks below (the type functions' and callbacks' calls into the generated code, the type table's
// place), never inside a body. Then the ports: an adapter per function (the original's argument registers in, what its
// caller reads back out), registered over every image's copy.
#include "game/camera/cameras.h"
#include "game/image_table.h"
#include "game/ovl/ovl.h"
#include "game/ovl/ovl_common.h"
#include "game/ports.h"

#include <runtime/recomp/rc_oracle.h>

#include <bit>
#include <cstdint>

namespace rac2::game {

// --- RAC2's hooks: what the bodies call where RAC2 is not rac1 ---------------------------------------------------------
namespace {
// the generated code's context the ports run on (the innermost port's: a type function may reach a camera port again)
thread_local rc::Ctx* t_ctx = nullptr;
struct CtxScope {
    rc::Ctx* prev;
    explicit CtxScope(rc::Ctx& c) : prev(t_ctx) { t_ctx = &c; }
    ~CtxScope() { t_ctx = prev; }
    CtxScope(const CtxScope&) = delete;
    CtxScope& operator=(const CtxScope&) = delete;
};

// orig: (helper) the type table: the overlay's (rac1's types_base(): its session copy is rac1's enhancement, not RAC2's)
uint32_t types_base() { return image_row("camera").g.camera_types; }
// orig: (helper) the type-table function `col` (4 accept, 8 init, 0xc update, 0x10 exit) of a camera (rac1's type_fn,
// without its level cache: rac1's cached_tables.h)
uint32_t type_fn(uint32_t cam, uint32_t col) {
    const int32_t off = camera_at(cam).type_row * 0x14 + static_cast<int32_t>(col);
    return lwu(types_base() + static_cast<uint32_t>(off));
}
// orig: (helper) abs.s (L1 0x2e33e0: `jr ra; abs.s f0, f12`)
float abs_f(float x) { return std::bit_cast<float>(std::bit_cast<uint32_t>(x) & 0x7fffffffu); }

// orig: (helper) jalr to a camera type function (rac1's camera_type_call): the generated code's (or its port's), through
// the dispatch. RAC2's callers leave $a0 = cam and $a1 = the other camera, or cam itself where rac1's pass 0 (init / exit:
// `move a1, a0`), and call from a frame 0x10 bytes below the caller's; the accept's -1 / 0 / 1 in $v0.
int32_t camera_type_call(uint32_t fn, uint32_t cam, uint32_t other) {
    rc::Ctx& c = *t_ctx;
    const uint32_t sp = c.r32(29);
    c.set32(29, static_cast<int32_t>(sp - 0x10u));
    c.set32(4, static_cast<int32_t>(cam));
    c.set32(5, static_cast<int32_t>(other != 0 ? other : cam));
    rc::call(c, fn);
    c.set32(29, static_cast<int32_t>(sp));
    return c.s32(2);
}

// orig: (helper) jalr to one of the end-of-update callbacks queued (rac1's camera_callback_call): the generated code's,
// through the dispatch, from the caller's frame 0x20 bytes down ($a0 as the caller left it).
void camera_callback_call(uint32_t fn) {
    rc::Ctx& c = *t_ctx;
    const uint32_t sp = c.r32(29);
    c.set32(29, static_cast<int32_t>(sp - 0x20u));
    rc::call(c, fn);
    c.set32(29, static_cast<int32_t>(sp));
}

// --- the bodies: rac1's ------------------------------------------------------------------------------------------------
// camera_spring's body over the velocity at EE address `vel`
[[gnu::always_inline]] inline float vel_get(uint32_t a) { return lwc1(a); }
[[gnu::always_inline]] inline void vel_set(uint32_t a, float v) { swc1(a, v); }
template <typename Vel>
[[gnu::always_inline]] inline float camera_spring_body(float cur, float target, float k, float d, float max, const Vel& vel) {
    const float diff = fpu::sub(target, cur);
    float v = vel_get(vel);
    v = fpu::add(v, fpu::sub(fpu::mul(k, diff), fpu::mul(d, v)));
    vel_set(vel, v);
    if (max != 0.0f) {
        if (max < v) vel_set(vel, max);
        else if (v < -max) vel_set(vel, -max);
    }
    if (abs_f(diff) < vel_get(vel)) {
        vel_set(vel, abs_f(diff));
    } else {
        const float n = -abs_f(diff);
        if (vel_get(vel) < n) vel_set(vel, -abs_f(diff));
    }
    return fpu::add(cur, vel_get(vel));
}
}  // namespace

// orig: L1:0x002cd2a0 (rac1 0x001eb240) — move `cur` toward `target` with the velocity *vel (spring k, damping d,
// |vel| clamped to max when max != 0, never past the target).
float camera_spring(float cur, float target, float k, float d, float max, uint32_t vel) { return camera_spring_body(cur, target, k, d, max, vel); }

// orig: L1:0x002cd1e8 (rac1 0x001eb188) — run and clear the callbacks queued.
void camera_callbacks_run() {
    for (int32_t i = 0; i < camera_view().callback_count; ++i) camera_callback_call(camera_view().callbacks[i]);
    camera_view().callback_count = 0;
}

// orig: L1:0x002cd528 (rac1 0x001eb4c8) — the type's init function.
void camera_type_init(uint32_t cam) {
    const uint32_t fn = type_fn(cam, 8);
    if (fn != 0) camera_type_call(fn, cam, 0);
}

// orig: L1:0x002cd9d8 (rac1 0x001eb9d8) — the type's exit / pre-update function.
void camera_type_exit(uint32_t cam) {
    const uint32_t fn = type_fn(cam, 0x10);
    if (fn != 0) camera_type_call(fn, cam, 0);
}

// orig: L1:0x002cde80 (rac1 0x001ebe68) — the blend start from the transition end (state 1 / 2 restarts).
void camera_trans_start_from_end() {
    if (camera_view().transition_state == 0) return;
    camera_view().v_166f40.copy_from(camera_view().v_166fb0);
    camera_view().v_166f50.copy_from(camera_view().v_166fc0);
}

// orig: L1:0x002cf518 (rac1 0x001ed230) — the row of the type table with id `type` (the end row if none).
int32_t camera_type_row(int32_t type) {
    int32_t i = 0;
    int32_t v = lw(types_base());
    if (v == -1 || v == type) return i;
    uint32_t p = types_base() + 0x14;
    do {
        v = lw(p);
        ++i;
        if (v == -1) return i;
        p += 0x14;
    } while (v != type);
    return i;
}

// --- the ports: RAC2's adapters, every image's copy ----------------------------------------------------------------------
namespace {
void camera_spring_port(rc::Ctx& c) {
    CtxScope s(c);
    c.fpr[0] = camera_spring(c.fpr[12], c.fpr[13], c.fpr[14], c.fpr[15], c.fpr[16], c.r32(4));
}
void camera_callbacks_run_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_callbacks_run();
}
void camera_type_init_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_type_init(c.r32(4));
}
void camera_type_exit_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_type_exit(c.r32(4));
}
void camera_trans_start_from_end_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_trans_start_from_end();
}
void camera_type_row_port(rc::Ctx& c) {
    CtxScope s(c);
    c.set32(2, camera_type_row(c.s32(4)));
}
}  // namespace

void camera_register() {
    using rc::Ret;
    register_copies([](const ImageTable& t) { return t.f.camera_spring; }, camera_spring_port, "camera_spring", Ret::Float);
    register_copies([](const ImageTable& t) { return t.f.camera_callbacks_run; }, camera_callbacks_run_port, "camera_callbacks_run", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_type_init; }, camera_type_init_port, "camera_type_init", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_type_exit; }, camera_type_exit_port, "camera_type_exit", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_trans_start_from_end; }, camera_trans_start_from_end_port, "camera_trans_start_from_end",
                    Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_type_row; }, camera_type_row_port, "camera_type_row", Ret::Int);  // (not the front end's)
}

}  // namespace rac2::game
