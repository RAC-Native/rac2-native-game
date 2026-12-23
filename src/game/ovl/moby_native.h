// The game's side of the MRP's native mobys (runtime/mrp/moby_native.h): what the draw loop and the skinning tell of each moby,
// put together for the moby's mark (moby_native.cpp).
#ifndef RAC2_GAME_MOBY_NATIVE_H
#define RAC2_GAME_MOBY_NATIVE_H

#include <cstdint>

namespace rac2::game {

// (ports.cpp, after moby_scene_init) on when RAC2_MRP_MOBYS asks: the draw observer chained after the scene's
void moby_native_init();
// (moby_scene_begin_frame) a frame's drawing starts
void moby_native_begin_frame();
// (the skinning's skip, MobySkip::next) false when ring record `rec` cannot be drawn natively without its skinning: a part without
// its asset or not resolved (it reads a VU0 matrix or a vertex another record wrote), a record over 255 parts, the assets not read yet
bool moby_native_record_drawable(uint32_t rec);
// (MobySkip::next) ring record `rec`'s skinning is skipped
void moby_native_skipped(uint32_t rec);

}  // namespace rac2::game

#endif
