// The debug tools' tabs on the game's state (openly invented, src/_devtools/README.md).
//
// Going Commando's state is the recompiled game's own, at the PS2's addresses: the save game's block in the core
// (0x1a79f0 on: the level, the bolts...), each level's own globals (its code links the engine again: the camera, the next
// level, the level exit are at other addresses in each level, rc2_addresses.inc), the mobys (rac1's layout, 0x100 bytes
// each: docs/mrp-roadmap.md). What these tabs write is written on the game's thread, between two of its frames
// (rc::pad_set_game_hook), or at once while the game is held (the Game tab's Pause).
#include "dev_game.h"

#include "game/camera/cameras.h"
#include "game/hero/fireboots.h"
#include "game/hero/laser_mines.h"
#include "game/image_table.h"
#include "host/game.h"
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu1.h>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace rac2::devtools {

namespace {

// --- the game's memory ---
// the save game's block (core): the current level (the LEVEL header reader's argument, rc_iop.cpp), the bolts (what the
// bolt pickups add to: 1, 5, 20, 50, 100, 500 or 1000, level code 0x3818cc in level 0's)
constexpr std::uint32_t kCurrentLevel = 0x1a79f0;
constexpr std::uint32_t kBolts = 0x1a79f8;
// the save game's: the nanotech's maximum (the game works it out again: 4, the levels the experience gave, one for each
// Nanotech Boost found: level 0's 0x2d5eb8), the ten Nanotech Boosts (a byte each), the items owned (a byte each, by the
// item's number: the quick select's and the vendor's checks) and a second byte for each (1 for each item a new game
// starts with), each level's byte on the ship's map (the level load writes 2: 0x1a7be8 + the level)
constexpr std::uint32_t kHealthMax = 0x1a7a00;
constexpr std::uint32_t kBoosts = 0x1a7a28;
constexpr int kBoostCount = 10;
constexpr std::uint32_t kItemsOwned = 0x1a7af8, kItems2 = 0x1a7b30;
constexpr int kItemCount = 0x38;
constexpr std::uint32_t kPlanets = 0x1a7be8;
// The PAL disc's addresses (github.com/Programie/RCMemory, RC2.md) at the North American disc's: the save game's block
// 0x88 lower, the weapons' tables 0x80 lower (each checked where a new game's dump shows it: the bolts, the items owned,
// the Lancer's 200 shots going down as it fires, the variants' table 0, 1, 2, ...). The raritanium (the PS3 version's
// too: the word after the bolts), the skill points (30 bytes), the nanotech's experience (its maximum grows with it)
constexpr std::uint32_t kRaritanium = 0x1a79fc;
constexpr std::uint32_t kHealthExp = 0x1a7a0c;
constexpr std::uint32_t kSkillPoints = 0x1a7a60;
constexpr int kSkillPointCount = 30;
// by the item's number: the ammo (a word), the experience (a word: the weapon's own, its upgrade at its threshold), the
// variant (a byte: the item it is now, its own number until it is upgraded: the Lancer 0x1e, the Heavy Lancer 60, the
// Mega Heavy Lancer 79, the Ultra 80)
constexpr std::uint32_t kAmmo = 0x139688, kWeaponExp = 0x139868, kVariant = 0x139568;
constexpr int kVariantCount = 0x80;
constexpr int kFillAmmo = 100;  // (the ammo Unlock everything gives the weapons with less)
// the item the hero holds (0 put away: the Lancer's number while it fires, in the dump), its last weapon (the quick
// select's: the Lancer's at a new game)
constexpr std::uint32_t kInHand = 0x189e20 + 0x24b4, kLastWeapon = 0x18b068;

// The items by number (the PAL notes' and the PS3 version's trainer's, racman RC2Unlocks.cs: the same numbers), the
// names the game's own text gives them. A weapon's variants: upgraded (its V2 at its experience's threshold), Mega and
// Ultra (the Challenge Mode's): the variant byte's values, 0 none.
enum class Kind : std::uint8_t { Weapon, Gadget, Item };
struct ItemInfo {
    std::uint8_t id;
    Kind kind;
    const char* name;
    const char* upgraded;  // (its upgraded name, the Mega's and the Ultra's after "Mega " / "Ultra ")
    std::uint8_t up, mega, ultra;
};
constexpr ItemInfo kItemTable[] = {
    {0x09, Kind::Weapon, "Clank Zapper", "Clank Shocker", 0, 73, 0},
    {0x0c, Kind::Weapon, "Bomb Glove", nullptr, 0, 115, 0},
    {0x0e, Kind::Weapon, "Visibomb Gun", nullptr, 0, 117, 0},
    {0x10, Kind::Weapon, "Sheepinator", "Black Sheepinator", 72, 109, 110},
    {0x11, Kind::Weapon, "Decoy Glove", nullptr, 0, 118, 0},
    {0x12, Kind::Weapon, "Tesla Claw", nullptr, 0, 114, 0},
    {0x16, Kind::Weapon, "Chopper", "Multi-Star", 65, 83, 84},
    {0x17, Kind::Weapon, "Pulse Rifle", "Vaporizer", 66, 87, 88},
    {0x18, Kind::Weapon, "Seeker Gun", "HK22 Gun", 67, 85, 86},
    {0x19, Kind::Weapon, "Hoverbomb Gun", "Tetrabomb Gun", 70, 103, 104},
    {0x1a, Kind::Weapon, "Blitz Gun", "Blitz Cannon", 68, 91, 92},
    {0x1b, Kind::Weapon, "Minirocket Tube", "Megarocket Cannon", 69, 99, 100},
    {0x1c, Kind::Weapon, "Plasma Coil", "Plasma Storm", 62, 101, 102},
    {0x1d, Kind::Weapon, "Lava Gun", "Meteor Gun", 63, 95, 96},
    {0x1e, Kind::Weapon, "Lancer", "Heavy Lancer", 60, 79, 80},
    {0x1f, Kind::Weapon, "Synthenoid", "Kilonoid", 61, 93, 94},
    {0x20, Kind::Weapon, "Spiderbot Glove", "Tankbot Glove", 78, 105, 106},
    {0x25, Kind::Weapon, "Bouncer", "Heavy Bouncer", 76, 97, 98},
    {0x29, Kind::Weapon, "Miniturret Glove", "Megaturret Glove", 64, 89, 90},
    {0x2a, Kind::Weapon, "Gravity Bomb", "Mini-Nuke", 71, 81, 82},
    {0x2b, Kind::Weapon, "Zodiac", nullptr, 0, 0, 0},
    {0x2c, Kind::Weapon, "RYNO II", nullptr, 0, 0, 0},
    {0x2d, Kind::Weapon, "Shield Charger", "Tesla Barrier", 77, 107, 108},
    {0x35, Kind::Weapon, "Walloper", nullptr, 0, 116, 0},
    {0x02, Kind::Gadget, "Heli-Pack", nullptr, 0, 0, 0},
    {0x03, Kind::Gadget, "Thruster-Pack", nullptr, 0, 0, 0},
    {0x0d, Kind::Gadget, "Swingshot", nullptr, 0, 0, 0},
    {0x13, Kind::Gadget, "Gravity Boots", nullptr, 0, 0, 0},
    {0x14, Kind::Gadget, "Grindboots", nullptr, 0, 0, 0},
    {0x24, Kind::Gadget, "Dynamo", nullptr, 0, 0, 0},
    {0x27, Kind::Gadget, "Thermanator", nullptr, 0, 0, 0},
    {0x2e, Kind::Gadget, "Tractor Beam", nullptr, 0, 0, 0},
    {0x36, Kind::Gadget, "Charge Boots", nullptr, 0, 0, 0},
    {0x37, Kind::Gadget, "Hypnomatic", nullptr, 0, 0, 0},
    {0x04, Kind::Item, "Hydro-Pack", nullptr, 0, 0, 0},
    {0x05, Kind::Item, "Mapper", nullptr, 0, 0, 0},
    {0x06, Kind::Item, "Commando Suit", nullptr, 0, 0, 0},
    {0x07, Kind::Item, "Armor Magnetizer", nullptr, 0, 0, 0},
    {0x08, Kind::Item, "Levitator", nullptr, 0, 0, 0},
    {0x15, Kind::Item, "Glider", nullptr, 0, 0, 0},
    {0x26, Kind::Item, "Electrolyzer", nullptr, 0, 0, 0},
    {0x2f, Kind::Item, "Megacorp Helmet", nullptr, 0, 0, 0},
    {0x30, Kind::Item, "Biker Helmet", nullptr, 0, 0, 0},
    {0x31, Kind::Item, "Qwark Statuette", nullptr, 0, 0, 0},
    {0x32, Kind::Item, "Box Breaker", nullptr, 0, 0, 0},
    {0x33, Kind::Item, "Infiltrator", nullptr, 0, 0, 0},
};
const ItemInfo* item_info(int id) {
    for (const ItemInfo& it : kItemTable)
        if (it.id == id) return &it;
    return nullptr;
}
// the hero (core, the same in every level: the levels' code reaches it as 0x190000 - 0x61e0): rac1's player block
// (0x13f350 there) in another layout. +0x80 the position, +0x90 the angles (+0x98 the facing), +0xd0 / +0xe0 two
// points above it, +0xf0 .. +0x140 the velocities, +0x1d90 the last 32 positions, +0x2290 the hero's moby, +0x24cc the
// nanotech (what a hit takes from: level 0's 0x2a4fb4; at 0, 0x360d30 the death)
constexpr std::uint32_t kPlayer = 0x189e20;
constexpr std::uint32_t kPos = kPlayer + 0x80, kRot = kPlayer + 0x90;
// where he turns to by himself: a direction, its heading, the turn's speed (game/control_style.cpp's TURN_*)
constexpr std::uint32_t kTurnForward = kPlayer + 0x190, kTurnYaw = kPlayer + 0x1a0, kTurnSpeed = kPlayer + 0x1a4;
constexpr std::uint32_t kPosRing = kPlayer + 0x1d90;
constexpr std::uint32_t kHeroMoby = kPlayer + 0x2290;
constexpr std::uint32_t kHealth = kPlayer + 0x24cc;

// each level's: {the projection's view (its scale at +0xb0: the wide view's), the next level (the level load copies it to
// the current level), the level exit's flag (a word of the level's small data, from gp: set, the main loop leaves for
// the next level), the mobys (the first one's address, then the last's)}
struct LevelAddr {
    std::uint32_t view, next;
    std::int32_t exit_gp;
    std::uint32_t mobys;
};
constexpr LevelAddr kLevelAddr[27] = {
#include "rc2_addresses.inc"
};

// The disc's level numbers (host/progress.cpp's names).
constexpr const char* kLevels[27] = {
    "Aranos",          "Oozla",  "Maktar Nebula", "Endako", "Barlow",     "Feltzin System",   "Notak",
    "Siberius",        "Tabora", "Dobbo",         "Hrugis Cloud", "Joba", "Todano",          "Boldan",
    "Aranos (prison)", "Gorn",   "Snivelak",      "Smolg",  "Damosel",    "Grelbin",          "Yeedil",
    "Insomniac Museum", "Dobbo orbit", "Damosel orbit", "Ship Shack", "Wupash Nebula", "Jamming Array",
};

template <typename T>
T rd(std::uint32_t a) {
    const void* p = ee_ram_ptr_read(a);
    T v{};
    if (p != nullptr) std::memcpy(&v, p, sizeof v);
    return v;
}
template <typename T>
void wr(std::uint32_t a, T v) {
    if (void* p = ee_ram_ptr_write(a, sizeof v)) std::memcpy(p, &v, sizeof v);
}
struct Vec3 {
    float x = 0, y = 0, z = 0;
};
Vec3 rv(std::uint32_t a) { return {rd<float>(a), rd<float>(a + 4), rd<float>(a + 8)}; }
void wv(std::uint32_t a, const Vec3& v) {
    wr<float>(a, v.x);
    wr<float>(a + 4, v.y);
    wr<float>(a + 8, v.z);
}
float dist(const Vec3& a, const Vec3& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

// the level whose code is loaded (the overlay "levelNN"), -1 for none (the front end, the core alone)
int loaded_level() {
    const char* ov = rc::overlay_name();
    if (ov == nullptr || std::strncmp(ov, "level", 5) != 0) return -1;
    const int l = std::atoi(ov + 5);
    return l >= 0 && l < 27 ? l : -1;
}
const char* level_name(int l) { return l >= 0 && l < 27 ? kLevels[l] : "?"; }

// --- the game's thread ---
// Jobs run on it between two of its frames (at its pad poll, with its context), once a vsync.
std::mutex g_jobs_m;
std::vector<std::function<void(rc::Ctx&)>> g_jobs;
host::GameThread* g_game = nullptr;  // (the window's game: held means its memory is the window's to write)
std::atomic<std::uint32_t> g_gp{0};   // the game's gp at its last frame (the level's small data)
std::atomic<int> g_script_tab{-1};    // (RAC2_DEVTOOLS_SCRIPT's `tab <n>`)

struct Holds {  // (set by the window, read on the game's thread)
    std::atomic<bool> bolts{false};  // the bolts held at a value
    std::atomic<int> bolts_value{0};
    std::atomic<bool> god{false};  // the nanotech held at its maximum
    std::atomic<bool> ammo{false};  // each weapon's ammo held at the most it had since
    std::atomic<int> bolt_mult{1};  // the bolts picked up multiplied
} g_holds;

// Moving him by hand (fly_move.h): asked by the host's thread, done on the game's
struct Fly {
    std::atomic<bool> on{false};
    std::atomic<bool> playing{false};  // he is in gameplay, held by it
    std::atomic<bool> taken{false};    // his place is the one kept here (false: read again, after a teleport too)
    std::atomic<float> right{0.0f}, forward{0.0f}, up{0.0f};
    std::atomic<bool> fast{false};
    std::atomic<float> speed{fly::kSpeed};  // metres a second (the Player tab's)
} g_fly;
void fly_set(bool on) {
    g_fly.taken = false;
    g_fly.playing = on;
    g_fly.on = on;
}

// (testing) RAC2_DEVTOOLS_SCRIPT="<vsync>:<command>,...": the tabs' actions at those vsyncs, each said on stderr: `warp <level>`,
// `bolts <n>`, `fireboots <0|1>`, `mines <0|1>` (the options), `god <0|1>`, `health <n>`, `up <metres>` (a teleport that high above the hero), `boosts` (all ten),
// `hide <0..4>` (the layers: none, the ties, the shrubs, the mobys, the tfrags), `tab <n>` (the window on its n-th tab), `say` (the level, the hero's position,
// nanotech, bolts), `mobys <metres>` (the live mobys that near the hero: class, position, distance), `goto <x> <y> <z>` (a teleport there),
// `fly <0|1>` (moved by hand), `flygo <right> <forward> <up>` (what the stick and the buttons ask for, until the next one),
// `near <class> <metres>` (a teleport that far short of the nearest live moby of that class, facing it), `pokeh <address> <value>` /
// `pokew <address> <value>` (a halfword / a word of EE memory written; 0x.. for hex)
struct ScriptStep {
    std::uint64_t vsync;
    std::string cmd;
    double arg, arg2, arg3;
};
std::vector<ScriptStep> parse_script() {
    std::vector<ScriptStep> out;
    const char* e = std::getenv("RAC2_DEVTOOLS_SCRIPT");
    if (e == nullptr) return out;
    std::string s(e);
    std::size_t i = 0;
    while (i < s.size()) {
        std::size_t j = s.find(',', i);
        if (j == std::string::npos) j = s.size();
        const std::string one = s.substr(i, j - i);
        const std::size_t colon = one.find(':');
        if (colon != std::string::npos) {
            ScriptStep st{std::strtoull(one.c_str(), nullptr, 10), one.substr(colon + 1), 0.0, 0.0, 0.0};
            if (const std::size_t sp = st.cmd.find(' '); sp != std::string::npos) {
                char* end = nullptr;
                st.arg = std::strtod(st.cmd.c_str() + sp + 1, &end);
                if (end != nullptr) st.arg2 = std::strtod(end, &end);
                if (end != nullptr) st.arg3 = std::strtod(end, nullptr);
                st.cmd.resize(sp);
            }
            out.push_back(st);
        }
        i = j + 1;
    }
    return out;
}
void say(const char* what) {
    const Vec3 p = rv(kPos);
    std::fprintf(stderr, "[devtools] vsync %llu %s: level %d (code %s), hero %.2f %.2f %.2f, nanotech %d of %d, bolts %d\n",
                 static_cast<unsigned long long>(rc::kernel_vsyncs()), what, rd<std::int32_t>(kCurrentLevel),
                 rc::overlay_name() != nullptr ? rc::overlay_name() : "-", static_cast<double>(p.x), static_cast<double>(p.y),
                 static_cast<double>(p.z), rd<std::int32_t>(kHealth), rd<std::int32_t>(kHealthMax), rd<std::int32_t>(kBolts));
}
void hero_teleport(const Vec3& p, const float* yaw = nullptr);
void mobys_say(double metres);
bool moby_near(int cls, double metres, Vec3& to, float& yaw);
void warp(int level);
void unlock_everything();
void items_section();
void weapons_say() {
    std::fprintf(stderr, "[devtools]   raritanium %d, in hand 0x%02x, last weapon 0x%02x; owned:", rd<std::int32_t>(kRaritanium),
                 rd<std::uint8_t>(kInHand), rd<std::uint8_t>(kLastWeapon));
    for (int id = 1; id < kItemCount; ++id)
        if (rd<std::uint8_t>(kItemsOwned + static_cast<std::uint32_t>(id)) != 0)
            std::fprintf(stderr, " %02x(ammo %d, exp %d, variant %d)", id, rd<std::int32_t>(kAmmo + 4u * static_cast<std::uint32_t>(id)),
                         rd<std::int32_t>(kWeaponExp + 4u * static_cast<std::uint32_t>(id)), rd<std::uint8_t>(kVariant + static_cast<std::uint32_t>(id)));
    std::fprintf(stderr, "\n");
}
void run_script(std::uint64_t vs) {
    static std::vector<ScriptStep> steps = parse_script();
    static std::size_t next = 0;
    while (next < steps.size() && steps[next].vsync <= vs) {
        const ScriptStep& st = steps[next++];
        const int l = loaded_level();
        if (st.cmd == "warp" && l >= 0) warp(static_cast<int>(st.arg));
        else if (st.cmd == "bolts") wr<std::int32_t>(kBolts, static_cast<std::int32_t>(st.arg));
        else if (st.cmd == "god") g_holds.god = st.arg != 0.0;
        else if (st.cmd == "fly") fly_set(st.arg != 0.0);
        else if (st.cmd == "flygo") g_fly.right = static_cast<float>(st.arg), g_fly.forward = static_cast<float>(st.arg2), g_fly.up = static_cast<float>(st.arg3);
        else if (st.cmd == "tab") g_script_tab = static_cast<int>(st.arg);
        else if (st.cmd == "health") wr<std::int32_t>(kHealth, static_cast<std::int32_t>(st.arg));
        else if (st.cmd == "unlock") unlock_everything();
        else if (st.cmd == "pokeh") wr<std::int16_t>(static_cast<std::uint32_t>(st.arg), static_cast<std::int16_t>(st.arg2));
        else if (st.cmd == "pokew") wr<std::int32_t>(static_cast<std::uint32_t>(st.arg), static_cast<std::int32_t>(st.arg2));
        else if (st.cmd == "variant") wr<std::uint8_t>(kVariant + static_cast<std::uint32_t>(st.arg), static_cast<std::uint8_t>(st.arg2));
        else if (st.cmd == "ammo") wr<std::int32_t>(kAmmo + 4u * static_cast<std::uint32_t>(st.arg), static_cast<std::int32_t>(st.arg2));
        else if (st.cmd == "fireboots") rac2::game::fireboots_set(st.arg != 0.0);
        else if (st.cmd == "mines") rac2::game::laser_mines_set(st.arg != 0.0);
        else if (st.cmd == "infammo") g_holds.ammo = st.arg != 0.0;
        else if (st.cmd == "mult") g_holds.bolt_mult = std::max(1, static_cast<int>(st.arg));
        else if (st.cmd == "boosts") for (int b = 0; b < kBoostCount; ++b) wr<std::uint8_t>(kBoosts + static_cast<std::uint32_t>(b), 1);
        else if (st.cmd == "hide") {  // (the Rendering tab's layers: 0 all shown, 1 the ties, 2 the shrubs, 3 the mobys, 4 the tfrags)
            static const std::uint64_t kHashes[] = {0xe69a22593ba80e82ull, 0x617e427100e072d3ull, 0x7cd6461a1108d0efull, 0xf42c16b8b9f7e9f8ull};
            std::uint64_t mask = 0;
            const int k = static_cast<int>(st.arg);
            for (std::uint32_t p = 1; k >= 1 && k <= 4 && p <= vu1::program_count() && p < vu1::kLayerProgs; ++p)
                if (vu1::program_hash(p) == kHashes[k - 1]) mask |= 1ull << p;
            vu1::g_layers_hidden.store(mask, std::memory_order_relaxed);
        } else if (st.cmd == "up") {
            const Vec3 p = rv(kPos);
            hero_teleport({p.x, p.y, p.z + static_cast<float>(st.arg)}, nullptr);
        } else if (st.cmd == "dump" || st.cmd == "dumpp") {  // (`dump <addr> <words>`) words of EE memory, eight a line;
            // (`dumpp <addr> <words> <offset>`) from the address the word at <addr> holds, plus the offset
            std::uint32_t at = static_cast<std::uint32_t>(st.arg);
            if (st.cmd == "dumpp") at = rd<std::uint32_t>(at) + static_cast<std::uint32_t>(st.arg3);
            if (st.cmd == "dumpp" && st.arg3 == 0x68) at = rd<std::uint32_t>(at);  // (a moby's pVars: what it points at)
            for (int i = 0; i < static_cast<int>(st.arg2); ++i)
                std::fprintf(stderr, "%s%08x", i % 8 == 0 ? (i ? "\n[devtools]   " : "[devtools]   ") : " ", rd<std::uint32_t>(at + 4u * static_cast<std::uint32_t>(i)));
            std::fprintf(stderr, "\n");
        } else if (st.cmd == "goto") {
            hero_teleport({static_cast<float>(st.arg), static_cast<float>(st.arg2), static_cast<float>(st.arg3)}, nullptr);
        } else if (st.cmd == "near") {
            Vec3 to{};
            float yaw = 0.0f;
            if (moby_near(static_cast<int>(st.arg), st.arg2, to, yaw)) hero_teleport(to, &yaw);
            else std::fprintf(stderr, "[devtools]   no live moby of class %d\n", static_cast<int>(st.arg));
        }
        say(st.cmd.c_str());
        if (st.cmd == "weapons" || st.cmd == "unlock") weapons_say();
        if (st.cmd == "mobys") mobys_say(st.arg);
        if (st.cmd == "hide") {
            std::fprintf(stderr, "[devtools]   %u VU1 programs, hidden %016llx; starts:", vu1::program_count(),
                         static_cast<unsigned long long>(vu1::g_layers_hidden.load()));
            for (std::uint32_t p = 1; p <= vu1::program_count() && p < vu1::kLayerProgs; ++p)
                std::fprintf(stderr, " %016llx=%llu", static_cast<unsigned long long>(vu1::program_hash(p)),
                             static_cast<unsigned long long>(vu1::g_layer_starts[p].load()));
            std::fprintf(stderr, "\n");
        }
    }
}

// (testing) RAC2_DEVTOOLS_WATCH="<b|h|w><hex address>,...": each one, a byte, a halfword or a word of EE memory (signed), said on
// stderr at every vsync it changed: `[watch] vsync <n> <address>=<value>`
void watch_memory(std::uint64_t vs) {
    struct Watch {
        char size;
        std::uint32_t addr;
        std::int64_t last;
    };
    static std::vector<Watch> w = [] {
        std::vector<Watch> out;
        const char* e = std::getenv("RAC2_DEVTOOLS_WATCH");
        for (const char* p = e; p != nullptr && *p != '\0';) {
            const char size = *p;
            char* end = nullptr;
            const auto addr = static_cast<std::uint32_t>(std::strtoul(p + 1, &end, 16));
            if ((size == 'b' || size == 'h' || size == 'w') && end != p + 1) out.push_back({size, addr, INT64_MIN});
            p = end != nullptr && *end == ',' ? end + 1 : nullptr;
        }
        return out;
    }();
    for (Watch& x : w) {
        const std::int64_t v = x.size == 'b'   ? rd<std::int8_t>(x.addr)
                               : x.size == 'h' ? rd<std::int16_t>(x.addr)
                                               : rd<std::int32_t>(x.addr);
        if (v == x.last) continue;
        x.last = v;
        std::fprintf(stderr, "[watch] vsync %llu %08x=%lld\n", static_cast<unsigned long long>(vs), x.addr, static_cast<long long>(v));
    }
}

void teleport_now(const Vec3& to, bool turn, float yaw);
// Once a frame, at the game's pad poll (before his update): him moved by what is asked for and put there, still, so that the
// frame's own fall and walls never add up. The time is the game's vsyncs (its speed is his).
void fly_frame(std::uint64_t vs) {
    static fly::Place at;
    static std::uint64_t last = 0;
    static int level = -1;
    if (!g_fly.on) return;
    const int l = loaded_level();
    const bool was = g_fly.taken;
    if (rd<std::uint32_t>(kHeroMoby) == 0 || rd<std::int32_t>(kHealth) <= 0 || (was && l != level)) {  // (no hero, dead, another level)
        fly_set(false);
        return;
    }
    const rac2::game::ImageTable* t = rac2::game::image_table();
    if (t != nullptr && rd<std::int32_t>(t->g.game_mode) != 0) {  // a scene, a menu: the game's, and he is taken again where it leaves him
        g_fly.playing = false;
        g_fly.taken = false;
        return;
    }
    if (!was) {
        const Vec3 p = rv(kPos);
        at = {p.x, p.y, p.z, rd<float>(kRot + 8)};
        last = vs;
        level = l;
    }
    const float seconds = static_cast<float>(vs - last) / 60.0f;
    last = vs;
    Vec3 camera{at.x, at.y, at.z};
    if (const std::uint32_t cam = t != nullptr ? static_cast<std::uint32_t>(rac2::game::camera_view().active) : 0u; cam != 0)
        camera = rv(rac2::game::camera_at(cam).position.ee_addr());
    fly::step(at, {g_fly.right, g_fly.forward, g_fly.up, g_fly.fast}, camera.x, camera.y, g_fly.speed, seconds);
    teleport_now({at.x, at.y, at.z}, true, at.yaw);
    wv(kTurnForward, {std::cos(at.yaw), std::sin(at.yaw), 0.0f});
    wr<float>(kTurnYaw, at.yaw);
    wr<float>(kTurnSpeed, 0.0f);
    g_fly.taken = true;
    g_fly.playing = true;
}

// Each time it goes on or off, where he is: a place to come back to (the script's `goto`, the Player tab)
void fly_say() {
    static bool was = false;
    const bool on = g_fly.on;
    if (on == was) return;
    was = on;
    const Vec3 p = rv(kPos);
    std::fprintf(stderr, "[devtools] move Ratchet %s: level %d, position %.3f %.3f %.3f, facing %.4f\n", on ? "on" : "off", rd<std::int32_t>(kCurrentLevel),
                 static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.z), static_cast<double>(rd<float>(kRot + 8)));
}

void game_hook(rc::Ctx& c) {
    static std::uint64_t last = ~0ull;
    const std::uint64_t vs = rc::kernel_vsyncs();
    if (vs == last) return;  // (both ports are read: once a frame)
    last = vs;
    g_gp.store(static_cast<std::uint32_t>(c.gpr[28].lo), std::memory_order_relaxed);
    run_script(vs);
    watch_memory(vs);
    std::vector<std::function<void(rc::Ctx&)>> jobs;
    {
        std::lock_guard<std::mutex> lock(g_jobs_m);
        jobs.swap(g_jobs);
    }
    for (auto& j : jobs) j(c);
    if (loaded_level() < 0) {
        if (g_fly.on) fly_set(false);
        fly_say();
        return;
    }
    fly_frame(vs);
    fly_say();
    if (g_holds.bolts) wr<std::int32_t>(kBolts, g_holds.bolts_value);
    if (g_holds.god && rd<std::int32_t>(kHealth) > 0) wr<std::int32_t>(kHealth, rd<std::int32_t>(kHealthMax));  // (not once dead)
    // the bolts picked up since the last frame (what they grew by: a purchase lowers them) multiplied
    static std::int32_t bolts_seen = -1;
    const std::int32_t bolts = rd<std::int32_t>(kBolts);
    if (const int k = g_holds.bolt_mult; k > 1 && bolts_seen >= 0 && bolts > bolts_seen && !g_holds.bolts) {
        const std::int64_t more = std::min<std::int64_t>(static_cast<std::int64_t>(bolts) + static_cast<std::int64_t>(bolts - bolts_seen) * (k - 1), 99999999);
        wr<std::int32_t>(kBolts, static_cast<std::int32_t>(more));
    }
    bolts_seen = rd<std::int32_t>(kBolts);
    // each weapon's ammo held at the most it had since the hold began (a refill, a pickup raise it)
    static std::array<std::int32_t, kItemCount> ammo_held{};
    static bool ammo_was = false;
    const bool ammo = g_holds.ammo;
    for (int id = 1; ammo && id < kItemCount; ++id) {
        const std::uint32_t a = kAmmo + 4u * static_cast<std::uint32_t>(id);
        const std::int32_t v = rd<std::int32_t>(a);
        std::int32_t& h = ammo_held[static_cast<std::size_t>(id)];
        if (!ammo_was || v > h) h = v;
        else if (v < h) wr<std::int32_t>(a, h);
    }
    ammo_was = ammo;
}

// A write to the game's memory: at once while the game is held (its thread waits between two vsyncs), else on its thread.
void poke(std::function<void()> f) {
    if (g_game != nullptr && g_game->paused()) {
        f();
        return;
    }
    std::lock_guard<std::mutex> lock(g_jobs_m);
    g_jobs.emplace_back([f = std::move(f)](rc::Ctx&) { f(); });
}
// The game's own way to another level (the ship's travel, a level's exits): the next level written, the level's exit
// flag set; the main loop leaves the level at its end and the level load loads the next one (behind its loading screen).
// On the game's thread (the flag is a word of the level's small data: the game's gp).
void warp(int level) {
    std::lock_guard<std::mutex> lock(g_jobs_m);
    g_jobs.emplace_back([level](rc::Ctx& c) {
        const int l = loaded_level();
        if (l < 0) return;
        wr<std::int32_t>(kLevelAddr[l].next, level);
        wr<std::int32_t>(static_cast<std::uint32_t>(c.gpr[28].lo) + static_cast<std::uint32_t>(kLevelAddr[l].exit_gp), 1);
    });
}
bool jobs_pending() {
    std::lock_guard<std::mutex> lock(g_jobs_m);
    return !g_jobs.empty();
}

// --- the hero ---
Vec3 hero_position() { return rv(kPos); }
// (on the game's thread, or with the game held)
void teleport_now(const Vec3& to, bool turn, float yaw) {
    const Vec3 old = rv(kPos);
    wv(kPos, to);
    for (std::uint32_t above : {kPlayer + 0xd0u, kPlayer + 0xe0u}) {
        Vec3 a = rv(above);
        wv(above, {to.x, to.y, to.z + (a.z - old.z)});
    }
    for (std::uint32_t i = 0; i < 32; ++i) wv(kPosRing + i * 16, to);
    for (std::uint32_t v : {0xf0u, 0x110u, 0x120u, 0x140u}) wv(kPlayer + v, {});
    if (turn) wr<float>(kRot + 8, yaw);
    if (const std::uint32_t m = rd<std::uint32_t>(kHeroMoby); m != 0) wv(m + 0x10, to);
}
// A teleport: the position (the hero's, the two points above it, the last 32, the moby's) set, the velocities cleared;
// the game's next frame finds the ground (or makes him fall).
void hero_teleport(const Vec3& p, const float* yaw) {
    const Vec3 to = p;
    const bool turn = yaw != nullptr;
    const float y = turn ? *yaw : 0.0f;
    poke([to, turn, y] {
        teleport_now(to, turn, y);
        g_fly.taken = false;  // (moved by hand: on from there)
    });
}

struct SavedPos {
    bool set = false;
    int level = -1;
    Vec3 p;
    float yaw = 0;
};
std::array<SavedPos, 8> g_saved_pos;
bool g_saved_loaded = false;
const char* const kPosFile = "devtools_positions.txt";  // (the working directory's, as rac1-native's devmenu_positions.txt)
void positions_save() {
    if (std::FILE* f = std::fopen(kPosFile, "w")) {
        for (const SavedPos& p : g_saved_pos)
            std::fprintf(f, "%d %d %f %f %f %f\n", p.set ? 1 : 0, p.level, static_cast<double>(p.p.x), static_cast<double>(p.p.y),
                         static_cast<double>(p.p.z), static_cast<double>(p.yaw));
        std::fclose(f);
    }
}
void positions_load() {
    g_saved_loaded = true;
    if (std::FILE* f = std::fopen(kPosFile, "r")) {
        for (SavedPos& p : g_saved_pos) {
            int set = 0;
            if (std::fscanf(f, "%d %d %f %f %f %f", &set, &p.level, &p.p.x, &p.p.y, &p.p.z, &p.yaw) != 6) break;
            p.set = set != 0;
        }
        std::fclose(f);
    }
}

}  // namespace

void game_tools_install() { rc::pad_set_game_hook(&game_hook); }
void fly_toggle() { fly_set(!g_fly.on); }
void fly_ask(const fly::Ask& a) {
    g_fly.right = a.right;
    g_fly.forward = a.forward;
    g_fly.up = a.up;
    g_fly.fast = a.fast;
}
bool fly_has_pad() { return g_fly.on && g_fly.playing; }
int script_tab_take() { return g_script_tab.exchange(-1); }

// --- Levels ---
void tab_levels(host::GameThread* game) {
    g_game = game;
    if (game == nullptr) {
        ImGui::TextDisabled("No game running.");
        return;
    }
    const int cur = static_cast<int>(rd<std::int32_t>(kCurrentLevel));
    const int code = loaded_level();
    const char* ov = rc::overlay_name();
    ImGui::Text("Level %d: %s   code: %s", cur, level_name(cur), ov != nullptr ? ov : "(the core alone)");
    ImGui::TextWrapped("Going to a level is the game's own way there, as the ship's travel and the levels' exits take it: the next "
                       "level written (level 0's 0x1b19c0) and the level's exit flag set (a word of its small data, gp - 0x611c); "
                       "the main loop leaves the level, the level load copies the next level to the current one (0x1a79f0) and "
                       "loads it behind its loading screen.");
    static int selected = 1;
    if (ImGui::BeginTable("planets", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0, 300))) {
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 24);
        ImGui::TableSetupColumn("Level");
        ImGui::TableHeadersRow();
        for (int i = 0; i < 27; ++i) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%d", i);
            ImGui::TableNextColumn();
            char label[64];
            std::snprintf(label, sizeof label, "%s%s", kLevels[i], i == cur ? "  (here)" : "");
            if (ImGui::Selectable(label, selected == i, ImGuiSelectableFlags_SpanAllColumns)) selected = i;
        }
        ImGui::EndTable();
    }
    const std::uint32_t gp = g_gp.load(std::memory_order_relaxed);
    const bool can = code >= 0 && gp != 0;
    const bool busy = jobs_pending() || (can && rd<std::int32_t>(gp + static_cast<std::uint32_t>(kLevelAddr[code].exit_gp)) != 0);
    ImGui::BeginDisabled(!can || busy || selected == cur);
    if (ImGui::Button("Go to this level")) warp(selected);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (!can) ImGui::TextDisabled("(in a level only: not in the front end's menus)");
    else if (busy) ImGui::TextDisabled("(leaving the level)");
    else if (game->paused()) ImGui::TextDisabled("(the game is paused: it changes level when it runs again)");
    else ImGui::TextDisabled("(testing: RAC2_WARP=N makes a new game start on level N)");
}

