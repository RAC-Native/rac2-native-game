// See ports.h.
#include "game/ovl/animation_bridge.h"
#include "game/ovl/lifetime_bridge.h"
#include "game/ovl/colour_bridge.h"
#include "game/ovl/sphere_bridge.h"
#include "game/ovl/world_bridge.h"
#include "game/ovl/contact_bridge.h"
#include "game/ovl/moby_draw.h"
#include "game/ovl/moby_native.h"
#include "game/ports.h"

#include "game/hero/weapon_step.h"
#include "game/ovl/update.h"
#include "game/render/vu1_moby.h"

#include <runtime/recomp/rc_oracle.h>
#include <runtime/vu/vu1.h>

#ifdef RAC2_FOLDED
namespace rac2::rc::img_fold {
void fold_select(const char* image);  // (the generated code's fold/select.cpp)
}
#endif

namespace rac2::game {
void crate_register();

void ports_register() {
#ifdef RAC2_FOLDED
    rc::set_image_select(&rc::img_fold::fold_select);
#endif
    using rc::Ret;
    rc::register_port("core", 0x001163b0u, rand_, "rand", Ret::Int);
    rc::register_port("level22", 0x002f3d60u, vec3_set_length, "vec3_set_length", Ret::None);
    vu0_helpers_register();
    draw_vu0_register();
    rc::register_port("core", 0x00127220u, dma_send, "dma_send", Ret::Int);
    rc::register_port("core", 0x00126108u, gif_send, "gif_send", Ret::Int);
    rc::register_port("level01", 0x003712d8u, vif0_send, "vif0_send", Ret::None);
    dma_send_selftest_register();
    moby_skin_register();
    render_frame_register();
    render_view_register();
    moby_pass_register();
    moby_draw_loop_register();
    moby_joints_register();
    world_shrub_register();
    world_tfrag_register();
    world_tie_register();
    collision_register();
    update_register();  // (the game update: docs/native-update.md)
    animation_bridge::install();
    lifetime_bridge::install();
    colour_bridge::install();
    sphere_bridge::install();
    world_bridge::install();
    contact_bridge::install();
    crate_register();
    camera_register();  // (the camera: docs/native.md stage C)
    camera_types_register();
    weapon_step_register();  // (the PC's next / previous weapon)
    moby_scene_init();
    moby_native_init();  // (after the scene: its observer chained after the scene's)
    // the VU1 programs (the code's hash as tools/codegen/vu registers it; the second range the start runs through)
    vu1::register_hand_port(0xe69a22593ba80e82ull, 0x000, 0x123, 754, 0xf5960e4b4a282ec6ull, 1u << 13, vu1_tie_instance, "tie instance");
    // (the shrub draw keeps vi11 / vi12, the class; vf17 / vf28, the buffers; vf18..vf22 as its pipeline leaves them)
    vu1::register_hand_port(0x617e427100e072d3ull, 0x063, 0, 0, 0, static_cast<uint16_t>(~((1u << 11) | (1u << 12))), vu1_shrub_instances,
                            "shrub instances", (1u << 17) | (0x1fu << 18) | (1u << 28));
    // (the moby draw without clipping: its templates made by running the generated port, vu1::run_original; it keeps every vi,
    // the registers it loads -- vf17..vf24, vf28 -- and vf27, the buffers; vf12's w too, the rest its scratch)
    vu1::register_hand_port(0x7cd6461a1108d0efull, 0x00e, 0x43, 1218, 0x3da36d8b839afe72ull, 0,
                            [](VUState& s, const std::function<void(uint32_t)>& kick) { return moby::draw_e(s, kick, vu1::run_original); },
                            "moby", (0xffu << 17) | (3u << 27));
    // (the MRP's native mobys, runtime/mrp/moby_native.h: the clipping start too, its chunks drawn by the GPU; otherwise the
    // generated port)
    vu1::register_hand_port(0x7cd6461a1108d0efull, 0x00a, 0x43, 1218, 0x3da36d8b839afe72ull, 0,
                            [](VUState& s, const std::function<void(uint32_t)>& kick) { return moby::draw_a(s, kick, vu1::run_original, vu1::run_original_at); },
                            "moby clip", (0xffu << 17) | (3u << 27));
    // (the tfrag program's starts, docs/mrp-roadmap.md: the generated port still runs them, their packets made from records
    // where RAC2_MRP_TFRAG asks; the morphed levels through the emitter 0x45d, the far ones through 0x652)
    for (const uint32_t start : {0x008u, 0x00au, 0x00eu, 0x010u})
        vu1::register_hand_port(0xf42c16b8b9f7e9f8ull, start, 0x45d, 192, 0x8c2ea778b9cb01ceull, 0, vu1_tfrag, "tfrag");
    for (const uint32_t start : {0x006u, 0x00cu, 0x014u})
        vu1::register_hand_port(0xf42c16b8b9f7e9f8ull, start, 0x5fd, 334, 0x1618b07132bac539ull, 0, vu1_tfrag, "tfrag far");
    // (the particles' batch draw, runtime/mrp/fx_particles.h: every register as the program leaves it)
    vu1::register_hand_port(0xfe3067f86e1fab03ull, 0x015, 0, 0, 0, 0, vu1_particles, "particles", ~0u);
}

}  // namespace rac2::game
