// See ports.h.
#include "game/ports.h"

#include <runtime/recomp/rc_oracle.h>

namespace rac2::game {

void ports_register() {
    using rc::Ret;
    rc::register_port("core", 0x001163b0u, rand_, "rand", Ret::Int);
}

}  // namespace rac2::game
