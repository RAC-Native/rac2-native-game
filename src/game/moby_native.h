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
// (moby_skin.cpp) the skinning of ring record `rec` starts: its pose on the scratchpad
void moby_native_skin(uint32_t rec);

}  // namespace rac2::game

#endif
