// See fireboots.h. The addresses are the resident data's, the same in every level.
//
// The boots are asked for as the game asks for its own (the hero's +0x22c8, a word a place: the hand, the feet, the head, the
// back). That path does not look at the items owned, so none is given.
//
// A save made with the option on is one made without it. What a save holds of the boots:
//  - the pair chosen: the game writes the one asked for, takes the old pair off and makes the new one from that word, two frames in
//    all. The word is then put back to what it held (the Charge Boots' dash reads it too). A game held in those two frames (the
//    pause menu, where it is saved) has it put back until it goes on.
//  - the pair a loaded save starts with: not written when the hero has a pair to go back to, as for the Grindboots.
//  - the experience of the enemies the trail kills. The game gives it to item 0x31, the Qwark Statuette, which it does nothing for
//    (0x13992c), not to the Fireboots; both are held, from the boots put on to the end of the level: an enemy burnt gives it when it
//    dies, by whatever kills it. Only what is added while the game runs is taken back: a loaded save's own is kept.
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

constexpr uint32_t kHero = 0x00189e20;
constexpr uint32_t kWorn = kHero + 0x1298;   // the item on his feet
constexpr uint32_t kBoot = kHero + 0x1270;   // the moby of the first of the two on his feet
constexpr uint32_t kAsked = kHero + 0x22cc;  // the item asked for there, 0 none
constexpr uint32_t kChosen = kHero + 0x22e8;  // the last one it took up: the same asked for again is dropped
constexpr uint32_t kBack = kHero + 0x2304;   // the item the game puts back there by itself, 0 none
constexpr uint32_t kFireboots = 0x23, kPlain = 0x34, kCharge = 0x36;
constexpr uint32_t kSaved = 0x001a739c;                         // in the save: the pair chosen (the places' items from 0x1a7398)
constexpr uint32_t kSavedStart = 0x001a7a24;                    // in the save: the pair a loaded save starts with, a halfword
constexpr uint32_t kExperience[] = {0x00139868 + 4 * kFireboots, 0x00139868 + 4 * 0x31};  // in the save: the items' experience
constexpr uint32_t kClass = 2080;                               // the Fireboots' model
constexpr uint32_t kMobyState = 0x20, kMobyUpdate = 0x64, kMobyClass = 0xaa;
constexpr int kStuck = 30;  // frames: more than any change of boots takes

std::atomic<bool> g_on{false};
// (the game's thread) his own pair, under the Fireboots, and what the save's words held with it
uint32_t g_own = kPlain, g_saved = kPlain, g_experience[2] = {};
const char* g_burnt = nullptr;  // the level the boots were put on in, 0 none
bool g_asked = false;   // asked for, not on yet
bool g_hidden = false;  // the game is held in the middle of the change
int g_waiting = 0;      // frames the word has named the Fireboots with his own pair on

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
    if (boot == 0 || t == nullptr || static_cast<int8_t>(rd<uint8_t>(boot + kMobyState)) < 0) return;  // (negative: dead)
    if (rd<uint16_t>(boot + kMobyClass) != kClass || rd<uint32_t>(boot + kMobyUpdate) != 0) return;
    const uint32_t update = class_update(*t);
    if (update == 0) return;
    wr<uint32_t>(boot + kMobyUpdate, update);
    if (trace) std::fprintf(stderr, "[weapon] boots: the trail's update %08x\n", update);
}

// What the trail's kills add to the save, taken back
void hold_experience(bool worn, bool runs, bool trace) {
    const ImageTable* t = image_table();
    const char* level = t != nullptr ? t->image : nullptr;
    const bool held = g_burnt != nullptr && g_burnt == level;
    if (!worn && !held) g_burnt = nullptr;
    for (int i = 0; i < 2; ++i) {
        const uint32_t got = rd<uint32_t>(kExperience[i]);
        if (g_burnt != nullptr && runs && got > g_experience[i]) {
            wr<uint32_t>(kExperience[i], g_experience[i]);
            if (trace) std::fprintf(stderr, "[weapon] boots: experience %u, back to %u\n", got, g_experience[i]);
        } else {
            g_experience[i] = got;
        }
    }
    if (worn) g_burnt = level;
}

}  // namespace

void fireboots_set(bool on) { g_on.store(on, std::memory_order_relaxed); }

void fireboots_frame(bool runs, bool can_change) {
    static const bool trace = std::getenv("RAC2_WEAPON_TRACE") != nullptr;
    const uint32_t worn = rd<uint32_t>(kWorn);
    const bool own = worn == kPlain || worn == kCharge;
    if (worn == kFireboots) {
        if (rd<uint32_t>(kSaved) == kFireboots) wr<uint32_t>(kSaved, g_saved);
        if (g_asked && rd<uint32_t>(kBack) == g_own) wr<uint32_t>(kBack, 0);
        g_asked = false;
        light(trace);
    }
    hold_experience(worn == kFireboots, runs, trace);
    // (a save that starts with them, from elsewhere)
    if (rd<uint16_t>(kSavedStart) == kFireboots) wr<uint16_t>(kSavedStart, static_cast<uint16_t>(kPlain));
    if (!runs) {
        if (rd<uint32_t>(kSaved) == kFireboots) wr<uint32_t>(kSaved, g_saved), g_hidden = true;
        return;
    }
    if (g_hidden) {  // (going on: his pair is off and the new one is still to make, or his own was made from the word just now)
        g_hidden = false;
        if (worn == 0 && rd<uint32_t>(kSaved) == g_saved) wr<uint32_t>(kSaved, kFireboots);
    }
    // (another game loaded in the middle of the change: nothing is being changed any more)
    g_waiting = own && rd<uint32_t>(kSaved) == kFireboots ? g_waiting + 1 : 0;
    if (g_waiting > kStuck) wr<uint32_t>(kSaved, g_saved);

    if (!can_change || rd<uint32_t>(kAsked) != 0 || rd<uint32_t>(kSaved) == kFireboots) return;
    const bool on = g_on.load(std::memory_order_relaxed);
    if (on && own) {
        if (rd<uint32_t>(kBack) != 0 && !g_asked) return;  // (on for a dash: the game changes them back)
        g_own = worn, g_saved = rd<uint32_t>(kSaved);
        g_asked = true;
        if (rd<uint32_t>(kChosen) == kFireboots) wr<uint32_t>(kChosen, g_own);  // (a change that was held did not end)
        wr<uint32_t>(kBack, g_own);
        wr<uint32_t>(kAsked, kFireboots);
    } else if (!on && worn == kFireboots) {
        wr<uint32_t>(kAsked, g_own);
    } else {
        return;
    }
    if (trace) std::fprintf(stderr, "[weapon] boots: item %u worn, %u asked for\n", worn, rd<uint32_t>(kAsked));
}

}  // namespace rac2::game
