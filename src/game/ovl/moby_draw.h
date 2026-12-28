// The moby pass's draw loop (moby_draw.cpp) and what it tells the host per moby drawn: the draw observer (rac1-native's
// g_moby_draw_observer, its render/mrp_scene.cpp's source) and the frame's moby scene the MRP's moby renderer draws
// from (moby_scene.cpp).
#ifndef RAC2_GAME_MOBY_DRAW_H
#define RAC2_GAME_MOBY_DRAW_H

#include "game/image_table.h"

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

// (render_frame, for the frame's moby pass) the game's own shadows under the mobys not drawn, the sun's are in their place: docs/mrp-sun.md
extern bool g_moby_no_shadows;

// Level of Detail (moby_lod.cpp; Options > Graphics, the debug tools' Rendering tab, RAC2_LOD): 0 the original, 1..99 the
// distances scaled by lod_scale(), 100 no limit. Read by the draw loop at each pass's start.
void set_lod(int v);
int lod();
// a value's scale: 1 at 0, 16^(v / 100) between, 0 (no limit) at 100 (rac1-native's mrp_lod_scale)
float lod_scale(int v);
// (the draw loop's hooks: moby_lod.cpp)
void moby_lod_begin(std::uint32_t a3, std::uint32_t cur, std::uint32_t limit);
void moby_lod_end(std::uint32_t cur);
// (the near-end check's: the last moby pass's cursor at its start, its scaled mobys' bytes)
void moby_lod_last_pass(std::uint32_t& start, std::uint32_t& scaled_bytes);
// the frame's last packet checked against the packet buffer's end (moby_pass.cpp; at render_frame's end)
void packet_tail_check(const ImageTable::Globals& g);
void moby_lod_dist(rc::Ctx& c);
void moby_lod_test(rc::Ctx& c);
void moby_lod_out(rc::Ctx& c);
void moby_lod_reset();
void moby_lod_far(rc::Ctx& c);
// (the world culls' hooks: world_lod.cpp)
void world_lod_tie_begin();
void world_lod_tie_class(rc::Ctx& c);
void world_lod_tie_inst(rc::Ctx& c);
void world_lod_shrub_begin();
void world_lod_shrub_inst(rc::Ctx& c);
void world_lod_shrub_far_class(rc::Ctx& c);
void world_lod_shrub_far_inst(rc::Ctx& c);
void world_lod_tfrag_begin();
void world_lod_tfrag_dist(rc::Ctx& c);
void world_lod_tfrag_bands(rc::Ctx& c);
void world_lod_tfrag_morph(rc::Ctx& c);
unsigned lod_parts();  // (testing: RAC2_LOD_PARTS)

// The frame's moby scene: per moby drawn, the observer's record with what the MRP needs of the moby itself, gathered
// while the frame is drawn (a frame is a moby pass: moby_pass_start's port starts one; the front end's menus draw
// their mobys with a pass too). RAC2_MOBY_SCENE=1 records it; =stats also prints a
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
    std::vector<float> joints;           // its joints as posed for the skinning (16 floats, 4 rows, each; the pose observer's)
};
// The pose observer (rac1-native's g_moby_pose_observer; moby_joints.cpp): a record's joints just posed on the
// scratchpad (0x40 bytes a joint from 0x70000000, their count at the record's +0x10), before the skinning reads them.
using MobyPoseObserver = void (*)(uint32_t rec);
extern MobyPoseObserver g_moby_pose_observer;

// The skip of the EE's work only the GS path reads (rac1-native's g_moby_mrp_skip), for when the MRP draws the mobys:
// On by default with the MRP's native mobys (RAC2_RENDERER=mrp, RAC2_MRP_MOBYS=native: the skinning only; RAC2_MOBY_SKIP=0 keeps
// it); off with the replica drawing the mobys. RAC2_MOBY_SKIP=1 skips the skinning (its output is the moby chains' vertices) and the texture slots (the class
// packets' TEX0); =verify runs the skinning and checks the next record the skip would have taken. RAC2_MOBY_SKIP_PARTS
// (hex: 1 the skinning, 2 the texture slots; default 3). It needs the moby scene (the draw loop's records): on with it.
// The skinning's part only with the GS path not running the moby chains (the MRP drawing them): the replica's VU1 moby
// program reads the vertices the skinning did not write, and the run stops (docs/image-table.md).
struct MobySkip {
    bool skinning = false, slots = false, verify = false;
    uint64_t ok = 0, bad = 0, unknown = 0;  // (verify: the next records right, wrong; records the scene did not know)
    uint64_t skipped = 0, shadows = 0;      // (the records skipped, of them with a shadow mesh)
    uint64_t kept_drawable = 0, kept_shadow = 0;  // (the records skinned: the MRP cannot draw it or the one after; its shadow mesh not the reference's)
    uint32_t next(uint32_t rec);            // the record after `rec`, 0 when unknown (the skinning then runs)
    void checked(uint32_t predicted, uint32_t actual);
};
extern MobySkip g_moby_skip;
void moby_joints(rc::Ctx& c);
void moby_skin_all(rc::Ctx& c);
void moby_pose(rc::Ctx& c);
void moby_joints_register();

void moby_scene_init();
void moby_scene_begin_frame();
const std::vector<MobySceneEntry>& moby_scene();

}  // namespace rac2::game

#endif