// --- Player ---
void tab_player(host::GameThread* game) {
    g_game = game;
    if (game == nullptr || loaded_level() < 0) {
        ImGui::TextDisabled("No level running.");
        return;
    }
    int bolts = rd<std::int32_t>(kBolts);
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::InputInt("Bolts (0x1a79f8)", &bolts, 100, 1000)) {
        const int v = std::clamp(bolts, 0, 99999999);
        poke([v] { wr<std::int32_t>(kBolts, v); });
        g_holds.bolts_value = v;
    }
    if (ImGui::Button("+1000 bolts")) poke([] { wr<std::int32_t>(kBolts, std::min(rd<std::int32_t>(kBolts) + 1000, 99999999)); });
    ImGui::SameLine();
    if (ImGui::Button("+100000 bolts")) poke([] { wr<std::int32_t>(kBolts, std::min(rd<std::int32_t>(kBolts) + 100000, 99999999)); });
    ImGui::SameLine();
    bool hold = g_holds.bolts;
    if (ImGui::Checkbox("Hold the bolts", &hold)) {
        g_holds.bolts_value = rd<std::int32_t>(kBolts);
        g_holds.bolts = hold;
    }
    int mult = g_holds.bolt_mult;
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::SliderInt("Bolt multiplier (the bolts picked up)", &mult, 1, 20)) g_holds.bolt_mult = mult;
    int rari = rd<std::int32_t>(kRaritanium);
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::InputInt("Raritanium (0x1a79fc)", &rari, 10, 100)) {
        const int v = std::clamp(rari, 0, 99999999);
        poke([v] { wr<std::int32_t>(kRaritanium, v); });
    }
    ImGui::Text("In hand 0x%02x %s, last weapon 0x%02x %s", rd<std::uint8_t>(kInHand),
                item_info(rd<std::uint8_t>(kInHand)) != nullptr ? item_info(rd<std::uint8_t>(kInHand))->name : "",
                rd<std::uint8_t>(kLastWeapon), item_info(rd<std::uint8_t>(kLastWeapon)) != nullptr ? item_info(rd<std::uint8_t>(kLastWeapon))->name : "");

    ImGui::SeparatorText("Nanotech");
    int hp = rd<std::int32_t>(kHealth);
    const int hpmax = rd<std::int32_t>(kHealthMax);
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::InputInt("Nanotech (0x18c2ec)", &hp)) {
        const int v = std::clamp(hp, 1, 999);
        poke([v] { wr<std::int32_t>(kHealth, v); });
    }
    ImGui::SameLine();
    ImGui::Text("of %d (0x1a7a00)", hpmax);
    if (ImGui::Button("Refill")) poke([] { wr<std::int32_t>(kHealth, rd<std::int32_t>(kHealthMax)); });
    ImGui::SameLine();
    bool god = g_holds.god;
    if (ImGui::Checkbox("God mode (the nanotech held at its maximum)", &god)) g_holds.god = god;
    ImGui::TextDisabled("The maximum is the game's own sum (4, the experience's levels, the Nanotech Boosts: the Unlocks tab).");
    int hexp = rd<std::int32_t>(kHealthExp);
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::InputInt("Nanotech experience (0x1a7a0c)", &hexp, 10, 100)) {
        const int v = std::max(hexp, 0);
        poke([v] { wr<std::int32_t>(kHealthExp, v); });
    }

    ImGui::SeparatorText("Position");
    bool flying = g_fly.on;
    if (ImGui::Checkbox("Move Ratchet (F6 / L3)", &flying)) fly_set(flying);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160.0f);
    float speed = g_fly.speed;
    if (ImGui::SliderFloat("Move speed", &speed, 1.0f, 60.0f, "%.0f", ImGuiSliderFlags_Logarithmic)) g_fly.speed = speed;
    if (flying)
        ImGui::TextDisabled("WASD / left stick move (from the camera), E Q / R1 L1 up / down, Shift / R2 faster; off: he falls.\n"
                            "While this window has the pad (the Game tab), only the keyboard moves him.");
    const Vec3 p = hero_position();
    const std::uint32_t hm = rd<std::uint32_t>(kHeroMoby);
    ImGui::Text("The hero's moby %08x   velocity %.3f %.3f %.3f", hm, static_cast<double>(rd<float>(kPlayer + 0xf0)),
                static_cast<double>(rd<float>(kPlayer + 0xf4)), static_cast<double>(rd<float>(kPlayer + 0xf8)));
    static Vec3 edit;
    static bool editing = false;
    if (!editing) edit = p;
    ImGui::SetNextItemWidth(300.0f);
    ImGui::DragFloat3("Position (0x189ea0)", &edit.x, 0.1f, -10000.0f, 10000.0f, "%.2f");
    editing = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit()) hero_teleport(edit);
    float yaw = rd<float>(kRot + 8);
    ImGui::SetNextItemWidth(300.0f);
    if (ImGui::SliderAngle("Facing", &yaw, -180.0f, 180.0f)) hero_teleport(p, &yaw);
    ImGui::TextUnformatted("Nudge:");
    static float step = 2.0f;
    ImGui::SameLine();
    if (ImGui::Button("+X")) hero_teleport({p.x + step, p.y, p.z});
    ImGui::SameLine();
    if (ImGui::Button("-X")) hero_teleport({p.x - step, p.y, p.z});
    ImGui::SameLine();
    if (ImGui::Button("+Y")) hero_teleport({p.x, p.y + step, p.z});
    ImGui::SameLine();
    if (ImGui::Button("-Y")) hero_teleport({p.x, p.y - step, p.z});
    ImGui::SameLine();
    if (ImGui::Button("Up")) hero_teleport({p.x, p.y, p.z + step});
    ImGui::SameLine();
    if (ImGui::Button("Down")) hero_teleport({p.x, p.y, p.z - step});
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90.0f);
    ImGui::InputFloat("##step", &step, 0.0f, 0.0f, "%.1f");
    ImGui::SameLine();
    if (ImGui::Button("Forward")) {
        const float y = rd<float>(kRot + 8);
        hero_teleport({p.x + std::cos(y) * step, p.y + std::sin(y) * step, p.z});
    }

    ImGui::SeparatorText("Saved positions (devtools_positions.txt)");
    if (!g_saved_loaded) positions_load();
    const int level = loaded_level();
    for (int i = 0; i < static_cast<int>(g_saved_pos.size()); ++i) {
        SavedPos& sp = g_saved_pos[static_cast<std::size_t>(i)];
        ImGui::PushID(i);
        if (ImGui::Button("Save")) {
            sp = {true, level, p, rd<float>(kRot + 8)};
            positions_save();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!sp.set || sp.level != level);
        if (ImGui::Button("Go")) hero_teleport(sp.p, &sp.yaw);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (sp.set) ImGui::Text("%d: %s  %.1f %.1f %.1f", i + 1, level_name(sp.level), static_cast<double>(sp.p.x), static_cast<double>(sp.p.y),
                                static_cast<double>(sp.p.z));
        else ImGui::TextDisabled("%d: -", i + 1);
        ImGui::PopID();
    }
}

