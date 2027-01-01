// RAC2's world handed to the engine's native renderer (rac-engine src/rac/facade/scene.h, docs/native.md): the levels' ties read
// from the game's tables as plain data. On by Options > Display > World Renderer (Native, the default in a window), or by RAC2_NATIVE_WORLD:
//   draw    the ties, the shrubs and the ground drawn by the engine inside the GS's picture, at the ties' place in it (with
//           the GS on Vulkan and an engine that has the scene's marker and the `level` module, else the game's): the game's
//           chains of them left out, the ties' colours taken as the game lights them (level_adapter.cpp). A level whose assets
//           are not found: the game's, and said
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
#if RAC2_MATERIALS && RAC2_HAS_NATIVE_DRAW  // (materials.cpp comes with the game's code)
void materials_set(bool detail, bool lights);
bool materials_marked();  // (the game thread; reads the disk) the game or an active mod has lights or materials for a level
#else
inline void materials_set(bool, bool) {}
inline bool materials_marked() { return false; }
#endif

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

// What the engine draws of the world, of a frame
enum Kinds : unsigned { kTies = 1, kShrubs = 2, kGround = 4, kAllKinds = 7 };
#if RAC2_HAS_NATIVE_DRAW
extern bool g_tie_draw;  // (the frame has ties to light for the engine)
// (any thread) the player's World Renderer: on, as RAC2_NATIVE_WORLD=draw, from the next frame. The variable wins when it is set
void world_draw_set(bool on);
// Before the world's passes: `passes`, the kinds the game draws this frame
void world_begin(const game::ImageTable& t, unsigned passes);
bool world_engines(unsigned kind);  // (a pass) the kind is the engine's this frame: its chain is to be left out
// (the ties' pass, after the cull) the number of the scene that draws the frame's world; 0: the game draws all of it
uint32_t tie_draw(const game::ImageTable& t);
void tie_lit_note(uint32_t record, uint32_t spr);
// (the lighting) `record`'s colours are lit: at +0x2000 of the scratchpad's address `spr`, the special one at +0x27fc
inline void tie_lit(uint32_t record, uint32_t spr) {
    if (g_tie_draw) tie_lit_note(record, spr);
}
void tie_draw_end();  // (the lighting is over)
#else
inline void world_draw_set(bool) {}
inline void world_begin(const game::ImageTable&, unsigned) {}
inline bool world_engines(unsigned) { return false; }
inline uint32_t tie_draw(const game::ImageTable&) { return 0; }
inline void tie_lit(uint32_t, uint32_t) {}
inline void tie_draw_end() {}
#endif

}  // namespace rac2::native

#endif
