// The view and the sun of a frame for the MRP's sun shadows and rays (docs/mrp-sun.md): made by the game's thread as it draws the frame
// (src/game/ovl/sun_look.cpp), its number put in the frame's packets where the solid 3D ends (kSunMark, the scenes' marker of
// gs/gs_emu.h), read by the drawing's when it gets there (src/render/gs_factory.cpp).
#pragma once

#include <atomic>
#include <cstdint>

namespace rac2::mrp {

// (the bit that tells its number from a native scene's: the engine's rac::gs_gpu::kLookMark)
inline constexpr uint32_t kSunMark = 0x80000000u;

struct SunFrame {
    uint32_t id = 0;
    float right[3], down[3], ahead[3], eye[3];            // the view's axes in the world and its eye
    float fog_near, fog_far, clear_near, clear_far;       // what the fog leaves of a colour (0 .. 1) at two distances
    float to[3], weight;                                  // toward the sun; its strength where the hero is, 0 .. 1
    float key[3], away;                                   // its colour, and how much of it the faces turned away get
};

inline std::atomic<bool> g_sun_wanted{false};  // (Options > Graphics: its shadows or its rays on)
bool sun_look_on();                            // that, or RAC2_SUN_SHADOWS / RAC2_SUN_RAYS

void sun_frame_put(const SunFrame& f);
bool sun_frame(uint32_t id, SunFrame& out);  // false: too old, or never made

}  // namespace rac2::mrp
