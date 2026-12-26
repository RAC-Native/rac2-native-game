// The view and the sun of a frame for the MRP's sun shadows and rays (docs/mrp-sun.md): made by the game's thread as it draws the frame
// (src/game/ovl/sun_look.cpp), its number put in the frame's packets where the solid 3D ends (kSunMark, the scenes' marker of
// gs/gs_emu.h), read by the drawing's when it gets there (src/render/gs_factory.cpp).
#pragma once

#include <atomic>
#include <cstdint>

namespace rac2::mrp {

// (the bit that tells its number from a native scene's: the engine's rac::gs_gpu::kLookMark)
inline constexpr uint32_t kSunMark = 0x80000000u;

// Sent alone, before the mobys (native/world_cast.h): no sun has that number, so what was drawn so far no longer casts
inline constexpr uint32_t kForgetWorld = kSunMark;

struct SunFrame {
    uint32_t id = 0;
    float right[3], down[3], ahead[3], eye[3];            // the view's axes in the world and its eye
    float near_z;                                         // its near plane, units: the GS's w is a distance over it
    float fog_near, fog_far, clear_near, clear_far;       // what the fog leaves of a colour (0 .. 1) at two distances
    float to[3], weight;                                  // toward the sun; its strength where the hero is, 0 .. 1
    float key[3], away;                                   // its colour, and how much of it the faces turned away get
};

inline std::atomic<bool> g_sun_wanted{false};  // (Options > Graphics: its shadows or its rays on)
bool sun_look_on();                            // that, or RAC2_SUN_SHADOWS / RAC2_SUN_RAYS

// The GS's pixels are at their integers, the picture's at their halves: every vertex is drawn half a GS pixel right and down (gs_vert.glsl), and
// what is read back from the depth lies as much off the world -- the frame's own draws with it, the level's geometry not. So `ahead` leans by
// half a pixel of a picture of 512 x `rows` at these tangents, and both are where they are
inline void half_pixel(float (&ahead)[3], const float (&right)[3], const float (&down)[3], float tan_x, float tan_y, float rows) {
    for (int i = 0; i < 3; ++i) ahead[i] -= right[i] * (tan_x / 512.0f) + down[i] * (tan_y / rows);
}

// What the 3D's depth is times a point's distance, for a frame with that near plane: the MRP's depth is an eighth of 1 / w (the engine's
// kMrpDepth). The engine's own number for it (GsLookView::depth) is a w of 16 a unit; the games' near plane, 32 1024ths, makes it 32
inline float depth_scale(float near_z) { return 0.125f * near_z; }
inline float g_look_near = 32.0f / 1024.0f;  // the near plane of the frame whose look is drawn (the drawing's thread: look_view)
inline uint32_t g_look_id = 0;               // and its number
inline std::atomic<uint32_t> g_look_shadowed{0};  // the last frame's whose sun shadows were drawn (the drawing's thread's, for the game's)

void sun_frame_put(const SunFrame& f);
bool sun_frame(uint32_t id, SunFrame& out);  // false: too old, or never made

}  // namespace rac2::mrp
