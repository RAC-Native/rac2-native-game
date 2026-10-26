// The debug tools' tabs on the game's state (openly invented, src/_devtools/README.md).
//
// Going Commando's state is the recompiled game's own, at the PS2's addresses: the save game's block in the core
// (0x1a79f0 on: the level, the bolts...), each level's own globals (its code links the engine again: the camera, the next
// level, the level exit are at other addresses in each level, rc2_addresses.inc), the mobys (rac1's layout, 0x100 bytes
// each: docs/mrp-roadmap.md). What these tabs write is written on the game's thread, between two of its frames
// (rc::pad_set_game_hook), or at once while the game is held (the Game tab's Pause).
#include "dev_game.h"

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
// the hero (core, the same in every level: the levels' code reaches it as 0x190000 - 0x61e0): rac1's player block
// (0x13f350 there) in another layout. +0x80 the position, +0x90 the angles (+0x98 the facing), +0xd0 / +0xe0 two
// points above it, +0xf0 .. +0x140 the velocities, +0x1d90 the last 32 positions, +0x2290 the hero's moby, +0x24cc the
// nanotech (what a hit takes from: level 0's 0x2a4fb4; at 0, 0x360d30 the death)
constexpr std::uint32_t kPlayer = 0x189e20;
constexpr std::uint32_t kPos = kPlayer + 0x80, kRot = kPlayer + 0x90;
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
    const void* p = ee_ram_ptr_const(a);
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
} g_holds;

// (testing) RAC2_DEVTOOLS_SCRIPT="<vsync>:<command>,...": the tabs' actions at those vsyncs, each said on stderr: `warp <level>`,
// `bolts <n>`, `god <0|1>`, `health <n>`, `up <metres>` (a teleport that high above the hero), `boosts` (all ten),
// `hide <0..4>` (the layers: none, the ties, the shrubs, the mobys, the tfrags), `tab <n>` (the window on its n-th tab), `say` (the level, the hero's position,
// nanotech, bolts)
struct ScriptStep {
    std::uint64_t vsync;
    std::string cmd;
    double arg;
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
            ScriptStep st{std::strtoull(one.c_str(), nullptr, 10), one.substr(colon + 1), 0.0};
            if (const std::size_t sp = st.cmd.find(' '); sp != std::string::npos) {
                st.arg = std::atof(st.cmd.c_str() + sp + 1);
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
void warp(int level);
void run_script(std::uint64_t vs) {
    static std::vector<ScriptStep> steps = parse_script();
    static std::size_t next = 0;
    while (next < steps.size() && steps[next].vsync <= vs) {
        const ScriptStep& st = steps[next++];
        const int l = loaded_level();
        if (st.cmd == "warp" && l >= 0) warp(static_cast<int>(st.arg));
        else if (st.cmd == "bolts") wr<std::int32_t>(kBolts, static_cast<std::int32_t>(st.arg));
        else if (st.cmd == "god") g_holds.god = st.arg != 0.0;
        else if (st.cmd == "tab") g_script_tab = static_cast<int>(st.arg);
        else if (st.cmd == "health") wr<std::int32_t>(kHealth, static_cast<std::int32_t>(st.arg));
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
        }
        say(st.cmd.c_str());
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

void game_hook(rc::Ctx& c) {
    static std::uint64_t last = ~0ull;
    const std::uint64_t vs = rc::kernel_vsyncs();
    if (vs == last) return;  // (both ports are read: once a frame)
    last = vs;
    g_gp.store(static_cast<std::uint32_t>(c.gpr[28].lo), std::memory_order_relaxed);
    run_script(vs);
    std::vector<std::function<void(rc::Ctx&)>> jobs;
    {
        std::lock_guard<std::mutex> lock(g_jobs_m);
        jobs.swap(g_jobs);
    }
    for (auto& j : jobs) j(c);
    if (loaded_level() < 0) return;
    if (g_holds.bolts) wr<std::int32_t>(kBolts, g_holds.bolts_value);
    if (g_holds.god && rd<std::int32_t>(kHealth) > 0) wr<std::int32_t>(kHealth, rd<std::int32_t>(kHealthMax));  // (not once dead)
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
// A teleport: the position (the hero's, the two points above it, the last 32, the moby's) set, the velocities cleared;
// the game's next frame finds the ground (or makes him fall).
void hero_teleport(const Vec3& p, const float* yaw) {
    const Vec3 to = p;
    const bool turn = yaw != nullptr;
    const float y = turn ? *yaw : 0.0f;
    poke([to, turn, y] {
        const Vec3 old = rv(kPos);
        wv(kPos, to);
        for (std::uint32_t above : {kPlayer + 0xd0u, kPlayer + 0xe0u}) {
            Vec3 a = rv(above);
            wv(above, {to.x, to.y, to.z + (a.z - old.z)});
        }
        for (std::uint32_t i = 0; i < 32; ++i) wv(kPosRing + i * 16, to);
        for (std::uint32_t v : {0xf0u, 0x110u, 0x120u, 0x140u}) wv(kPlayer + v, {});
        if (turn) wr<float>(kRot + 8, y);
        if (const std::uint32_t m = rd<std::uint32_t>(kHeroMoby); m != 0) wv(m + 0x10, to);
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

    ImGui::SeparatorText("Position");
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

    ImGui::SeparatorText("Items (0x1a7af8: owned, a byte by the item's number)");
    ImGui::TextWrapped("The items' numbers only: their names, their ammo and the item in hand are not known in Going Commando's memory "
                       "yet (a new game owns 0x06, 0x1e, 0x2a and 0x2f). The second byte (0x1a7b30) is 1 for each item a new game starts "
                       "with; Owned set here sets the second byte too, as a new game has them.");
    if (ImGui::BeginTable("items", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 300))) {
        ImGui::TableSetupColumn("Item");
        ImGui::TableSetupColumn("Owned");
        ImGui::TableSetupColumn("Second byte");
        ImGui::TableHeadersRow();
        for (int id = 1; id < kItemCount; ++id) {
            const std::uint32_t o = kItemsOwned + static_cast<std::uint32_t>(id), t = kItems2 + static_cast<std::uint32_t>(id);
            ImGui::PushID(id);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("0x%02x", id);
            ImGui::TableNextColumn();
            bool owned = rd<std::uint8_t>(o) != 0;
            if (ImGui::Checkbox("##own", &owned)) {
                const std::uint8_t v = owned ? 1 : 0;
                poke([o, t, v] {
                    wr<std::uint8_t>(o, v);
                    if (v != 0 && rd<std::uint8_t>(t) == 0) wr<std::uint8_t>(t, 1);
                });
            }
            ImGui::TableNextColumn();
            ImGui::Text("%u", rd<std::uint8_t>(t));
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

}  // namespace rac2::devtools
