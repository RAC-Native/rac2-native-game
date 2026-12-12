// The hand ports (docs/plan.md, rule 2): one original function each, `// orig: 0xADDR`, proved by the oracle
// (runtime/recomp/rc_oracle.h). Each is listed in ports.cpp and in tools/recomp/overrides.txt.
#ifndef RAC2_GAME_PORTS_H
#define RAC2_GAME_PORTS_H

#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu_interpreter.h>

#include <functional>

namespace rac2::game {

using rc::Ctx;

// libc.cpp: the C library (newlib) the game links
void rand_(Ctx& c);

// vec_math.cpp: the engine's vector math
void vec3_set_length(Ctx& c);
void vu0_helpers_register();  // the engine's small VU0 vector / matrix helpers (vu0_helpers.cpp)
void draw_vu0_register();     // the sky's and the shadow volumes' VU0 leaf routines (draw_vu0.cpp)

// dma_send.cpp: the engine's DMA kicks (proved by the port checker, RAC2_PORT_CHECK)
void dma_send(Ctx& c);
void gif_send(Ctx& c);
void vif0_send(Ctx& c);
void dma_send_selftest_register();  // (testing, RAC2_PORT_CHECK_SELFTEST=1: these and rand broken on purpose, in their place)

// vu1_tie.cpp: the tie program's instance draw (VU1)
bool vu1_tie_instance(VUState& s, const std::function<void(uint32_t)>& kick);

// vu1_shrub.cpp: the shrub program's instance draw (VU1)
bool vu1_shrub_instances(VUState& s, const std::function<void(uint32_t)>& kick);
// vu1_particles.cpp: the particle program's batch draw (VU1)
bool vu1_particles(VUState& s, const std::function<void(uint32_t)>& kick);

// vu1_tfrag.cpp: the tfrag program's starts as the MRP's records (VU1)
bool vu1_tfrag(VUState& s, const std::function<void(uint32_t)>& kick);

// moby_skin.cpp: the moby skinning by the MRP's reference (RAC2_MRP_MOBY=1; 3 checks it)
void moby_skin_register();

// render_frame.cpp: the frame's drawing, every image's copy (image_table.h); RAC2_GENERATED=render_frame keeps them
void render_frame(Ctx& c);
void render_frame_register();
// render_view.cpp: the view's set-up (the camera block's matrices), every image's copy
void render_view_setup(Ctx& c);
void projection_setup(Ctx& c);
void render_view_register();
// ovl/camera.cpp: the camera system's ports (rac1's camera.cpp: ovl/ovl.h), every image's copy
void camera_register();
void camera_types_register();
// moby_pass.cpp: the moby pass's frame (its start, end, and moby_draw_list), every image's copy
void moby_pass(Ctx& c);
void moby_pass_start(Ctx& c);
void moby_pass_end(Ctx& c);
void moby_draw_list(Ctx& c);
void moby_pass_register();
// world_shrub.cpp: the shrub pass (render_frame's flag 8), its cull, packets, lighting and end, every image's copy
void world_shrub_pass(Ctx& c);
void world_shrub_cull(Ctx& c);
void world_shrub_packets(Ctx& c);
void world_shrub_texture_packets(Ctx& c);
void world_shrub_lighting(Ctx& c);
void world_shrub_end(Ctx& c);
void world_shrub_register();
// world_tfrag.cpp: the tfrag pass (render_frame's flag 2) and its parts, every image's copy
void world_tfrag_pass(Ctx& c);
void world_tfrag_cull(Ctx& c);
void world_tfrag_packets(Ctx& c);
void world_tfrag_visible_textures(Ctx& c);
void world_tfrag_texture_packets(Ctx& c);
void world_tfrag_lighting(Ctx& c);
void world_tfrag_end(Ctx& c);
void world_tfrag_register();
// world_tie.cpp: the tie pass (render_frame's flag 4), its parts and RC2's three stages, every image's copy
void world_tie_pass(Ctx& c);
void world_tie_cull(Ctx& c);
void world_tie_packets(Ctx& c);
void world_tie_texture_packets(Ctx& c);
void world_tie_stage_spr(Ctx& c);
void world_tie_chain_a(Ctx& c);
void world_tie_chain_b(Ctx& c);
void tie_chain_sub1(Ctx& c);
void tie_chain_sub2(Ctx& c);
void tie_wait_from_spr(Ctx& c);
void world_tie_lighting(Ctx& c);
// (world_tie_light.cpp) world_tie_lighting's VCALLMS 0x58 / 0x84 / 0xb0: VU0's lighting program native
void tie_light_vcallms(Ctx& c, uint32_t start);
void world_tie_end(Ctx& c);
void world_tie_register();
// collision.cpp: the level's collision tests (rac1's segment_collide_v, sphere_collide_v), every image's copy
void coll_tree_walk(Ctx& c);
void segment_collide_v(Ctx& c);
void sphere_collide_v(Ctx& c);
void sphere_collide_v_kept(Ctx& c);  // (instruction for instruction: collision_native.cpp's for flags & 0x40)
void collision_register();

// All of them in place of the generated functions (after the images are registered).
void ports_register();

}  // namespace rac2::game

#endif
