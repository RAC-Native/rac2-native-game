// The frame's view and sun for the MRP's sun shadows and rays (runtime/mrp/sun_look.h, docs/mrp-sun.md).
#pragma once

#include <cstdint>

namespace rac2::game {
struct ImageTable;

// The number of the frame's view and sun, as the frame is drawn now (kSunMark in it)
uint32_t sun_look_frame(const ImageTable& t);
}  // namespace rac2::game
