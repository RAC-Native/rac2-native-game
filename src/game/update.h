// The game update's hand ports (docs/native-update.md): the mobys' per-frame update and what it spends its time in, every
// level's copy through the images' table (image_table.h; the front end's moby code is laid out otherwise: not ported there).
#ifndef RAC2_GAME_UPDATE_H
#define RAC2_GAME_UPDATE_H

#include "game/image_table.h"

#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu_interpreter.h>

#include <cstdint>

namespace rac2::game {

// update_vu0.cpp: VU0's angle program (micro 0x190 .. 0x1ed) as straight C++, and its EE callers
void vu0_sin_cos(VUState& s, bool cos);  // micro 0x192 (sin) / 0x190 (cos) of vf1.x
void vu0_euler_rows(VUState& s);         // micro 0x1a3: vf20..vf23 the rotation of the angles vf1.xyz
void vu0_run_angles(uint32_t start);     // one of the three on VU0's state (RAC2_UPDATE_VU0_CHECK=1: checked against the program)
void vu0_cos(rc::Ctx& c);
void vu0_sin(rc::Ctx& c);
void euler_rows(rc::Ctx& c);
void euler_matrix(rc::Ctx& c);
void update_vu0_register();

// update_mobys.cpp: the mobys' update loop, their visible queue, animation step and transform
void moby_updates(rc::Ctx& c);
void moby_visible_queue(rc::Ctx& c);
void moby_anim_advance(rc::Ctx& c);
void moby_transform(rc::Ctx& c);
void moby_transform_kept(rc::Ctx& c);
void update_mobys_register();

// update_joints.cpp: the joint chains' pose (native)
void moby_pose_masked(rc::Ctx& c);
// update_pose.cpp: the joints' local pose and chains, the grid's filing, the collision tests (kept instruction for instruction)
void moby_pose_local(rc::Ctx& c);
void moby_chain_pose(rc::Ctx& c);
void moby_chain_points_pose(rc::Ctx& c);
void moby_grid_move(rc::Ctx& c);
void grid_bits_free(rc::Ctx& c);
void grid_bits_alloc(rc::Ctx& c);
void mobys_in_sphere(rc::Ctx& c);
void capsule_collide_v(rc::Ctx& c);
void sphere_mesh_collide(rc::Ctx& c);
void update_pose_register();

// a port registered over every level's copy (the table's address, 0 where the image has none) unless RAC2_GENERATED names it
void register_update_copies(uint32_t (*addr)(const ImageTable&), rc::Fn port, const char* name);
// all of them (ports.cpp)
void update_register();

}  // namespace rac2::game

#endif
