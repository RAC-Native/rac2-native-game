// See ports.h.
#include "game/ports.h"

#include <runtime/recomp/rc_oracle.h>

namespace rac2::game {

void ports_register() {
    using rc::Ret;
    rc::register_port("core", 0x001163b0u, rand_, "rand", Ret::Int);
    rc::register_port("level22", 0x002f3d60u, vec3_set_length, "vec3_set_length", Ret::None);
}

}  // namespace rac2::game
