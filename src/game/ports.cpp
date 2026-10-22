// See ports.h.
#include "game/ports.h"

#include <runtime/recomp/rc_oracle.h>
#include <runtime/vu/vu1.h>

namespace rac2::game {

void ports_register() {
    using rc::Ret;
    rc::register_port("core", 0x001163b0u, rand_, "rand", Ret::Int);
    rc::register_port("level22", 0x002f3d60u, vec3_set_length, "vec3_set_length", Ret::None);
    // the VU1 programs (the code's hash as tools/codegen/vu registers it; the second range the start runs through)
    vu1::register_hand_port(0xe69a22593ba80e82ull, 0x000, 0x123, 754, 0xf5960e4b4a282ec6ull, 1u << 13, vu1_tie_instance, "tie instance");
}

}  // namespace rac2::game