// --- Mobys ---
// rac1's moby (0x100 bytes): +0x10 the position, +0x20 the state (negative: dead / unused; 0xff past the last), +0x64
// the update function, +0xaa the class
constexpr std::uint32_t kMobySize = 0x100;
std::uint32_t mobys_first() {
    const int l = loaded_level();
    return l >= 0 ? rd<std::uint32_t>(kLevelAddr[l].mobys) : 0;
}
std::uint32_t mobys_last() {
    const int l = loaded_level();
    return l >= 0 ? rd<std::uint32_t>(kLevelAddr[l].mobys + 4) : 0;
}
template <typename F>
void for_each_moby(F&& f) {
    const std::uint32_t first = mobys_first(), last = mobys_last();
    if (first == 0 || last < first || last - first > 0x400000u) return;
    for (std::uint32_t m = first; m <= last; m += kMobySize) f(m);
}
bool moby_live(std::uint32_t m) { return static_cast<std::int8_t>(rd<std::uint8_t>(m + 0x20)) >= 0; }
int moby_class(std::uint32_t m) { return rd<std::int16_t>(m + 0xaa); }

namespace {
// (RAC2_DEVTOOLS_SCRIPT's `mobys <metres>`) the live mobys within that distance of the hero, nearest first
void mobys_say(double metres) {
    const Vec3 h = rv(kPos);
    std::vector<std::pair<float, std::uint32_t>> near;
    for_each_moby([&](std::uint32_t m) {
        if (!moby_live(m)) return;
        const Vec3 p = rv(m + 0x10);
        const float d = std::sqrt((p.x - h.x) * (p.x - h.x) + (p.y - h.y) * (p.y - h.y) + (p.z - h.z) * (p.z - h.z));
        if (d <= metres) near.emplace_back(d, m);
    });
    std::sort(near.begin(), near.end());
    std::fprintf(stderr, "[devtools]   %zu live mobys within %.0f m:", near.size(), metres);
    for (const auto& [d, m] : near) {
        const Vec3 p = rv(m + 0x10);
        std::fprintf(stderr, " [%08x class %d update %08x kind %d at %.1f %.1f %.1f, %.1f m]", m, moby_class(m), rd<std::uint32_t>(m + 0x64),
                     rd<std::uint32_t>(m + 0x24) ? rd<std::int16_t>(rd<std::uint32_t>(m + 0x24) + 70) : -1,
                     static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.z), static_cast<double>(d));
    }
    std::fprintf(stderr, "\n");
}
// (`near <class> <metres>`) the place that far short of the nearest live moby of that class, on the line from the hero, and the
// facing toward it
bool moby_near(int cls, double metres, Vec3& to, float& yaw) {
    const Vec3 h = rv(kPos);
    float best = 1e30f;
    Vec3 at{};
    for_each_moby([&](std::uint32_t m) {
        if (!moby_live(m) || moby_class(m) != cls) return;
        const Vec3 p = rv(m + 0x10);
        const float d = (p.x - h.x) * (p.x - h.x) + (p.y - h.y) * (p.y - h.y);
        if (d < best) best = d, at = p;
    });
    if (best >= 1e30f) return false;
    const float dx = at.x - h.x, dy = at.y - h.y, l = std::max(1e-3f, std::sqrt(dx * dx + dy * dy));
    to = {at.x - dx / l * static_cast<float>(metres), at.y - dy / l * static_cast<float>(metres), at.z + 0.5f};
    yaw = std::atan2(dy, dx);
    return true;
}
}  // namespace

