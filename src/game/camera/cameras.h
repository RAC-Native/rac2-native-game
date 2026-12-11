#ifndef RAC2_GAME_CAMERA_CAMERAS_H
#define RAC2_GAME_CAMERA_CAMERAS_H
// The cameras' state, by rac1-native's names (its src/game/camera/cameras.h at dad0add0; docs/native.md stage C): the
// camera records (`Camera`, 0xa0 bytes each), the fixed words (`CameraGlobals`, the camera block: L1 0x1b9380, rac1's
// 0x166c80), the end-of-update callbacks and their count. `camera_view()` reads and writes them by name, as rac1's does:
//   camera_view().transition_state        a fixed word by its name (read now; `=` writes it)
//   camera_at(cam).type_row               a field of the camera record at EE address `cam`
//   camera_view().callbacks[i]            an element of an array, i at run time (no bounds check, as the original's)
//   x.copy_from(y)                        vector y's 16 bytes copied into vector x (lq / sq)
//   .ee_addr()                            a field's EE address, for a callee that takes one
// The interface names no address. A fixed block's address is its level01 address read from the images' table
// (image_table.h: the overlay loaded now's row; rac1's `OV()`), plus the field's offset; a record reached through a
// pointer (a camera handed on as `cam`) is at the EE address the pointer holds. Every read and write is the original's,
// through the same EE access (a byte lbu / sb, a halfword lh / sh, a word lw / sw, a float lwc1 / swc1, a vector lq / sq).
// Storage: EE memory only (cameras_state.h).
//
// RAC2's layouts are its own, under rac1's names: a field is listed when a port uses it and its offset is read from
// RAC2's code (the comment says where); rac1's other fields come with the ports that use them. RAC2's camera block has
// 0x20 more bytes than rac1's before the transition (rac1 +0x270, RAC2 +0x290): the offsets below are RAC2's.
#include "game/camera/cameras_state.h"
#include "game/fpu.h"
#include "game/image_table.h"

#include <runtime/kernel/vu0.h>
#include <runtime/recomp/rc_runtime.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace rac2::game {

// One camera, 0xa0 bytes.
// The offsets are rac1's (camera_switch reads and writes them at the same places).
struct Camera {
    float rows[3][4];          // +0x00 the rotation's rows +0x00 / +0x10 / +0x20
    float position[4];         // +0x30 the position
    uint8_t pad_040[0x24];
    float drawn_position[3];   // +0x64 the drawn position
    uint32_t work;             // +0x70 the work block (the active camera's, or the previous one's copy)
    uint32_t trigger;          // +0x74 how it takes over (camera_accept: 0 always, 1 / 2 when armed, 4 in its box, 7 by the hero)
    float blend_speed;         // +0x78 the blend speed when it becomes the active camera (> 0; else the default)
    uint8_t priority;          // +0x7c its priority (0: never)
    uint8_t switch_state;      // +0x7d the switch state
    int16_t request;           // +0x7e the active camera's request (camera_switch: lh 0x7e(s3))
    int16_t f_80;              // +0x80 (rac1's; camera_init: -1)
    int16_t f_82;              // +0x82 (rac1's; camera_init: -1)
    int16_t level_index;       // +0x84 the level camera's index (camera_switch: lh 0x84(s4), times 0x20)
    int16_t type;              // +0x86 the type id (camera_marker_update: lh 0x86(a0))
    uint8_t pad_088[0x1];
    uint8_t f_89;              // +0x89 (rac1's; camera_init: 0)
    int16_t f_8a;              // +0x8a (rac1's; camera_init: 0)
    int16_t type_row;          // +0x8c the row of the type table (camera_type_init / camera_type_exit: lh 0x8c(a0), times 0x14)
    int16_t active;            // +0x8e the active flag (camera_switch: sh 0x8e(s4))
    uint8_t pad_090[0x10];
};
static_assert(sizeof(Camera) == 0xa0);
static_assert(offsetof(Camera, rows) == 0x0);
static_assert(offsetof(Camera, position) == 0x30);
static_assert(offsetof(Camera, drawn_position) == 0x64);
static_assert(offsetof(Camera, work) == 0x70);
static_assert(offsetof(Camera, trigger) == 0x74);
static_assert(offsetof(Camera, blend_speed) == 0x78);
static_assert(offsetof(Camera, priority) == 0x7c);
static_assert(offsetof(Camera, switch_state) == 0x7d);
static_assert(offsetof(Camera, request) == 0x7e);
static_assert(offsetof(Camera, level_index) == 0x84);
static_assert(offsetof(Camera, type) == 0x86);
static_assert(offsetof(Camera, type_row) == 0x8c);
static_assert(offsetof(Camera, active) == 0x8e);

