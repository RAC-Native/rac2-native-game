#pragma once
#include <game/image_table.h>
#include <rac/logic/crate_fields.h>

namespace rac2::game::crate {

// L1 391080, 3918d0. The path table and slot words have fixed deltas
// from these globals over all 27 images.
struct Game : logic::CrateFields {
    static constexpr moby::Field<uint16_t> top_flags{0x3e};
    static constexpr uint32_t kLinks = 0xa0, kSlots = 0x1a73e0, kPaths = 0x1fe180;
    static constexpr uint32_t kQuarterTurn = 0x3fc90fdc, kKill = 0x01000000;
    static uint32_t at(uint32_t ref) {
        const auto& g = image_table()->g;
        return ref == kSlots ? g.screen_h + 0x9c : g.debug - 0x12e4;
    }
    static uint32_t frame() { return ee_read<uint32_t>(image_table()->g.anim_sound_frame); }
    static Path path(int i) { return {ee_read<uint32_t>(at(kPaths) + 4 * i)}; }
    struct Calls;
};
using Box = moby::Moby<Game>;
using Vars = logic::Crate<Game>::Vars;
struct LocalCrate final : logic::CrateBehaviour<Game> {
    using logic::CrateBehaviour<Game>::Hit;
    void update(Object m, Calls& calls) const override;
    static void start(Object m, Calls& calls);
};

} // namespace rac2::game::crate
