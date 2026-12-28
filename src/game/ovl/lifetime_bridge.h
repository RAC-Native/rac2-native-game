#pragma once
#include "translated_calls.h"
#include "update.h"
#include <game/image_table.h>
#include <rac/moby/layout.h>
#include <rac/moby/lifetime.h>

namespace rac2::game::lifetime_bridge {

using Object = rac2::moby::Moby<rac2::moby::Rac2>;

struct RetireCalls {
    TranslatedCalls& calls;
    void move_grid(Object m, uint32_t rect, uint32_t frame) {
        auto& c = calls.cpu;
        c.set32(2, int32_t(frame));
        c.gpr[3].lo = c.gpr[4].lo;
        c.set32(4, m.address());
        c.set32(5, int32_t(rect));
        calls.link(0x4c);
        moby_grid_move(c);
    }
};

// L1 306250. The first dynamic slot follows the list pointer at 1b255c.
inline void retire(rc::Ctx& c) {
    const auto& t = image_row("moby_retire");
    TranslatedCalls calls(c, t.f.moby_retire);
    TranslatedCalls::Frame frame(calls, 16, 0, 0);
    RetireCalls hooks{calls};
    rac2::moby::moby_retire(Object(c.r32(4)), {t.g.moby_list + 4, t.g.anim_sound_frame}, hooks);
}

inline void install() {
    register_update_copies([](const ImageTable& t) { return t.g.anim_slot_roots ? t.f.moby_retire : 0; }, retire, "moby_retire");
}

}  // namespace rac2::game::lifetime_bridge
