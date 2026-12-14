// RAC2's world handed to the engine's native renderer (rac-engine src/rac/facade/scene.h, docs/native.md): the levels' ties read
// from the game's tables as plain data. Off by default; by RAC2_NATIVE_WORLD:
//   draw    the ties drawn by the engine inside the GS's picture (with RAC2_GS_DEVICE=facade and an engine that has the scene's
//           marker, else the game's): the game's two chains of them not made, a marker in their place, their colours taken as
//           the game lights them. A level whose classes or textures are not found in the assets: the game's, and said
//   check   the engine's choice of ties (rac::scene::cull_world) against the game's own cull, each frame: a line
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
extern bool g_tie_draw;  // (the frame's ties are the engine's)
// (the pass, after the cull) the number of the scene that draws the frame's ties; 0: the game draws them
uint32_t tie_draw(const game::ImageTable& t);
void tie_lit_note(uint32_t record, uint32_t spr);
// (the lighting) `record`'s colours are lit: at +0x2000 of the scratchpad's address `spr`, the special one at +0x27fc
inline void tie_lit(uint32_t record, uint32_t spr) {
    if (g_tie_draw) tie_lit_note(record, spr);
}
void tie_draw_end();  // (the lighting is over)
// (the cull, at its choice of an instance's detail) `record`: the instance's
inline void tie_chosen(uint32_t record, int detail, bool morphs) {
    if (g_tie_check) tie_note(record, detail, morphs);
}
#else
inline void tie_cull_begin() {}
inline void tie_cull_end(const game::ImageTable&) {}
inline void tie_chosen(uint32_t, int, bool) {}
inline uint32_t tie_draw(const game::ImageTable&) { return 0; }
inline void tie_lit(uint32_t, uint32_t) {}
inline void tie_draw_end() {}
#endif

}  // namespace rac2::native

#endif
