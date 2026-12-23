// Ported overlay code: the camera types 2 / 3 / 4 of the type table (ids 5 / 6 / 7), their init / update functions and the helpers
// under them (rac1-native's src/game/ovl/camera_types.cpp at dad0add0, camera_angle_spring and cubic_interp from its
// camera_follow.cpp; docs/native.md stage C). As camera.cpp: rac1's bodies, what RAC2 does otherwise in the hooks below.
//
// Type 2 (id 5), the scripted camera: the mode +0x88 picks the motion: 1 snaps to the target position w+0x80 / angles
// w+0x90, 2 cosine-eases there over the timer w+0xe0 (length w+0xe4), 3 swings round the hero (yaw / pitch / distance w+0xfc..
// eased toward those of the target, the centre w+0x110 toward the hero), anything else follows the target with springs.
// Type 3 (id 6), the orbit: yaw / pitch / distance / two offsets at cam+0x50.. sprung toward w+0x14.. about the centre
// w+0xb0 (sprung toward w+0x80 unless w+0x9c); RAC2's can ride a moby instead (step_ride).
// Type 4 (id 7), a swing or a ride: behind the hero along a sprung yaw w+0xb8, the distances w+0xa0 / w+0xb0 eased.
#include "game/ovl/camera_types.h"
#include "game/camera/cameras.h"
#include "game/hero/hero.h"
#include "game/image_table.h"
#include "game/math/vecmath.h"
#include "game/ovl/camera_port.h"
#include "game/ovl/ovl.h"
#include "game/ovl/ovl_common.h"
#include "game/ports.h"

