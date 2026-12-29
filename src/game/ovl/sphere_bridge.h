#pragma once
#include "update.h"
#include <rac/moby/gap.h>
#include <cstring>

namespace rac2::game::sphere_bridge {

// L8 31f288. Only four levels use the sphere query.
// There is no level 1 address to use as an anchor.
inline uint32_t gap_site(const ImageTable& t) {
    if (!std::strcmp(t.image, "level00")) return 0x312188;
    if (!std::strcmp(t.image, "level08")) return 0x31f288;
    if (!std::strcmp(t.image, "level19")) return 0x30fd70;
    if (!std::strcmp(t.image, "level21")) return 0x318b00;
    return 0;
}

inline void gap(rc::Ctx& c) {
    using Object = rac2::moby::Moby<rac2::moby::ObjectFields>;
    c.fpr[0] = rac2::moby::moby_sphere_gap(Object(c.r32(4)), Object(c.r32(5)), rc::vu0_xfer(false),
                                          [] { rc::vu0_sync(); }, c.gpr[1].hi);
    c.gpr[1] = rc::sqc2(1);
}

inline void install() { register_update_copies(gap_site, gap, "moby_sphere_gap", rc::Ret::Float); }

}  // namespace rac2::game::sphere_bridge
