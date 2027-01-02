// The frame's view and sun for the MRP's sun shadows and rays (runtime/mrp/sun_look.h, docs/mrp-sun.md).
#pragma once

#include <cstdint>
namespace rac::look { struct Sun; }

namespace rac2::game {
struct ImageTable;
rac::look::Sun hero_sun(const ImageTable&);

// The frame's sun goes a step toward where the hero is, once a frame, before the other. False: none of it is left there, or too little to be seen
bool sun_look_step(const ImageTable& t);
// The number of the frame's view and sun, as the frame is drawn now (kSunMark in it)
uint32_t sun_look_frame(const ImageTable& t);
}  // namespace rac2::game
