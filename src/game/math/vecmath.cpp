// The games' vector math library: see vecmath.h. Each body's comment gives the original's sequence, then the port (rac1's
// bodies, with the PS2's rounding and clamping of each step made explicit: math/ps2_arith.h).

#include "game/math/vecmath.h"

#include "game/math/ps2_arith.h"

#include <bit>
#include <cmath>
#include <cstdint>

namespace rac2::game {

namespace {

constexpr float f32(uint32_t bits) { return std::bit_cast<float>(bits); }
constexpr float HALF_PI = f32(0x3fc90fdb);
constexpr float PI = f32(0x40490fdb);

// asin_f's polynomial (the overlay's data at gp-0x2930 in RAC2, rac1's 0x160760): the same four words in all 28 of RAC2's
// images (tools/recomp/image_table.py's asin_coeffs, read from each)
constexpr float ASIN_C0 = f32(0x3fc90da4), ASIN_C1 = f32(0xbe593484), ASIN_C2 = f32(0x3d981627), ASIN_C3 = f32(0xbc996e30);

}  // namespace

// --- scalars

// mfc1 / qmtc2 ; vsqrt Q, vf1x ; vaddq.x vf1, vf0, Q
float sqrt_f(float v) { return ps2::vout(0.0f + ps2::vsqrt(v)); }

// abs.s
float abs_f(float v) { return std::bit_cast<float>(std::bit_cast<uint32_t>(v) & 0x7fffffffu); }

// sign * (pi/2 - sqrt(1 - |x|) * (c0 + |x| c1 + x^2 c2 + |x|^3 c3)): the FPU's sub / mul / adda / madda / madd, the root by
// VU0 (vsqrt, vaddq)
float asin_f(float v) {
    float sign = 1.0f;
    if (v < 0.0f) {
        v = abs_f(v);
        sign = -1.0f;
    }
    const float one_minus = ps2::sub(1.0f, v);
    const float x2 = ps2::mul(v, v);
    const float q = ps2::vsqrt(one_minus);
    const float x3 = ps2::mul(v, x2);
    float acc = ps2::adda(ASIN_C0, 0.0f);
    acc = ps2::madd(acc, v, ASIN_C1);
    acc = ps2::madd(acc, x2, ASIN_C2);
    const float poly = ps2::madd(acc, x3, ASIN_C3);
    const float root = ps2::vout(0.0f + q);
    return ps2::mul(sign, ps2::sub(HALF_PI, ps2::mul(poly, root)));
}

// cvt.s.w
float int_to_float(int32_t v) { return static_cast<float>(v); }

// mul.s 1/(2 pi) ; add.s 0.5 ; cvt.w.s (truncated, saturated) less 1 below 0 (the sign bit's sra) ; cvt.s.w ;
// (f - n - 0.5) * 2 pi
float angle_wrap(float a) {
    const float f = ps2::add(ps2::mul(a, std::bit_cast<float>(0x3e22f983u)), 0.5f);
    int32_t w;
    if (f >= 2147483648.0f) w = INT32_MAX;
    else if (f <= -2147483648.0f) w = INT32_MIN;
    else w = static_cast<int32_t>(f);
    const int32_t n = static_cast<int32_t>(static_cast<uint32_t>(w) + (std::bit_cast<uint32_t>(f) >> 31 ? 0xffffffffu : 0u));
    return ps2::mul(ps2::sub(ps2::sub(f, static_cast<float>(n)), 0.5f), std::bit_cast<float>(0x40c90fdbu));
}

// add.s ; not (s < pi): two sub.s pi ; else s < -pi (compared before): two add.s pi
float angle_add(float a, float b) {
    float s = ps2::add(a, b);
    if (!(s < PI)) s = ps2::sub(ps2::sub(s, PI), PI);
    else if (s < -PI) s = ps2::add(ps2::add(s, PI), PI);
    return s;
}
// sub.s, the same wrap
float angle_sub(float a, float b) {
    float s = ps2::sub(a, b);
    if (!(s < PI)) s = ps2::sub(ps2::sub(s, PI), PI);
    else if (s < -PI) s = ps2::add(ps2::add(s, PI), PI);
    return s;
}

// t 0: a ; t 1: b ; else a + (b - a) * ((1 - cos_vu(t pi)) * 0.5), the FPU's sub / mul / add
float cos_ease(float a, float b, float t) {
    if (t == 0.0f) return a;
    if (t == 1.0f) return b;
    const float c = cos_vu(ps2::mul(t, PI));
    const float k = ps2::mul(ps2::sub(1.0f, c), 0.5f);
    return ps2::add(a, ps2::mul(ps2::sub(b, a), k));
}

// lw ; 0: 1 (nothing stored) ; pmaxw with 1, minus 1, stored ; > 0: 0, else 2
int32_t timer_tick_i32(int32_t& t) {
    if (t == 0) return 1;
    const int32_t v = (t > 1 ? t : 1) - 1;
    t = v;
    return v > 0 ? 0 : 2;
}

// --- vectors

// vadd.xyz / vsub.xyz (w a's: the register `a` was loaded into)
void vec3_add(Vec4& d, const Vec4& a, const Vec4& b) { d = Vec4{ps2::vadd(a.x, b.x), ps2::vadd(a.y, b.y), ps2::vadd(a.z, b.z), a.w}; }
void vec3_sub(Vec4& d, const Vec4& a, const Vec4& b) { d = Vec4{ps2::vsub(a.x, b.x), ps2::vsub(a.y, b.y), ps2::vsub(a.z, b.z), a.w}; }
// vmulx.xyz vf1, vf1, vf2 (w a's)
void vec_clear(Vec4& d) { d = Vec4{0.0f, 0.0f, 0.0f, 0.0f}; }
void vec3_scale(Vec4& d, const Vec4& a, float s) { d = Vec4{ps2::vmul(a.x, s), ps2::vmul(a.y, s), ps2::vmul(a.z, s), a.w}; }
// vdiv Q, vf0w, s ; vmulq.xyz
void vec3_div(Vec4& d, const Vec4& a, float s) {
    const float q = ps2::vdiv(1.0f, s);
    d = Vec4{ps2::vmul(a.x, q), ps2::vmul(a.y, q), ps2::vmul(a.z, q), a.w};
}

namespace {
// vmul.xyz ; vadday.x ACC = x + y ; vmaddz.x = ACC + 1 * z (the 1 from vaddw.xyz vf0, vf0)
inline float dot3(const Vec4& a, const Vec4& b) {
    const float x = ps2::vmul(a.x, b.x), y = ps2::vmul(a.y, b.y), z = ps2::vmul(a.z, b.z);
    return ps2::vmadd(ps2::vadd(x, y), 1.0f, z);
}
}  // namespace

float vec3_dot(const Vec4& a, const Vec4& b) { return dot3(a, b); }

// vopmula.xyz ACC, b, a ; vopmsub.xyz vf3, a, b: (b.y a.z - a.y b.z, b.z a.x - a.z b.x, b.x a.y - a.x b.y). The original's
// w is whatever VU0's vf3 held (sqc2 of the whole register); the port writes 0, as rac1's does
void vec3_cross_ba(Vec4& d, const Vec4& a, const Vec4& b) {
    d = Vec4{ps2::vmsub(ps2::vmul(b.y, a.z), a.y, b.z), ps2::vmsub(ps2::vmul(b.z, a.x), a.z, b.x),
             ps2::vmsub(ps2::vmul(b.x, a.y), a.x, b.y), 0.0f};
}

// the dot with itself ; vsqrt Q, vf1x ; vaddq.x vf1, vf0, Q
float vec3_length(const Vec4& a) { return ps2::vout(0.0f + ps2::vsqrt(dot3(a, a))); }

// the dot with itself ; a zero (+0, its bits) gives (0, 0, 0, a.w) ; vrsqrt Q = len / sqrt ; vmulq.xyz (w a's)
void vec3_set_length(Vec4& d, const Vec4& a, float len) {
    const float l2 = dot3(a, a);
    if (std::bit_cast<uint32_t>(l2) == 0) {
        d = Vec4{0.0f, 0.0f, 0.0f, a.w};
        return;
    }
    const float q = ps2::vrsqrt(len, l2);
    d = Vec4{ps2::vmul(a.x, q), ps2::vmul(a.y, q), ps2::vmul(a.z, q), a.w};
}

// --- matrices and quaternions

// lq rows 0..2 ; row 3 = vf0 (0, 0, 0, 1)
void mat3_copy_affine(Mat4& d, const Mat4& s) {
    const Vec4 r0 = s.r[0], r1 = s.r[1], r2 = s.r[2];
    d.r[0] = r0;
    d.r[1] = r1;
    d.r[2] = r2;
    d.r[3] = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
}

// lq / sq rows 0..2
void mat3_copy(Mat4& d, const Mat4& s) {
    const Vec4 r0 = s.r[0], r1 = s.r[1], r2 = s.r[2];
    d.r[0] = r0;
    d.r[1] = r1;
    d.r[2] = r2;
}

// vmul.w vf3 = b.w a.w ; vmul.xyz vf4 = b a ; vmulw.xyz vf5 = b a.w ; vmulw.xyz vf6 = a b.w ; vopmula / vopmsub vf7 = a x b ;
// vadday.x / vmaddz.x vf4.x = (x + y) + 1 z ; vadd.xyz vf8 = (vf5 + vf6) + vf7 ; vsubx.w vf8.w = vf3.w - vf4.x
void quat_mul(Vec4& d, const Vec4& a, const Vec4& b) {
    const float ww = ps2::vmul(b.w, a.w);
    const float dot = ps2::vmadd(ps2::vadd(ps2::vmul(b.x, a.x), ps2::vmul(b.y, a.y)), 1.0f, ps2::vmul(b.z, a.z));
    const Vec4 bw{ps2::vmul(b.x, a.w), ps2::vmul(b.y, a.w), ps2::vmul(b.z, a.w), 0.0f};
    const Vec4 aw{ps2::vmul(a.x, b.w), ps2::vmul(a.y, b.w), ps2::vmul(a.z, b.w), 0.0f};
    // OPMULA ACC = a.yzx * b.zxy ; OPMSUB vf7 = ACC - b.yzx * a.zxy
    const Vec4 cr{ps2::vmsub(ps2::vmul(a.y, b.z), b.y, a.z), ps2::vmsub(ps2::vmul(a.z, b.x), b.z, a.x),
                  ps2::vmsub(ps2::vmul(a.x, b.y), b.x, a.y), 0.0f};
    d = Vec4{ps2::vadd(ps2::vadd(bw.x, aw.x), cr.x), ps2::vadd(ps2::vadd(bw.y, aw.y), cr.y), ps2::vadd(ps2::vadd(bw.z, aw.z), cr.z),
             ps2::vsub(ww, dot)};
}

// vf1 = a (1 - t), vf2 = b t (every lane) ; vf4 = vf1 + vf2 ; the dot of vf1, vf2 (((y + x) + 1 z) + 1 w) negative:
// vf4 = vf1 - vf2 ; vrsqrt Q = 1 / sqrt(|vf4 . vf4|) (((x + y) + 1 z) + 1 w) ; d = vf4 Q
void quat_nlerp(Vec4& d, const Vec4& a, const Vec4& b, float t) {
    const float s = ps2::vsub(1.0f, t);
    const Vec4 p{ps2::vmul(a.x, s), ps2::vmul(a.y, s), ps2::vmul(a.z, s), ps2::vmul(a.w, s)};
    const Vec4 q{ps2::vmul(b.x, t), ps2::vmul(b.y, t), ps2::vmul(b.z, t), ps2::vmul(b.w, t)};
    Vec4 r{ps2::vadd(p.x, q.x), ps2::vadd(p.y, q.y), ps2::vadd(p.z, q.z), ps2::vadd(p.w, q.w)};
    const float dot = ps2::vmadd(ps2::vmadd(ps2::vadd(ps2::vmul(p.y, q.y), ps2::vmul(p.x, q.x)), 1.0f, ps2::vmul(p.z, q.z)), 1.0f,
                                 ps2::vmul(p.w, q.w));
    if (std::signbit(dot)) r = Vec4{ps2::vsub(p.x, q.x), ps2::vsub(p.y, q.y), ps2::vsub(p.z, q.z), ps2::vsub(p.w, q.w)};
    const float l2 = ps2::vmadd(ps2::vmadd(ps2::vadd(ps2::vmul(r.x, r.x), ps2::vmul(r.y, r.y)), 1.0f, ps2::vmul(r.z, r.z)), 1.0f,
                                ps2::vmul(r.w, r.w));
    const float k = ps2::vrsqrt(1.0f, l2);
    d = Vec4{ps2::vmul(r.x, k), ps2::vmul(r.y, k), ps2::vmul(r.z, k), ps2::vmul(r.w, k)};
}

namespace {
// the rotation rows of a unit quaternion (L1 0x2e4220 / 0x2e4298's shared sequence): t = q + q ; vf10 = t q.w, vf11 = t q.x,
// vf12.yz = t q.y, vf13.z = t q.z ; the rows from identity rows by vadd / vsub, in the original's order
void quat_rows(const Vec4& q, Vec4& r0, Vec4& r1, Vec4& r2) {
    const Vec4 t{ps2::vadd(q.x, q.x), ps2::vadd(q.y, q.y), ps2::vadd(q.z, q.z), ps2::vadd(q.w, q.w)};
    const float xw = ps2::vmul(t.x, q.w), yw = ps2::vmul(t.y, q.w), zw = ps2::vmul(t.z, q.w);
    const float xx = ps2::vmul(t.x, q.x), yx = ps2::vmul(t.y, q.x), zx = ps2::vmul(t.z, q.x);
    const float yy = ps2::vmul(t.y, q.y), zy = ps2::vmul(t.z, q.y), zz = ps2::vmul(t.z, q.z);
    r0 = Vec4{ps2::vsub(ps2::vsub(1.0f, yy), zz), ps2::vsub(yx, zw), ps2::vadd(zx, yw), 0.0f};
    r1 = Vec4{ps2::vadd(ps2::vadd(0.0f, zw), yx), ps2::vsub(ps2::vsub(1.0f, xx), zz), ps2::vsub(zy, xw), 0.0f};
    r2 = Vec4{ps2::vadd(ps2::vsub(0.0f, yw), zx), ps2::vadd(ps2::vadd(0.0f, xw), zy), ps2::vsub(ps2::vsub(1.0f, xx), yy), 0.0f};
}
}  // namespace

// the rows 0..2 (sqc2 vf14 .. vf16)
// vmulax / vmadday / vmaddz on each of b's rows (a's rows the operands), the three rows stored after
void mat3_mul(Mat4& d, const Mat4& a, const Mat4& b) {
    const Mat4 A = a, B = b;
    for (int i = 0; i < 3; ++i) {
        const Vec4& v = B.r[i];
        auto lane = [&](float Vec4::*l) { return ps2::vmadd(ps2::vmadd(ps2::vmul(A.r[0].*l, v.x), A.r[1].*l, v.y), A.r[2].*l, v.z); };
        d.r[i] = Vec4{lane(&Vec4::x), lane(&Vec4::y), lane(&Vec4::z), lane(&Vec4::w)};
    }
}

// vec3_set_length to s ; w = sqrt_f(1 - s * s)
void quat_from_axis_sin(Vec4& q, const Vec4& axis, float s) {
    vec3_set_length(q, axis, s);
    q.w = sqrt_f(ps2::sub(1.0f, ps2::mul(s, s)));
}

void quat_to_mat3(const Vec4& q, Mat4& m) {
    Vec4 r0, r1, r2;
    quat_rows(q, r0, r1, r2);
    m.r[0] = r0;
    m.r[1] = r1;
    m.r[2] = r2;
}
// and row 3 = vf0 (0, 0, 0, 1)
void quat_to_mat4(const Vec4& q, Mat4& m) {
    quat_to_mat3(q, m);
    m.r[3] = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
}

// --- trigonometry

namespace {
// VU0 micro program 0x192's body (0x190 adds pi/2 first): x folded into [-pi/2, pi/2] with MINI / MAX against pi - x and
// -pi - x, then the odd polynomial of degree 9 (rac1's vu_sin_kernel)
float vu_sin_kernel(float x) {
    constexpr float VPI = f32(0x40490fda), VNPI = f32(0xc0490fda);
    const float pi = 0.0f + VPI, npi = 0.0f + VNPI;
    x = ps2::vmax(ps2::vmini(x, ps2::vout(pi - x)), ps2::vout(npi - x));
    const float x2 = ps2::vout(x * x), x3 = ps2::vout(x * x2), x5 = ps2::vout(x3 * x2), x7 = ps2::vout(x5 * x2), x9 = ps2::vout(x7 * x2);
    float acc = ps2::vout(x * 1.0f);
    acc = ps2::vout(acc + ps2::vout(x3 * f32(0xbe2aaaa4)));
    acc = ps2::vout(acc + ps2::vout(x5 * f32(0x3c08873e)));
    acc = ps2::vout(acc + ps2::vout(x7 * f32(0xb94fb21d)));
    return ps2::vout(acc + ps2::vout(x9 * f32(0x362e9c14)));
}
constexpr float VU_HALF_PI = f32(0x3fc90fda);
}  // namespace

float cos_vu(float a) { return vu_sin_kernel(a + VU_HALF_PI); }
float sin_vu(float a) { return vu_sin_kernel(a); }

// --- rac1's overlay helpers

// The rotation rows 0..2 of m as a quaternion: by the trace when it is positive, else from the largest diagonal element
// (i, then j and k after it, the table {1, 2, 0}); the FPU's add / sub / mul / div, sqrt_f.
void mat_to_quat(Vec4& q, const Mat4& m) {
    const float m00 = m.r[0].x, m11 = m.r[1].y, m22 = m.r[2].z;
    const float tr = ps2::add(ps2::add(m00, m11), m22);
    if (0.0f < tr) {
        const float s = sqrt_f(ps2::add(tr, 1.0f));
        q.w = ps2::mul(s, 0.5f);
        const float k = ps2::div(0.5f, s);
        q.x = ps2::mul(ps2::sub(m.r[2].y, m.r[1].z), k);
        q.y = ps2::mul(ps2::sub(m.r[0].z, m.r[2].x), k);
        q.z = ps2::mul(ps2::sub(m.r[1].x, m.r[0].y), k);
        return;
    }
    const float a[9] = {m00, m.r[0].y, m.r[0].z, m.r[1].x, m11, m.r[1].z, m.r[2].x, m.r[2].y, m22};  // 3x3, stride 3
    static constexpr int32_t next[3] = {1, 2, 0};
    int32_t i = (m00 < m11) ? 1 : 0;
    if (a[i * 4] < m22) i = 2;
    const int32_t j = next[i], k = next[j];
    float* out = &q.x;
    const float s = sqrt_f(ps2::add(ps2::sub(a[i * 4], ps2::add(a[j * 4], a[k * 4])), 1.0f));
    out[i] = ps2::mul(s, 0.5f);
    const float h = (s == 0.0f) ? s : ps2::div(0.5f, s);
    const float w = ps2::mul(ps2::sub(a[k * 3 + j], a[j * 3 + k]), h);
    const float vj = ps2::mul(ps2::add(a[j * 3 + i], a[i * 3 + j]), h);
    const float vk = ps2::mul(ps2::add(a[k * 3 + i], a[i * 3 + k]), h);
    q.w = w;
    out[j] = vj;
    out[k] = vk;
}

// h = angle * 0.5 ; q.xyz = axis * sin_vu(h) (w axis's) ; q.w = cos_vu(h)
void quat_axis_angle(Vec4& q, const Vec4& axis, float angle) {
    const float h = ps2::mul(angle, 0.5f);
    vec3_scale(q, axis, sin_vu(h));
    q.w = cos_vu(h);
}

// c = q's conjugate (xyz * -1, w q's) ; p = v with w 0 ; d = (q p) c
void quat_rotate(Vec4& d, const Vec4& v, const Vec4& q) {
    Vec4 c;
    vec3_scale(c, q, -1.0f);
    c.w = q.w;
    Vec4 p = v;
    p.w = 0.0f;
    Vec4 t;
    quat_mul(t, q, p);
    quat_mul(d, t, c);
}

// v rotated by angle about axis (normalised first); a copy of v when |angle| < 1e-5
void vec_rotate_axis(Vec4& d, const Vec4& v, const Vec4& axis, float angle) {
    if (abs_f(angle) < f32(0x3727c5acu)) {
        d = v;
        return;
    }
    Vec4 q;
    vec3_set_length(q, axis, 1.0f);
    quat_axis_angle(q, q, angle);
    quat_rotate(d, v, q);
}

}  // namespace rac2::game