// The camera block's fixed words (L1 0x1b9380; rac1's CameraGlobals at 0x166c80): the fields the ports use.
struct CameraGlobals {
    uint8_t pad_000[0x190];
    uint32_t active;           // +0x190 the active camera (rac1 0x166e00: +0x180; camera_switch: lw 0x190(s1))
    uint32_t previous;         // +0x194 the previous one (rac1 +0x184)
    uint8_t pad_198[0x8];
    // (the hero's tracking, camera_track: rac1's 0x166e10 .. 0x166ed0 at +0x1a0 .. +0x260, the same order, 0x10 above rac1's
    // offsets as the whole block from +0x180 on; L1 0x1b9520 .., camera_track's s5)
    float hero_smoothed[4];    // +0x1a0 the hero's position, z sprung (w: his z unsprung) (rac1 0x166e10)
    float f_166e20;            // +0x1b0 the spring's velocity of z
    uint8_t pad_1b4[0xc];
    float axis[4];             // +0x1c0 the up axis followed, sprung toward `facing`
    float facing[4];           // +0x1d0 the hero's down axis now (rac1 0x166e40)
    float v_166e50[4];         // +0x1e0 the previous frame's `facing`
    float v_166e60[4];         // +0x1f0 the axis' spring velocities
    float v_166e70[4];         // +0x200 the hero's position last frame
    float v_166e80[4];         // +0x210 his move this frame
    float v_166e90[4];         // +0x220 its part across the axis, unit
    float v_166ea0[4];         // +0x230 its part along the axis
    float f_166eb0;            // +0x240 the move's length
    float f_166eb4;            // +0x244 across
    float f_166eb8;            // +0x248 along
    float hero_headings[5];    // +0x24c the hero's last five yaws (rac1 0x166ebc)
    uint32_t f_166ed0;         // +0x260 (rac1 0x166ed0; camera_init: 0)
    uint32_t f_166ed4;         // +0x264 the camera marker moby (rac1 0x166ed4: +0x254; camera_marker_update's 0xc4(s0), s0 +0x1a0)
    float fade_black_step;     // +0x268 the black fade's step a frame, 0 idle (rac1's timer step 0x166ed8 is here)
    float fade_black_target;   // +0x26c the black fade's target (camera_init: 0)
    int32_t fade_black_hold;   // +0x270 the frames the black fade stays at its target before it goes back to 0
    float fade_white_step;     // +0x274 the white fade's step towards a target, 0 idle
    float fade_white_out_step; // +0x278 its step back to 0
    float fade_white_target;   // +0x27c its target
    int32_t fade_white_hold;   // +0x280 the frames it stays there
    uint32_t w_284;            // +0x284 RAC2's (camera_init clears it where rac1 clears its platform words)
    uint32_t w_288;            // +0x288 RAC2's (the same)
    uint8_t pad_28c[0x4];
    int16_t transition_mode;   // +0x290 the transition: mode (rac1 +0x270; L1 0x1b9610, camera_trans_start_from_end)
    uint8_t transition_state;  // +0x292 its state (lbu 0x2(a2))
    uint8_t transition_kind;   // +0x293 its kind
    // (the transition's words below: rac1's 0x166f00 .. 0x166fd0 at +0x2a0 .. +0x370, the same order; L1 0x1b9620 ..)
    uint8_t pad_294[0xc];
    float f_166f00;            // +0x2a0 the blend's rotation parameter (0 .. 1)
    float f_166f04;            // +0x2a4 its speed
    float f_166f08;            // +0x2a8 the blend's speed (rac1 0x166f08: +0x288; camera_switch: swc1 0x2a8)
    float f_166f0c;            // +0x2ac the blend's position parameter (0 .. 1)
    float f_166f10;            // +0x2b0 its speed
    float f_166f14;            // +0x2b4 the same, the second (rac1 0x166f14: +0x294)
    uint8_t pad_2b8[0x8];
    float v_166f20[4];         // +0x2c0 the blend's start rotation (a quaternion)
    float v_166f30[4];         // +0x2d0 the blend's start position
    float v_166f40[4];         // +0x2e0 the blend start's position (rac1 0x166f40: +0x50 of the transition)
    float v_166f50[4];         // +0x2f0 the blend start's rotation (rac1 0x166f50: +0x60)
    float f_166f60[3];         // +0x300 the orbit's angles and distance (camera_angles' out)
    int32_t f_166f6c;          // +0x30c the orbit's frames
    float f_166f70;            // +0x310 1 / frames
    uint32_t f_166f74;         // +0x314 the blend's frames for kind 5 (rac1 0x166f74: +0x2f4; camera_switch: sw 0x314(s1))
    uint8_t pad_318[0x8];
    float v_166f80[4];         // +0x320 the hero's row 0 at the transition's start
    float v_166f90[4];         // +0x330 his row 2
    float v_166fa0[4];         // +0x340 the orbit's start rotation (a quaternion)
    float v_166fb0[4];         // +0x350 the transition end's position (rac1 0x166fb0: +0xc0)
    float v_166fc0[4];         // +0x360 the transition end's rotation (rac1 0x166fc0: +0xd0)
    float rows[4][4];          // +0x370 the view's rotation rows (rac1 0x166ff0 .. : the transition step's copy of the camera's), r3 its
                               // fourth row (camera_init clears r3's x / y / w)
    uint32_t follow_hook;      // +0x3b0 the follow-camera hook (rac1 0x167010: +0x390)
    uint8_t pad_3b4[0xc];
    float v_3c0[4];            // +0x3c0 RAC2's (camera_init: sq zero)
    uint8_t pad_3d0[0x30];
    int32_t underwater;        // +0x400 (rac1's +0x394, just before the frames as here; camera_init: 0)
    int32_t frames;            // +0x404 the frames since the switch (rac1 0x167018: +0x398; camera_switch: sw zero,0x404(s0))
};
static_assert(offsetof(CameraGlobals, active) == 0x190);
static_assert(offsetof(CameraGlobals, previous) == 0x194);
static_assert(offsetof(CameraGlobals, f_166ed4) == 0x264);
static_assert(offsetof(CameraGlobals, hero_smoothed) == 0x1a0);
static_assert(offsetof(CameraGlobals, f_166e20) == 0x1b0);
static_assert(offsetof(CameraGlobals, axis) == 0x1c0);
static_assert(offsetof(CameraGlobals, v_166e70) == 0x200);
static_assert(offsetof(CameraGlobals, f_166eb0) == 0x240);
static_assert(offsetof(CameraGlobals, f_166eb8) == 0x248);
static_assert(offsetof(CameraGlobals, hero_headings) == 0x24c);
static_assert(offsetof(CameraGlobals, f_166f08) == 0x2a8);
static_assert(offsetof(CameraGlobals, f_166f14) == 0x2b4);
static_assert(offsetof(CameraGlobals, f_166f74) == 0x314);
static_assert(offsetof(CameraGlobals, frames) == 0x404);
static_assert(offsetof(CameraGlobals, rows) == 0x370);
static_assert(offsetof(CameraGlobals, follow_hook) == 0x3b0);
static_assert(offsetof(CameraGlobals, v_3c0) == 0x3c0);
static_assert(offsetof(CameraGlobals, underwater) == 0x400);
static_assert(offsetof(CameraGlobals, f_166ed0) == 0x260);
static_assert(offsetof(CameraGlobals, fade_black_target) == 0x26c);
static_assert(offsetof(CameraGlobals, fade_white_hold) == 0x280);
static_assert(offsetof(CameraGlobals, w_284) == 0x284);
static_assert(offsetof(Camera, f_80) == 0x80);
static_assert(offsetof(Camera, f_89) == 0x89);
static_assert(offsetof(Camera, f_8a) == 0x8a);
static_assert(offsetof(CameraGlobals, transition_mode) == 0x290);
static_assert(offsetof(CameraGlobals, transition_state) == 0x292);
static_assert(offsetof(CameraGlobals, transition_kind) == 0x293);
static_assert(offsetof(CameraGlobals, v_166f40) == 0x2e0);
static_assert(offsetof(CameraGlobals, v_166f50) == 0x2f0);
static_assert(offsetof(CameraGlobals, v_166fb0) == 0x350);
static_assert(offsetof(CameraGlobals, f_166f00) == 0x2a0);
static_assert(offsetof(CameraGlobals, v_166f20) == 0x2c0);
static_assert(offsetof(CameraGlobals, f_166f60) == 0x300);
static_assert(offsetof(CameraGlobals, f_166f6c) == 0x30c);
static_assert(offsetof(CameraGlobals, v_166f80) == 0x320);
static_assert(offsetof(CameraGlobals, v_166fa0) == 0x340);
static_assert(offsetof(CameraGlobals, v_166fc0) == 0x360);

