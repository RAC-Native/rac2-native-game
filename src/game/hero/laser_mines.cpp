// See laser_mines.h. The addresses are the resident data's, the same in every level; the items' table is the level's own.
//
// The weapon is asked for as the quick select asks (the hero's +0x22c8), a path that does not look at the items owned: none is given.
//
// What is the disc's: the code (the throw, the landing, the lasers between the mines that land near
// each other, the chase of what crosses one, the blast), the damage (8), the
// most ammo (50), both models. The weapon's textures are the disc's too: grey ones, never finished.
// What the disc lacks and is made up here:
//  - the name (rc_pause_text.h), and for an icon the game's own question mark, an image no item uses.
//  - the ammo: no crate gives any. It is full when the option goes on and at the start of each level.
//  - the mine's volumes. The finished game has 1, 2, 3 and 4 % of full: placeholders, nearly mute. The first demo and the beta have
//    full, which is what is used.
//
// A save made with the option on is one made without it. What a save holds of the weapon (the game's list of a save's parts, 0x256148
// in the resident code) is the item in hand, the one before it, its ammo and its experience: while the game stands still, but for the quick select,
// they are what they were without it (the pause menu is where it is saved). The quick select's place is not the ring's own (rc_rings.cpp).
#include "game/hero/laser_mines.h"

#include "game/image_table.h"

#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_menu.h>
#include <runtime/recomp/rc_menu_content.h>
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
constexpr uint32_t kHeld = kHero + 0x1248;   // the item in hand
constexpr uint32_t kAsked = kHero + 0x22c8;  // the item asked for there, 0 none
constexpr uint32_t kItem = kLaserMines, kWrench = 0x0a;
constexpr uint32_t kWeapon = 2078, kMine = 2079;  // the classes
constexpr uint32_t kSaved = 0x001a7398;                                             // in the save: the item in hand
constexpr uint32_t kLast = 0x001a7a04;                                              // in the save: the item in hand before that one
constexpr uint32_t kAmmo = 0x00139688 + 4 * kItem, kExperience = 0x00139868 + 4 * kItem;  // in the save
// the item's row in the level's table: whether it is a weapon to be had, its class, the texts of its name, its icon, the most ammo
constexpr uint32_t kRow = 0xe0, kActive = 0x00, kPreview = 0x06, kName = 0x08, kClass = 0x14, kName2 = 0x48, kIcon = 0x3c, kMostAmmo = 0x8e;
constexpr uint32_t kQuestionMark = 60024;
// a class's sounds: how many, where (from the class), a record each, its loudest volume in it (2048 full)
constexpr uint32_t kSounds = 0x0d, kSoundsAt = 0x28, kSound = 0x20, kVolume = 0x0c, kFull = 2048, kMineSounds = 4;

std::atomic<bool> g_on{false};
// (the game's thread)
const char* g_level = nullptr;  // the level the weapon is in, 0 none
uint16_t g_preview = 0;         // the stream index of the menu's preview, the disc's
uint32_t g_before = kWrench;    // what he held before it
uint32_t g_saved = kWrench, g_last_saved = 0, g_ammo_saved = 0, g_experience_saved = 0;  // what the save's words are without it
bool g_out = false;             // the save's words are without it now
uint32_t g_ammo = 0;            // its ammo while they are
bool g_hand = false;            // and it was in hand
uint32_t g_last = 0;            // and the item before
uint32_t g_volumes[kMineSounds] = {};

bool trace() {
    static const bool on = std::getenv("RAC2_WEAPON_TRACE") != nullptr;
    return on;
}

// the class's model in this level, 0 when the level does not have it (fireboots.cpp's class_update, for the models' table)
uint32_t class_model(const ImageTable& t, uint32_t cls) {
    const uint32_t slots = t.g.skin_regs - 0x3fa0;
    const uint32_t slot = rd<uint8_t>(slots + cls);
    if (rd<uint16_t>(slots - 0x1e0 + 2 * slot) != cls) return 0;
    return rd<uint32_t>(slots - 0x960 + 4 * slot);
}

// the item's row in this level's table, 0 when it is not where it should be
uint32_t item_row() {
    const uint32_t rows = rc::quick_rows();
    if (rows == 0) return 0;
    const uint32_t row = rows + kItem * kRow;
    return rd<uint32_t>(row + kClass) == kWeapon ? row : 0;
}

void volumes(const ImageTable& t, bool ours) {
    const uint32_t mine = class_model(t, kMine);
    if (mine == 0 || rd<uint8_t>(mine + kSounds) != kMineSounds) return;
    const uint32_t at = rd<uint32_t>(mine + kSoundsAt);
    if (at == 0) return;
    for (uint32_t i = 0; i < kMineSounds; ++i) {
        const uint32_t v = at + i * kSound + kVolume;
        if (ours) g_volumes[i] = rd<uint32_t>(v);
        wr<uint32_t>(v, ours ? kFull : g_volumes[i]);
    }
}

// the save's words as they are without the weapon
void out() {
    if (g_out) return;
    g_out = true;
    g_ammo = rd<uint32_t>(kAmmo);
    g_hand = rd<uint32_t>(kSaved) == kItem;
    g_last = rd<uint32_t>(kLast);
    wr<uint32_t>(kAmmo, g_ammo_saved);
    wr<uint32_t>(kExperience, g_experience_saved);
    if (g_hand || g_last == kItem) wr<uint32_t>(kLast, g_last_saved);
    if (g_hand) wr<uint32_t>(kSaved, g_saved);
}
// and with it again
void in() {
    if (!g_out) return;
    g_out = false;
    wr<uint32_t>(kAmmo, g_ammo);
    if (rd<uint32_t>(kSaved) != g_saved) return;  // (another save read, or another item taken)
    if (g_hand || g_last == kItem) wr<uint32_t>(kLast, g_last);
    if (g_hand) wr<uint32_t>(kSaved, kItem);
}

