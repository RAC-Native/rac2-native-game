// RAC2's world handed to the engine's native renderer (rac-engine src/rac/facade/scene.h, docs/native.md): the levels' ties read
// from the game's tables as plain data. Only a check so far, nothing drawn by it:
//   RAC2_NATIVE_WORLD=check   the engine's choice of ties (rac::scene::cull_world) against the game's own cull, each frame: a line
//                             on stderr when they differ in another way than the last, and every 600 frames
// Built when the engine has its scene module (CMakeLists.txt, rac2_native_world); without it these calls do nothing.
#ifndef RAC2_NATIVE_WORLD_ADAPTER_H
#define RAC2_NATIVE_WORLD_ADAPTER_H

#include <cstdint>

namespace rac2::game {
struct ImageTable;
}

namespace rac2::native {

#if RAC2_HAS_NATIVE_WORLD
extern bool g_tie_check;  // (the frame's cull is being noted)
void tie_cull_begin();
void tie_cull_end(const game::ImageTable& t);
void tie_note(uint32_t record, int detail, bool morphs);
// (the cull, at its choice of an instance's detail) `record`: the instance's
inline void tie_chosen(uint32_t record, int detail, bool morphs) {
    if (g_tie_check) tie_note(record, detail, morphs);
}
#else
inline void tie_cull_begin() {}
inline void tie_cull_end(const game::ImageTable&) {}
inline void tie_chosen(uint32_t, int, bool) {}
#endif

}  // namespace rac2::native

#endif
