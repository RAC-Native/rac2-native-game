// The moby pass's draw loop (moby_draw.cpp) and what it tells the host per moby drawn: the draw observer (rac1-native's
// g_moby_draw_observer, its render/mrp_scene.cpp's source) and the frame's moby scene the MRP's moby renderer draws
// from (moby_scene.cpp).
#ifndef RAC2_GAME_MOBY_DRAW_H
#define RAC2_GAME_MOBY_DRAW_H

#include <runtime/recomp/rc_runtime.h>

#include <cstdint>
#include <vector>

namespace rac2::game {

// A moby the draw loop drew, at its skinning record's send (the fromSPR to the ring just started):
struct MobyDraw {
    uint32_t moby;                       // the moby (0x100 bytes)
    uint32_t chain_begin, chain_end;     // its chain parts in the packet buffer [begin, end)
    uint32_t ring;                       // its skinning record's place in the ring (the joints' pass reads it there)
    uint32_t spr_rec;                    // the record on the scratchpad (the fromSPR's source)
    uint32_t qwords;                     // the record's size
    uint32_t far_lod;                    // 1: the far mesh
    uint32_t deferred;                   // 1: the second pass (a moby whose shadow is seen)
    float rows[4][4];                    // the model-to-view rows (VU0's vf15 .. vf18: rotation times scale, then position)
};
using MobyDrawObserver = void (*)(const MobyDraw&);
// null: nothing (the loop does not depend on it)
extern MobyDrawObserver g_moby_draw_observer;

// The draw loop's port (orig L1:0x0030db30) and its registration over every image's copy.
void moby_draw_loop(rc::Ctx& c);
void moby_draw_loop_register();

// The frame's moby scene: per moby drawn, the observer's record with what the MRP needs of the moby itself, gathered
// while the frame is drawn (render_frame's port starts a frame). RAC2_MOBY_SCENE=1 records it; =stats also prints a
// summary every 300 frames.
struct MobySceneEntry {
    MobyDraw draw;
    uint32_t class_ptr;                  // the class (moby +0x24)
    uint32_t flags;                      // moby +0x34
    uint8_t state;                       // moby +0x20
    uint8_t alpha;                       // moby +0x23 (the fade's base)
    uint8_t light_sets[3];               // moby +0x38 .. +0x3a (the light sets and their blend)
    uint32_t colour;                     // moby +0x3c (the tint's bytes)
    float pos[3], scale;                 // moby +0x10, +0x2c
    std::vector<uint8_t> record;         // the skinning record (the lights' colours and directions, the tint, the fade)
};
void moby_scene_init();
void moby_scene_begin_frame();
const std::vector<MobySceneEntry>& moby_scene();

}  // namespace rac2::game

#endif
