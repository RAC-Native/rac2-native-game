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
#include "game/hero/hero.h"
#include "game/image_table.h"
#include "game/level/level_data.h"
#include "game/math/vecmath.h"
#include "game/ovl/ovl.h"
#include "game/ovl/ovl_common.h"
#include "game/ports.h"

#include <runtime/recomp/rc_oracle.h>

#include <bit>
#include <cassert>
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

// orig: (helper) jalr to a camera type function (rac1's camera_type_call): the generated code's (or its port's), through
// the dispatch, with $a0 = cam, $a1 = other (RAC2's init / exit leave cam there, `move a1, a0`: the oracle shows the type
// functions do not read it), from a frame 0x10 bytes below the caller's; the accept's -1 / 0 / 1 in $v0.
int32_t camera_type_call(uint32_t fn, uint32_t cam, uint32_t other) {
    assert(t_ctx != nullptr && "camera_type_call: no port's context (a body called from native code)");
    rc::Ctx& c = *t_ctx;
    const uint32_t sp = c.r32(29);
    c.set32(29, static_cast<int32_t>(sp - 0x10u));
    c.set32(4, static_cast<int32_t>(cam));
    c.set32(5, static_cast<int32_t>(other));
    rc::call(c, fn);
    c.set32(29, static_cast<int32_t>(sp));
    return c.s32(2);
}

// orig: (helper) jalr to one of the end-of-update callbacks queued (rac1's camera_callback_call): the generated code's,
// through the dispatch, from the caller's frame 0x20 bytes down ($a0 as the caller left it).
void camera_callback_call(uint32_t fn) {
    assert(t_ctx != nullptr && "camera_callback_call: no port's context (a body called from native code)");
    rc::Ctx& c = *t_ctx;
    const uint32_t sp = c.r32(29);
    c.set32(29, static_cast<int32_t>(sp - 0x20u));
    rc::call(c, fn);
    c.set32(29, static_cast<int32_t>(sp));
}

// the EE address of a host reference into EE memory (cameras.h's / hero.h's .ref())
uint32_t ee_of(const void* p) { return static_cast<uint32_t>(static_cast<const uint8_t*>(p) - ee_detail::g_ram); }
// a call into the generated code (or its port) through the dispatch, $a0..$a2 given, from a frame 0x10 bytes below the
// caller's (RAC2's callers here: one frame of 0x10); $v0 back
uint32_t ee_call(uint32_t fn, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0, int nargs = 1) {
    assert(t_ctx != nullptr && "camera.cpp: a call into the game's code with no port's context");
    rc::Ctx& c = *t_ctx;
    const uint32_t sp = c.r32(29);
    c.set32(29, static_cast<int32_t>(sp - 0x10u));
    c.set32(4, static_cast<int32_t>(a0));
    if (nargs > 1) c.set32(5, static_cast<int32_t>(a1));
    if (nargs > 2) c.set32(6, static_cast<int32_t>(a2));
    rc::call(c, fn);
    c.set32(29, static_cast<int32_t>(sp));
    return c.r32(2);
}

// orig: (helper) the camera marker moby spawned at the view's position (rac1's camera_marker_spawn; L1 0x378820)
uint32_t camera_marker_spawn(uint32_t pos) { return ee_call(image_row("camera").f.camera_marker_spawn, pos); }
// orig: (helper) a moby retired (rac1's moby_retire; L1 0x306250)
void moby_retire(uint32_t moby) { ee_call(image_row("camera").f.moby_retire, moby); }
// a call into the generated code with one float argument ($f12), $v0 back (float_to_int)
uint32_t ee_call_f(uint32_t fn, float f12) {
    assert(t_ctx != nullptr && "camera.cpp: a call into the game's code with no port's context");
    rc::Ctx& c = *t_ctx;
    const uint32_t sp = c.r32(29);
    c.set32(29, static_cast<int32_t>(sp - 0x10u));
    c.fpr[12] = f12;
    rc::call(c, fn);
    c.set32(29, static_cast<int32_t>(sp));
    return c.r32(2);
}

// orig: (helper) n bytes copied by quadwords, lq / sq (rac1's mem_copy128): RAC2's copy_qwords (L1 0x2e32e8) through the dispatch
void mem_copy128(uint32_t dst, uint32_t src, int32_t n) {
    ee_call(image_row("camera").f.copy_qwords, dst, src, static_cast<uint32_t>(n), 3);
}
// orig: (helper) cvt.w.s (rac1's float_to_int): RAC2's (L1 0x2e45b8) through the dispatch
int32_t float_to_int(float v) { return static_cast<int32_t>(ee_call_f(image_row("camera").f.float_to_int, v)); }
// orig: (helper) rac1's sub_001eb128 (the work block and the active camera's record saved): RAC2's L1 0x2cd188 through the dispatch
void sub_001eb128() { ee_call(image_row("camera").f.sub_001eb128, 0, 0, 0, 0); }

// orig: (helper) is the point inside the level's box `idx` (rac1's point_in_box_v, 0x25f960): RAC2's (L1 0x3163c8) through
// the dispatch, on the point's EE address, as the original calls it
int32_t point_in_box_v(const Vec4& pos, int32_t idx) {
    return static_cast<int32_t>(ee_call(image_row("camera").f.point_in_box, ee_of(&pos), static_cast<uint32_t>(idx), 0, 2));
}
// orig: (helper) rac1's point_in_box_ref: point_in_box_v on a field's host reference (RAC2's original calls it for every
// idx, -1 too: no skip here)
template <typename F>
int32_t point_in_box_ref(const F& field, int32_t idx) { return point_in_box_v(field.ref(), idx); }

// RAC2's camera_switch where it is not rac1's (L1 0x2cd570 against rac1 0x1eb510):
// rac1 slows the default blend on PAL (lw 0x15ed84 == 1) after a copied switch; RAC2 has no such test
constexpr bool switch_pal_slow() { return false; }
// rac1 starts a transition (mode) after a copied switch that blends (request 5 or kind 6); RAC2 only sets the speeds
constexpr bool switch_copy_starts_transition() { return false; }
// rac1 moves the view to the new camera unless 0x16c06c is set; RAC2 always does
constexpr bool switch_moves_view() { return true; }

// rac1 scales the orbit's frames by the frame rate (frame_scale_i, 0x1fef20); RAC2 takes them as counted (trans_begin's
// int_to_float of the count, L1 0x2ce0c0: RAC2's library has no frame_scale_i)
int32_t trans_frames(int32_t n) { return n; }
// rac1 advances the blend's parameters by their speed times the frame's time (0x15ed60); RAC2 by the speed alone (camera_blend's
// add.s of +0x10 / +0x4, L1 0x2ce248 / 0x2ce268)
float trans_rate(float speed) { return speed; }
// rac1 leaves the view alone while 0x16c06c is set (blend, orbit, trans_step); RAC2 has no such switch: it always moves it
constexpr bool trans_moves_view() { return true; }
// the orbit's turn past half a turn (rac1: pi/2 and 2 pi, 0x3fc90fdb / 0x40c90fdb): RAC2's constants are one ulp up
// (L1 0x2ce5d4: 0x3fc90fdc; 0x2ce64c / 0x2ce660: 0x40c90fdc)
constexpr uint32_t kOrbitFarBits = 0x3fc90fdcu, kOrbitTurnBits = 0x40c90fdcu;