namespace cam_detail {
// the blocks by their level01 address (B), each the images' table's field
inline constexpr uint32_t kGlobals = 0x001b9380u;    // the camera block (g.camera)
inline constexpr uint32_t kCallbacks = 0x001b1ec0u;  // the end-of-update callbacks (g.camera_callbacks; rac1 0x168ff0)
inline constexpr uint32_t kCallbackN = 0x001b1f00u;  // their count (g.camera_callback_n; rac1 0x15ef4c)
inline constexpr uint32_t kWorkCopy = 0x001bbb30u;   // the previous camera's copy of the work block (g.camera_work_copy; rac1 0x169390)
inline constexpr uint32_t kRecords = 0x001b98d0u;    // the 48 camera records (g.camera_records; rac1 0x167150)
inline constexpr uint32_t kLive = 0x001bc030u;       // their live words (g.camera_live)
inline constexpr uint32_t kWork = 0x001bb8b0u;       // the active camera's work block, 0x280 below the copy (rac1 0x169110)

// block B's address in the overlay loaded now (rac1's ov_site<B>())
template <uint32_t B>
[[gnu::always_inline]] inline uint32_t lv_site() {
    const ImageTable& t = image_row("cameras");
    if constexpr (B == kGlobals) return t.g.camera;
    else if constexpr (B == kCallbacks) return t.g.camera_callbacks;
    else if constexpr (B == kCallbackN) return t.g.camera_callback_n;
    else if constexpr (B == kWorkCopy) return t.g.camera_work_copy;
    else if constexpr (B == kWork) return t.g.camera_work_copy - 0x280u;
    else if constexpr (B == kRecords) return t.g.camera_records;
    else if constexpr (B == kLive) return t.g.camera_live;
    else static_assert(B == 0, "cameras.h: a block the images' table does not name");
}
// the EE address of the field at `off`: B 0, `off` is the address; else block B's, plus `off`
template <uint32_t B>
[[gnu::always_inline]] inline uint32_t at(uint32_t off) {
    if constexpr (B == 0) return off;
    else return lv_site<B>() + off;
}
// A read of the field at EE address `a` as T, through the EE access the original uses for T.
template <typename T>
[[gnu::always_inline]] inline T load(uint32_t a) {
    if constexpr (std::is_same_v<T, float>) return fpu::lwc1(a);
    else return rc::rd<T>(a);
}
// A write of the field at EE address `a` (T its type).
template <typename T>
[[gnu::always_inline]] inline void store(uint32_t a, T v) {
    if constexpr (std::is_same_v<T, float>) fpu::swc1(a, v);
    else rc::wr<std::make_unsigned_t<T>>(a, static_cast<std::make_unsigned_t<T>>(v));  // (sw / sh / sb: the run time's unsigned stores)
}
}  // namespace cam_detail

