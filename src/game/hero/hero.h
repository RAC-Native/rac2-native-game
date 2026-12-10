#ifndef RAC2_GAME_HERO_HERO_H
#define RAC2_GAME_HERO_HERO_H
// The hero's block, by rac1-native's names (its src/game/hero/hero.h at dad0add0; docs/native.md stage C):
// `hero_view()` reads and writes its fields by name, as rac1's does (hero_view().vec_140.ref(), .ee_addr()). The block is
// the player block of the resident code (the images' table's `debug_pos`, L1 0x189e20 in every image; rac1's 0x13f350),
// EE memory only. RAC2's layout is its own under rac1's names: a field is listed when a port uses it, its offset read
// from RAC2's code and tools/xmatch's data map (the comment says where). RAC2's block has 0x10 more bytes than rac1's
// before +0x140.
#include "game/image_table.h"

#include <runtime/kernel/vu0.h>
#include <runtime/recomp/rc_runtime.h>

#include <cstdint>

namespace rac2::game {

namespace hero_detail {
// the block's EE address (rac1's g::PLAYER)
[[gnu::always_inline]] inline uint32_t ee_base() { return image_row("hero").g.debug_pos; }
}  // namespace hero_detail

// A vector field of the hero's block.
class HeroVec4 {
public:
    [[gnu::always_inline]] constexpr explicit HeroVec4(uint32_t off) : off_(off) {}
    HeroVec4(const HeroVec4&) = delete;
    HeroVec4(HeroVec4&&) = delete;
    // the vector's host reference into EE memory (rac1's V())
    [[gnu::always_inline]] Vec4& ref() const { return *reinterpret_cast<Vec4*>(ee_detail::g_ram + ee_addr()); }
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_base() + off_; }

private:
    uint32_t off_;
};

struct HeroView {
    // rac1's +0x140 (role unknown): RAC2's +0x150 (camera_trans_end_from_start's lui 0x19 / -0x6090, L1 0x189f70; xmatch maps
    // rac1's 0x13f490 to it, 7 / 9 votes)
    static constexpr HeroVec4 vec_140{0x150};
};
[[gnu::always_inline]] inline HeroView hero_view() { return {}; }

}  // namespace rac2::game

#endif  // RAC2_GAME_HERO_HERO_H