// RAC2's camera_track where it is not rac1's (L1 0x2ceb68 against rac1 0x1eca70): rac1 then follows the platform the hero
// stands on (his +0x2fc; its height in 0x166ee8 / 0x166eec, the platform in 0x166ee4); RAC2's ends with the yaws: no
// platform words in its block
void track_hero_platform() {}
// RAC2's camera_select_first where it is not rac1's (L1 0x2cf568 against rac1 0x1ed280): the new camera's switch state
// cleared once it holds the work block (sb zero,0x7d), the frames since the switch before its type's init (sw zero,0x404),
// and the view's projection reset at the end (L1 0x2ccdc0: the field of view, the near and far words at +0x3d0 .. +0x3e9 of
// the block; RAC2's code only, through the dispatch, $a0 the active camera as the original leaves it)
void select_first_camera_set(uint32_t cam) { camera_at(cam).switch_state = 0; }
void select_first_before_init() { camera_view().frames = 0; }
// a call into the generated code with $a0..$t0 given (segment_collide_v's five), from a frame 0x10 bytes below the caller's
uint32_t ee_call5(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) {
    assert(t_ctx != nullptr && "camera.cpp: a call into the game's code with no port's context");
    rc::Ctx& c = *t_ctx;
    const uint32_t sp = c.r32(29);
    c.set32(29, static_cast<int32_t>(sp - 0x10u));
    c.set32(4, static_cast<int32_t>(a0));
    c.set32(5, static_cast<int32_t>(a1));
    c.set32(6, static_cast<int32_t>(a2));
    c.set32(7, static_cast<int32_t>(a3));
    c.set32(8, static_cast<int32_t>(t0));
    rc::call(c, fn);
    c.set32(29, static_cast<int32_t>(sp));
    return c.r32(2);
}
// the port's own frame on the EE stack (`n` bytes, quadword aligned): the vectors an original keeps on its stack and passes
// by address (camera_ground_check's segment), so the callees read them where the original's read them
struct EeFrame {
    explicit EeFrame(uint32_t n) : c(*t_ctx), sp(c.r32(29)) { c.set32(29, static_cast<int32_t>(sp - n)); }
    ~EeFrame() { c.set32(29, static_cast<int32_t>(sp)); }
    EeFrame(const EeFrame&) = delete;
    EeFrame& operator=(const EeFrame&) = delete;
    uint32_t at(uint32_t off) const { return c.r32(29) + off; }
    rc::Ctx& c;
    uint32_t sp;
};

// orig: (helper) rac1's segment_collide_v (0x1efc70; RAC2 L1 0x2d3c80) through the dispatch, on the segment's EE addresses
int32_t segment_collide_ee(uint32_t a, uint32_t b, uint32_t mask) {
    return static_cast<int32_t>(ee_call5(image_row("camera").f.segment_collide_v, a, b, mask, 0, 0));
}
// orig: (helper) rac1's sub_001f35d8 (the hit's surface kind: 0 water; RAC2 L1 0x2d77e8) through the dispatch
int32_t sub_001f35d8() { return static_cast<int32_t>(ee_call(image_row("camera").f.sub_001f35d8, 0, 0, 0, 0)); }
// orig: (helper) rac1's surface_height_at (RAC2 L1 0x312608) through the dispatch: the water's height at the hit point, $f0
float surface_height_at_hit() {
    ee_call(image_row("camera").f.surface_height_at, image_row("camera").g.coll_hit_point, 0, 0, 2);
    return t_ctx->fpr[0];
}

// RAC2's camera_shake where it is not rac1's (L1 0x2ce930 against rac1 0x1ec960): RAC2's third shake (axis 2) rolls the
// view about its x row: an angle growing with the frames shaken (the rate gp-0x66e8 in degrees a frame, from -10 frames'
// worth, wrapped), its sine times the amplitude, the decay cubed and a ramp over the first 10 frames; a quaternion about
// the x row with that sine, its matrix applied to the rows
void shake_roll(uint32_t s, float frac) {
    const float rate = fpu::mul(fpu::lwc1(image_row("camera").g.shake_roll_rate), fpu::u2f(0x3c8efa36u));
    const float t = fpu::mul(int_to_float(lw(s + 0xc) - lw(s + 8)), fpu::u2f(0x3c888889u));
    float ramp = fpu::mul(t, 6.0f);
    if (1.0f < ramp) ramp = 1.0f;
    const float sn = sin_vu(angle_wrap(fpu::sub(fpu::mul(t, rate), fpu::mul(rate, 10.0f))));
    const float off = fpu::mul(fpu::mul(fpu::mul(fpu::lwc1(s), sn), fpu::mul(fpu::mul(frac, frac), frac)), ramp);
    fpu::swc1(s + 4, off);
    alignas(16) Vec4 q;
    quat_from_axis_sin(q, camera_view().rows.r0.ref(), off);
    alignas(16) Mat4 m;
    quat_to_mat3(q, m);
    Mat4& rows = *reinterpret_cast<Mat4*>(&camera_view().rows.r0.ref());
    mat3_mul(rows, m, rows);
}

// RAC2's camera_masks where it is not rac1's (L1 0x2cefb0 against rac1 0x1ecf40):
// the hero's state that sets 0x34 with the sub-states 0x11 / 0x12: rac1's 0x73, RAC2's 0x70
constexpr int32_t kMasksState = 0x70;
// after the water test: RAC2's level 6 sets 0x34 inside a box of the hero's x / y (486.7 .. 570.7, 250 .. 334.5)
void masks_level_box() {
    if (rc::rd<int32_t>(image_row("camera").g.level_id) != 6) return;
    const float x = hero_view().pos.x, y = hero_view().pos.y;
    if (fpu::u2f(0x43f2d99au) < x && x < fpu::u2f(0x440eaccdu) && fpu::u2f(0x437a0000u) < y && y < fpu::u2f(0x43a74000u))
        sw(image_row("camera").g.camera_word_15ef5c, 0x34);
}

// RAC2's camera_init where it is not rac1's (L1 0x2cf650 against rac1 0x1ed358):
// rac1's 0x15ef40 (0.75; role unknown) is RAC2's gp-0x66f0, 0.85 (0x3f59999a)
void init_word_15ef40() { fpu::swc1(image_row("camera").g.camera_word_15ef40, fpu::u2f(0x3f59999au)); }
// after the records' flags: RAC2 calls L1 0x2cc838 (32 bytes cleared 0x40 apart, gp+0x2f54 = -1) and its projection reset
// (camera_fov_reset), both through the dispatch
void init_after_records() {
    ee_call(image_row("camera").f.sub_002cc838, camera_view().active, 0, 0, 1);
    ee_call(image_row("camera").f.camera_fov_reset, camera_view().active, 0, 0, 1);
}
// after the transition's mode: RAC2 clears the block's +0x3c0 (sq zero)
void init_clear_3c0() { rc::wr128(camera_view().v_3c0.ee_addr(), u128{}); }
// rac1 then sets its platform words (0x166ed8 / 0x166ee0 / 0x166ee4 / 0x166eec cleared, 0x166ee8 the hero's z); RAC2 has no
// platform words: it clears +0x284 / +0x288 there
void init_platform_words(float z) {
    (void)z;
    camera_view().w_284 = 0;
    camera_view().w_288 = 0;
}
// rac1 lists the level's cameras in its trace (cam_trace_list, rac1's own); RAC2: nothing
void cam_trace_list() {}
void select_first_end() { ee_call(image_row("camera").f.camera_fov_reset, camera_view().active, 0, 0, 1); }

