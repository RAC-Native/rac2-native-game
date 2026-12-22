#ifndef RAC2_GAME_MATH_VECMATH_H
#define RAC2_GAME_MATH_VECMATH_H

// The games' vector / matrix / scalar library: the engine's rac::math (engine/docs/shared-math.md), the same code in R&C 1, 2 and 3
// (tools/xmatch: rac1 0x1fef10.., RAC2 L1 0x2e30e0.., in every level's overlay and the front end), and rac1's and RAC2's overlay
// helpers of the same kind (the quaternions, the axis rotation). Host functions on host references, called by the hand ports
// directly (not ports of the copies: those stay the generated code's, or math/vu0_helpers.cpp's).
//
// Each gives the original's bits, on the game's thread (the EE's rounding): the engine's are checked against RAC2's disc
// (engine tests/math) and against this file's own bodies before it (2026-12-22: a million calls each, the same bits but for
// operands with exponent 255, which the PS2 has not). Here RAC2's names on RAC2's Vec4 (runtime/kernel/vu0.h: the same layout).

#include <runtime/kernel/vu0.h>  // Vec4: the runtime's 16-byte 4-float vector

#include <rac/math/motion.h>
#include <rac/math/trig.h>

#include <cstdint>

namespace rac2::game {

struct alignas(16) Mat4 {
    Vec4 r[4];
};

namespace vm {
namespace m = ::RAC_PS2_NS::math;
static_assert(sizeof(Vec4) == sizeof(m::Vec4) && alignof(Vec4) == alignof(m::Vec4));
static_assert(sizeof(Mat4) == sizeof(m::Mat4) && alignof(Mat4) == alignof(m::Mat4));
using Trig = m::Trig<m::Programs::First>;  // (RAC1's and RAC2's VU0 programs)
using Motion = m::Motion<2>;
inline m::Vec4& e(Vec4& v) { return reinterpret_cast<m::Vec4&>(v); }
inline const m::Vec4& e(const Vec4& v) { return reinterpret_cast<const m::Vec4&>(v); }
inline m::Mat4& e(Mat4& v) { return reinterpret_cast<m::Mat4&>(v); }
inline const m::Mat4& e(const Mat4& v) { return reinterpret_cast<const m::Mat4&>(v); }
}  // namespace vm

// --- scalars
inline float sqrt_f(float v) { return vm::m::sqrt_f(v); }                    // orig: L1:0x002e33a8: VU0's VSQRT, 0 + Q
inline float abs_f(float v) { return vm::m::fpu::abs(v); }                   // orig: L1:0x002e33e0
inline float asin_f(float v) { return vm::m::asin_f(v); }                    // orig: L1:0x002e3a78
inline float int_to_float(int32_t v) { return vm::m::fpu::from_int(v); }    // orig: L1:0x002e45a8
inline float angle_add(float a, float b) { return vm::m::angle_add(a, b); }  // orig: L1:0x002e4460: a + b wrapped into [-pi, pi)
inline float angle_wrap(float a) { return vm::m::angle_wrap(a); }            // orig: L1:0x002e44f0: by its floor, into [-pi, pi)
inline float angle_sub(float a, float b) { return vm::m::angle_sub(a, b); }  // orig: L1:0x002e44a8: a - b wrapped
inline float cos_ease(float a, float b, float t) { return vm::Motion::cos_ease(a, b, t); }  // orig: L1:0x00310908
inline int32_t timer_tick_i32(int32_t& t) { return vm::m::timer_tick(t); }  // orig: L1:0x002e30e0: 1 if 0, else max(t, 1) - 1 stored, 0 / 2

// --- vectors (x, y, z; w the first operand's unless said)
inline void vec3_add(Vec4& d, const Vec4& a, const Vec4& b) { vm::m::vec3_add(vm::e(d), vm::e(a), vm::e(b)); }  // orig: L1:0x002e3470
inline void vec3_sub(Vec4& d, const Vec4& a, const Vec4& b) { vm::m::vec3_sub(vm::e(d), vm::e(a), vm::e(b)); }  // orig: L1:0x002e34a0
inline void vec_clear(Vec4& d) { vm::m::vec_clear(vm::e(d)); }                                                    // orig: L1:0x002e3438
inline void vec3_scale(Vec4& d, const Vec4& a, float s) { vm::m::vec3_scale(vm::e(d), vm::e(a), s); }             // orig: L1:0x002e34e0
inline void vec3_div(Vec4& d, const Vec4& a, float s) { vm::m::vec3_div(vm::e(d), vm::e(a), s); }                 // orig: L1:0x002e3540: a * (1 / s)
inline float vec3_dot(const Vec4& a, const Vec4& b) { return vm::m::vec3_dot(vm::e(a), vm::e(b)); }              // orig: L1:0x002e3560
// orig: L1:0x002e3588: b x a, w 0 (the original's register keeps what it held: no caller reads it)
inline void vec3_cross_ba(Vec4& d, const Vec4& a, const Vec4& b) { vm::m::vec3_cross_ba(vm::e(d), vm::e(a), vm::e(b)); }
inline float vec3_length(const Vec4& a) { return vm::m::vec3_length(vm::e(a)); }                                  // orig: L1:0x002e35a0
inline void vec3_set_length(Vec4& d, const Vec4& a, float len) { vm::m::vec3_set_length(vm::e(d), vm::e(a), len); }  // orig: L1:0x002e3738

// --- matrices and quaternions
inline void mat3_copy_affine(Mat4& d, const Mat4& s) { vm::m::mat3_copy_affine(vm::e(d), vm::e(s)); }  // orig: L1:0x002e3f20 (row 3 = 0, 0, 0, 1)
inline void mat3_copy(Mat4& d, const Mat4& s) { vm::m::mat3_copy(vm::e(d), vm::e(s)); }                // orig: L1:0x002e3f40
inline void quat_mul(Vec4& d, const Vec4& a, const Vec4& b) { vm::m::quat_mul(vm::e(d), vm::e(a), vm::e(b)); }  // orig: L1:0x002e4098
inline void quat_nlerp(Vec4& d, const Vec4& a, const Vec4& b, float t) { vm::m::quat_nlerp(vm::e(d), vm::e(a), vm::e(b), t); }  // orig: L1:0x002e40d8
inline void quat_to_mat3(const Vec4& q, Mat4& m) { vm::Trig::quat_to_mat3(vm::e(m), vm::e(q)); }  // orig: L1:0x002e4220
inline void quat_to_mat4(const Vec4& q, Mat4& m) { vm::Trig::quat_to_mat4(vm::e(m), vm::e(q)); }  // orig: L1:0x002e4298
inline void mat3_mul(Mat4& d, const Mat4& a, const Mat4& b) { vm::m::mat3_mul(vm::e(d), vm::e(a), vm::e(b)); }  // orig: L1:0x002e4000: d's rows a's rows by b's
// orig: L1:0x003167d8: xyz the axis at length s, w sqrt(1 - s^2)
inline void quat_from_axis_sin(Vec4& q, const Vec4& axis, float s) { vm::m::quat_from_axis_sin(vm::e(q), vm::e(axis), s); }

// --- trigonometry (VU0 micro programs 0x190 / 0x192)
inline float cos_vu(float a) { return vm::Trig::cos_vu(a); }  // orig: L1:0x002e3a48
inline float sin_vu(float a) { return vm::Trig::sin_vu(a); }  // orig: L1:0x002e3a60

// --- rac1's and RAC2's overlay helpers of the same kind (rac1's ovl_24_25.cpp)
inline void mat_to_quat(Vec4& q, const Mat4& m) { vm::m::mat_to_quat(vm::e(q), vm::e(m)); }  // orig: L1:0x00314a28
inline void quat_axis_angle(Vec4& q, const Vec4& axis, float angle) { vm::Trig::quat_axis_angle(vm::e(q), vm::e(axis), angle); }  // orig: L1:0x00314d18
inline void quat_rotate(Vec4& d, const Vec4& v, const Vec4& q) { vm::m::quat_rotate_product(vm::e(d), vm::e(v), vm::e(q)); }      // orig: L1:0x00316748
inline void vec_rotate_axis(Vec4& d, const Vec4& v, const Vec4& axis, float angle) {  // orig: L1:0x00316820
    vm::Trig::vec_rotate_axis(vm::e(d), vm::e(v), vm::e(axis), angle);
}

}  // namespace rac2::game

#endif
