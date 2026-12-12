#ifndef RAC2_GAME_MATH_VECMATH_H
#define RAC2_GAME_MATH_VECMATH_H

// The games' vector / matrix / scalar library (rac1-native's src/game/math/vecmath.h at dad0add0, its names and signatures):
// the same code in R&C 1, 2 and 3 (tools/xmatch: rac1 0x1fef10.., RAC2 L1 0x2e30e0.., in every level's overlay and the front
// end), and a few of rac1's overlay helpers of the same kind (rac1's ovl_24_25.cpp: the quaternions, the axis rotation).
// Host functions on host references, called by the hand ports directly (not ports of the copies: those stay the generated
// code's, or math/vu0_helpers.cpp's).
//
// Each gives the original's bits: its operations in its order, as the EE's FPU or VU0 does them (math/ps2_arith.h), on the
// game's thread (rounding toward zero). Self-contained (the standard library and the runtime's Vec4 only): a candidate to
// lift into the shared engine unchanged (docs/native.md). Only what the ports use so far is here; the rest of rac1's file
// comes as ports need it.

#include <runtime/kernel/vu0.h>  // Vec4: the runtime's 16-byte 4-float vector (rac1's is the same)

#include <cstdint>

namespace rac2::game {

struct alignas(16) Mat4 {
    Vec4 r[4];
};

// --- scalars
float sqrt_f(float v);                 // orig: L1:0x002e33a8 (rac1 0x001ff1e0): VU0's VSQRT, 0 + Q
float abs_f(float v);                  // orig: L1:0x002e33e0 (rac1 0x001ff218)
float asin_f(float v);                 // orig: L1:0x002e3a78 (rac1 0x001ff818)
float int_to_float(int32_t v);         // orig: L1:0x002e45a8 (rac1 0x00200240)
float angle_add(float a, float b);     // orig: L1:0x002e4460 (rac1 0x002000e8): a + b wrapped into [-pi, pi)
float angle_wrap(float a);             // orig: L1:0x002e44f0 (rac1 0x00200178, a loop there): RAC2's by its floor, into [-pi, pi)
float angle_sub(float a, float b);     // orig: L1:0x002e44a8 (rac1 0x00200130): a - b wrapped
float cos_ease(float a, float b, float t);  // orig: L1:0x00310908 (rac1 0x00257e58, an overlay helper there)
int32_t timer_tick_i32(int32_t& t);    // orig: L1:0x002e30e0 (rac1 0x001fef68): 1 if 0, else max(t, 1) - 1 stored, 0 / 2

// --- vectors (x, y, z; w the first operand's unless said)
void vec3_add(Vec4& d, const Vec4& a, const Vec4& b);     // orig: L1:0x002e3470 (rac1 0x001ff278)
void vec3_sub(Vec4& d, const Vec4& a, const Vec4& b);     // orig: L1:0x002e34a0 (rac1 0x001ff2a8)
void vec_clear(Vec4& d);                                  // orig: L1:0x002e3438 (rac1 0x001ff260)
void vec3_scale(Vec4& d, const Vec4& a, float s);         // orig: L1:0x002e34e0 (rac1 0x001ff300)
void vec3_div(Vec4& d, const Vec4& a, float s);           // orig: L1:0x002e3540 (rac1 0x001ff378): a * (1 / s)
float vec3_dot(const Vec4& a, const Vec4& b);             // orig: L1:0x002e3560 (rac1 0x001ff398)
void vec3_cross_ba(Vec4& d, const Vec4& a, const Vec4& b);  // orig: L1:0x002e3588 (rac1 0x001ff3c0): b x a, w 0 (see the body)
float vec3_length(const Vec4& a);                         // orig: L1:0x002e35a0 (rac1 0x001ff3d8)
void vec3_set_length(Vec4& d, const Vec4& a, float len);  // orig: L1:0x002e3738 (rac1 0x001ff500)

// --- matrices and quaternions
void mat3_copy_affine(Mat4& d, const Mat4& s);                // orig: L1:0x002e3f20 (rac1 0x001ffcb8: row 3 = 0, 0, 0, 1)
void mat3_copy(Mat4& d, const Mat4& s);                       // orig: L1:0x002e3f40 (rac1 0x001ffcd8)
void quat_mul(Vec4& d, const Vec4& a, const Vec4& b);         // orig: L1:0x002e4098 (rac1 0x001ffe68)
void quat_nlerp(Vec4& d, const Vec4& a, const Vec4& b, float t);  // orig: L1:0x002e40d8 (rac1 0x001ffea8)
void quat_to_mat3(const Vec4& q, Mat4& m);                    // orig: L1:0x002e4220 (rac1 0x001fffe8)
void quat_to_mat4(const Vec4& q, Mat4& m);
void mat3_mul(Mat4& d, const Mat4& a, const Mat4& b);         // orig: L1:0x002e4000 (rac1 0x001ffd88): d's rows a's rows by b's
void quat_from_axis_sin(Vec4& q, const Vec4& axis, float s);  // orig: L1:0x003167d8: xyz the axis at length s, w sqrt(1 - s^2)                    // orig: L1:0x002e4298 (rac1 0x00200060)

// --- trigonometry (VU0 micro programs 0x190 / 0x192)
float cos_vu(float a);  // orig: L1:0x002e3a48 (rac1 0x001ff7e8)
float sin_vu(float a);  // orig: L1:0x002e3a60 (rac1 0x001ff800)

// --- rac1's overlay helpers of the same kind (rac1's ovl_24_25.cpp)
void mat_to_quat(Vec4& q, const Mat4& m);                                     // orig: L1:0x00314a28 (rac1 0x0025cef0)
void quat_axis_angle(Vec4& q, const Vec4& axis, float angle);                 // orig: L1:0x00314d18 (rac1 0x0025d1d0)
void quat_rotate(Vec4& d, const Vec4& v, const Vec4& q);                      // orig: L1:0x00316748 (rac1 0x0025fb78)
void vec_rotate_axis(Vec4& d, const Vec4& v, const Vec4& axis, float angle);  // orig: L1:0x00316820 (rac1 0x0025fc08)

}  // namespace rac2::game

#endif