// orig: (helper) the host reference of a vector / matrix in EE memory at EE address a (rac1's V() / M())
Vec4& V(uint32_t a) { return *reinterpret_cast<Vec4*>(ee_detail::g_ram + a); }
Mat4& M(uint32_t a) { return *reinterpret_cast<Mat4*>(ee_detail::g_ram + a); }
int32_t& I(uint32_t a) { return *reinterpret_cast<int32_t*>(ee_detail::g_ram + a); }
// orig: (helper) L1:0x002cd258 (rac1 0x001eb1f8, its ovl_1e_1f.cpp) — the camera record whose type (+0x86) is `uid`, by a
// linear search of the 48 records; 0 if none (rac1's name)
uint32_t moby_table_find_by_uid(int32_t uid) {
    const uint32_t first = camera_view().cameras[0u].ee_addr();
    const uint32_t end = first + 0x1e00;
    uint32_t p = first;
    int32_t v = camera_at(p).type;
    for (;;) {
        if (v == uid) return p;
        p += 0xa0;
        if (!(static_cast<int32_t>(p) < static_cast<int32_t>(end))) return 0;
        v = camera_at(p).type;
    }
}
// orig: (helper) the three unit rows of the hero's moby's matrix (his moby +0xc0 .. +0xe0; rac1's hero_rows)
void hero_rows(Vec4& r0, Vec4& r1, Vec4& r2) {
    const uint32_t m = hero_view().moby;
    vec3_set_length(r0, V(m + 0xc0), 1.0f);
    vec3_set_length(r1, V(m + 0xd0), 1.0f);
    vec3_set_length(r2, V(m + 0xe0), 1.0f);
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

// orig: L1:0x002cd4c8 (rac1 0x001eb468) — the camera marker moby: spawned for the type-0 camera, retired otherwise.
void camera_marker_update(uint32_t cam) {
    if (camera_at(cam).type == 0) {
        if (camera_view().f_166ed4 == 0) camera_view().f_166ed4 = camera_marker_spawn(camera_view().position.ee_addr());
    } else if (camera_view().f_166ed4 != 0) {
        moby_retire(camera_view().f_166ed4.as<uint32_t>());
        camera_view().f_166ed4 = 0;
    }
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

// orig: L1:0x002cd570 (rac1 0x001eb510) — make `cam` the active camera, with the transition the old one asks for.
void camera_switch(uint32_t cam) {
    int32_t kind = 0;
    const uint32_t old = camera_view().active;
    const uint32_t data = lvd::camera_data_of(lvd::camera(camera_at(cam).level_index));
    const int32_t req = camera_at(old).request;
    if (data != 0) kind = lbu(data + 0x1d);
    auto speed = [&](bool pal_slow) {  // the blend speed of the new camera (+0x78, default 0.018)
        const float f = camera_at(cam).blend_speed;
        camera_view().transition_kind = 0;
        if (0.0f < f) {
            camera_view().f_166f08 = f;
            camera_view().f_166f14 = f;
        } else {
            camera_view().f_166f08 = fpu::u2f(0x3c9374bcu);
            camera_view().f_166f14 = fpu::u2f(0x3c9374bcu);
            if (pal_slow && switch_pal_slow()) {
                camera_view().f_166f08 = fpu::u2f(0x3c23d70au);
                camera_view().f_166f14 = fpu::u2f(0x3c23d70au);
            }
        }
    };
    auto mode = [&] { camera_view().transition_mode = camera_view().transition_mode == 0 ? 1 : 2; };
    if (req == 4) {
        camera_at(cam).active = 1;
    } else if (req == 2 || kind == 1 || kind == 5) {
        if (kind == 1) {
            speed(false);
        } else if (kind == 5) {
            camera_view().transition_kind = 2;
            const float f = camera_at(cam).blend_speed;
            camera_view().f_166f74 = 0.0f < f ? static_cast<uint32_t>(float_to_int(f)) : 0x28u;
        }
        mode();
    } else if (req == 3 || req == 5 || kind == 3 || kind == 6) {
        camera_at(cam).position.copy_from_ee(camera_at(old).position.ee_addr());
        camera_at(cam).rows[0].copy_from_ee(old);
        camera_at(cam).rows[1].copy_from_ee(camera_at(old).rows[1].ee_addr());
        camera_at(cam).rows[2].copy_from_ee(camera_at(old).rows[2].ee_addr());
        camera_at(cam).switch_state = 2;
        if (camera_at(old).request == 5 || kind == 6) {
            speed(true);
            if (switch_copy_starts_transition()) mode();
        }
    } else {
        camera_at(cam).active = 1;
    }
    camera_at(old).request = 0;
    camera_at(old).switch_state = 0;
    camera_at(old).active = 0;
    camera_view().previous = old;
    mem_copy128(camera_view().work_copy.ee_addr(), camera_view().work.ee_addr(), 0x280);
    camera_view().previous_camera().work = camera_view().work_copy.ee_addr();
    camera_view().active = cam;
    camera_at(cam).work = camera_view().work.ee_addr();
    camera_view().frames = 0;
    camera_type_init(cam);
    sub_001eb128();
    if (switch_moves_view()) camera_view().position.copy_from_ee(camera_at(cam).position.ee_addr());
    camera_at(cam).drawn_position[0] = camera_at(cam).position.x;
    camera_at(cam).drawn_position[1] = camera_at(cam).position.y;
    camera_at(cam).drawn_position[2] = camera_at(cam).position.z;
}

// orig: L1:0x002cd810 (rac1 0x001eb810) — may camera `cam` take over from `cur`? (by its type's accept function,
// then by its trigger kind +0x74: 0 always, 1 / 2 when armed, 4 inside its box, 7 by the
// hero's state; a higher priority +0x7c than the current camera unless that one asks out)
int32_t camera_accept(uint32_t cam, uint32_t cur) {
    if (camera_at(cam).priority == 0) return 0;
    const uint32_t fn = type_fn(cam, 4);
    if (fn != 0) {
        const int32_t r = camera_type_call(fn, cam, cur);
        if (r == -1) return 0;
        if (r == 1) return 1;
    }
    const uint32_t trig = camera_at(cam).trigger;
    auto higher = [&] { return camera_at(cur).priority < camera_at(cam).priority; };
    switch (trig) {
    case 1:
    case 2:
        if (camera_at(cam).switch_state == 0) return 0;
        [[fallthrough]];
    case 0:
        if (cur == 0) return 1;
        if (camera_at(cur).request != 0) return 1;
        return higher() ? 1 : 0;
    case 4: {
        const uint32_t data = lvd::camera_data_of(lvd::camera(camera_at(cam).level_index));
        if (cur != 0 && camera_at(cur).request == 0 && !higher()) return 0;
        return point_in_box_ref(hero_view().pos, lw(data + 0xc)) != 0 ? 1 : 0;
    }
    case 7: {
        const int32_t id = camera_at(cam).type;
        if (id != hero_view().word_2284) return 0;
        if (camera_at(cur).request == 0 && !higher()) return 0;
        if (id != 3) return 1;
        const int32_t k = lw(lvd::camera_data_of(lvd::camera(camera_at(cam).level_index)) + 0x24);
        if (k < 0) return 1;
        if (hero_view().word_560 != lvd::rail_s32(lvd::rail(k) + 0x10)) return 0;
        return hero_view().word_570 == 0 ? 1 : 0;
    }
    default:
        return 0;
    }
}

// orig: L1:0x002cda20 (rac1 0x001eba20) — pick the camera for this frame (switching when a live one accepts) and
// run its type update; the drawn position +0x64 follows +0x30.
int32_t camera_select() {
    uint32_t cur = camera_view().active;
    bool switched = false;
    camera_type_exit(cur);
    uint32_t c = camera_view().cameras[0].ee_addr();
    for (int32_t i = 0; i < 48; ++i, c += 0xa0) {
        if (camera_view().live[i] == 0 || c == cur) continue;
        if (camera_accept(c, cur) != 0) {
            cur = c;
            switched = true;
        }
    }
    if (switched) camera_switch(cur);
    const uint32_t fn = type_fn(cur, 0xc);
    camera_marker_update(cur);
    if (fn != 0) camera_type_call(fn, cur, 0);
    swc1(cur + 0x64, lwc1(cur + 0x30));
    swc1(cur + 0x68, lwc1(cur + 0x34));
    swc1(cur + 0x6c, lwc1(cur + 0x38));
    camera_callbacks_run();
    return -1;
}

// orig: L1:0x002cde08 (rac1 0x001ebdf0) — the transition end from the blend start (moved with the hero for kind 2).
void camera_trans_end_from_start() {
    if (camera_view().transition_state != 0) return;
    camera_view().v_166fb0.copy_from(camera_view().v_166f40);
    if (camera_view().transition_kind == 2) vec3_add(camera_view().v_166fb0.ref(), hero_view().vec_140.ref(), camera_view().v_166fb0.ref());
    camera_view().v_166fc0.copy_from(camera_view().v_166f50);
}

// orig: L1:0x002cde80 (rac1 0x001ebe68) — the blend start from the transition end (state 1 / 2 restarts).
void camera_trans_start_from_end() {
    if (camera_view().transition_state == 0) return;
    camera_view().v_166f40.copy_from(camera_view().v_166fb0);
    camera_view().v_166f50.copy_from(camera_view().v_166fc0);
}

// orig: L1:0x002cdb30 (rac1 0x001ebb30) — the two angles and distance of a - b in the frame (x, y, z): out = {yaw
// about z from x (signed by y), pitch from the z axis plane, distance}.
void camera_angles_v(float* out, const Vec4& a, const Vec4& b, const Vec4& x, const Vec4& y, const Vec4& z) {
    Vec4 d, pz, flat, unit, rot;
    vec3_sub(d, a, b);
    vec3_set_length(pz, z, vec3_dot(d, z));
    vec3_sub(flat, d, pz);
    float dot = vec3_dot(x, flat);
    float len = vec3_length(flat);
    if (len == 0.0f) len = fpu::u2f(0x38d1b717u);
    float yaw = fpu::sub(fpu::u2f(0x3fc90fdbu), asin_f(fpu::div(dot, len)));
    vec3_set_length(unit, flat, 1.0f);
    if (vec3_dot(y, unit) < 0.0f) yaw = -yaw;
    out[0] = yaw;
    vec_rotate_axis(rot, x, z, yaw);
    dot = vec3_dot(rot, d);
    len = vec3_length(d);
    if (len == 0.0f) len = fpu::u2f(0x38d1b717u);
    const float p = fpu::sub(fpu::u2f(0x3fc90fdbu), asin_f(fpu::div(dot, len)));
    vec3_set_length(unit, d, 1.0f);
    out[1] = vec3_dot(z, unit) < 0.0f ? p : -p;
    out[2] = vec3_length(d);
}
// orig: L1:0x002cdb30 (EE-address form: out at an EE address, as the original's callers hand it)
void camera_angles(uint32_t out, const Vec4& a, const Vec4& b, const Vec4& x, const Vec4& y, const Vec4& z) {
    camera_angles_v(reinterpret_cast<float*>(ee_detail::g_ram + out), a, b, x, y, z);
}

// orig: (helper) the quaternion of the matrix at EE address m (its rows 0..2; rac1's mat_to_quat_at_v, RAC2's L1 0x314cb0):
// copied with row 3 set, the quaternion of the copy, the copy's rows 0..2 written back
void mat_to_quat_at_v(Vec4& q, uint32_t m) {
    Mat4 t;
    mat3_copy_affine(t, M(m));
    mat_to_quat(q, t);
    mat3_copy(M(m), t);
}

// orig: L1:0x002cdd28 (rac1 0x001ebd10) — the hero-relative angles of the transition end (v_166fb0) into f_166f60.
void camera_trans_hero_angles() {
    Vec4 r0, r1, r2;
    hero_rows(r0, r1, r2);
    camera_view().v_166f80.ref() = r0;
    camera_view().v_166f90.ref() = r2;
    camera_angles(camera_view().f_166f60.ee_addr(), camera_view().v_166fb0.ref(), hero_view().pos.ref(), r0, r1, r2);
    camera_view().v_166fa0.copy_from(camera_view().v_166fc0);
}

// orig: L1:0x002cdeb8 (rac1 0x001ebea0) — start a transition from camera `old` (mode 1: fresh, 2: interrupted).
void camera_trans_begin(uint32_t old) {
    if (camera_view().transition_mode == 1) {
        const int32_t kind = camera_view().transition_kind;
        if (kind == 0) {
            camera_view().v_166f40.copy_from_ee(camera_at(old).position.ee_addr());
            mat_to_quat_at_v(camera_view().v_166f50.ref(), old);
        } else if (kind == 2) {
            camera_view().v_166fb0.copy_from_ee(camera_at(old).position.ee_addr());
            mat_to_quat_at_v(camera_view().v_166fc0.ref(), old);
            camera_trans_hero_angles();
        } else {
            Vec4 r0, r1, r2;
            hero_rows(r0, r1, r2);
            camera_angles(camera_view().f_166f60.ee_addr(), camera_at(old).position.ref(), camera_view().active_camera().position.ref(), r0, r1, r2);
            mat_to_quat_at_v(camera_view().v_166fa0.ref(), old);
            camera_view().v_166fc0.copy_from(camera_view().v_166fa0);
        }
    } else {
        const int32_t kind = camera_view().transition_kind;
        if (kind == 2) {
            camera_trans_end_from_start();
            camera_trans_hero_angles();
        } else if (kind == 1) {
            camera_trans_end_from_start();
            camera_view().v_166fa0.copy_from(camera_view().v_166fc0);
        } else if (kind == 0) {
            camera_trans_start_from_end();
        }
    }
    const uint32_t kind = camera_view().transition_kind;
    camera_view().transition_mode = 3;
    camera_view().transition_state = kind;
    if (kind == 0) {
        camera_view().f_166f0c = 0;
        camera_view().f_166f10 = camera_view().f_166f14;
        camera_view().v_166f30.copy_from(camera_view().v_166f40);
        camera_view().f_166f00 = 0;
        camera_view().f_166f04 = camera_view().f_166f08;
        camera_view().v_166f20.copy_from(camera_view().v_166f50);
        return;
    }
    const int32_t n = static_cast<int32_t>(camera_view().f_166f74) + 1;
    camera_view().f_166f74 = static_cast<uint32_t>(n);
    const int32_t frames = trans_frames(n);
    camera_view().f_166f6c = frames;
    camera_view().f_166f70 = fpu::div(1.0f, int_to_float(frames));
}

// orig: L1:0x002ce108 (rac1 0x001ec0f8) — one frame of the position / rotation blend (kind 0) over the transition's words at
// EE address t (+0x0 rotation parameter, +0xc position parameter): 1 once both reached 1.
int32_t camera_blend(uint32_t cam, uint32_t t) {
    using fpu::lwc1;
    using fpu::swc1;
    if (lwc1(t + 0xc) == 1.0f && lwc1(t) == 1.0f) return 1;
    const float k = cos_ease(0.0f, 1.0f, lwc1(t + 0xc));
    vec3_add(V(t + 0x30), hero_view().vec_140.ref(), V(t + 0x30));
    for (uint32_t o = 0; o < 0xc; o += 4) {
        const float a = lwc1(t + 0x30 + o);
        swc1(t + 0x40 + o, fpu::add(a, fpu::mul(fpu::sub(lwc1(cam + 0x30 + o), a), k)));
    }
    if (trans_moves_view()) camera_view().position.copy_from_ee(t + 0x40);
    Vec4 q;
    Mat4 m;
    mat_to_quat_at_v(q, cam);
    quat_nlerp(V(t + 0x50), V(t + 0x20), q, cos_ease(0.0f, 1.0f, lwc1(t)));
    quat_to_mat4(V(t + 0x50), m);
    if (trans_moves_view()) mat3_copy(M(camera_view().rows.r0.ee_addr()), m);
    float c = fpu::add(lwc1(t + 0xc), trans_rate(lwc1(t + 0x10)));
    swc1(t + 0xc, c);
    if (1.0f < c) swc1(t + 0xc, 1.0f);
    c = fpu::add(lwc1(t), trans_rate(lwc1(t + 4)));
    swc1(t, c);
    if (1.0f < c) swc1(t, 1.0f);
    return 0;
}

// orig: L1:0x002ce2b0 (rac1 0x001ec2d8) — one frame of the orbiting transition (kinds 1 / 2) over the words at EE address t:
// yaw, pitch and distance around the target ease toward the new camera's, the view rows turn with them. 1 when the frame
// count +0xc ran out.
int32_t camera_orbit(uint32_t cam, uint32_t t) {
    using fpu::lwc1;
    using fpu::swc1;
    using fpu::u2f;
    const int32_t n = I(t + 0xc);
    if (n <= 0) return 1;
    const float e = cos_ease(1.0f, static_cast<float>(I(t + 0x14)), fpu::mul(static_cast<float>(n), lwc1(t + 0x10)));
    const float k = fpu::div(1.0f, e);
    alignas(16) float ang[4];
    Vec4 centre, r0, r1, r2;
    if (camera_view().transition_state == 2) {
        centre = hero_view().pos.ref();
        r0 = V(t + 0x20);
        r2 = V(t + 0x30);
        vec3_cross_ba(r1, r0, r2);
        camera_angles_v(ang, camera_at(cam).position.ref(), centre, r0, r1, r2);
    } else {
        centre = camera_at(cam).position.ref();
        vec3_set_length(r0, V(hero_view().moby + 0xc0), 1.0f);
        vec3_set_length(r2, V(hero_view().moby + 0xe0), 1.0f);
        ang[0] = u2f(0x40490fdbu);
        ang[1] = 0.0f;
        ang[2] = 0.0f;
    }
    const float dyaw = angle_sub(ang[0], lwc1(t));
    swc1(t, angle_add(lwc1(t), fpu::mul(dyaw, k)));
    swc1(t + 4, angle_add(lwc1(t + 4), fpu::mul(angle_sub(ang[1], lwc1(t + 4)), k)));
    const float d = lwc1(t + 8);
    swc1(t + 8, fpu::add(d, fpu::mul(fpu::sub(ang[2], d), k)));
    Vec4 off, side;
    vec3_set_length(off, r0, lwc1(t + 8));
    vec_rotate_axis(off, off, r2, lwc1(t));
    vec3_cross_ba(side, off, r2);
    vec3_set_length(side, side, 1.0f);
    vec_rotate_axis(off, off, side, lwc1(t + 4));
    vec3_add(V(t + 0x50), centre, off);
    if (trans_moves_view()) camera_view().position.copy_from_ee(t + 0x50);
    // the current rotation's rows; how far the new camera's x row is turned about row 2
    Mat4 m;
    quat_to_mat3(V(t + 0x40), m);
    Vec4 proj, rest;
    vec3_scale(proj, m.r[2], vec3_dot(m.r[2], camera_at(cam).rows[0].ref()));
    vec3_sub(rest, camera_at(cam).rows[0].ref(), proj);
    const float dt = vec3_dot(m.r[0], rest);
    float yaw = fpu::sub(u2f(0x3fc90fdbu), asin_f(fpu::div(dt, vec3_length(rest))));
    const float sgn = (0.0f <= vec3_dot(rest, m.r[1])) ? 1.0f : -1.0f;
    yaw = fpu::mul(yaw, sgn);
    const bool far = u2f(kOrbitFarBits) < abs_f(dyaw);
    if (far && ((0.0f <= dyaw && sgn < 0.0f) || (dyaw < 0.0f && 0.0f <= sgn))) {
        if (yaw < 0.0f) yaw = fpu::add(yaw, u2f(kOrbitTurnBits));
        else yaw = fpu::sub(yaw, u2f(kOrbitTurnBits));
    }
    const float step = fpu::mul(yaw, k);
    Vec4 x, y, xr;
    if (abs_f(step) < u2f(0x3727c5acu)) {
        x = m.r[0];
        y = m.r[1];
    } else {
        Vec4 q;
        quat_axis_angle(q, m.r[2], step);
        quat_rotate(x, m.r[0], q);
        quat_rotate(y, m.r[1], q);
    }
    if (abs_f(yaw) < u2f(0x3727c5acu)) {
        xr = m.r[0];
    } else {
        Vec4 q2;
        quat_axis_angle(q2, m.r[2], yaw);
        quat_rotate(xr, m.r[0], q2);
    }
    float tilt = fpu::sub(u2f(0x3fc90fdbu), asin_f(vec3_dot(xr, camera_at(cam).rows[0].ref())));
    tilt = fpu::mul(tilt, (0.0f <= vec3_dot(xr, camera_at(cam).rows[2].ref())) ? 1.0f : -1.0f);
    vec_rotate_axis(x, x, y, fpu::mul(tilt, k));
    Vec4& v0 = camera_view().rows.r0.ref();
    Vec4& v1 = camera_view().rows.r1.ref();
    Vec4& v2 = camera_view().rows.r2.ref();
    vec3_set_length(v0, x, 1.0f);
    vec3_cross_ba(v1, v0, hero_view().up.ref());
    vec3_set_length(v1, v1, -1.0f);
    vec3_cross_ba(v2, v1, v0);
    mat_to_quat_at_v(V(t + 0x60), camera_view().rows.r0.ee_addr());
    mat_to_quat_at_v(V(t + 0x40), camera_view().rows.r0.ee_addr());
    timer_tick_i32(I(t + 0xc));
    return 0;
}

// orig: L1:0x002ce890 (rac1 0x001ec8b0) — run the transition (blend or orbit); when it ends the view takes the camera's rows
// and position and the transition mode returns to 0.
void camera_trans_step(uint32_t cam) {
    const int32_t done = camera_view().transition_state == 0 ? camera_blend(cam, camera_view().f_166f00.ee_addr())
                                                              : camera_orbit(cam, camera_view().f_166f60.ee_addr());
    if (done == 0) return;
    if (trans_moves_view()) {
        camera_view().rows.r0.copy_from_ee(cam);
        camera_view().rows.r1.copy_from_ee(camera_at(cam).rows[1].ee_addr());
        camera_view().rows.r2.copy_from_ee(camera_at(cam).rows[2].ee_addr());
        camera_view().position.copy_from_ee(camera_at(cam).position.ee_addr());
    }
    camera_view().transition_state = 0;
    camera_view().transition_mode = 0;
}

// orig: L1:0x002ceb68 (rac1 0x001eca70) — the hero followed: the up axis sprung toward his down axis, his move this frame
// split along and across it, his position (z sprung unless he is on a camera of type 0x50 outside state 0x11) and his last
// five yaws.
void camera_track() {
    alignas(16) Vec4 dir{};
    vec3_set_length(dir, hero_view().up.ref(), -1.0f);
    camera_view().v_166e50.copy_from(camera_view().facing);
    camera_view().facing.ref() = dir;
    if (vec3_dot(camera_view().axis.ref(), dir) < fpu::u2f(0xbf7ae148u)) {
        dir.x = fpu::add(dir.x, fpu::u2f(0x3e4ccccdu));
        dir.y = fpu::add(dir.y, fpu::u2f(0x3e4ccccdu));
        dir.z = fpu::add(dir.z, fpu::u2f(0x3e4ccccdu));
    }
    const float k = fpu::u2f(0x3c75c28fu), d = fpu::u2f(0x3e4ccccdu);
    camera_view().axis.x = camera_spring(camera_view().axis.x, dir.x, k, d, 0.0f, camera_view().v_166e60.x.ee_addr());
    camera_view().axis.y = camera_spring(camera_view().axis.y, dir.y, k, d, 0.0f, camera_view().v_166e60.y.ee_addr());
    camera_view().axis.z = camera_spring(camera_view().axis.z, dir.z, k, d, 0.0f, camera_view().v_166e60.z.ee_addr());
    vec3_set_length(camera_view().axis.ref(), camera_view().axis.ref(), 1.0f);
    vec3_sub(camera_view().v_166e80.ref(), hero_view().pos.ref(), camera_view().v_166e70.ref());
    camera_view().f_166eb0 = vec3_length(camera_view().v_166e80.ref());
    const float along = vec3_dot(camera_view().v_166e80.ref(), dir);
    camera_view().f_166eb8 = along;
    alignas(16) Vec4 a{};
    vec3_set_length(a, dir, along);
    camera_view().v_166ea0.ref() = a;
    vec3_sub(camera_view().v_166e90.ref(), camera_view().v_166e80.ref(), a);
    const float across = vec3_length(camera_view().v_166e90.ref());
    camera_view().f_166eb4 = across;
    vec3_scale(camera_view().v_166e90.ref(), camera_view().v_166e90.ref(), fpu::div(1.0f, across));
    camera_view().v_166e70.copy_from_ee(hero_view().pos.ee_addr());
    if (hero_view().word_2284 == 0x50 && hero_view().state != 0x11) {
        camera_view().hero_smoothed.x = hero_view().pos.x;
        camera_view().hero_smoothed.y = hero_view().pos.y;
    } else {
        const float x = hero_view().pos.x, y = hero_view().pos.y;
        camera_view().hero_smoothed.x = x;
        camera_view().hero_smoothed.y = y;
        camera_view().hero_smoothed.z = camera_spring(camera_view().hero_smoothed.z, hero_view().pos.z, fpu::u2f(0x3bf5c28fu),
                                                      fpu::u2f(0x3e333333u), 0.0f, camera_view().f_166e20.ee_addr());
        camera_view().hero_smoothed.w = hero_view().pos.z;
    }
    for (uint32_t i = 0; i < 4; ++i) camera_view().hero_headings[i].set_as<uint32_t>(camera_view().hero_headings[i + 1].as<uint32_t>());
    camera_view().hero_headings[4u] = hero_view().rot.z;
    track_hero_platform();
}

// orig: L1:0x002cf568 (rac1 0x001ed280) — the level's first camera (type 0) made active: the hero tracked, its type's init,
// the view put at it.
void camera_select_first() {
    const uint32_t old = camera_view().active;
    if (old != 0) {
        camera_at(old).active = 0;
        camera_view().active_camera().switch_state = 0;
        camera_view().active_camera().request = 0;
    }
    const uint32_t cam = moby_table_find_by_uid(0);
    camera_view().active = cam;
    camera_at(cam).active = 1;
    camera_view().active_camera().work = camera_view().work.ee_addr();
    select_first_camera_set(camera_view().active);
    camera_view().transition_mode = 0;
    camera_track();
    select_first_before_init();
    camera_type_init(camera_view().active);
    sub_001eb128();
    const uint32_t c = camera_view().active;
    camera_view().position.copy_from_ee(camera_at(c).position.ee_addr());
    camera_at(c).drawn_position[0u] = camera_view().position.x;
    camera_at(c).drawn_position[1u] = camera_view().position.y;
    camera_at(c).drawn_position[2u] = camera_view().position.z;
    camera_view().hero_smoothed.x = hero_view().pos.x;
    camera_view().hero_smoothed.z = hero_view().pos.z;
    camera_view().hero_smoothed.y = hero_view().pos.y;
    select_first_end();
}

// orig: L1:0x002cee60 (rac1 0x001ecdf0) — is the view under water: off for the fixed type 6 and the game's other modes;
// else a segment 0.75 above / below the view, down through at most six hits, until the first water hit: under water when
// the view is below its surface + 0.04
void camera_ground_check() {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type == 6 || rc::rd<int32_t>(image_row("camera").g.game_mode) != 0) {
        camera_view().underwater = 0;
        return;
    }
    EeFrame f(0x40);
    Vec4& a = V(f.at(0x0));
    Vec4& b = V(f.at(0x10));
    a = camera_view().position.ref();
    b = camera_view().position.ref();
    a.z = fpu::add(a.z, 0.75f);
    b.z = fpu::sub(b.z, 0.75f);
    for (int32_t i = 0; i < 6; ++i) {
        if (segment_collide_ee(f.at(0x0), f.at(0x10), 0x12) == 0) return;
        if (sub_001f35d8() == 0) {
            const float h = surface_height_at_hit();
            camera_view().underwater = camera_view().position.z < fpu::add(h, fpu::u2f(0x3d23d70au)) ? 1 : 0;
            return;
        }
        a = V(image_row("camera").g.coll_hit_point);
        a.z = fpu::sub(a.z, fpu::u2f(0x3c23d70au));
    }
}

// orig: L1:0x002cefb0 (rac1 0x001ecf40) — the collision masks the view uses this frame by the hero's state and surface: the swim / water mask
// (0x14 / 0x34) and the surface's (lava, quicksand, ...; f_166ed0 the last one kept)
void camera_masks() {
    const auto& g = image_row("camera").g;
    sw(g.camera_word_15ef5c, 0x14);
    if (static_cast<uint32_t>(hero_view().substate - 0x11) < 2u || hero_view().state == kMasksState) sw(g.camera_word_15ef5c, 0x34);
    if (hero_view().substate != 0x11 && hero_view().water_z < camera_view().position.z) sw(g.camera_word_15ef5c, 0x14);
    masks_level_box();
    const uint32_t m = lwu(g.camera_word_15ef5c);
    sw(g.camera_word_15ef60, m);
    sw(g.camera_word_15ef5c, m | 0x80);
    sw(g.camera_word_15ef58, 0xb4);
    uint32_t v, w;
    if (hero_view().byte_12e5 != 0) { v = 0x100; w = 0x1b4; }
    else if (hero_view().quicksand != 0) { v = 0xb00; w = 0xbb4; }
    else if (hero_view().lava != 0) { v = 0x300; w = 0x3b4; }
    else if (hero_view().byte_12ec != 0) { v = 0xd00; w = 0xdb4; }
    else {
        if (hero_view().byte_12e4 != 0) {
            camera_view().f_166ed0 = 0;
            sw(g.camera_word_15ef58, 0xb4);
        } else {
            sw(g.camera_word_15ef58, camera_view().f_166ed0 | 0xb4);
        }
        return;
    }
    camera_view().f_166ed0 = v;
    sw(g.camera_word_15ef58, w);
}

// orig: (helper) L1:0x00313998 — *a moved towards target by at most step (its |target - *a| after, unread here)
void approach(uint32_t a, float target, float step) {
    float d = fpu::sub(target, fpu::lwc1(a));
    if (step < d) d = step;
    else if (d < fpu::neg(step)) d = fpu::neg(step);
    fpu::swc1(a, fpu::add(fpu::lwc1(a), d));
}

// orig: L1:0x002cf1a0 (RAC2's own; rac1's camera_timer_tick 0x1ed060 counts one timer down there) — the black fade a step
// towards its target; held there for its frames, then the target goes back to 0; idle once both are at 0
void camera_fade_black() {
    const uint32_t fade = image_row("camera").g.fade_black;
    if (camera_view().fade_black_step == 0.0f) return;
    approach(fade, camera_view().fade_black_target, camera_view().fade_black_step);
    if (fpu::lwc1(fade) == camera_view().fade_black_target) {
        if (timer_tick_i32(I(camera_view().fade_black_hold.ee_addr())) == 1) camera_view().fade_black_target = 0.0f;
    }
    if (camera_view().fade_black_target <= 0.0f && fpu::lwc1(fade) <= 0.0f) camera_view().fade_black_step = 0.0f;
}

// orig: L1:0x002cf258 (RAC2's own) — the white fade: as the black one, back to 0 by its own step
void camera_fade_white() {
    const uint32_t fade = image_row("camera").g.fade_white;
    if (camera_view().fade_white_step == 0.0f) return;
    if (camera_view().fade_white_target == 0.0f) approach(fade, 0.0f, camera_view().fade_white_out_step);
    else approach(fade, camera_view().fade_white_target, camera_view().fade_white_step);
    if (fpu::lwc1(fade) == camera_view().fade_white_target) {
        if (timer_tick_i32(I(camera_view().fade_white_hold.ee_addr())) == 1) camera_view().fade_white_target.set_as<uint32_t>(0);
    }
    if (camera_view().fade_white_target <= 0.0f && fpu::lwc1(fade) <= 0.0f) camera_view().fade_white_step = 0.0f;
}

// orig: L1:0x002ce930 (rac1 0x001ec960) — one camera shake (amplitude +0, offset +4, frames left +8, of +0xc): a decaying
// cosine along the view's z row (axis 0) or x row (axis 1) added to the view's position; RAC2's axis 2 rolls the view
// (shake_roll)
void camera_shake(uint32_t s, int32_t axis) {
    const uint32_t cam = camera_view().active;
    if (cam != 0 && camera_at(cam).type == 6) {
        sw(s + 0xc, 0);
        sw(s + 8, 0);
        return;
    }
    const int32_t left = lw(s + 8);
    if (left == 0) {
        sw(s + 0xc, 0);
        return;
    }
    if (lw(s + 0xc) < left) sw(s + 0xc, static_cast<uint32_t>(left));
    timer_tick_i32(I(s + 8));
    const float f = fpu::div(int_to_float(lw(s + 8)), int_to_float(lw(s + 0xc)));
    if (axis == 2) {
        shake_roll(s, f);
        return;
    }
    if (axis != 0 && axis != 1) return;
    const float a = int_to_float(lw(s + 8));
    const float c = cos_vu(angle_wrap(fpu::add(a, a)));
    const float off = fpu::mul(fpu::mul(fpu::mul(fpu::lwc1(s), c), f), f);
    fpu::swc1(s + 4, off);
    alignas(16) Vec4 v;
    vec3_set_length(v, axis == 0 ? camera_view().rows.r2.ref() : camera_view().rows.r0.ref(), off);
    vec3_add(camera_view().position.ref(), camera_view().position.ref(), v);
}

// orig: L1:0x002d1028 (rac1 0x001ee6b8) — the fog of the fog region around pos (0x80 each; flag 2): the colour and the
// near / far values blended by the region's weight
void camera_fog(uint32_t pos) {
    const auto& g = image_row("camera").g;
    float t;
    int32_t idx;
    {
        EeFrame f(0x10);  // (the region's weight and index: the original's stack words, passed by address)
        if (ee_call(image_row("camera").f.fog_region_at, pos, f.at(0), f.at(4), 3) == 0) return;
        t = fpu::lwc1(f.at(0));
        idx = lw(f.at(4));
    }
    const uint32_t r = g.fog_regions + static_cast<uint32_t>(idx) * 0x80;
    if ((lw(r + 0x50) & 2) == 0) return;
    const int32_t a = float_to_int(fpu::mul(t, 255.0f));
    const int32_t b = 0xff - a;
    const float inv = fpu::sub(1.0f, t);
    const int32_t c1 = lw(r + 0x58), c0 = lw(r + 0x54);
    const auto mix = [&](uint32_t hi, uint32_t lo, float k) {
        return fpu::mul(fpu::add(fpu::mul(fpu::lwc1(r + hi), t), fpu::mul(fpu::lwc1(r + lo), inv)), k);
    };
    const float f2 = mix(0x78, 0x68, 255.0f), f5 = mix(0x70, 0x60, 255.0f);
    const float f6 = mix(0x6c, 0x5c, 1024.0f), f3 = mix(0x74, 0x64, 1024.0f);
    sb(g.fog_params + 2, static_cast<uint32_t>((((c1 >> 16) & 0xff) * a + ((c0 >> 16) & 0xff) * b) >> 8));
    sb(g.fog_params + 0, static_cast<uint32_t>(((c1 & 0xff) * a + (c0 & 0xff) * b) >> 8));
    sb(g.fog_params + 1, static_cast<uint32_t>((((c1 >> 8) & 0xff) * a + ((c0 >> 8) & 0xff) * b) >> 8));
    fpu::swc1(g.fog_params + 4, f6);
    fpu::swc1(g.fog_params + 8, f3);
    fpu::swc1(g.fog_params + 0xc, fpu::sub(255.0f, f5));
    fpu::swc1(g.fog_params + 0x10, fpu::sub(255.0f, f2));
}

// RAC2's camera_update where it is not rac1's (L1 0x2cf340 against rac1 0x1ed0a8):
// rac1's mode-5 test (0x15f5c4 == 5 and 0x1ca500: no update, the transition stopped) has no counterpart in RAC2
bool update_mode5_skip() { return false; }
// rac1's timer (camera_timer_tick) is RAC2's two fades
void update_timers() {
    camera_fade_black();
    camera_fade_white();
}
// rac1's 0x16c06c (the view kept as it is) has no counterpart: RAC2 always copies the camera's view
bool update_view_kept() { return false; }
// after the view's copy: RAC2's override (L1 0x2cbbe8 says when: the game's state, the hero's) puts the view at
// override_view (+0x10 its forward row), its up from the hero's +0x20, the rows crossed and normalised
void update_override() {
    if (ee_call(image_row("camera").f.camera_override_on, 0, 0, 0, 0) == 0) return;
    const uint32_t src = image_row("camera").g.camera_override_view;
    camera_view().position.copy_from_ee(src);
    camera_view().rows.r0.copy_from_ee(src + 0x10);
    vec3_cross_ba(camera_view().rows.r1.ref(), camera_view().rows.r0.ref(), hero_view().vec_20.ref());
    vec3_set_length(camera_view().rows.r1.ref(), camera_view().rows.r1.ref(), 1.0f);
    vec3_cross_ba(camera_view().rows.r2.ref(), camera_view().rows.r1.ref(), camera_view().rows.r0.ref());
    vec3_set_length(camera_view().rows.r2.ref(), camera_view().rows.r2.ref(), 1.0f);
}
// rac1 copies the rows to a matrix (mat3_copy_affine) and takes the angles; RAC2 takes them from the rows (L1 0x314e80,
// rac1's mat_to_euler_r, through the dispatch)
void update_angles() {
    ee_call(image_row("camera").f.mat_to_euler_r, camera_view().rows.r0.ee_addr(), camera_view().angles.ee_addr(), 0, 2);
}
// RAC2's third shake (the roll)
void update_shake_roll() { camera_shake(camera_view().shake_roll.ee_addr(), 2); }
// at the end: RAC2's L1 0x2ccf78 (its own, the block's +0x3d0 .. +0x3ea) through the dispatch, and +0x3c0 cleared
void update_end() {
    ee_call(image_row("camera").f.sub_002ccf78, 0, 0, 0, 0);
    rc::wr128(camera_view().v_3c0.ee_addr(), u128{});
}

// orig: L1:0x002cf340 (rac1 0x001ed0a8) — the camera update of a gameplay frame: the fades, the masks, the targets, the
// camera choice and its type update, the transition, the view rows and angles, the shakes, the ground check and the fog
void camera_update() {
    if (update_mode5_skip()) return;
    camera_view().frames = camera_view().frames.as<uint32_t>() + 1;
    update_timers();
    camera_masks();
    camera_track();
    camera_select();
    const uint32_t cam = camera_view().active;
    if (static_cast<uint32_t>(camera_view().transition_mode.as<uint16_t>() - 1) < 2u) camera_trans_begin(camera_view().previous);
    bool view = true;
    if (camera_view().transition_mode == 3) {
        camera_trans_step(cam);
    } else if (update_view_kept()) {
        view = false;
    } else {
        camera_view().position.copy_from_ee(camera_at(cam).position.ee_addr());
        camera_view().rows.r0.copy_from_ee(cam);
        camera_view().rows.r1.copy_from_ee(camera_at(cam).rows[1].ee_addr());
        camera_view().rows.r2.copy_from_ee(camera_at(cam).rows[2].ee_addr());
    }
    update_override();
    if (view && !update_view_kept()) update_angles();
    camera_shake(camera_view().shake.ee_addr(), 0);
    camera_shake(camera_view().f_166df0.ee_addr(), 1);
    update_shake_roll();
    camera_ground_check();
    camera_fog(camera_view().position.ee_addr());
    if (lbu(image_row("camera").g.camera_flag_15edb4) != 0)
        vec3_cross_ba(camera_view().rows.r1.ref(), camera_view().rows.r2.ref(), camera_view().rows.r0.ref());
    update_end();
}

// orig: L1:0x002cf650 (rac1 0x001ed358) — the level's cameras set up: the flags and the hero's tracking reset, each level
// camera's record filled from its entry, then the first camera selected.
void camera_init() {
    camera_view().frames = 0;
    init_word_15ef40();
    camera_view().underwater = 0;
    camera_view().callback_count = 0;
    for (uint32_t i = 0; i < 48; ++i) {
        camera_view().cameras[i].active = 0;
        camera_view().live[i] = 0;
    }
    init_after_records();
    camera_view().previous = 0;
    camera_view().transition_mode = 0;
    init_clear_3c0();
    vec3_set_length(camera_view().axis.ref(), V(hero_view().moby + 0xe0), 1.0f);
    camera_view().facing.copy_from(camera_view().axis);
    camera_view().v_166e50.copy_from(camera_view().axis);
    vec_clear(camera_view().v_166e60.ref());
    camera_view().v_166e70.copy_from_ee(hero_view().pos.ee_addr());
    const float z = hero_view().pos.z, g = hero_view().rot.z;
    camera_view().hero_headings[0u] = g;
    camera_view().f_166ed4 = 0;
    camera_view().fade_black_target.set_as<uint32_t>(0);
    camera_view().f_166ed0 = 0;
    init_platform_words(z);
    camera_view().hero_headings[4u] = g;
    camera_view().hero_headings[3u] = g;
    camera_view().hero_headings[2u] = g;
    camera_view().hero_headings[1u] = g;
    for (int32_t i = 0; i < lvd::camera_count(); ++i) {
        const uint32_t cam = camera_view().cameras[i].ee_addr();
        const uint32_t e = lvd::camera(i);
        const uint32_t data = lvd::camera_data_of(e);
        camera_at(cam).level_index = static_cast<int16_t>(i);
        sw(data + 4, cam);
        camera_at(cam).active = 0;
        camera_at(cam).f_89 = 0;
        camera_at(cam).f_8a = 0;
        camera_at(cam).f_82 = static_cast<int16_t>(0xffff);
        camera_at(cam).f_80 = static_cast<int16_t>(0xffff);
        camera_at(cam).switch_state = 0;
        camera_at(cam).request = 0;
        camera_at(cam).blend_speed = -1.0f;
        camera_at(cam).priority = lbu(data + 0x1c);
        camera_at(cam).trigger = lbu(data + 0x1f);
        const uint16_t type = lvd::camera_u16(e + 0xc);
        camera_view().live[i] = 1;
        camera_at(cam).type = static_cast<int16_t>(type);
        camera_at(cam).type_row = static_cast<int16_t>(camera_type_row(static_cast<int16_t>(type)));
    }
    camera_select_first();
    cam_trace_list();
    camera_view().transition_mode = 0;
    camera_view().rows.r3.x.set_as<uint32_t>(0);
    camera_view().follow_hook = 0;
    camera_view().rows.r3.w.set_as<uint32_t>(0);
    camera_view().rows.r3.y.set_as<uint32_t>(0);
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
void camera_marker_update_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_marker_update(c.r32(4));
}
void camera_trans_end_from_start_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_trans_end_from_start();
}
void camera_angles_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_angles(c.r32(4), V(c.r32(5)), V(c.r32(6)), V(c.r32(7)), V(c.r32(8)), V(c.r32(9)));
}
void camera_trans_hero_angles_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_trans_hero_angles();
}
void camera_trans_begin_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_trans_begin(c.r32(4));
}
void camera_blend_port(rc::Ctx& c) {
    CtxScope s(c);
    c.set32(2, camera_blend(c.r32(4), c.r32(5)));
}
void camera_orbit_port(rc::Ctx& c) {
    CtxScope s(c);
    c.set32(2, camera_orbit(c.r32(4), c.r32(5)));
}
void camera_trans_step_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_trans_step(c.r32(4));
}
void camera_accept_port(rc::Ctx& c) {
    CtxScope s(c);
    c.set32(2, camera_accept(c.r32(4), c.r32(5)));
}
void camera_select_port(rc::Ctx& c) {
    CtxScope s(c);
    c.set32(2, camera_select());
}
void camera_switch_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_switch(c.r32(4));
}
void camera_track_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_track();
}
void camera_fade_black_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_fade_black();
}
void camera_fade_white_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_fade_white();
}
void camera_update_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_update();
}
void camera_fog_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_fog(c.r32(4));
}
void camera_shake_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_shake(c.r32(4), c.s32(5));
}
void camera_ground_check_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_ground_check();
}
void camera_masks_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_masks();
}
void camera_init_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_init();
}
void camera_select_first_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_select_first();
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
    register_copies([](const ImageTable& t) { return t.f.camera_marker_update; }, camera_marker_update_port, "camera_marker_update", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_trans_end_from_start; }, camera_trans_end_from_start_port, "camera_trans_end_from_start",
                    Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_angles; }, camera_angles_port, "camera_angles", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_trans_hero_angles; }, camera_trans_hero_angles_port, "camera_trans_hero_angles", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_trans_begin; }, camera_trans_begin_port, "camera_trans_begin", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_blend; }, camera_blend_port, "camera_blend", Ret::Int);
    register_copies([](const ImageTable& t) { return t.f.camera_orbit; }, camera_orbit_port, "camera_orbit", Ret::Int);
    register_copies([](const ImageTable& t) { return t.f.camera_trans_step; }, camera_trans_step_port, "camera_trans_step", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_accept; }, camera_accept_port, "camera_accept", Ret::Int);
    register_copies([](const ImageTable& t) { return t.f.camera_select; }, camera_select_port, "camera_select", Ret::Int);
    register_copies([](const ImageTable& t) { return t.f.camera_switch; }, camera_switch_port, "camera_switch", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_track; }, camera_track_port, "camera_track", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_fade_black; }, camera_fade_black_port, "camera_fade_black", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_fade_white; }, camera_fade_white_port, "camera_fade_white", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_update; }, camera_update_port, "camera_update", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_fog; }, camera_fog_port, "camera_fog", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_shake; }, camera_shake_port, "camera_shake", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_ground_check; }, camera_ground_check_port, "camera_ground_check", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_masks; }, camera_masks_port, "camera_masks", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_init; }, camera_init_port, "camera_init", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_select_first; }, camera_select_first_port, "camera_select_first", Ret::None);
    register_copies([](const ImageTable& t) { return t.f.camera_type_row; }, camera_type_row_port, "camera_type_row", Ret::Int);  // (not the front end's)
}

}  // namespace rac2::game
