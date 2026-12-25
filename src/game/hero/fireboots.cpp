// See fireboots.h. The addresses are the resident data's, the same in every level.
//
// The boots are asked for as the game asks for its own (the hero's +0x22c8, a word a place: the hand, the feet, the head, the
// back). That path does not look at the items owned, so none is given. The two words a save keeps of the boots worn are put back to
// what they held as soon as the game has changed them: a save made with the option on is one made without it, and the Charge
// Boots' dash, which reads one of them, still works.
//
// The trail is the boots' own update function (level02 0x3bbf08): while the fire button of what he holds is down it lays points of fire
// behind him, and a closed loop of them sets off a blast in its middle. The hero clears the update of every pair he puts on
// (level02 0x2b353c), so in the game it never runs: it is put back here, on one of the two, from the level's own table.
#include "game/hero/fireboots.h"

#include "game/image_table.h"

#include <runtime/recomp/rc_runtime.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace rac2::game {

namespace {

using rc::rd;
using rc::wr;

constexpr uint32_t kWorn = 0x00189e20 + 0x1298;   // the item on his feet
constexpr uint32_t kAsked = 0x00189e20 + 0x22cc;  // the item asked for there, 0 none
constexpr uint32_t kSaved = 0x001a739c;           // the boots worn, in the save (the places' items from 0x1a7398)
constexpr uint32_t kSavedStart = 0x001a7a24;      // those a loaded save starts with, a halfword
constexpr uint32_t kFireboots = 0x23, kPlain = 0x34, kCharge = 0x36;
constexpr uint32_t kBoot = 0x00189e20 + 0x1270;  // the moby of the first of the two on his feet
constexpr uint32_t kClass = 2080;                 // the Fireboots' model
constexpr uint32_t kMobyUpdate = 0x64, kMobyClass = 0xaa;

std::atomic<bool> g_on{false};
// (the game's thread) his own pair, under the Fireboots, and what the two saved words held with it (0 until he has changed boots)
uint32_t g_own = kPlain, g_saved = 0;
uint16_t g_saved_start = 0;

// The class's update in this level, 0 when the level does not have it. As a moby made reads it (level02 0x314268): the class's
// slot, a byte a class; the slots' classes, a halfword each; their updates, a word each. The three are at a fixed distance
// from a block the images' table has (the same in the 27 levels), and the slot's class is checked.
uint32_t class_update(const ImageTable& t) {
    const uint32_t slots = t.g.skin_regs - 0x3fa0;
    const uint32_t slot = rd<uint8_t>(slots + kClass);
    if (rd<uint16_t>(slots - 0x1e0 + 2 * slot) != kClass) return 0;
    return rd<uint32_t>(slots - 0x5a0 + 4 * slot);
}

// The trail on: the update given back to the boot that lost it
void light(bool trace) {
    const uint32_t boot = rd<uint32_t>(kBoot);
    const ImageTable* t = image_table();
    if (boot == 0 || t == nullptr || rd<uint16_t>(boot + kMobyClass) != kClass || rd<uint32_t>(boot + kMobyUpdate) != 0) return;
    const uint32_t update = class_update(*t);
    if (update == 0) return;
    wr<uint32_t>(boot + kMobyUpdate, update);
    if (trace) std::fprintf(stderr, "[weapon] boots: the trail's update %08x\n", update);
}

}  // namespace

void fireboots_set(bool on) { g_on.store(on, std::memory_order_relaxed); }

void fireboots_frame(bool can_change) {
    static const bool trace = std::getenv("RAC2_WEAPON_TRACE") != nullptr;
    const uint32_t worn = rd<uint32_t>(kWorn);
    // Once they are on, the saved words get back what they held. Not before: the game writes the word as it takes the request, then
    // makes the new pair from it (level02 0x2b34c8).
    if (worn != 0 && worn != kPlain && worn != kCharge) {
        if (rd<uint32_t>(kSaved) == kFireboots) wr<uint32_t>(kSaved, g_saved);
        if (rd<uint16_t>(kSavedStart) == kFireboots) wr<uint16_t>(kSavedStart, g_saved_start);
    }
    if (worn == kFireboots) light(trace);
    if (!can_change || rd<uint32_t>(kAsked) != 0 || rd<uint32_t>(kSaved) == kFireboots) return;  // (the last: they are being changed)
    const bool on = g_on.load(std::memory_order_relaxed);
    if (on && (worn == kPlain || worn == kCharge)) {
        g_own = worn, g_saved = rd<uint32_t>(kSaved), g_saved_start = rd<uint16_t>(kSavedStart);
        wr<uint32_t>(kAsked, kFireboots);
    } else if (!on && worn == kFireboots) {
        wr<uint32_t>(kAsked, g_own);
    } else {
        return;
    }
    if (trace) std::fprintf(stderr, "[weapon] boots: item %u worn, %u asked for\n", worn, rd<uint32_t>(kAsked));
}

}  // namespace rac2::game
