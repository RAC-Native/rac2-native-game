// The frame's view and sun for the MRP's sun shadows and rays (runtime/mrp/sun_look.h, docs/mrp-sun.md).
#pragma once

#include <cstdint>

namespace rac2::game {
struct ImageTable;

// The frame's sun goes a step toward where the hero is, once a frame, before the other. False: none of it is left there, or too little to be seen
bool sun_look_step(const ImageTable& t);
// Whether the frames before this one got the sun's shadows: asked for, and drawn by a device that can
bool sun_shadows_drawn();
// The number of the frame's view and sun, as the frame is drawn now (kSunMark in it)
uint32_t sun_look_frame(const ImageTable& t);
}  // namespace rac2::game