// A scalar field of type T.
template <typename T, uint32_t B>
class CamScalar {
public:
    [[gnu::always_inline]] constexpr explicit CamScalar(uint32_t off) : off_(off) {}
    CamScalar(const CamScalar&) = delete;
    CamScalar(CamScalar&&) = delete;
    // the value, read now
    [[gnu::always_inline]] operator T() const { return cam_detail::load<T>(cam_detail::at<B>(off_)); }
    // the same bytes read as U (the original's other load of the field)
    template <typename U>
    [[gnu::always_inline]] U as() const {
        static_assert(sizeof(U) == sizeof(T));
        return cam_detail::load<U>(cam_detail::at<B>(off_));
    }
    // v's bytes written as U (the original's other store of the field)
    template <typename U>
    [[gnu::always_inline]] void set_as(U v) const {
        static_assert(sizeof(U) == sizeof(T));
        cam_detail::store<U>(cam_detail::at<B>(off_), v);
    }
    // the field written
    [[gnu::always_inline]] const CamScalar& operator=(T v) const {
        cam_detail::store<T>(cam_detail::at<B>(off_), v);
        return *this;
    }
    // another field's value written to this one (read first)
    template <uint32_t B2>
    [[gnu::always_inline]] const CamScalar& operator=(const CamScalar<T, B2>& v) const { return *this = static_cast<T>(v); }
    [[gnu::always_inline]] const CamScalar& operator=(const CamScalar& v) const { return *this = static_cast<T>(v); }
    // the field's EE address, for a callee that takes one
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::at<B>(off_); }

