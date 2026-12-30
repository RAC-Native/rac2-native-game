#pragma once
#include "update.h"
#include <rac/moby/gap.h>

namespace rac2::game::sphere_bridge {

// orig: L8 0x31f288
inline void gap(rc::Ctx& c) {
    using Object = rac2::moby::Moby<rac2::moby::ObjectFields>;
    c.fpr[0] = rac2::moby::moby_sphere_gap(Object(c.r32(4)), Object(c.r32(5)), rc::vu0_xfer(false),
                                          [] { rc::vu0_sync(); }, c.gpr[1].hi);
    c.gpr[1] = rc::sqc2(1);
}

inline void install() {
    register_update_copies([](const ImageTable& t) { return t.f.moby_sphere_gap; }, gap, "moby_sphere_gap", rc::Ret::Float);
}

}  // namespace rac2::game::sphere_bridge
