// See ports.h.
#include "game/ports.h"
#include "game/vu1_moby.h"

#include <runtime/recomp/rc_oracle.h>
#include <runtime/vu/vu1.h>

namespace rac2::game {

void ports_register() {
    using rc::Ret;
    rc::register_port("core", 0x001163b0u, rand_, "rand", Ret::Int);
    rc::register_port("level22", 0x002f3d60u, vec3_set_length, "vec3_set_length", Ret::None);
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
}

}  // namespace rac2::game
