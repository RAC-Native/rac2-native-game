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

// dma_send.cpp: the engine's DMA kicks (proved by the port checker, RAC2_PORT_CHECK)
void dma_send(Ctx& c);
void gif_send(Ctx& c);
void vif0_send(Ctx& c);
void dma_send_selftest_register();  // (testing, RAC2_PORT_CHECK_SELFTEST=1: these and rand broken on purpose, in their place)

// vu1_tie.cpp: the tie program's instance draw (VU1)
bool vu1_tie_instance(VUState& s, const std::function<void(uint32_t)>& kick);

// vu1_shrub.cpp: the shrub program's instance draw (VU1)
bool vu1_shrub_instances(VUState& s, const std::function<void(uint32_t)>& kick);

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
// moby_pass.cpp: the moby pass's frame (its start, end, and moby_draw_list), every image's copy
void moby_pass(Ctx& c);
void moby_pass_start(Ctx& c);
void moby_pass_end(Ctx& c);
void moby_draw_list(Ctx& c);
void moby_pass_register();

// All of them in place of the generated functions (after the images are registered).
void ports_register();

}  // namespace rac2::game

#endif
