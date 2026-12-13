#ifndef RAC2_GAME_HERO_HERO_H
#define RAC2_GAME_HERO_HERO_H
// The hero's block, by rac1-native's names (its src/game/hero/hero.h at dad0add0; docs/native.md stage C):
// `hero_view()` reads and writes its fields by name, as rac1's does (hero_view().vec_140.ref(), .ee_addr()). The block is
// the player block of the resident code (the images' table's `debug_pos`, L1 0x189e20 in every image; rac1's 0x13f350),
// EE memory only. RAC2's layout is its own under rac1's names: a field is listed when a port uses it, its offset read
// from RAC2's code and tools/xmatch's data map (the comment says where). RAC2's block has 0x10 more bytes than rac1's
// before +0x140.
#include "game/fpu.h"
#include "game/image_table.h"

#include <runtime/kernel/vu0.h>
#include <runtime/recomp/rc_runtime.h>

#include <cstdint>
#include <type_traits>

namespace rac2::game {

namespace hero_detail {
// the block's EE address (rac1's g::PLAYER)
[[gnu::always_inline]] inline uint32_t ee_base() { return image_row("hero").g.debug_pos; }
}  // namespace hero_detail

// A scalar field of the hero's block (T its type), through the EE access the original uses.
template <typename T>
class HeroScalar {
public:
    [[gnu::always_inline]] constexpr explicit HeroScalar(uint32_t off) : off_(off) {}
    HeroScalar(const HeroScalar&) = delete;
    HeroScalar(HeroScalar&&) = delete;
    [[gnu::always_inline]] operator T() const {
        if constexpr (std::is_same_v<T, float>) return fpu::lwc1(ee_addr());
        else return rc::rd<T>(ee_addr());
    }
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_base() + off_; }

private:
    uint32_t off_;
};

// A vector field of the hero's block (its components the lanes' floats).
class HeroVec4 {
public:
    [[gnu::always_inline]] constexpr explicit HeroVec4(uint32_t off) : x(off), y(off + 4), z(off + 8), w(off + 12), off_(off) {}
    HeroScalar<float> x, y, z, w;
    HeroVec4(const HeroVec4&) = delete;
    HeroVec4(HeroVec4&&) = delete;
    // the vector's host reference into EE memory (rac1's V())
    [[gnu::always_inline]] Vec4& ref() const { return *reinterpret_cast<Vec4*>(ee_detail::g_ram + ee_addr()); }
    [[gnu::always_inline]] uint32_t ee_addr() const { return hero_detail::ee_base() + off_; }

private:
    uint32_t off_;
};

struct HeroView {
    // his position: rac1's +0x80, RAC2's too (camera_accept's lui 0x19 / -0x6160, L1 0x189ea0; xmatch maps rac1's 0x13f3d0 to it)
    static constexpr HeroVec4 pos{0x80};
    // his rotation as Euler angles (z: his yaw): rac1's +0x90, RAC2's too (camera_track's lwc1 0x98 of L1 0x189e20)
    static constexpr HeroVec4 rot{0x90};
    // his state (rac1's +0x2084): RAC2's +0x2294 (camera_track's lw 0x2294(s4) compared with 0x11, as rac1's)
    static constexpr HeroScalar<int32_t> state{0x2294};
    // his sub-state (rac1's +0x208c): RAC2's +0x229c (camera_masks' lw 0x229c(a1) compared with 0x11, as rac1's)
    static constexpr HeroScalar<int32_t> substate{0x229c};
    // the height of the water he is in (rac1's +0x2f0): RAC2's +0x330 (camera_masks' lwc1 0x330(a0) against the view's z)
    static constexpr HeroScalar<float> water_z{0x330};
    // rac1's +0x12e4 .. +0x12ec (camera_masks' flags, in rac1's order): RAC2's +0x1494 .. +0x149c (lbu 0x1494 .. 0x149c(a1))
    static constexpr HeroScalar<uint8_t> byte_12e4{0x1494};
    static constexpr HeroScalar<uint8_t> byte_12e5{0x1495};
    static constexpr HeroScalar<uint8_t> lava{0x1496};
    static constexpr HeroScalar<uint8_t> quicksand{0x149b};
    static constexpr HeroScalar<uint8_t> byte_12ec{0x149c};
    // rac1's +0x560 / +0x570 (roles unknown; the rail he rides, compared with a rail's +0x10, and a word tested 0): RAC2's
    // +0x630 / +0x640 (camera_accept's 0x630(a2) / 0x640(a2), a2 the block)
    static constexpr HeroScalar<int32_t> word_560{0x630};
    static constexpr HeroScalar<int32_t> word_570{0x640};
    // rac1's +0x2284 (role unknown; the camera type id he asks for): RAC2's +0x24a0 (camera_accept's 0x24a0(a2))
    static constexpr HeroScalar<int32_t> word_2284{0x24a0};
    // his moby (rac1's +0x2080, whose matrix rows +0xc0 .. +0xe0 hero_rows reads): RAC2's +0x2290 (camera_trans_hero_angles'
    // lw a1, 0x2290(s2), s2 the block)
    static constexpr HeroScalar<uint32_t> moby{0x2290};
    // the moby he rides (rac1's `riding_moby`, +0x964) and the one he swings from or rides in state 0x2b (`riding_moby_2`,
    // +0x994): RAC2's +0xaa4 / +0xad4 (cam7_init's and cam7_update's lw 0xaa4 / 0xad4 of L1 0x189e20)
    static constexpr HeroScalar<uint32_t> riding_moby{0xaa4};
    static constexpr HeroScalar<uint32_t> riding_moby_2{0xad4};
    // the swing rope's rest length (rac1's `swing_rope_rest`): RAC2's +0xae0 (cam7_track's lwc1 0xae0(a1))
    static constexpr HeroScalar<float> swing_rope_rest{0xae0};
    // rac1's +0x9ac (role unknown; the yaw cam7_init starts from): RAC2's +0xaec (its lwc1 0xaec(s4))
    static constexpr HeroScalar<float> float_9ac{0xaec};
    // rac1's +0x140 (role unknown): RAC2's +0x150 (camera_trans_end_from_start's lui 0x19 / -0x6090, L1 0x189f70; xmatch maps
    // rac1's 0x13f490 to it, 7 / 9 votes)
    static constexpr HeroVec4 vec_140{0x150};
    // +0x20 (L1 0x189e40): camera_update's override takes the view's up from it
    static constexpr HeroVec4 vec_20{0x20};
    // his up vector (rac1's `up`): camera_orbit's third cross operand, L1 0x18a0e0 (lui 0x19 - 0x5f20)
    static constexpr HeroVec4 up{0x2c0};
};
[[gnu::always_inline]] inline HeroView hero_view() { return {}; }

}  // namespace rac2::game

#endif  // RAC2_GAME_HERO_HERO_H