// A save can also be assembled outside the pause page. Restore only the
// bytes belonging to this item in the game's copy, before its checksum.
void save_copy(uint32_t source, uint32_t dest, uint32_t size) {
    auto field = [&](uint32_t at, uint32_t value) {
        if (at >= source && size >= 4 && at - source <= size - 4)
            wr<uint32_t>(dest + (at - source), value);
    };
    field(kAmmo, g_ammo_saved);
    field(kExperience, g_experience_saved);
    if (rd<uint32_t>(kSaved) == kItem || rd<uint32_t>(kLast) == kItem) field(kLast, g_last_saved);
    if (rd<uint32_t>(kSaved) == kItem) field(kSaved, g_saved);
}

uint32_t ammo() { return g_out ? g_ammo : rd<uint32_t>(kAmmo); }

void start(const ImageTable& t, uint32_t row) {
    g_level = t.image;
    g_out = false;
    g_ammo_saved = rd<uint32_t>(kAmmo);
    g_experience_saved = rd<uint32_t>(kExperience);
    if (rd<uint32_t>(kSaved) == kItem) wr<uint32_t>(kSaved, kWrench);  // (a save from elsewhere)
    if (rd<uint32_t>(kLast) == kItem) wr<uint32_t>(kLast, 0);
    g_saved = rd<uint32_t>(kSaved);
    g_last_saved = rd<uint32_t>(kLast);
    // No menu preview was authored. Use the same stream sentinel as
    // an empty cell. Index zero would request an unrelated movie.
    g_preview = rd<uint16_t>(row + kPreview);
    wr<uint16_t>(row + kPreview, 0xffff);
    wr<uint16_t>(row + kActive, 1);
    wr<uint32_t>(row + kName, rc::kTextLaserMines);
    wr<uint16_t>(row + kName2, static_cast<uint16_t>(rc::kTextLaserMines));
    wr<uint16_t>(row + kIcon, static_cast<uint16_t>(kQuestionMark));
    wr<uint32_t>(kAmmo, rd<uint16_t>(row + kMostAmmo));
    volumes(t, true);
    if (trace()) std::fprintf(stderr, "[weapon] mines: in %s, row %08x, ammo %u (%u in the save), volumes %u %u %u %u\n", t.image, row,
                              rd<uint32_t>(kAmmo), g_ammo_saved, g_volumes[0], g_volumes[1], g_volumes[2], g_volumes[3]);
}

void stop(const ImageTable& t, uint32_t row) {
    out();
    g_out = false;
    rc::set_quick_extra(0);
    wr<uint16_t>(row + kPreview, g_preview);
    wr<uint16_t>(row + kActive, 0);
    wr<uint32_t>(row + kName, 0);
    wr<uint16_t>(row + kName2, 0);
    wr<uint16_t>(row + kIcon, 0);
    volumes(t, false);
    g_level = nullptr;
    if (trace()) std::fprintf(stderr, "[weapon] mines: out of %s\n", t.image);
}

}  // namespace

void laser_mines_set(bool on) { g_on.store(on, std::memory_order_relaxed); }

bool laser_mines_here() { return g_level != nullptr && g_on.load(std::memory_order_relaxed); }

void laser_mines_frame(bool runs, bool can_change) {
    const ImageTable* t = image_table();
    if (t == nullptr) return;
    const bool on = g_on.load(std::memory_order_relaxed);
    const uint32_t row = item_row();
    // (a level loaded, the same one too: its table is the disc's again)
    if (g_level != nullptr && (g_level != t->image || row == 0 || rd<uint32_t>(row + kName) != rc::kTextLaserMines)) {
        out();
        g_out = false;
        rc::set_quick_extra(0);
        g_level = nullptr;
    }
    if (row == 0) return;
    const bool paused = rc::menu_active.load(std::memory_order_relaxed);
    if (on && g_level == nullptr && (runs || paused))
        start(*t, row);
    if (g_level == nullptr) return;
    // A settings change is visible on the next page even if Ratchet has to
    // finish putting the weapon away after the menu closes.
    rc::set_quick_extra(on ? kItem : 0, ammo, save_copy);
    if (!runs) {
        bool chosen = false;
        if (rc::quick_open(chosen)) in();  // the HUD shows live ammo
        else out();
        return;
    }
    in();
    const uint32_t held = rd<uint32_t>(kHeld), saved = rd<uint32_t>(kSaved);
    if (saved != kItem) {
        const uint32_t last = rd<uint32_t>(kLast);
        if (last != kItem) g_last_saved = last;
        else if (saved != g_saved) g_last_saved = g_saved;  // (from it to another: without it, from what he held before)
        g_saved = saved;
    }
    if (held != kItem && held != 0) g_before = held;
    if (on) return;
    if (held != kItem && saved != kItem && rd<uint32_t>(kAsked) != kItem) {
        stop(*t, row);
    } else if (can_change && rd<uint32_t>(kAsked) == 0) {
        wr<uint32_t>(kAsked, g_before);
        if (trace()) std::fprintf(stderr, "[weapon] mines: put away, %u asked for\n", g_before);
    }
}

}  // namespace rac2::game
