// The view the frame is drawn with, for the MRP's screen-space passes (docs/mrp-ao.md): the projection's tangents of the view's
// axis at the picture's half width and half height (the camera's +0xb0 / +0xb4 as the frame's drawing uses them: widened, the
// field of view's), written by the game's thread at each projection (rc_game.cpp wide_view_out), read by the drawing's
#pragma once

#include <atomic>

namespace rac2::mrp {

inline std::atomic<float> g_view_tan_x{0.0f}, g_view_tan_y{0.0f};

}  // namespace rac2::mrp
