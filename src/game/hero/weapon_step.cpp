// See weapon_step.h. The addresses are level 1's copy of the code; the data is the resident one, the same in every image.
#include "game/hero/weapon_step.h"

#include "game/hero/fireboots.h"
#include "game/hero/laser_mines.h"
#include "game/image_table.h"

#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/recomp/rc_runtime.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace rac2::game {

namespace {

using rc::rd;
using rc::wr;

constexpr uint32_t kHero = 0x00189e20;        // the hero's block (rac1 0x13f350)
constexpr uint32_t kPlaces = 8;                // the quick select's, of the ring it shows (its items: rc::quick_item), 0 an empty one

// Where the hero could open the quick select (his transitions, 0x2c38a4): the same tests, but for the help's hold and the game's
// option that has it stop the world (the byte 0x1a7bb3, on by default: the ring is then opened elsewhere)
bool can_change() {
    if (rd<uint8_t>(kHero + 0x123c) == 2) return false;
    const uint8_t mode = rd<uint8_t>(kHero + 0x22b4);
    if (mode != 0 && mode != 3) return false;
    const bool free = rd<uint16_t>(kHero + 0x1d2) != 0;
    return (rd<uint8_t>(kHero + 0x22bc) == 0 || free) && (rd<uint8_t>(kHero + 0x22b7) == 0 || free);
}

// The item at a place, with one more after the ring's for the LaserMines when a full ring has no place for them
uint32_t place_item(uint32_t i) {
    if (i < kPlaces) return rc::quick_item(i);
    if (!laser_mines_here()) return 0;
    for (uint32_t k = 0; k < kPlaces; ++k)
        if (rc::quick_item(k) == kLaserMines) return 0;
    return kLaserMines;
}

// The next place (`dir` 1, -1 the one before) with another item than the one in hand, asked for as the quick select asks as it
// closes (0x2ed450: the hero's +0x22c8); the hero puts it in hand when he can
void step(int dir) {
    const uint32_t now = rd<uint32_t>(kHero + 0x1248);
    constexpr uint32_t kAll = kPlaces + 1;
    int at = dir > 0 ? -1 : static_cast<int>(kAll);
    for (uint32_t i = 0; i < kAll; ++i)
        if (place_item(i) == now && now != 0) at = static_cast<int>(i);
    for (int k = 1; k <= static_cast<int>(kAll); ++k) {
        const uint32_t t = static_cast<uint32_t>(at + dir * k + 2 * static_cast<int>(kAll)) % kAll;
        const uint32_t item = place_item(t);
        if (item == 0 || item == now) continue;
        static const bool trace = std::getenv("RAC2_WEAPON_TRACE") != nullptr;
        if (trace) std::fprintf(stderr, "[weapon] %s: item %u in hand, %u asked for (place %u)\n", dir > 0 ? "next" : "previous", now, item, t);
        wr<uint32_t>(kHero + 0x22c8, item);
        return;
    }
}

// At the game's read of the first pad, on its thread
void frame(EeCpu&) {
    static bool was_next = false, was_prev = false;
    static uint32_t last_frame = 0;
    const rc::PadState pad = rc::pad_seen(0);
    const bool next = pad.next_weapon && !was_next, prev = pad.prev_weapon && !was_prev;
    was_next = pad.next_weapon, was_prev = pad.prev_weapon;
    const ImageTable* t = image_table();
    if (t == nullptr || t->image[0] != 'l') return;  // (a front: no hero)
    const uint32_t f = rd<uint32_t>(t->g.anim_sound_frame);  // the game's frames: still while it is paused
    const bool runs = f != last_frame;
    last_frame = f;
    fireboots_frame(runs, rd<uint8_t>(kHero + 0x22b4) == 0 && can_change());  // (mode 3: the pairs on his feet are not changed)
    laser_mines_frame(runs, can_change());
    if (!runs || next == prev || (pad.buttons & rc::kPadTriangle) != 0 || !can_change()) return;  // (Triangle: the ring is open)
    step(next ? 1 : -1);
}

}  // namespace

void weapon_step_register() { rc::pad_set_action_hook(&frame); }

}  // namespace rac2::game
