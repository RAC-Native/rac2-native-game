#pragma once
#include "update.h"
#include <game/image_table.h>
#include <rac/moby/animation.h>
#include <rac/moby/layout.h>
#include <runtime/recomp/rc_runtime.h>

namespace rac2::game::animation_bridge {

using Object = rac2::moby::Moby<rac2::moby::Rac2>;

// orig: L1 0x003062a8. The 16 captured poses precede their root table
// in all 27 levels. Neither table is present in the two front ends.
inline void frames(rc::Ctx& c) {
    const auto& g = image_row("moby_anim_frames").g;
    const auto p = rac2::moby::moby_anim_frames(Object(c.r32(4)), g.anim_slot_roots - 0x8000);
    c.gpr[8].lo = c.gpr[4].lo;
    c.set32(2, p.second_entry);
    c.set32(3, p.second);
    c.set32(4, p.second_slot);
    c.set32(5, p.second_offset);
    if (!p.captured) {
        c.set32(6, p.first_offset);
        c.set32(7, p.first);
    }
}

inline void install() {
    register_update_copies([](const ImageTable& t) -> uint32_t {
        return t.g.anim_slot_roots ? t.f.moby_retire + 0x58 : 0;
    }, frames, "moby_anim_frames");
}

}  // namespace rac2::game::animation_bridge