namespace rac2::game {

using namespace camport;

namespace {
// --- RAC2's hooks: what the bodies call where RAC2 is not rac1 ---------------------------------------------------------
const ImageTable& row() { return image_row("camera"); }

// orig: (helper) rac1's sub_001ed630 (the yaw / pitch / distance of a - b; L1 0x2cf938) through the dispatch
void sub_001ed630(uint32_t out, uint32_t a, uint32_t b) { ee_call(row().f.sub_001ed630, out, a, b, 3); }
// orig: (helper) rac1's float_to_int (L1 0x2e45b8) through the dispatch
int32_t float_to_int(float v) { return static_cast<int32_t>(ee_call_f(row().f.float_to_int, v)); }
// orig: (helper) rac1's sphere_collide (L1 0x2d4ce0) through the dispatch: the sphere at EE address pos, the hero's moby left out
int32_t sphere_collide(uint32_t pos, float radius, uint32_t mask, uint32_t skip) {
    t_ctx->fpr[12] = radius;
    return static_cast<int32_t>(ee_call(row().f.sphere_collide_v, pos, mask, skip, 3));
}
// orig: (helper) rac1's euler_to_mat4_vu (L1 0x2e3cd8: VU0's micro 0x1a3, update_vu0.cpp's port) through the dispatch
void euler_to_mat4_vu(uint32_t d, uint32_t angles) { ee_call(row().f.euler_matrix, d, angles, 0, 2); }

// orig: (helper) rac1's approach_f (L1 0x313998, RAC2's `approach`) through the dispatch: the float at EE address p
void approach_f(uint32_t p, float target, float step) {
    t_ctx->fpr[13] = step;
    t_ctx->fpr[12] = target;
    ee_call(row().f.approach, p);
}
// orig: (helper) rac1's atan2_f (L1 0x2e3b10) through the dispatch
float atan2_f(float a, float b) {
    t_ctx->fpr[13] = b;
    ee_call_f(row().f.vu0_atan2, a);
    return t_ctx->fpr[0];
}
// orig: L1:0x002e3110 (a counter of frames, a halfword, taken down: cam7_track's only call of it that matters here)
void timer_tick_i16(uint32_t p) {
    const int32_t v = lh(p);
    if (v != 0) sh(p, static_cast<uint32_t>((v < 1 ? 1 : v) - 1));
}
// the hero's states of cam7, one below rac1's (0x2c, 0x2d; 0x25; 0x24 .. 0x26): RAC2's table of states lost one before them
constexpr int32_t kStateSwing = 0x2b, kStateRide = 0x24, kStateRideFirst = 0x23;
// cam7's constants: rac1's one or two units in the last place off; its distances' steps are constants (8 / 60, 4 / 60 a
// frame; rac1's take the frame step), its counts of frames too (rac1's frame_scale_i)
constexpr uint32_t kRide88 = 0x3e567751u, kRide98 = 0x3ae4c38au, kRide9c = 0xbb8efa36u;
constexpr uint32_t kRideFar = 0x4069999au, kStep8 = 0x3e088889u, kStep4 = 0x3d888889u;
constexpr uint32_t kMobyClass = 0xaa, kMobyYaw = 0xf8;  // (a moby's class and yaw: rac1's +0xa6, +0x48)
// the ride camera's place at the end of cam7_track: RAC2 counts w+0x1e down and puts the view at `at` whatever the count says
// (rac1 casts a segment there and pulls the view in by the collision)
void track_place(uint32_t cam, uint32_t w, const Vec4& at) {
    timer_tick_i16(camera_ride_work_at(w).f_1e.ee_addr());
    camera_at(cam).position.ref() = at;
}

// the swing's other way round (cam5_step): both turns over 20 degrees; rac1's 0x3eb2b8c2 is 0x3eb2b8c4 here (L1 0x42ac40)
constexpr uint32_t kSwingCrossBits = 0x3eb2b8c4u;
// RAC2's cam6_reset also clears the moby the camera rides (w+0xf4)
void reset_ride(uint32_t w) { camera_orbit_work_at(w).ride = 0; }
// RAC2's cam6_step (L1 0x42b2a0): with the game's word 0x1a9030 set and a moby in w+0xf4 the camera rides it: its position
// plus its rows 2 and 0 by two lengths, its rows, tilted about its row 1 by an angle in degrees. True: the frame is done.
bool step_ride(uint32_t cam, uint32_t w) {
    const auto& g = row().g;
    if (lw(g.camera_ride_on) == 0) return false;
    const uint32_t m = camera_orbit_work_at(w).ride;
    if (m == 0) return false;
    Vec4 t;
    vec3_scale(t, V(m + 0xe0), lwc1(g.camera_ride_up));
    vec3_add(camera_at(cam).position.ref(), V(m + 0x10), t);
    vec3_scale(t, V(m + 0xc0), lwc1(g.camera_ride_ahead));
    vec3_add(camera_at(cam).position.ref(), camera_at(cam).position.ref(), t);
    camera_at(cam).rows[0].copy_from_ee(m + 0xc0);
    camera_at(cam).rows[1].copy_from_ee(m + 0xd0);
    camera_at(cam).rows[2].copy_from_ee(m + 0xe0);
    Vec4 q;
    quat_axis_angle(q, camera_at(cam).rows[1].ref(), fpu::mul(lwc1(g.camera_ride_tilt), fpu::u2f(0x3c8efa36u)));
    quat_rotate(camera_at(cam).rows[0].ref(), camera_at(cam).rows[0].ref(), q);
    quat_rotate(camera_at(cam).rows[2].ref(), camera_at(cam).rows[2].ref(), q);
    return true;
}

// orig: (helper) repeated in cam5_init, cam5_step, cam6_place, cam6_step — the rows from the Euler angles at cam+0x40
// (built on the stack, rows 0..2 copied)
void rows_from_angles(uint32_t cam) {
    EeFrame f(0x40);
    euler_to_mat4_vu(f.at(0), camera_at(cam).v_40.ee_addr());
    mat3_copy(M(cam), M(f.at(0)));
}
// orig: (helper) repeated in cam6_place, cam6_step — the angles +0x40 from the orbit angles +0x50: pitch + pitch offset,
// pi + yaw + roll offset (RAC2's step leaves their w as it is; its place clears it, as rac1's both)
void orbit_angles(uint32_t cam) {
    camera_at(cam).v_40.y = angle_add(camera_at(cam).f_54, camera_at(cam).f_5c);
    const float f = angle_add(fpu::u2f(0x40490fdbu), camera_at(cam).f_50);
    camera_at(cam).v_40.z = f;
    camera_at(cam).v_40.z = angle_add(f, camera_at(cam).f_60);
}
}  // namespace

// --- the bodies: rac1's ------------------------------------------------------------------------------------------------
// The five words of a spring block cleared.
// orig: L1:0x002cd110 (rac1 0x001eb0b0)
void cam_springs_clear(uint32_t p) {
    sw(p + 0x10, 0);
    sw(p, 0);
    sw(p + 4, 0);
    sw(p + 8, 0);
    sw(p + 0xc, 0);
}

// d = s with its first angle turned by `yaw` (the four floats after it copied).
// orig: L1:0x002cd128 (rac1 0x001eb0c8)
void cam_angles_copy_turned(uint32_t d, uint32_t s, float yaw) {
    swc1(d, angle_add(lwc1(s), yaw));
    swc1(d + 4, lwc1(s + 4));
    swc1(d + 8, lwc1(s + 8));
    swc1(d + 0xc, lwc1(s + 0xc));
    swc1(d + 0x10, lwc1(s + 0x10));
}

// camera_spring for an angle: the shortest way round, the result wrapped.
// orig: L1:0x002cd388 (rac1 0x001eb328)
float camera_angle_spring(float cur, float target, float k, float d, float max, uint32_t vel) {
    const float diff = angle_sub(target, cur);
    float v = lwc1(vel);
    v = fpu::add(v, fpu::sub(fpu::mul(k, diff), fpu::mul(d, v)));
    swc1(vel, v);
    if (max != 0.0f) {
        if (max < v) swc1(vel, max);
        else if (v < -max) swc1(vel, -max);
    }
    if (abs_f(diff) < lwc1(vel)) {
        swc1(vel, abs_f(diff));
    } else {
        const float n = -abs_f(diff);
        if (lwc1(vel) < n) swc1(vel, -abs_f(diff));
    }
    return angle_add(cur, lwc1(vel));
}

// out = base + the point at {yaw, pitch, distance} (ang +0 / +4 / +8); out.w = 0.
// orig: L1:0x002cf888 (rac1 0x001ed580)
void camera_polar_point(uint32_t out, uint32_t ang, uint32_t base) {
    float c = cos_vu(lwc1(ang + 4));
    float o = cos_vu(lwc1(ang));
    swc1(out, fpu::mul(fpu::mul(lwc1(ang + 8), c), o));
    c = cos_vu(lwc1(ang + 4));
    o = sin_vu(lwc1(ang));
    swc1(out + 4, fpu::mul(fpu::mul(lwc1(ang + 8), c), o));
    const float s = sin_vu(lwc1(ang + 4));
    sw(out + 0xc, 0);
    swc1(out + 8, fpu::mul(lwc1(ang + 8), s));
    vec3_add(V(out), V(out), V(base));
}

// The view moved from the active camera's drawn position (+0x64) to `pos` in steps under 0.9 radius, each step pushed out
// of the collision (up to six tries, the active camera's +0x89 set when it was); then the view's position. With the active
// camera's +0x8a set, `pos` is taken as it is (and +0x8a cleared).
// orig: L1:0x002cf9b0 (rac1 0x001ed6a8)
void camera_collide_sweep(uint32_t pos, float radius) {
    const uint32_t a = camera_view().active;
    const Vec4 start = {camera_at(a).drawn_position[0u], camera_at(a).drawn_position[1u], camera_at(a).drawn_position[2u], 0.0f};
    if (camera_at(a).f_8a != 0) {
        camera_view().position.copy_from_ee(pos);
        camera_at(a).f_8a = 0;
        return;
    }
    Vec4 step;
    vec3_sub(step, V(pos), start);
    const float len = vec3_length(step);
    const int32_t n = float_to_int(fpu::div(len, fpu::mul(radius, fpu::u2f(0x3f666666u)))) + 1;
    vec3_div(step, step, int_to_float(n));
    V(pos) = start;
    for (int32_t i = 0; i < n; ++i) {
        vec3_add(V(pos), V(pos), step);
        for (int32_t k = 0; k < 6; ++k) {
            if (sphere_collide(pos, radius, lwu(row().g.camera_word_15ef5c), hero_view().moby) == 0) break;
            fpu::lq_sq(pos, row().g.coll_hit_pushed);
            const uint32_t c = camera_view().active;
            if (camera_at(c).f_89 == 0) camera_at(c).f_89 = 1;
        }
    }
    camera_view().position.copy_from_ee(pos);
}

// x, y, z cleared (w kept).
// orig: L1:0x002e3428 (rac1 0x001ff250)
void vec3_clear_xyz(uint32_t p) {
    sw(p, 0);
    sw(p + 4, 0);
    sw(p + 8, 0);
}

// A cubic through p1..p2 (Catmull-Rom style weights) at t.
// orig: L1:0x003107b0 (rac1 0x00257e20)
float cubic_interp(float p0, float p1, float p2, float p3, float t) {
    float a = fpu::sub(p0, p1);
    float b = fpu::sub(p3, p2);
    const float t2 = fpu::mul(t, t);
    const float c = fpu::mul(fpu::sub(p2, p0), t);
    b = fpu::sub(b, a);
    a = fpu::sub(a, b);
    return fpu::add(fpu::add(fpu::add(fpu::mul(b, fpu::mul(t2, t)), fpu::mul(a, t2)), c), p1);
}

// The angle from a toward b (the short way) at t (0..1) on a cosine ease.
// orig: L1:0x003109a0 (rac1 0x00257ef0)
float angle_cos_ease(float a, float b, float t) {
    const float d = angle_sub(b, a);
    const float c = cos_vu(fpu::mul(t, fpu::u2f(0x40490fdbu)));
    return angle_add(a, fpu::mul(fpu::mul(d, 0.5f), fpu::sub(1.0f, c)));
}

// out = a + (b - a) at t (0..1) on a cosine ease (a at 0, b at 1, whole quadwords).
// orig: L1:0x00310a20 (rac1 0x00257f70)
void vec3_cos_ease(uint32_t out, uint32_t a, uint32_t b, float t) {
    if (t == 0.0f) {
        fpu::lq_sq(out, a);
        return;
    }
    if (t == 1.0f) {
        fpu::lq_sq(out, b);
        return;
    }
    const float c = cos_vu(fpu::mul(t, fpu::u2f(0x40490fdbu)));
    const float s = fpu::mul(fpu::sub(1.0f, c), 0.5f);
    Vec4 d;
    vec3_sub(d, V(b), V(a));
    vec3_scale(d, d, s);
    vec3_add(V(out), V(a), d);
}

// The three angles from a toward b (each the short way) at t on a cosine ease.
// orig: L1:0x00310b00 (rac1 0x00258050)
void angles_cos_ease(uint32_t out, uint32_t a, uint32_t b, float t) {
    const float c = cos_vu(fpu::mul(t, fpu::u2f(0x40490fdbu)));
    const float s = fpu::mul(fpu::sub(1.0f, c), 0.5f);
    for (uint32_t o = 0; o < 0xc; o += 4) {
        const float d = angle_sub(lwc1(b + o), lwc1(a + o));
        swc1(out + o, angle_add(lwc1(a + o), fpu::mul(d, s)));
    }
}

// ---- type 2 (id 5) ------------------------------------------------------------------------

// The springs: position k 0.3 / damping 0.3 / max 1 (+0x10.., on +0x1c), angles 0.05 / 0.3 / 1 (+0x50.., on +0x5c), their
// speeds cleared; the rows from the angles.
// orig: L1:0x0042aa30 (rac1 0x002ead60)
void cam5_init(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    const CameraScriptedWorkView s = camera_scripted_work_at(w);
    s.f_c0 = 4;
    s.angles_k = fpu::u2f(0x3d4ccccdu);
    s.angles_damping = fpu::u2f(0x3e99999au);
    s.angles_max = 1.0f;
    s.angles_on = 1;
    vec_clear(s.angles_speed.ref());
    s.position_damping = fpu::u2f(0x3e99999au);
    s.position_max = 1.0f;
    s.position_on = 1;
    s.position_k = fpu::u2f(0x3e99999au);
    vec_clear(s.position_speed.ref());
    rows_from_angles(cam);
    camera_at(cam).request = 0;
}

// orig: L1:0x0042aaf0 (rac1 0x002eae20)
void cam5_step(uint32_t cam) {
    const CameraView<0> c = camera_at(cam);
    const uint32_t w = c.work;
    const CameraScriptedWorkView s = camera_scripted_work_at(w);
    const uint32_t mode = c.f_88;
    auto snap = [&] {
        c.position.copy_from(s.target_position);
        c.v_40.copy_from(s.target_angles);
    };
    auto fraction = [&] {  // the ease's time so far, 0 .. 1
        const float n = int_to_float(s.timer_length);
        return fpu::div(int_to_float(s.timer_length - s.timer), n);
    };
    if (mode == 1) {
        snap();
    } else if (mode == 2) {
        timer_tick_i32(I(s.timer.ee_addr()));
        const float f = fraction();
        vec3_cos_ease(c.position.ee_addr(), c.position.ee_addr(), s.target_position.ee_addr(), f);
        angles_cos_ease(c.v_40.ee_addr(), c.v_40.ee_addr(), s.target_angles.ee_addr(), f);
    } else if (mode == 3) {
        if (timer_tick_i32(I(s.timer.ee_addr())) != 0) {
            snap();
        } else {
            const float f = fraction();
            sub_001ed630(s.f_e8.ee_addr(), s.target_position.ee_addr(), hero_view().pos.ee_addr());
            const float dyaw = angle_sub(s.f_e8, s.swing[0u]);
            const float vyaw = angle_sub(s.target_angles.z, camera_view().angles.z);
            const float lim = fpu::u2f(kSwingCrossBits);
            bool cross = false;  // the swing the other way round (both turns over 20 degrees, opposite)
            if (lim < dyaw && vyaw < -lim) cross = true;
            else if (dyaw < -lim && lim < vyaw) cross = true;
            if (cross) {
                float d = fpu::sub(s.f_e8, s.swing[0u]);
                if (d < 0.0f) {
                    if (0.0f < vyaw) d = -d;
                } else if (0.0f < d) {
                    if (vyaw < 0.0f) d = -d;
                }
                const float r = cos_ease(0.0f, d, f);
                s.swing[0u] = fpu::add(s.swing[0u], r);
            } else {
                s.swing[0u] = angle_cos_ease(s.swing[0u], s.f_e8, f);
            }
            const float e = cubic_interp(s.f_124, 0.0f, 1.0f, s.f_128, f);
            const float d0 = s.swing[2u];
            s.swing[2u] = fpu::add(d0, fpu::mul(fpu::sub(s.f_f0, d0), e));
            s.swing[1u] = angle_cos_ease(s.swing[1u], s.f_ec, f);
            vec3_cos_ease(s.swing_centre.ee_addr(), s.swing_centre.ee_addr(), hero_view().pos.ee_addr(), f);
            camera_polar_point(c.position.ee_addr(), s.swing[0u].ee_addr(), s.swing_centre.ee_addr());
            angles_cos_ease(c.v_40.ee_addr(), c.v_40.ee_addr(), s.target_angles.ee_addr(), f);
        }
    } else {
        if (s.position_on == 1) {
            c.position.x = camera_spring(c.position.x, s.target_position.x, s.position_k, s.position_damping, s.position_max, s.position_speed.x.ee_addr());
            c.position.y = camera_spring(c.position.y, s.target_position.y, s.position_k, s.position_damping, s.position_max, s.position_speed.y.ee_addr());
            c.position.z = camera_spring(c.position.z, s.target_position.z, s.position_k, s.position_damping, s.position_max, s.position_speed.z.ee_addr());
        }
        if (s.angles_on == 1) {
            c.v_40.x = camera_angle_spring(c.v_40.x, s.target_angles.x, s.angles_k, s.angles_damping, s.angles_max, s.angles_speed.x.ee_addr());
            c.v_40.y = camera_angle_spring(c.v_40.y, s.target_angles.y, s.angles_k, s.angles_damping, s.angles_max, s.angles_speed.y.ee_addr());
            c.v_40.z = camera_angle_spring(c.v_40.z, s.target_angles.z, s.angles_k, s.angles_damping, s.angles_max, s.angles_speed.z.ee_addr());
        }
    }
    rows_from_angles(cam);
}

// The step, then (with w+0x120 set) the view pushed out of the collision (radius 0.5).
// orig: L1:0x0042aee8 (rac1 0x002eb218)
void cam5_update(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    cam5_step(cam);
    if (camera_scripted_work_at(w).collide != 0) {
        camera_at(cam).f_89 = 0;
        camera_collide_sweep(camera_at(cam).position.ee_addr(), 0.5f);
    }
}

// ---- type 3 (id 6) ------------------------------------------------------------------------

// The position from the orbit angles about the centre w+0xb0 (the yaw turned by w+0xc8 first), then the angles and the rows.
// orig: L1:0x0042af48 (rac1 0x002eb278)
void cam6_place(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    camera_polar_point(camera_at(cam).position.ee_addr(), camera_at(cam).f_50.ee_addr(), camera_orbit_work_at(w).centre.ee_addr());
    const float yaw = angle_add(camera_at(cam).f_50, camera_orbit_work_at(w).hero_row.z);
    camera_at(cam).v_40.x.set_as<uint32_t>(0);
    camera_at(cam).f_50 = yaw;
    orbit_angles(cam);
    camera_at(cam).v_40.w.set_as<uint32_t>(0);
    rows_from_angles(cam);
}

// The orbit's spring constants, the speeds cleared, the view placed.
// orig: L1:0x0042b080 (rac1 0x002eb3b0)
void cam6_reset(uint32_t cam) {
    const float k4 = fpu::u2f(0x3d23d70au), k7 = fpu::u2f(0x3d8f5c29u), k3 = fpu::u2f(0x3e99999au), k99 = fpu::u2f(0x3f7d70a4u);
    const uint32_t w = camera_at(cam).work;
    const CameraOrbitWorkView o = camera_orbit_work_at(w);
    o.f_f0 = 0;
    reset_ride(w);
    o.centre_snap = 0;
    o.f_a8.set_as<uint32_t>(0);
    o.f_ac.set_as<uint32_t>(0);
    o.f_a4 = k3;
    o.f_48 = k99;
    o.f_4c = k4;
    o.f_34 = 1.0f;
    o.f_38 = k7;
    o.f_a0 = k3;
    o.f_3c = k4;
    o.f_40 = k4;
    o.f_44 = k4;
    o.f_28 = k7;
    o.f_2c = 1.0f;
    o.f_30 = k7;
    cam_springs_clear(o.f_50.ee_addr());
    cam_springs_clear(w);
    vec3_clear_xyz(o.f_90.ee_addr());
    cam6_place(cam);
    camera_at(cam).request = 0;
}

// The orbit angles sprung toward w+0x14.. (the yaw turned by w+0xc8), the centre toward w+0x80 (or put there with w+0x9c),
// the position and rows from them.
// orig: L1:0x0042b158 (rac1 0x002eb480)
void cam6_step(uint32_t cam) {
    const CameraView<0> c = camera_at(cam);
    const uint32_t w = c.work;
    const CameraOrbitWorkView o = camera_orbit_work_at(w);
    const float yaw = angle_add(o.hero_row.z, o.targets[0u]);
    c.f_50 = camera_angle_spring(c.f_50, yaw, o.f_28, o.f_3c, o.f_50, w);
    c.f_54 = camera_angle_spring(c.f_54, o.targets[1u], o.f_2c, o.f_40, o.f_54, o.f_04.ee_addr());
    c.f_58 = camera_spring(c.f_58, o.targets[2u], o.f_30, o.f_44, o.f_58, o.f_08.ee_addr());
    c.f_5c = camera_angle_spring(c.f_5c, o.targets[3u], o.f_34, o.f_48, o.f_5c, o.f_0c.ee_addr());
    c.f_60 = camera_angle_spring(c.f_60, o.targets[4u], o.f_38, o.f_4c, o.f_60, o.f_10.ee_addr());
    if (o.centre_snap == 0) {
        o.centre.x = camera_spring(o.centre.x, o.centre_target.x, o.f_a0, o.f_a4, o.f_a8, o.f_90.ee_addr());
        o.centre.y = camera_spring(o.centre.y, o.centre_target.y, o.f_a0, o.f_a4, o.f_a8, o.f_94.ee_addr());
        o.centre.z = camera_spring(o.centre.z, o.centre_target.z, o.f_a0, o.f_a4, o.f_a8, o.f_98.ee_addr());
    } else {
        o.centre.copy_from(o.centre_target);
    }
    if (step_ride(cam, w)) return;
    camera_polar_point(c.position.ee_addr(), c.f_50.ee_addr(), o.centre.ee_addr());
    c.v_40.x = o.f_ac;
    orbit_angles(cam);
    rows_from_angles(cam);
}

// The centre 2 above the hero (w+0xc0: the hero's +0x10 row), the target there, the orbit targets cleared but the distance
// 4.64, the orbit angles from them, then the reset.
// orig: L1:0x0042b8b8 (rac1 0x002ebb00)
void cam6_init(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    const CameraOrbitWorkView o = camera_orbit_work_at(w);
    o.centre.copy_from_ee(hero_view().pos.ee_addr());
    o.centre.z = fpu::add(o.centre.z, 2.0f);
    o.hero_row.copy_from_ee(hero_view().rot.ee_addr());
    o.centre_target.copy_from(o.centre);
    cam_springs_clear(o.targets[0u].ee_addr());
    o.targets[2u] = fpu::u2f(0x40947ae1u);
    cam_angles_copy_turned(camera_at(cam).f_50.ee_addr(), o.targets[0u].ee_addr(), 0.0f);
    cam6_reset(cam);
}

// ---- type 4 (id 7) ------------------------------------------------------------------------

// The constants, the distances at their rest, the view the previous camera's, the yaw w+0xb8 the swing's or from the view to
// the moby ridden, the transition's kind 2.
// orig: L1:0x0042b990 (rac1 0x002ebbd8)
void cam7_init(uint32_t cam) {
    const CameraView<0> c = camera_at(cam);
    const uint32_t w = c.work;
    const CameraRideWorkView r = camera_ride_work_at(w);
    r.aim_height = 1.5f;
    r.f_88 = fpu::u2f(kRide88);
    r.f_98 = fpu::u2f(kRide98);
    r.f_9c = fpu::u2f(kRide9c);
    r.f_80 = 0;
    r.f_84 = static_cast<uint32_t>(hero_view().moby);
    r.f_a0 = fpu::u2f(0x40947ae1u);
    r.f_b4 = fpu::u2f(0x3d4ccccdu);
    r.f_a4 = 0.5f;
    r.f_b0 = 2.0f;
    r.f_10 = fpu::u2f(0x3c23d70au);
    r.f_14 = fpu::u2f(0x3e99999au);
    r.f_1e = static_cast<int16_t>(0x78);
    r.f_18 = 0;
    r.f_1c = static_cast<int16_t>(0);
    vec_clear(r.v_00.ref());
    r.f_34 = fpu::u2f(0x3ca3d70au);
    r.f_38 = fpu::u2f(0x3e4ccccdu);
    r.f_3c = 0;
    r.ramp.set_as<uint32_t>(0);
    r.f_bc = 0;
    const CameraView<0> prev = camera_at(camera_view().previous);
    c.position.copy_from_ee(prev.position.ee_addr());
    c.rows[0].copy_from_ee(prev.rows[0].ee_addr());
    c.rows[1].copy_from_ee(prev.rows[1].ee_addr());
    c.rows[2].copy_from_ee(prev.rows[2].ee_addr());
    c.v_40.copy_from_ee(cam);
    c.request = static_cast<int16_t>(0);
    uint32_t moby;
    if (static_cast<uint32_t>(hero_view().state - kStateSwing) < 2u) {
        r.v_70.x = cos_vu(hero_view().float_9ac);
        r.v_70.y = sin_vu(hero_view().float_9ac);
        r.v_70.z.set_as<uint32_t>(0);
        r.yaw = static_cast<float>(hero_view().float_9ac);
        moby = hero_view().riding_moby_2;
    } else {
        vec3_sub(r.v_70.ref(), V(hero_view().riding_moby + 0x10), c.position.ref());
        r.v_70.z.set_as<uint32_t>(0);
        r.v_70.w.set_as<uint32_t>(0);
        vec3_set_length(r.v_70.ref(), r.v_70.ref(), 1.0f);
        r.yaw = atan2_f(r.v_70.x, r.v_70.y);
        moby = hero_view().riding_moby;
    }
    r.ridden_moby = moby;
    camera_view().transition_mode = static_cast<int16_t>(1);
    camera_view().transition_kind = static_cast<uint8_t>(2);
    camera_view().f_166f74 = 0x3cu;
}

// The distances eased, the yaw w+0xb8 sprung, the view put behind the hero along it.
// orig: L1:0x0042bbf0 (rac1 0x002ebe70)
void cam7_track(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    const CameraRideWorkView r = camera_ride_work_at(w);
    const uint32_t ride = hero_view().riding_moby_2;
    float far, h;
    if (ride != 0 && hero_view().state == kStateSwing) {
        float f = fpu::sub(lwc1(ride + 0x18), hero_view().pos.z);
        const float top = hero_view().swing_rope_rest;
        if (top < f) f = top;
        else if (f < 0.0f) f = 0.0f;
        f = fpu::div(f, hero_view().swing_rope_rest);
        far = fpu::add(f, fpu::u2f(kRideFar));
        h = fpu::add(f, f);
    } else {
        far = fpu::u2f(0x40947ae1u);
        h = 2.0f;
    }
    approach_f(camera_ride_work_at(camera_view().active_camera().work).f_a0.ee_addr(), far, fpu::u2f(kStep8));
    approach_f(camera_ride_work_at(camera_view().active_camera().work).f_b0.ee_addr(), h, fpu::u2f(kStep4));
    approach_f(camera_ride_work_at(camera_view().active_camera().work).aim_height.ee_addr(), fpu::sub(h, 0.5f), fpu::u2f(kStep8));
    const int32_t st = hero_view().state;
    bool spring = true;
    float target = 0.0f;
    const float k = fpu::u2f(0x3aa3d70au);
    // the yaw target: behind the hero (+0x98), the angle of the moby w+0x84 (when w+0x80 is 1), or the nearest moby of class
    // 0x323 / 0x2f6 in front, from the list of the ridden moby's group
    auto own = [&] { target = r.f_80 == 1 ? lwc1(r.f_84 + kMobyYaw) : static_cast<float>(hero_view().rot.z); };
    if (st == kStateSwing) {
        const int32_t level = lw(row().g.level_id);
        bool list = false;
        if (level == 0xe || level == 7 || level == 9) {
            const uint32_t m = hero_view().riding_moby_2;
            list = m == 0 || lbu(m + 0x21) != 0xff;
        }
        if (!list) {
            target = hero_view().rot.z;
        } else {
            const uint32_t own_moby = hero_view().riding_moby_2;
            uint32_t best = 0;
            float bd = fpu::u2f(0x447a0000u);
            uint32_t e = lwu(row().g.moby_group_lists + 4 * lbu(own_moby + 0x21));
            if (e != 0) {
                int32_t v;
                do {
                    const uint32_t m = lwu(row().g.moby_list) + ((lhu(e) & 0x7fffu) << 8);
                    if (m != own_moby && (lh(m + kMobyClass) == 0x323 || lh(m + kMobyClass) == 0x2f6)) {
                        Vec4 d, n;
                        vec3_sub(d, V(m + 0x10), V(own_moby + 0x10));
                        vec3_set_length(n, d, 1.0f);
                        const Vec4 f = {cos_vu(hero_view().rot.z), sin_vu(hero_view().rot.z), 0.0f, 0.0f};
                        const float dot = vec3_dot(n, f);
                        if (0.0f < dot) {
                            const float l = fpu::sub(vec3_length(d), fpu::mul(dot, 10.0f));
                            if (l < bd) {
                                best = m;
                                bd = l;
                            }
                        }
                    }
                    v = lh(e);
                    e += 2;
                } while (v >= 0);
            }
            if (best != 0) {
                Vec4 d;
                vec3_sub(d, V(best + 0x10), V(own_moby + 0x10));
                target = atan2_f(d.x, d.y);
            } else {
                own();
            }
        }
    } else if (st == kStateRide) {
        own();
    } else {
        spring = false;
    }
    if (spring) r.yaw = camera_angle_spring(r.yaw, target, k, fpu::u2f(0x3e333333u), 0.0f, r.f_bc.ee_addr());
    r.v_70.x = cos_vu(r.yaw);
    r.v_70.y = sin_vu(r.yaw);
    r.v_70.z.set_as<uint32_t>(0);
    r.v_70.w = static_cast<float>(r.v_70.z);
    Vec4 at;
    vec3_set_length(at, r.v_70.ref(), fpu::neg(r.f_a0));
    at.z = fpu::add(at.z, r.f_b0);
    vec3_add(at, at, hero_view().pos.ref());
    track_place(cam, w, at);
}

// The view turned toward the hero (w+0x8c above him): the pitch it is off by, sprung (or in hero state 0x24 taken in a ramp
// w+0x30 up to 1); the rows rebuilt with the up axis followed.
// orig: L1:0x0042c0e8 (rac1 0x002ec4a8)
void cam7_aim(uint32_t cam) {
    const CameraView<0> c = camera_at(cam);
    const CameraRideWorkView r = camera_ride_work_at(c.work);
    Vec4 at = hero_view().pos.ref();
    at.z = fpu::add(at.z, r.aim_height);
    Vec4 dir;
    vec3_sub(dir, at, c.position.ref());
    vec3_set_length(dir, dir, 1.0f);
    const float off = fpu::sub(fpu::u2f(0x3fc90fdbu), asin_f(vec3_dot(dir, c.rows[0].ref())));
    float turn;
    if (hero_view().state == kStateRide) {
        const float ramp = fpu::add(r.ramp, fpu::u2f(0x3c8b4396u));
        r.ramp = ramp;
        if (1.0f < ramp) r.ramp = 1.0f;
        turn = fpu::mul(off, r.ramp);
    } else {
        turn = camera_angle_spring(0.0f, off, fpu::u2f(0x3ca3d70au), fpu::u2f(0x3e333333u), 0.0f, r.ramp.ee_addr());
    }
    Vec4 axis;
    vec3_cross_ba(axis, dir, c.v_40.ref());
    vec_rotate_axis(c.rows[0].ref(), c.v_40.ref(), axis, turn);
    vec3_set_length(c.v_40.ref(), c.rows[0].ref(), 1.0f);
    c.rows[0].copy_from_ee(c.v_40.ee_addr());
    vec3_cross_ba(c.rows[1].ref(), c.rows[0].ref(), camera_view().axis.ref());
    vec3_set_length(c.rows[1].ref(), c.rows[1].ref(), 1.0f);
    vec3_cross_ba(c.rows[2].ref(), c.rows[1].ref(), c.rows[0].ref());
}

// orig: L1:0x0042c2b8 (rac1 0x002ec678)
void cam7_step(uint32_t cam) {
    cam7_track(cam);
    cam7_aim(cam);
}

// When the hero's moby (+0xad4 in state 0x2b, +0xaa4 in 0x23 .. 0x25) is not the one w+0xc0 was set up for: the previous
// camera takes this view, the camera starts again (the blend's frames 45). Then the step and the view pushed out of the
// collision.
// orig: L1:0x0042c308 (rac1 0x002ec6c0)
void cam7_update(uint32_t cam) {
    const CameraView<0> c = camera_at(cam);
    const int32_t st = hero_view().state;
    bool check = true;
    uint32_t moby = 0;
    if (st == kStateSwing) moby = hero_view().riding_moby_2;
    else if (static_cast<uint32_t>(st - kStateRideFirst) < 3u) moby = hero_view().riding_moby;
    else check = false;
    if (check && camera_ride_work_at(c.work).ridden_moby != moby) {
        const CameraView<0> prev = camera_at(camera_view().previous);
        prev.position.copy_from_ee(c.position.ee_addr());
        prev.rows[0].copy_from_ee(c.rows[0].ee_addr());
        prev.rows[1].copy_from_ee(c.rows[1].ee_addr());
        prev.rows[2].copy_from_ee(c.rows[2].ee_addr());
        cam7_init(cam);
        camera_view().f_166f74 = 0x2du;
    }
    cam7_step(cam);
    camera_collide_sweep(c.position.ee_addr(), 0.5f);
    camera_ride_work_at(c.work).f_80 = 0;
}

// Leaving (unless the hero still asks for this camera's type, or is in state 6): blend back (+0x7e = 3).
// orig: L1:0x0042c3f0 (rac1 0x002ec7b0)
void cam7_exit(uint32_t cam) {
    const CameraView<0> c = camera_at(cam);
    if (hero_view().word_2284 == c.type) return;
    if (hero_view().state == 6) return;
    c.switch_state = static_cast<uint8_t>(0);
    c.request = static_cast<int16_t>(3);
}

// --- the ports ---------------------------------------------------------------------------------------------------------
namespace {
template <void (*F)(uint32_t)>
void cam_port(rc::Ctx& c) {
    CtxScope s(c);
    F(c.r32(4));
}
void cam_angles_copy_turned_port(rc::Ctx& c) {
    CtxScope s(c);
    cam_angles_copy_turned(c.r32(4), c.r32(5), c.fpr[12]);
}
void camera_angle_spring_port(rc::Ctx& c) {
    CtxScope s(c);
    c.fpr[0] = camera_angle_spring(c.fpr[12], c.fpr[13], c.fpr[14], c.fpr[15], c.fpr[16], c.r32(4));
}
void camera_polar_point_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_polar_point(c.r32(4), c.r32(5), c.r32(6));
}
void camera_collide_sweep_port(rc::Ctx& c) {
    CtxScope s(c);
    camera_collide_sweep(c.r32(4), c.fpr[12]);
}
void cubic_interp_port(rc::Ctx& c) {
    CtxScope s(c);
    c.fpr[0] = cubic_interp(c.fpr[12], c.fpr[13], c.fpr[14], c.fpr[15], c.fpr[16]);
}
void angle_cos_ease_port(rc::Ctx& c) {
    CtxScope s(c);
    c.fpr[0] = angle_cos_ease(c.fpr[12], c.fpr[13], c.fpr[14]);
}
void vec3_cos_ease_port(rc::Ctx& c) {
    CtxScope s(c);
    vec3_cos_ease(c.r32(4), c.r32(5), c.r32(6), c.fpr[12]);
}
void angles_cos_ease_port(rc::Ctx& c) {
    CtxScope s(c);
    angles_cos_ease(c.r32(4), c.r32(5), c.r32(6), c.fpr[12]);
}
}  // namespace