void tab_mobys(host::GameThread* game) {
    g_game = game;
    if (game == nullptr || loaded_level() < 0) {
        ImGui::TextDisabled("No level running.");
        return;
    }
    const int l = loaded_level();
    ImGui::Text("The mobys from 0x%08x to 0x%08x (the level's words at 0x%08x)", mobys_first(), mobys_last(), kLevelAddr[l].mobys);
    struct ClassInfo {
        int alive = 0, all = 0;
        std::uint32_t fn = 0;
    };
    std::map<int, ClassInfo> classes;
    for_each_moby([&](std::uint32_t m) {
        ClassInfo& c = classes[moby_class(m)];
        ++c.all;
        if (moby_live(m)) ++c.alive;
        if (c.fn == 0) c.fn = rd<std::uint32_t>(m + 0x64);
    });
    if (ImGui::CollapsingHeader("Classes")) {
        if (ImGui::BeginTable("classes", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 200))) {
            ImGui::TableSetupColumn("Class");
            ImGui::TableSetupColumn("Alive / all");
            ImGui::TableSetupColumn("Update");
            ImGui::TableHeadersRow();
            for (const auto& [cls, c] : classes) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%d (0x%x)%s", cls, cls, cls == 0 ? " (the hero)" : "");
                ImGui::TableNextColumn();
                ImGui::Text("%d / %d", c.alive, c.all);
                ImGui::TableNextColumn();
                if (c.fn == 0) ImGui::TextDisabled("-");
                else ImGui::Text("%08x", c.fn);
            }
            ImGui::EndTable();
        }
    }
    static float radius = 30.0f;
    static bool only_live = true;
    ImGui::SetNextItemWidth(200);
    ImGui::SliderFloat("Within", &radius, 5.0f, 500.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
    ImGui::SameLine();
    ImGui::Checkbox("Alive only", &only_live);
    const Vec3 hp = hero_position();
    struct Row {
        std::uint32_t m;
        float d;
    };
    std::vector<Row> rows;
    for_each_moby([&](std::uint32_t m) {
        if (only_live && !moby_live(m)) return;
        const float d = dist(rv(m + 0x10), hp);
        if (d <= radius) rows.push_back({m, d});
    });
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.d < b.d; });
    ImGui::Text("%zu mobys within %.0f of the hero", rows.size(), static_cast<double>(radius));
    if (ImGui::BeginTable("mobys", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 300))) {
        ImGui::TableSetupColumn("Moby");
        ImGui::TableSetupColumn("Class");
        ImGui::TableSetupColumn("State");
        ImGui::TableSetupColumn("Distance");
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (const Row& r : rows) {
            const std::uint32_t m = r.m;
            ImGui::PushID(static_cast<int>(m));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%08x", m);
            ImGui::TableNextColumn();
            ImGui::Text("%d", moby_class(m));
            ImGui::TableNextColumn();
            ImGui::Text("%d", static_cast<std::int8_t>(rd<std::uint8_t>(m + 0x20)));
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", static_cast<double>(r.d));
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Go to")) {
                Vec3 t = rv(m + 0x10);
                t.z += 2.0f;
                hero_teleport(t);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

// --- Unlocks ---
void tab_unlocks(host::GameThread* game) {
    g_game = game;
    if (game == nullptr || loaded_level() < 0) {
        ImGui::TextDisabled("No level running.");
        return;
    }
    if (ImGui::Button("Unlock everything")) unlock_everything();
    ImGui::SameLine();
    ImGui::TextDisabled("(every weapon, gadget and item, %d ammo for each weapon with less, the boosts, every level on the map)", kFillAmmo);
    ImGui::SeparatorText("Nanotech Boosts (0x1a7a28: +1 to the nanotech's maximum each)");
    for (int i = 0; i < kBoostCount; ++i) {
        bool on = rd<std::uint8_t>(kBoosts + static_cast<std::uint32_t>(i)) != 0;
        ImGui::PushID(i);
        if (i % 5 != 0) ImGui::SameLine();
        if (ImGui::Checkbox("##boost", &on)) {
            const std::uint8_t v = on ? 1 : 0;
            poke([i, v] { wr<std::uint8_t>(kBoosts + static_cast<std::uint32_t>(i), v); });
        }
        ImGui::SameLine();
        ImGui::Text("%d", i + 1);
        ImGui::PopID();
    }
    if (ImGui::Button("All ten")) poke([] {
        for (int i = 0; i < kBoostCount; ++i) wr<std::uint8_t>(kBoosts + static_cast<std::uint32_t>(i), 1);
    });

    ImGui::SeparatorText("The ship's map (0x1a7be8: a byte per level)");
    ImGui::TextDisabled("The level load writes 2 for the level it loads (a new game starts with Aranos' 1).");
    if (ImGui::Button("Every level on the map")) poke([] {
        for (int l = 0; l < 27; ++l)
            if (rd<std::uint8_t>(kPlanets + static_cast<std::uint32_t>(l)) == 0) wr<std::uint8_t>(kPlanets + static_cast<std::uint32_t>(l), 1);
    });
    if (ImGui::BeginTable("planets", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 160))) {
        ImGui::TableSetupColumn("Level");
        ImGui::TableSetupColumn("Byte");
        ImGui::TableHeadersRow();
        for (int l = 0; l < 27; ++l) {
            ImGui::PushID(l);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%d %s", l, kLevels[l]);
            ImGui::TableNextColumn();
            int v = rd<std::uint8_t>(kPlanets + static_cast<std::uint32_t>(l));
            ImGui::SetNextItemWidth(120.0f);
            if (ImGui::SliderInt("##p", &v, 0, 2)) {
                const std::uint8_t b = static_cast<std::uint8_t>(v);
                poke([l, b] { wr<std::uint8_t>(kPlanets + static_cast<std::uint32_t>(l), b); });
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Skill points (0x1a7a60: a byte each)");
    int sp = 0;
    for (int i = 0; i < kSkillPointCount; ++i) sp += rd<std::uint8_t>(kSkillPoints + static_cast<std::uint32_t>(i)) != 0 ? 1 : 0;
    ImGui::Text("%d of %d", sp, kSkillPointCount);
    ImGui::SameLine();
    if (ImGui::Button("All skill points")) poke([] {
        for (int i = 0; i < kSkillPointCount; ++i) wr<std::uint8_t>(kSkillPoints + static_cast<std::uint32_t>(i), 1);
    });
    ImGui::SameLine();
    if (ImGui::Button("None##sp")) poke([] {
        for (int i = 0; i < kSkillPointCount; ++i) wr<std::uint8_t>(kSkillPoints + static_cast<std::uint32_t>(i), 0);
    });

    items_section();
}

namespace {

void set_owned(int id, bool owned) {
    const std::uint32_t o = kItemsOwned + static_cast<std::uint32_t>(id), t = kItems2 + static_cast<std::uint32_t>(id);
    const std::uint8_t v = owned ? 1 : 0;
    poke([o, t, v] {
        wr<std::uint8_t>(o, v);
        if (v != 0 && rd<std::uint8_t>(t) == 0) wr<std::uint8_t>(t, 1);
    });
}
// (on the game's thread)
void own_now(std::uint32_t id) {
    wr<std::uint8_t>(kItemsOwned + id, 1);
    if (rd<std::uint8_t>(kItems2 + id) == 0) wr<std::uint8_t>(kItems2 + id, 1);
}

// a variant's name: the item's own, its upgraded one, Mega / Ultra, or the number alone (a cut one: the game's text names
// the Platinum weapons, with no number known for them)
std::string variant_name(const ItemInfo& it, int v) {
    const std::string up = it.upgraded != nullptr ? it.upgraded : it.name;
    char n[16];
    std::snprintf(n, sizeof n, " (%d)", v);
    if (v == it.id) return std::string(it.name) + n;
    if (v == it.up && v != 0) return up + n;
    if (v == it.mega && v != 0) return "Mega " + up + n;
    if (v == it.ultra && v != 0) return "Ultra " + up + n;
    return std::string("variant") + n;
}

void items_section() {
    ImGui::SeparatorText("Weapons (by number: owned 0x1a7af8, ammo 0x139688, experience 0x139868, variant 0x139568)");
    ImGui::TextWrapped("The variant is the weapon the item is now: its upgraded one (V2), Mega and Ultra (the Challenge Mode's). "
                       "The game upgrades a weapon when its experience reaches the threshold; set here, it is that weapon at once.");
    static int fill = kFillAmmo;
    if (ImGui::Button("Every weapon")) poke([] {
        for (const ItemInfo& it : kItemTable)
            if (it.kind == Kind::Weapon) own_now(it.id);
    });
    ImGui::SameLine();
    if (ImGui::Button("All upgraded")) poke([] {
        for (const ItemInfo& it : kItemTable)
            if (it.up != 0) wr<std::uint8_t>(kVariant + it.id, it.up);
    });
    ImGui::SameLine();
    if (ImGui::Button("All Mega")) poke([] {
        for (const ItemInfo& it : kItemTable)
            if (it.mega != 0) wr<std::uint8_t>(kVariant + it.id, it.mega);
    });
    ImGui::SameLine();
    if (ImGui::Button("All Ultra")) poke([] {
        for (const ItemInfo& it : kItemTable)
            if (it.ultra != 0) wr<std::uint8_t>(kVariant + it.id, it.ultra);
    });
    ImGui::SameLine();
    if (ImGui::Button("All back to V1")) poke([] {
        for (const ItemInfo& it : kItemTable)
            if (it.kind == Kind::Weapon) wr<std::uint8_t>(kVariant + it.id, it.id);
    });
    if (ImGui::Button("Ammo of the owned to")) {
        const int v = fill;
        poke([v] {
            for (const ItemInfo& it : kItemTable)
                if (it.kind == Kind::Weapon && rd<std::uint8_t>(kItemsOwned + it.id) != 0) wr<std::int32_t>(kAmmo + 4u * it.id, v);
        });
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    ImGui::InputInt("##fill", &fill, 10, 100);
    fill = std::clamp(fill, 0, 9999);
    ImGui::SameLine();
    bool inf = g_holds.ammo;
    if (ImGui::Checkbox("Infinite ammo", &inf)) g_holds.ammo = inf;

    if (ImGui::BeginTable("weapons", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit, ImVec2(0, 320))) {
        ImGui::TableSetupColumn("Owned");
        ImGui::TableSetupColumn("Weapon", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Ammo");
        ImGui::TableSetupColumn("Experience");
        ImGui::TableSetupColumn("Variant");
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();
        for (const ItemInfo& it : kItemTable) {
            if (it.kind != Kind::Weapon) continue;
            const std::uint32_t id = it.id;
            ImGui::PushID(static_cast<int>(id));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            bool owned = rd<std::uint8_t>(kItemsOwned + id) != 0;
            if (ImGui::Checkbox("##own", &owned)) set_owned(static_cast<int>(id), owned);
            ImGui::TableNextColumn();
            ImGui::Text("%s  0x%02x", it.name, id);
            ImGui::TableNextColumn();
            int ammo = rd<std::int32_t>(kAmmo + 4u * id);
            ImGui::SetNextItemWidth(110.0f);
            if (ImGui::InputInt("##ammo", &ammo, 1, 10)) {
                const int v = std::clamp(ammo, 0, 9999);
                poke([id, v] { wr<std::int32_t>(kAmmo + 4u * id, v); });
            }
            ImGui::TableNextColumn();
            int exp = rd<std::int32_t>(kWeaponExp + 4u * id);
            ImGui::SetNextItemWidth(110.0f);
            if (ImGui::InputInt("##exp", &exp, 10, 100)) {
                const int v = std::max(exp, 0);
                poke([id, v] { wr<std::int32_t>(kWeaponExp + 4u * id, v); });
            }
            ImGui::TableNextColumn();
            const int cur = rd<std::uint8_t>(kVariant + id);
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::BeginCombo("##variant", variant_name(it, cur).c_str())) {
                for (int v : {static_cast<int>(it.id), static_cast<int>(it.up), static_cast<int>(it.mega), static_cast<int>(it.ultra)}) {
                    if (v == 0) continue;
                    if (ImGui::Selectable(variant_name(it, v).c_str(), v == cur)) {
                        const std::uint8_t b = static_cast<std::uint8_t>(v);
                        poke([id, b] { wr<std::uint8_t>(kVariant + id, b); });
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            int raw = cur;
            ImGui::SetNextItemWidth(80.0f);
            if (ImGui::InputInt("##raw", &raw, 0, 0) && raw >= 0 && raw < kVariantCount) {
                const std::uint8_t b = static_cast<std::uint8_t>(raw);
                poke([id, b] { wr<std::uint8_t>(kVariant + id, b); });
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    for (Kind kind : {Kind::Gadget, Kind::Item}) {
        ImGui::SeparatorText(kind == Kind::Gadget ? "Gadgets" : "Items");
        if (ImGui::Button(kind == Kind::Gadget ? "Every gadget" : "Every item"))
            poke([kind] {
                for (const ItemInfo& it : kItemTable)
                    if (it.kind == kind) own_now(it.id);
            });
        int col = 0;
        for (const ItemInfo& it : kItemTable) {
            if (it.kind != kind) continue;
            ImGui::PushID(it.id);
            if (col % 4 != 0) ImGui::SameLine(static_cast<float>(col % 4) * 180.0f + 8.0f);
            ++col;
            bool owned = rd<std::uint8_t>(kItemsOwned + it.id) != 0;
            if (ImGui::Checkbox(it.name, &owned)) set_owned(it.id, owned);
            ImGui::PopID();
        }
    }

    ImGui::SeparatorText("The other numbers (no name known: cut, or not items)");
    ImGui::TextWrapped("The numbers no weapon, gadget or item of the final game has. Owning one may do nothing, or bring back what "
                       "was cut.");
    int col = 0;
    for (int id = 1; id < kItemCount; ++id) {
        if (item_info(id) != nullptr) continue;
        ImGui::PushID(id);
        if (col % 6 != 0) ImGui::SameLine(static_cast<float>(col % 6) * 110.0f + 8.0f);
        ++col;
        bool owned = rd<std::uint8_t>(kItemsOwned + static_cast<std::uint32_t>(id)) != 0;
        char label[16];
        std::snprintf(label, sizeof label, "0x%02x", id);
        if (ImGui::Checkbox(label, &owned)) set_owned(id, owned);
        ImGui::PopID();
    }
}

// Every weapon, gadget and item of the final game owned (the weapons with less ammo given kFillAmmo), the ten Nanotech
// Boosts, every level on the ship's map.
void unlock_everything() {
    poke([] {
        for (const ItemInfo& it : kItemTable) {
            own_now(it.id);
            const std::uint32_t a = kAmmo + 4u * it.id;
            if (it.kind == Kind::Weapon && rd<std::int32_t>(a) < kFillAmmo) wr<std::int32_t>(a, kFillAmmo);
        }
        for (int i = 0; i < kBoostCount; ++i) wr<std::uint8_t>(kBoosts + static_cast<std::uint32_t>(i), 1);
        for (int l = 0; l < 27; ++l)
            if (rd<std::uint8_t>(kPlanets + static_cast<std::uint32_t>(l)) == 0) wr<std::uint8_t>(kPlanets + static_cast<std::uint32_t>(l), 1);
    });
}

}  // namespace

}  // namespace rac2::devtools