private:
    uint32_t off_;
};

// A vector field (16 bytes).
template <uint32_t B>
class CamVec4 {
public:
    [[gnu::always_inline]] constexpr explicit CamVec4(uint32_t off) : x(off), y(off + 4), z(off + 8), w(off + 12), off_(off) {}
    CamVec4(const CamVec4&) = delete;
    CamVec4(CamVec4&&) = delete;
    CamScalar<float, B> x, y, z, w;
    // the 16 bytes at EE address `src` copied into this vector (lq / sq)
    [[gnu::always_inline]] void copy_from_ee(uint32_t src) const { fpu::lq_sq(cam_detail::at<B>(off_), src); }
    // another vector's 16 bytes copied into this one (lq / sq)
    template <uint32_t B2>
    [[gnu::always_inline]] void copy_from(const CamVec4<B2>& src) const {
        fpu::lq_sq(cam_detail::at<B>(off_), src.ee_addr());
    }
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::at<B>(off_); }
    // the vector's host reference into EE memory (rac1's V()): for a callee that takes one
    [[gnu::always_inline]] Vec4& ref() const { return *reinterpret_cast<Vec4*>(ee_detail::g_ram + ee_addr()); }

private:
    uint32_t off_;
};

// A block of bytes (its address only: for a callee that takes one).
template <uint32_t B>
class CamBlock {
public:
    [[gnu::always_inline]] constexpr explicit CamBlock(uint32_t off) : off_(off) {}
    CamBlock(const CamBlock&) = delete;
    CamBlock(CamBlock&&) = delete;
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::at<B>(off_); }

private:
    uint32_t off_;
};

// An array of fields (E), kStride bytes apart.
template <typename E, uint32_t kStride>
class CamArray {
public:
    [[gnu::always_inline]] constexpr explicit CamArray(uint32_t off) : off_(off) {}
    CamArray(const CamArray&) = delete;
    CamArray(CamArray&&) = delete;
    [[gnu::always_inline]] E operator[](uint32_t i) const { return E(off_ + i * kStride); }
    [[gnu::always_inline]] E operator[](int32_t i) const { return E(off_ + static_cast<uint32_t>(i) * kStride); }

private:
    uint32_t off_;
};

// One camera's fields (B 0: the record at an EE address).
template <uint32_t B>
class CameraView {
public:
    [[gnu::always_inline]] constexpr explicit CameraView(uint32_t off)
        : rows(off + offsetof(Camera, rows)), position(off + offsetof(Camera, position)),
          drawn_position(off + offsetof(Camera, drawn_position)), work(off + offsetof(Camera, work)),
          trigger(off + offsetof(Camera, trigger)), blend_speed(off + offsetof(Camera, blend_speed)),
          priority(off + offsetof(Camera, priority)), switch_state(off + offsetof(Camera, switch_state)),
          request(off + offsetof(Camera, request)), f_80(off + offsetof(Camera, f_80)), f_82(off + offsetof(Camera, f_82)),
          level_index(off + offsetof(Camera, level_index)), type(off + offsetof(Camera, type)), f_89(off + offsetof(Camera, f_89)),
          f_8a(off + offsetof(Camera, f_8a)), type_row(off + offsetof(Camera, type_row)), active(off + offsetof(Camera, active)), off_(off) {}
    CameraView(const CameraView&) = delete;
    CameraView(CameraView&&) = delete;
    CamArray<CamVec4<B>, 0x10> rows;
    CamVec4<B> position;
    CamArray<CamScalar<float, B>, 4> drawn_position;
    CamScalar<uint32_t, B> work;
    CamScalar<uint32_t, B> trigger;
    CamScalar<float, B> blend_speed;
    CamScalar<uint8_t, B> priority;
    CamScalar<uint8_t, B> switch_state;
    CamScalar<int16_t, B> request;
    CamScalar<int16_t, B> f_80;
    CamScalar<int16_t, B> f_82;
    CamScalar<int16_t, B> level_index;
    CamScalar<int16_t, B> type;
    CamScalar<uint8_t, B> f_89;
    CamScalar<int16_t, B> f_8a;
    CamScalar<int16_t, B> type_row;
    CamScalar<int16_t, B> active;
    [[gnu::always_inline]] uint32_t ee_addr() const { return cam_detail::at<B>(off_); }

private:
    uint32_t off_;
};