void camera_types_register() {
    using rc::Ret;
#define PORT(name, fn, ret) register_copies([](const ImageTable& t) { return t.f.name; }, fn, #name, ret)
    PORT(cam_angles_copy_turned, cam_angles_copy_turned_port, Ret::None);
    PORT(camera_angle_spring, camera_angle_spring_port, Ret::Float);
    PORT(camera_polar_point, camera_polar_point_port, Ret::None);
    PORT(camera_collide_sweep, camera_collide_sweep_port, Ret::None);
    PORT(cubic_interp, cubic_interp_port, Ret::Float);
    PORT(angle_cos_ease, angle_cos_ease_port, Ret::Float);
    PORT(vec3_cos_ease, vec3_cos_ease_port, Ret::None);
    PORT(angles_cos_ease, angles_cos_ease_port, Ret::None);
    PORT(cam5_init, cam_port<cam5_init>, Ret::None);
    PORT(cam5_step, cam_port<cam5_step>, Ret::None);
    PORT(cam5_update, cam_port<cam5_update>, Ret::None);
    PORT(cam6_place, cam_port<cam6_place>, Ret::None);
    PORT(cam6_reset, cam_port<cam6_reset>, Ret::None);
    PORT(cam6_step, cam_port<cam6_step>, Ret::None);
    PORT(cam6_init, cam_port<cam6_init>, Ret::None);
    PORT(cam7_init, cam_port<cam7_init>, Ret::None);
    PORT(cam7_track, cam_port<cam7_track>, Ret::None);
    PORT(cam7_aim, cam_port<cam7_aim>, Ret::None);
    PORT(cam7_update, cam_port<cam7_update>, Ret::None);
    PORT(cam7_exit, cam_port<cam7_exit>, Ret::None);
#undef PORT
}

}  // namespace rac2::game