// The camera system's fixed words and blocks.
// three rows of vectors (the view's rotation)
struct CamRows {
    [[gnu::always_inline]] constexpr explicit CamRows(uint32_t off) : r0(off), r1(off + 0x10), r2(off + 0x20), r3(off + 0x30) {}
    CamVec4<cam_detail::kGlobals> r0, r1, r2, r3;
};

struct CameraSystemView {
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> active{offsetof(CameraGlobals, active)};
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> previous{offsetof(CameraGlobals, previous)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166f08{offsetof(CameraGlobals, f_166f08)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166f14{offsetof(CameraGlobals, f_166f14)};
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> f_166f74{offsetof(CameraGlobals, f_166f74)};
    static constexpr CamScalar<int32_t, cam_detail::kGlobals> frames{offsetof(CameraGlobals, frames)};
    static constexpr CamScalar<int32_t, cam_detail::kGlobals> underwater{offsetof(CameraGlobals, underwater)};
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> follow_hook{offsetof(CameraGlobals, follow_hook)};
    static constexpr CamVec4<cam_detail::kGlobals> v_3c0{offsetof(CameraGlobals, v_3c0)};
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> f_166ed0{offsetof(CameraGlobals, f_166ed0)};
    static constexpr CamScalar<float, cam_detail::kGlobals> fade_black_step{offsetof(CameraGlobals, fade_black_step)};
    static constexpr CamScalar<float, cam_detail::kGlobals> fade_black_target{offsetof(CameraGlobals, fade_black_target)};
    static constexpr CamScalar<int32_t, cam_detail::kGlobals> fade_black_hold{offsetof(CameraGlobals, fade_black_hold)};
    static constexpr CamScalar<float, cam_detail::kGlobals> fade_white_step{offsetof(CameraGlobals, fade_white_step)};
    static constexpr CamScalar<float, cam_detail::kGlobals> fade_white_out_step{offsetof(CameraGlobals, fade_white_out_step)};
    static constexpr CamScalar<float, cam_detail::kGlobals> fade_white_target{offsetof(CameraGlobals, fade_white_target)};
    static constexpr CamScalar<int32_t, cam_detail::kGlobals> fade_white_hold{offsetof(CameraGlobals, fade_white_hold)};
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> w_284{offsetof(CameraGlobals, w_284)};
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> w_288{offsetof(CameraGlobals, w_288)};
    static constexpr CamVec4<cam_detail::kGlobals> hero_smoothed{offsetof(CameraGlobals, hero_smoothed)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166e20{offsetof(CameraGlobals, f_166e20)};
    static constexpr CamVec4<cam_detail::kGlobals> axis{offsetof(CameraGlobals, axis)};
    static constexpr CamVec4<cam_detail::kGlobals> facing{offsetof(CameraGlobals, facing)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166e50{offsetof(CameraGlobals, v_166e50)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166e60{offsetof(CameraGlobals, v_166e60)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166e70{offsetof(CameraGlobals, v_166e70)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166e80{offsetof(CameraGlobals, v_166e80)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166e90{offsetof(CameraGlobals, v_166e90)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166ea0{offsetof(CameraGlobals, v_166ea0)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166eb0{offsetof(CameraGlobals, f_166eb0)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166eb4{offsetof(CameraGlobals, f_166eb4)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166eb8{offsetof(CameraGlobals, f_166eb8)};
    static constexpr CamArray<CamScalar<float, cam_detail::kGlobals>, 4> hero_headings{offsetof(CameraGlobals, hero_headings)};
    // the active camera's work block, the previous camera's copy of it (0x280 bytes each; their layouts come with the types' ports)
    static constexpr CamBlock<cam_detail::kWork> work{0};
    static constexpr CamBlock<cam_detail::kWorkCopy> work_copy{0};
    // the camera records and their live words
    static constexpr CamArray<CameraView<cam_detail::kRecords>, 0xa0> cameras{0};
    static constexpr CamArray<CamScalar<uint32_t, cam_detail::kLive>, 4> live{0};
    // the camera the pointer names (the pointer read first)
    [[gnu::always_inline]] static CameraView<0> active_camera() { return CameraView<0>(active); }
    [[gnu::always_inline]] static CameraView<0> previous_camera() { return CameraView<0>(previous); }
    static constexpr CamVec4<cam_detail::kGlobals> position{0x140};  // the view's position (rac1 0x166dc0: +0x140, the same)
    // the view's rotation rows (L1 0x1b96f0: camera_trans_step's / camera_orbit's sq 0x0 .. 0x20 of lui 0x1c - 0x6910)
    static constexpr CamRows rows{offsetof(CameraGlobals, rows)};
    // the view's angles (rac1 0x166dd0: +0x150, the same) and the shakes, 0x10 each (rac1 0x166de0 / 0x166df0: +0x160 /
    // +0x170; RAC2's third, the roll, at +0x180)
    static constexpr CamVec4<cam_detail::kGlobals> angles{0x150};
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> shake{0x160};
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> f_166df0{0x170};
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> shake_roll{0x180};
    static constexpr CamScalar<uint32_t, cam_detail::kGlobals> f_166ed4{offsetof(CameraGlobals, f_166ed4)};
    static constexpr CamScalar<int16_t, cam_detail::kGlobals> transition_mode{offsetof(CameraGlobals, transition_mode)};
    static constexpr CamScalar<uint8_t, cam_detail::kGlobals> transition_state{offsetof(CameraGlobals, transition_state)};
    static constexpr CamScalar<uint8_t, cam_detail::kGlobals> transition_kind{offsetof(CameraGlobals, transition_kind)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166f00{offsetof(CameraGlobals, f_166f00)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166f04{offsetof(CameraGlobals, f_166f04)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166f0c{offsetof(CameraGlobals, f_166f0c)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166f10{offsetof(CameraGlobals, f_166f10)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166f20{offsetof(CameraGlobals, v_166f20)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166f30{offsetof(CameraGlobals, v_166f30)};
    // the orbit's angles and distance: three floats (a vector's x, y, z: its w is f_166f6c)
    static constexpr CamVec4<cam_detail::kGlobals> f_166f60{offsetof(CameraGlobals, f_166f60)};
    static constexpr CamScalar<int32_t, cam_detail::kGlobals> f_166f6c{offsetof(CameraGlobals, f_166f6c)};
    static constexpr CamScalar<float, cam_detail::kGlobals> f_166f70{offsetof(CameraGlobals, f_166f70)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166f80{offsetof(CameraGlobals, v_166f80)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166f90{offsetof(CameraGlobals, v_166f90)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166fa0{offsetof(CameraGlobals, v_166fa0)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166f40{offsetof(CameraGlobals, v_166f40)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166f50{offsetof(CameraGlobals, v_166f50)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166fb0{offsetof(CameraGlobals, v_166fb0)};
    static constexpr CamVec4<cam_detail::kGlobals> v_166fc0{offsetof(CameraGlobals, v_166fc0)};
    // the end-of-update callbacks queued (camera_callbacks_run), their count
    static constexpr CamArray<CamScalar<uint32_t, cam_detail::kCallbacks>, 4> callbacks{0};
    static constexpr CamScalar<int32_t, cam_detail::kCallbackN> callback_count{0};
};
[[gnu::always_inline]] inline CameraSystemView camera_view() { return CameraSystemView{}; }
// the camera whose record is at EE address `ee` (a camera handed on: `cam`)
[[gnu::always_inline]] inline CameraView<0> camera_at(uint32_t ee) { return CameraView<0>(ee); }

}  // namespace rac2::game

#endif  // RAC2_GAME_CAMERA_CAMERAS_H
