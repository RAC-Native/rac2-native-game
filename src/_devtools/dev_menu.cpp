// The debug tools' window (openly invented, src/_devtools/README.md).
#include "dev_menu.h"

#include "dev_game.h"
#include "native/look_tools.h"

#include "host/settings.h"
#ifdef RAC2_HAVE_GAME
#include "game/ovl/moby_draw.h"
#include "host/game.h"
#include <rac/ps2/snd989_iop.h>
#include <rac/ps2/movie_hw.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/recomp/rc_gpu.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu1.h>
#include "render/gs_renderer.h"
#endif
#include <platform/platform.h>
#include "rac_game/prof.h"
#include <rac/profiler/view/profiler_view.h>

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace rac2::devtools {

#ifndef RAC2_HAVE_GAME
// (built without the game: dev_game.cpp left out)
void tab_player(host::GameThread*) { ImGui::TextDisabled("Built without the game."); }
void tab_mobys(host::GameThread*) { ImGui::TextDisabled("Built without the game."); }
void tab_levels(host::GameThread*) { ImGui::TextDisabled("Built without the game."); }
void tab_unlocks(host::GameThread*) { ImGui::TextDisabled("Built without the game."); }
#endif

namespace {

bool g_open = false;
std::string g_tab;  // (--debug-tools=<tab>, RAC2_DEBUG_TOOLS=<tab>, L1 / R1: the window on that tab at its next draw)
std::string g_cur;  // the tab shown
HostView g_host;
bool g_focus = false;            // (the window opened: focused, so that the pad's navigation starts in it)
bool g_pad_drives = true;        // the pad drives the window while it is open (the game gets no buttons)
bool g_pause_when_open = false;  // the game held while the window is open
bool g_paused_by_window = false;
bool g_stats = false;  // the stats overlay
std::uint16_t g_prev_buttons = 0;
// R3 opens and closes the window: off unless asked for (RAC2_DEBUG_R3=1, the Game tab), so that the game keeps its R3
bool g_r3 = [] {
    const char* v = std::getenv("RAC2_DEBUG_R3");
    return v != nullptr && *v != 0 && *v != '0';
}();
bool g_was_owned = false;  // the window, or moving Ratchet by hand, had the pad last frame
bool g_held = false;       // the window just opened or closed: the game gets no buttons until every one is let go
bool g_used = false;       // the debug tools are in use: the window opened once (F6 and L3 move Ratchet by hand from then on)
int g_tab_step = 0;   // L1 / R1 pressed: the tab before / after

// The tabs in the order shown (L1 / R1 go through them).
constexpr const char* kTabs[] = {"Profiler", "Game", "Player", "Mobys", "Levels", "Unlocks", "Rendering", "Lights", "Textures", "Display", "Audio", "Input", "Engine", "Environment"};

// The disc's level numbers (core 0x1a79f0, the current level: rc_iop.cpp's warp), as host/progress.cpp names them.
constexpr const char* kLevels[27] = {
    "Aranos",          "Oozla",  "Maktar Nebula", "Endako", "Barlow",     "Feltzin System",   "Notak",
    "Siberius",        "Tabora", "Dobbo",         "Hrugis Cloud", "Joba", "Todano",          "Boldan",
    "Aranos (prison)", "Gorn",   "Snivelak",      "Smolg",  "Damosel",    "Grelbin",          "Yeedil",
    "Insomniac Museum", "Dobbo orbit", "Damosel orbit", "Ship Shack", "Wupash Nebula", "Jamming Array",
};

#ifdef RAC2_HAVE_GAME
constexpr std::uint32_t kCurrentLevel = 0x1a79f0;
// the game's 52 sound slots (0x70 bytes from 0x1886d0, every level; the state byte at +4: game.cpp RAC2_PCM_STATS)
constexpr std::uint32_t kSoundSlots = 0x1886d0, kSoundSlot = 0x70;
constexpr int kSoundSlotCount = 52;

template <typename T>
T ee(std::uint32_t a) {
    const void* p = ee_ram_ptr_read(a);
    T v{};
    if (p != nullptr) std::memcpy(&v, p, sizeof v);
    return v;
}
int current_level() { return static_cast<int>(ee<std::uint32_t>(kCurrentLevel)); }
const char* level_name(int l) { return l >= 0 && l < 27 ? kLevels[l] : "?"; }
#endif

// The game's vsyncs a second, measured here every half second (the profiler's own measure needs it recording).
struct VsyncRate {
    std::uint64_t last = 0;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    double rate = 0.0;
    void update(std::uint64_t vsyncs) {
        const auto now = std::chrono::steady_clock::now();
        const double s = std::chrono::duration<double>(now - t0).count();
        if (s < 0.5) return;
        rate = last != 0 && vsyncs >= last ? static_cast<double>(vsyncs - last) / s : 0.0;
        last = vsyncs;
        t0 = now;
    }
} g_rate;
// The last frames' times (the Display tab's graphs), taken at each draw.
struct FrameHistory {
    static constexpr int kN = 240;
    float ms[kN] = {};
    float vps[kN] = {};
    int at = 0;
    void add(float frame_ms, float vsyncs_a_second) {
        ms[at] = frame_ms;
        vps[at] = vsyncs_a_second;
        at = (at + 1) % kN;
    }
} g_frames;

void tab_game(host::GameThread* game) {
    ImGui::Checkbox("Pad drives the window while it is open (the game gets no buttons)", &g_pad_drives);
    ImGui::Checkbox("R3 opens and closes the window (the game then never gets R3; RAC2_DEBUG_R3=1)", &g_r3);
    ImGui::Checkbox("Pause while the window is open", &g_pause_when_open);
    ImGui::Checkbox("Stats overlay", &g_stats);
    if (game == nullptr) {
        ImGui::TextDisabled("No game running (rac2-native <your image>.iso).");
        return;
    }
#ifdef RAC2_HAVE_GAME
    ImGui::Separator();
    const int level = current_level();
    const char* ov = rc::overlay_name();
    ImGui::Text("Level %d (%s)   code %s", level, level_name(level), ov != nullptr ? ov : "(the core alone)");
    ImGui::Text("Vsync %llu", static_cast<unsigned long long>(game->vsyncs()));
    ImGui::SameLine();
    ImGui::TextDisabled("  %.1f vsyncs a second (59.94 on the console)", g_rate.rate);
    bool paused = game->paused();
    if (ImGui::Checkbox("Pause", &paused)) {
        game->set_paused(paused);
        g_paused_by_window = false;  // (the user's own: left as it is when the window closes)
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!paused);
    if (ImGui::Button("Step one vsync")) game->step();
    ImGui::SameLine();
    if (ImGui::Button("Step 60")) {
        for (int i = 0; i < 60; ++i) game->step();
    }
    ImGui::EndDisabled();
    bool unpaced = game->unpaced();
    if (ImGui::Checkbox("No pacing (as fast as it goes)", &unpaced)) game->set_unpaced(unpaced);
    float speed = game->speed();
    ImGui::BeginDisabled(unpaced);
    ImGui::SetNextItemWidth(240.0f);
    if (ImGui::SliderFloat("Game speed", &speed, 0.1f, 4.0f, "%.2fx")) game->set_speed(speed);
    ImGui::SameLine();
    if (ImGui::Button("1x")) game->set_speed(1.0f);
    ImGui::EndDisabled();
    if (game->speed() != 1.0f) ImGui::TextDisabled("Not 1x: the vsyncs on the game's clock, not on the display's refresh.");
    ImGui::TextDisabled("The game's thread is held between two vsyncs: the game's state is never written. The sound plays on\n"
                        "alone while paused (the IOP's mirror).");
#endif
}

// --- the switches read at the start ---
// The MRP's paths and the renderer are chosen when the game starts, from their RAC2_* variables (rac2-native's own code
// reads them once). The tab keeps the ones picked for the next start in devtools_env.ini (beside settings.ini), set
// at the start (start_env) unless the environment already has them.
struct StartSwitch {
    const char* what;
    const char* var;
    int dflt;                      // its value when the variable is not set
    const char* const* names;      // by value
    int count;
};
const char* const kOnOff[] = {"off", "on"};
const char* const kTie[] = {"off (the generated port)", "on", "on, each packet checked against the program's"};
const char* const kMoby[] = {"off (the game's skinning)", "on", "off, checked against it", "off, checked (every record)"};
const char* const kMobysNative[] = {"replica (the records' vertices, the CPU's)", "native (skinned and lit on the GPU)"};
const char* const kWorldNative[] = {"replica (the records at the GS's positions)", "native (the MRP's projection and clipping)"};
const char* const kSkyNative[] = {"replica (the EE's triangles at the GS's positions)", "native (sky.mrps in the MRP's projection)"};
const char* const kFxNative[] = {"replica (the particles sized by the horizontal scale)", "native (their height the view's)"};
const char* const k2dNative[] = {"replica (the 2D at the Render Resolution)", "native (the 2D at the window's)"};
const char* const kChain2d[] = {"replica (the GS replica's primitives)", "MRP (its own reader of the GIF data)"};
const char* const kMobyDraw[] = {"off (the packets kicked)", "on", "off, each packet checked against its record's"};
const StartSwitch kStartSwitches[] = {
    {"Ties: drawn from templates and records", "RAC2_MRP_TIE", 1, kTie, 3},
    {"Ties: the vertices worked out on the GPU", "RAC2_MRP_TIE_GPU", 1, kOnOff, 2},
    {"Shrubs: drawn by the ties' path", "RAC2_MRP_SHRUB", 1, kTie, 3},
    {"Tfrags: drawn from records", "RAC2_MRP_TFRAG", 0, kTie, 3},
    {"Mobys: the hand port (start 0x00e)", "RAC2_VU1_MOBY", 1, kOnOff, 2},
    {"Mobys: drawn from records, the vertices on the GPU", "RAC2_MRP_MOBY_DRAW", -1, kMobyDraw, 3},
    {"Mobys: the skinning by the MRP's reference", "RAC2_MRP_MOBY", 0, kMoby, 4},
    {"Mobys: drawn natively by the MRP", "RAC2_MRP_MOBYS", -1, kMobysNative, 2},
    {"World: drawn natively by the MRP", "RAC2_MRP_WORLD", -1, kWorldNative, 2},
    {"Sky: drawn natively by the MRP", "RAC2_MRP_SKY", -1, kSkyNative, 2},
    {"Effects: in the widened view's shape", "RAC2_MRP_FX", -1, kFxNative, 2},
    {"2D: at the window's resolution", "RAC2_MRP_2D", -1, k2dNative, 2},
    {"2D: read by the MRP", "RAC2_MRP_CHAIN", -1, kChain2d, 2},
    {"VU1 hand ports (all)", "RAC2_VU1_HAND", 1, kOnOff, 2},
    {"GS: triangles of one state as one run", "RAC2_GS_RUNS", 1, kOnOff, 2},
    {"GS: a VU program's triangle tags at once", "RAC2_PACKED_TRIS", 1, kOnOff, 2},
};
// what this run started with (read once: the variables may be changed for the next start)
struct StartState {
    std::string renderer;  // RAC2_RENDERER
    bool soft_gs = false;
    std::vector<int> values;
};
const StartState& started() {
    static const StartState s = [] {
        StartState st;
        if (const char* r = std::getenv("RAC2_RENDERER")) st.renderer = r;
        st.soft_gs = std::getenv("RAC2_SOFT_GS") != nullptr;
        for (const StartSwitch& w : kStartSwitches) {
            const char* v = std::getenv(w.var);
            int d = w.dflt;
            if (d < 0) d = st.renderer == "mrp" ? 1 : 0;  // (RAC2_MRP_MOBY_DRAW, RAC2_MRP_MOBYS, RAC2_MRP_WORLD: on with the MRP's frame)
            // (RAC2_MRP_MOBYS: native / replica, or 1 / 0)
            const int named = v == nullptr ? -1 : std::strcmp(v, "native") == 0 || std::strcmp(v, "mrp") == 0 ? 1 : std::strcmp(v, "replica") == 0 ? 0 : -1;
            st.values.push_back(named >= 0 ? named : v != nullptr && *v != 0 ? std::atoi(v) : d);
        }
        return st;
    }();
    return s;
}
// the next start's: name -> value ("" removed)
std::vector<std::pair<std::string, std::string>> g_next_env;
bool g_next_env_loaded = false;

std::string next_env_path() {
    char* dir = SDL_GetPrefPath(nullptr, "rac2-native");
    if (dir == nullptr) return {};
    std::string p = std::string(dir) + "devtools_env.ini";
    SDL_free(dir);
    return p;
}
void next_env_load() {
    g_next_env_loaded = true;
    g_next_env.clear();
    const std::string p = next_env_path();
    std::FILE* f = p.empty() ? nullptr : std::fopen(p.c_str(), "r");
    if (f == nullptr) return;
    char line[512];
    while (std::fgets(line, sizeof line, f) != nullptr) {
        std::string l(line);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ')) l.pop_back();
        const std::size_t eq = l.find('=');
        if (l.empty() || l[0] == '#' || eq == std::string::npos || l.compare(0, 5, "RAC2_") != 0) continue;
        // (only the Rendering tab's own switches: a file from elsewhere sets no dump's path, no script)
        const std::string name = l.substr(0, eq);
        bool known = name == "RAC2_RENDERER" || name == "RAC2_SOFT_GS";
        for (const StartSwitch& w : kStartSwitches) known |= name == w.var;
        if (!known) continue;
        g_next_env.emplace_back(name, l.substr(eq + 1));
    }
    std::fclose(f);
}
void next_env_save() {
    const std::string p = next_env_path();
    std::FILE* f = p.empty() ? nullptr : std::fopen(p.c_str(), "w");
    if (f == nullptr) return;
    std::fprintf(f, "# the debug tools' switches for the next start (the Rendering tab); the environment's own win\n");
    for (const auto& [k, v] : g_next_env) std::fprintf(f, "%s=%s\n", k.c_str(), v.c_str());
    std::fclose(f);
}
const std::string* next_env(const char* var) {
    if (!g_next_env_loaded) next_env_load();
    for (const auto& kv : g_next_env)
        if (kv.first == var) return &kv.second;
    return nullptr;
}
void next_env_set(const char* var, const std::string& value) {  // ("": the default, removed)
    if (!g_next_env_loaded) next_env_load();
    g_next_env.erase(std::remove_if(g_next_env.begin(), g_next_env.end(), [var](const auto& kv) { return kv.first == var; }), g_next_env.end());
    if (!value.empty()) g_next_env.emplace_back(var, value);
    next_env_save();
}

// The VU1 programs Going Commando loads (docs/mrp.md), by their code's hash: what each draws.
const char* layer_name(std::uint64_t hash) {
    switch (hash) {
    case 0xe69a22593ba80e82ull: return "Ties (the level's static models)";
    case 0x617e427100e072d3ull: return "Shrubs (small static models)";
    case 0x7cd6461a1108d0efull: return "Mobys (the moving models: the hero, enemies, crates)";
    case 0xf42c16b8b9f7e9f8ull: return "Tfrags (the terrain)";
    default: return nullptr;
    }
}

void tab_rendering() {
    const StartState& st = started();
    ImGui::SeparatorText("Renderer (at the next start)");
    const bool mrp_now = st.renderer == "mrp";
    ImGui::Text("This run: %s%s", mrp_now ? "the MRP's frame (RAC2_RENDERER=mrp)" : "the GS replica",
                st.soft_gs ? ", the software GS (RAC2_SOFT_GS)" : ", the Vulkan GS");
    {
        const std::string* n = next_env("RAC2_RENDERER");
        int next = n != nullptr ? (*n == "mrp" ? 1 : 0) : (mrp_now ? 1 : 0);
        bool changed = ImGui::RadioButton("GS replica (the faithful reference)", &next, 0);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("MRP frame (docs/mrp-frame.md)", &next, 1);
        if (changed) next_env_set("RAC2_RENDERER", next == 1 ? "mrp" : "replica");
        const std::string* sg = next_env("RAC2_SOFT_GS");
        bool soft = sg != nullptr ? *sg == "1" : st.soft_gs;
        if (ImGui::Checkbox("Software GS (the CPU's, the reference; slow)", &soft)) next_env_set("RAC2_SOFT_GS", soft ? "1" : "");
        if (sg == nullptr && n == nullptr) ImGui::TextDisabled("The renderer is chosen when the game starts: a change here applies at the next start.");
        else ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "Kept for the next start (devtools_env.ini).");
    }

#ifdef RAC2_HAVE_GAME
    ImGui::SeparatorText("Level of Detail (live)");
    {
        // (src/game/ovl/moby_lod.cpp, world_lod.cpp: rac1-native's slider; Options > Graphics sets it at 0 / 25 / 50 / 75 / 100)
        int v = game::lod();
        ImGui::SetNextItemWidth(240.0f);
        if (ImGui::SliderInt("Level of Detail", &v, 0, 100, v == 0 ? "Original" : v == 100 ? "Maximum (no limit)" : "%d")) game::set_lod(v);
        const float s = game::lod_scale(v);
        if (v == 0) ImGui::TextDisabled("The game's own distances.");
        else if (s == 0.0f) ImGui::TextDisabled("The ties' and shrubs' draw distances, the ties' and the mobys' near models: no limit.");
        else ImGui::TextDisabled("The ties' and shrubs' draw distances, the ties' and the mobys' near models: x%.2f.", s);
    }
    ImGui::SeparatorText("Layers (live)");
    {
        // (vu1::g_layers_hidden: a hidden program's starts are not run, in the replica and in the MRP alike)
        static std::uint64_t prev_starts[vu1::kLayerProgs] = {};
        static double rate[vu1::kLayerProgs] = {};
        static auto t0 = std::chrono::steady_clock::now();
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (secs >= 1.0) {
            for (std::uint32_t i = 0; i < vu1::kLayerProgs; ++i) {
                const std::uint64_t n = vu1::g_layer_starts[i].load(std::memory_order_relaxed);
                rate[i] = static_cast<double>(n - prev_starts[i]) / secs;
                prev_starts[i] = n;
            }
            t0 = std::chrono::steady_clock::now();
        }
        const std::uint32_t n = std::min(vu1::program_count(), vu1::kLayerProgs - 1);
        std::uint64_t hidden = vu1::g_layers_hidden.load(std::memory_order_relaxed);
        std::vector<std::uint32_t> named, others;  // (the others: the ones this level starts, or hidden)
        for (std::uint32_t p = 1; p <= n; ++p) {
            if (layer_name(vu1::program_hash(p)) != nullptr) named.push_back(p);
            else if (rate[p] > 0.0 || (hidden >> p & 1) != 0) others.push_back(p);
        }
        auto row = [&](std::uint32_t p) {
            const char* name = layer_name(vu1::program_hash(p));
            bool shown = (hidden >> p & 1) == 0;
            ImGui::PushID(static_cast<int>(p));
            if (ImGui::Checkbox(name != nullptr ? name : vu1::program_name(p), &shown)) {
                hidden = shown ? hidden & ~(1ull << p) : hidden | (1ull << p);
                vu1::g_layers_hidden.store(hidden, std::memory_order_relaxed);
            }
            ImGui::SameLine(460.0f);
            ImGui::TextDisabled("%.0f starts/s", rate[p]);
            ImGui::PopID();
        };
        for (std::uint32_t p : named) row(p);
        if (!others.empty() && ImGui::TreeNode("The other VU1 programs (by their code's hash)")) {
            for (std::uint32_t p : others) row(p);
            ImGui::TreePop();
        }
        if (hidden != 0 && ImGui::Button("Show all")) vu1::g_layers_hidden.store(0, std::memory_order_relaxed);
        ImGui::TextDisabled("The level's other VU1 programs (the sky's, the effects'...) are listed by their code's hash, not named\n"
                            "yet. The HUD and the text are the EE's own packets (GIF paths 2 / 3): they have no switch here.");
    }

    ImGui::SeparatorText("Textures (live)");
    {
        static const char* const kDetail[] = {"As the GS has them (TEX1's mip levels and filters)", "The base level only (RAC2_NO_MIP)",
                                              "The base level, nearest (RAC2_NEAREST)"};
        int d = render::g_tex_detail.load(std::memory_order_relaxed);
        ImGui::SetNextItemWidth(380.0f);
        if (ImGui::Combo("Texture detail", &d, kDetail, 3)) render::g_tex_detail.store(d, std::memory_order_relaxed);
        ImGui::TextDisabled("The Vulkan GS's; the software GS reads RAC2_NO_MIP / RAC2_NEAREST at the start. Going Commando's own\n"
                            "textures are what the GS has; the MRP's full textures (every exported mip): Options > Graphics > Texture Detail.");
    }

#endif

    ImGui::SeparatorText("The MRP's paths (at the next start)");
    ImGui::TextDisabled("docs/mrp.md. Each is set when the game starts, by its variable: a change here applies at the next start.");
    if (ImGui::BeginTable("mrp", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch, 2.2f);
        ImGui::TableSetupColumn("This run", ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("Next start", ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("Variable", ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < std::size(kStartSwitches); ++i) {
            const StartSwitch& w = kStartSwitches[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(w.what);
            ImGui::TableNextColumn();
            const int v = std::clamp(st.values[i], 0, w.count - 1);
            if (v == 0) ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.25f, 1.0f), "%s", w.names[v]);
            else ImGui::TextUnformatted(w.names[v]);
            ImGui::TableNextColumn();
            const std::string* n = next_env(w.var);
            int next = n != nullptr ? std::clamp(std::atoi(n->c_str()), 0, w.count - 1) : -1;
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##next", next < 0 ? "(the default)" : w.names[next])) {
                if (ImGui::Selectable("(the default)", next < 0)) next_env_set(w.var, "");
                for (int k = 0; k < w.count; ++k)
                    if (ImGui::Selectable(w.names[k], k == next)) next_env_set(w.var, std::to_string(k));
                ImGui::EndCombo();
            }
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", w.var);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

#ifdef RAC2_HAVE_GAME
    ImGui::SeparatorText("Statistics (live)");
    ImGui::Text("Primitives drawn since the start: %llu", static_cast<unsigned long long>(rc::gpu_primitives()));
    const render::GsStats& g = render::g_gs_stats;
    if (g.vsync.load() == 0) {
        ImGui::TextDisabled("The Vulkan GS's counts: none yet (the software GS, or no game).");
    } else {
        ImGui::Text("The Vulkan GS over 60 vsyncs (at vsync %llu, as RAC2_GPU_STATS prints them):", static_cast<unsigned long long>(g.vsync.load()));
        ImGui::Text("  %llu primitives in %llu draws (%.0f a draw), %llu texture uploads, %llu copies, %llu in-place reads, %llu downloads",
                    static_cast<unsigned long long>(g.prims.load()), static_cast<unsigned long long>(g.draws.load()),
                    g.draws.load() != 0 ? static_cast<double>(g.prims.load()) / static_cast<double>(g.draws.load()) : 0.0,
                    static_cast<unsigned long long>(g.tex_up.load()), static_cast<unsigned long long>(g.copies.load()),
                    static_cast<unsigned long long>(g.fetches.load()), static_cast<unsigned long long>(g.downloads.load()));
        ImGui::Text("  %llu textures, %llu targets; the game thread waited %.1f ms on the GPU's fences, %.1f ms on the queue's lock",
                    static_cast<unsigned long long>(g.textures.load()), static_cast<unsigned long long>(g.targets.load()),
                    static_cast<double>(g.fence_us.load()) / 1000.0, static_cast<double>(g.lock_us.load()) / 1000.0);
    }
    if (g.mrp_vsync.load() != 0) {
        ImGui::Text("The MRP's frame over 300 vsyncs (at vsync %llu, as RAC2_MRP_STATS prints them):", static_cast<unsigned long long>(g.mrp_vsync.load()));
        ImGui::Text("  %llu primitives into its targets: %llu 3D, %llu the EE's 3D, the rest 2D; pictures shown again %llu, the replica's %llu",
                    static_cast<unsigned long long>(g.mrp_draws.load()), static_cast<unsigned long long>(g.mrp_3d.load()),
                    static_cast<unsigned long long>(g.mrp_eez.load()), static_cast<unsigned long long>(g.mrp_again.load()),
                    static_cast<unsigned long long>(g.mrp_replica.load()));
    } else if (mrp_now) {
        ImGui::TextDisabled("The MRP's frame: no counts yet (every 300 vsyncs).");
    }
    ImGui::TextDisabled("The GPU's time per command buffer, the threads' stages: the Profiler tab.");
#endif

    ImGui::SeparatorText("Not in rac2-native yet");
    ImGui::TextDisabled("rac1-native's wireframe and shading views, the MRP's fog and projection choices, and effects\n"
                        "taken back to world space (docs/mrp-parity.md).");
}

// (rac1-native's Display tab) the window and the picture; the settings are the game's Options > Graphics.
void tab_display() {
    SDL_Window* w = g_host.window;
    if (w != nullptr) {
        int ww = 0, wh = 0, pw = 0, ph = 0;
        SDL_GetWindowSize(w, &ww, &wh);
        SDL_GetWindowSizeInPixels(w, &pw, &ph);
        ImGui::Text("Window %dx%d  (pixels %dx%d, display scale %.2f)", ww, wh, pw, ph, static_cast<double>(SDL_GetWindowDisplayScale(w)));
        ImGui::Text("%s", (SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN) != 0 ? "Full screen" : "A window");
    }
    if (g_host.aspect != nullptr) ImGui::Text("The picture %.3f:1", static_cast<double>(*g_host.aspect));
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::Text("%.1f frames a second (%.2f ms)", static_cast<double>(io.Framerate), io.Framerate > 0 ? 1000.0 / static_cast<double>(io.Framerate) : 0.0);
    {  // (rac1-native's frame time graph) the window's frames and the game's vsyncs a second, the last 240 frames
        const FrameHistory& h = g_frames;
        float worst = 0.0f;
        for (float v : h.ms) worst = std::max(worst, v);
        char over[64];
        std::snprintf(over, sizeof over, "frame time (ms), worst %.1f", static_cast<double>(worst));
        ImGui::PlotLines("##ft", h.ms, FrameHistory::kN, h.at, over, 0.0f, std::max(33.4f, worst), ImVec2(-1.0f, 80.0f));
        std::snprintf(over, sizeof over, "the game's vsyncs a second (59.94 on the console)");
        ImGui::PlotLines("##vs", h.vps, FrameHistory::kN, h.at, over, 0.0f, 75.0f, ImVec2(-1.0f, 60.0f));
        ImGui::TextDisabled("Each thread's stages, the GPU's time, the bottleneck: the Profiler tab.");
    }
    if (const host::Settings* s = g_host.settings; s != nullptr) {
        ImGui::SeparatorText("Settings (Options > Graphics, F1's overlay)");
        static const char* const kAa[] = {"off", "FXAA"};
        static const char* const kAspects[] = {"4:3 (the original)", "16:9", "Fill Screen"};
        static const char* const kFits[] = {"black bars", "stretched"};
        static const char* const kHuds[] = {"4:3 (the original)", "16:9", "21:9", "Fit Screen"};
        static const char* const kLods[] = {"Original", "Low", "Medium", "High", "Maximum"};
        const int rs = host::Settings::kRenderScales[std::clamp(s->render_scale, 0, 6)];
        const int fv = host::Settings::kFovs[std::clamp(s->fov, 0, host::Settings::kFovCount - 1)];
        ImGui::Text("%s   window size %s   render resolution %d%%", s->fullscreen != 0 ? "Full screen" : "A window",
                    s->window_size < 0 || s->window_size >= host::Settings::kSizeCount
                        ? "the display's shape"
                        : (std::to_string(host::Settings::kSizes[s->window_size].w) + "x" + std::to_string(host::Settings::kSizes[s->window_size].h)).c_str(),
                    rs);
        ImGui::Text("Aspect ratio %s (%s)   HUD %s   anti-aliasing %s", kAspects[std::clamp(s->aspect, 0, 2)], kFits[std::clamp(s->fit, 0, 1)],
                    kHuds[std::clamp(s->hud, 0, 3)], kAa[std::clamp(s->aa, 0, 1)]);
        ImGui::Text("Field of view %d%%   level of detail %s   texture detail %s", fv,
                    kLods[std::clamp(s->lod, 0, host::Settings::kLodCount - 1)], s->texture_detail == 0 ? "full" : "original (PS2)");
        const int cap = s->fps_cap_value(), applied = s->fps_cap_applied();
        ImGui::Text("V-Sync %s   frame cap %s (applied: %s)", s->vsync != 0 ? "on" : "off", cap == 0 ? "none" : std::to_string(cap).c_str(),
                    applied == 0 ? "none" : std::to_string(applied).c_str());
        ImGui::Text("Vibration %s", s->vibration != 0 ? "on" : "off");
    }
    ImGui::TextDisabled("They are changed in the game's pause menu (Options > Graphics) or the F1 overlay.");
}

void tab_audio() {
#ifdef RAC2_HAVE_GAME
    ImGui::SetNextItemWidth(240.0f);
    ImGui::SliderFloat("Game sound gain", &g_snd989_gain, 0.0f, 2.0f);
    ImGui::SameLine();
    if (ImGui::Button(g_snd989_gain == 0.0f ? "Unmute" : "Mute")) g_snd989_gain = g_snd989_gain == 0.0f ? 1.0f : 0.0f;
    ImGui::SetNextItemWidth(240.0f);
    ImGui::SliderFloat("Movie volume", &g_movie_volume, 0.0f, 2.0f);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("A factor on the movies' sound (RAC2_MOVIE_VOLUME at the start). Not part of the original.");
    ImGui::Checkbox("Trace 989snd commands (stderr; RAC2_SND_TRACE)", &g_snd989_trace);
    ImGui::Text("Sounds playing %d", snd989_iop_active_sounds());
    ImGui::Text("The mirror (the audio thread's) %s, %d vsyncs queued", snd989_mirror_enabled() ? "on" : "off (no device)", snd989_mirror_queued());
    ImGui::SeparatorText("The game's sound slots (0x1886d0)");
    if (ImGui::BeginTable("slots", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 220))) {
        ImGui::TableSetupColumn("Slot");
        ImGui::TableSetupColumn("State (+4)");
        ImGui::TableSetupColumn("+0");
        ImGui::TableSetupColumn("+8");
        ImGui::TableHeadersRow();
        int used = 0;
        for (int i = 0; i < kSoundSlotCount; ++i) {
            const std::uint32_t e = kSoundSlots + static_cast<std::uint32_t>(i) * kSoundSlot;
            const std::uint8_t st = ee<std::uint8_t>(e + 4);
            if (st == 0) continue;
            ++used;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%d", i);
            ImGui::TableNextColumn();
            ImGui::Text("%u", st);
            ImGui::TableNextColumn();
            ImGui::Text("%08x", ee<std::uint32_t>(e));
            ImGui::TableNextColumn();
            ImGui::Text("%08x", ee<std::uint32_t>(e + 8));
        }
        ImGui::EndTable();
        ImGui::TextDisabled("%d of %d slots in use", used, kSoundSlotCount);
    }
    static std::string streams;
    if (ImGui::Button("Describe the streams")) streams = snd989_streams_describe(false);
    if (!streams.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Clear")) streams.clear();
        ImGui::TextUnformatted(streams.c_str());
    }
#else
    ImGui::TextDisabled("Built without the game.");
#endif
}

#ifdef RAC2_HAVE_GAME
void pad_line(const char* what, const rc::PadState& s) {
    static const struct { std::uint16_t bit; const char* name; } kButtons[] = {
        {rc::kPadCross, "cross"}, {rc::kPadCircle, "circle"}, {rc::kPadSquare, "square"}, {rc::kPadTriangle, "triangle"},
        {rc::kPadL1, "L1"}, {rc::kPadR1, "R1"}, {rc::kPadL2, "L2"}, {rc::kPadR2, "R2"}, {rc::kPadL3, "L3"}, {rc::kPadR3, "R3"},
        {rc::kPadStart, "start"}, {rc::kPadSelect, "select"}, {rc::kPadUp, "up"}, {rc::kPadDown, "down"},
        {rc::kPadLeft, "left"}, {rc::kPadRight, "right"},
    };
    std::string b;
    for (const auto& k : kButtons)
        if ((s.buttons & k.bit) != 0) b += std::string(b.empty() ? "" : " ") + k.name;
    ImGui::Text("%s: %04x  %s", what, s.buttons, b.empty() ? "-" : b.c_str());
    ImGui::Text("    sticks L %02x %02x  R %02x %02x", s.lx, s.ly, s.rx, s.ry);
}
#endif

void tab_input() {
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    if (n == 0) ImGui::TextDisabled("No gamepad (the keyboard: README's keys).");
    for (int i = 0; i < n; ++i) {
        const char* name = SDL_GetGamepadNameForID(ids[i]);
        ImGui::Text("Gamepad %d: %s%s", i, name != nullptr ? name : "?", i == 0 ? " (port 1)" : "");
    }
    SDL_free(ids);
#ifdef RAC2_HAVE_GAME
    ImGui::Separator();
    pad_line("What the host has", [] { rc::PadState s; s.buttons = g_prev_buttons; return s; }());
    pad_line("What the game reads (port 1)", rc::pad_seen(0));
    const rc::PadMotors m = rc::pad_motors(0);
    ImGui::Text("Vibration: small motor %s, big %u", m.small ? "on" : "off", m.big);
#endif
    ImGui::Separator();
    ImGui::TextDisabled("R3 or F2: this window. While it is open (and \"Pad drives the window\", the Game tab) the pad\n"
                        "moves through it: the d-pad / left stick, A / cross activates, B / circle back, L1 / R1 the tabs;\n"
                        "the game gets no buttons. L3 or F6: Ratchet moved by hand (the Player tab). The game's own menus filter the pad on the game's thread (Options, square).");
}

void tab_engine(host::GameThread* game) {
#ifdef RAC2_HAVE_GAME
    if (game == nullptr) {
        ImGui::TextDisabled("No game running.");
        return;
    }
    const char* ov = rc::overlay_name();
    ImGui::Text("The kernel's vsyncs %llu", static_cast<unsigned long long>(rc::kernel_vsyncs()));
    ImGui::Text("The overlay's code: %s", ov != nullptr ? ov : "(none: the core alone)");
    const int level = current_level();
    ImGui::Text("Current level (0x%06x) %d: %s", kCurrentLevel, level, level_name(level));
    ImGui::Text("Primitives drawn %llu", static_cast<unsigned long long>(rc::gpu_primitives()));
    ImGui::SeparatorText("The threads");
    ImGui::TextDisabled("game (the EE's code, the IOP's sound each vsync), the VU1 stage, the GS replica, the window's\n"
                        "drawing, the audio: their stages and CPU time are the Profiler tab's.");
#else
    (void)game;
    ImGui::TextDisabled("Built without the game.");
#endif
}

void tab_environment() {
    std::vector<std::string> names = platform::environment_names("RAC2_");
    std::sort(names.begin(), names.end());
    if (names.empty()) {
        ImGui::TextDisabled("No RAC2_* variable is set.");
        return;
    }
    ImGui::TextDisabled("The RAC2_* variables this run was started with:");
    if (ImGui::BeginTable("env", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableHeadersRow();
        for (const std::string& n : names) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(n.c_str());
            ImGui::TableNextColumn();
            const char* v = std::getenv(n.c_str());
            ImGui::TextUnformatted(v != nullptr ? v : "");
        }
        ImGui::EndTable();
    }
}

// (rac1-native's stats overlay) top left, under the F1 overlay's corner
void stats_overlay(host::GameThread* game) {
    ImGui::SetNextWindowPos(ImVec2(8, 8), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.5f);
    ImGui::Begin("stats", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::Text("%.1f fps  %.2f ms", static_cast<double>(io.Framerate), io.Framerate > 0 ? 1000.0 / static_cast<double>(io.Framerate) : 0.0);
#ifdef RAC2_HAVE_GAME
    if (game != nullptr) {
        const int level = current_level();
        ImGui::Text("vsync %llu  %.1f/s%s", static_cast<unsigned long long>(game->vsyncs()), g_rate.rate, game->paused() ? "  (paused)" : "");
        ImGui::Text("level %d %s  sounds %d", level, level_name(level), snd989_iop_active_sounds());
    }
#else
    (void)game;
#endif
    ImGui::End();
}

bool tab(const char* name) {
    const bool sel = g_tab == name;
    const bool shown = ImGui::BeginTabItem(name, nullptr, sel ? ImGuiTabItemFlags_SetSelected : 0);
    if (shown) g_cur = name;
    return shown;
}


// The Profiler tab and its overlay: the engine's view (rac::prof::view, docs/profiler.md) with RAC2's lanes, the window as
// the debug menu sizes it, no GL object count (no GL), the GPU lanes by their short names, the game lane drawn blue.
const char* gpu_lane_label(int g) { return g == prof::kGpuGs ? "the GS" : g == prof::kGpuWindow ? "the window" : nullptr; }
rac::prof::view::Options profiler_options() {
    rac::prof::view::Options o;
    o.min_window_w = o.min_window_h = 0;
    o.alloc_scan = false;
    o.gpu_lane_label = gpu_lane_label;
    o.graph_lane = prof::kLaneGame;
    return o;
}
}  // namespace

void set_host(const HostView& view) {
    g_host = view;
#ifdef RAC2_HAVE_GAME
    game_tools_install();
#endif
}

void start_env() {
    next_env_load();
    for (const auto& [k, v] : g_next_env) {
        if (std::getenv(k.c_str()) != nullptr) continue;  // (the environment's own wins)
        if (v == "replica" || v.empty()) continue;           // (the default: left unset)
        platform::set_environment(k.c_str(), v.c_str());
        std::fprintf(stderr, "rac2-native: %s=%s (the debug tools' Rendering tab, devtools_env.ini)\n", k.c_str(), v.c_str());
    }
}

void toggle() {
    g_open = !g_open;
    g_focus = g_open;
    g_used = true;
}
void open_at(const char* tab) {
    g_open = true;
    g_focus = true;
    g_used = true;
    g_tab = tab != nullptr ? tab : "";
}
bool open() { return g_open; }

void fly_key() {
#ifdef RAC2_HAVE_GAME
    if (g_used) fly_toggle();
#endif
}
void fly_input(const fly::Held& h, bool l3) {
#ifdef RAC2_HAVE_GAME
    static bool l3_was = false;
    if (l3 && !l3_was) fly_key();
    l3_was = l3;
    fly::Held held = h;
    if (g_open && g_pad_drives) {  // (the pad is the window's)
        held.stick_x = held.stick_y = 0.0f;
        held.right_trigger = -1.0f;
        held.r1 = held.l1 = false;
    }
    fly_ask(fly::ask(held));
#else
    (void)h;
    (void)l3;
#endif
}

bool pad_owned(std::uint16_t buttons) {
    auto pressed = [&](std::uint16_t b) { return (buttons & b) != 0 && (g_prev_buttons & b) == 0; };
    bool toggled = false;
#ifdef RAC2_HAVE_GAME
    if (g_r3 && pressed(rc::kPadR3)) {
        toggle();
        toggled = true;
    }
    const bool window = g_open && g_pad_drives;
    const bool owned = window || fly_has_pad();  // (Ratchet moved by hand: the pad moves him, the game gets none)
    if (window && pressed(rc::kPadL1)) g_tab_step = -1;
    if (window && pressed(rc::kPadR1)) g_tab_step = 1;
#else
    (void)pressed;
    const bool owned = g_open && g_pad_drives;
#endif
    // (opened or closed by R3, closed by F2 or the window's own button: what is still held then -- R3, the cross that
    // closed it -- reaches the game only once let go, never as a press)
    if (toggled || owned != g_was_owned) g_held = true;
    if (buttons == 0) g_held = false;
    g_was_owned = owned;
    g_prev_buttons = buttons;
    return owned || g_held;
}

void draw(host::GameThread* game) {
    static bool env_done = false;
    if (!env_done) {
        env_done = true;
        if (const char* t = std::getenv("RAC2_DEBUG_TOOLS"); t != nullptr && *t != 0 && !g_open) open_at(t);
    }
#ifdef RAC2_HAVE_GAME
    if (game != nullptr) {
        g_rate.update(game->vsyncs());
        // the game held when the window opens (and let go when it closes, unless the Pause box was changed meanwhile)
        static bool was_open = false;
        if (g_open && !was_open && g_pause_when_open && !game->paused()) {
            game->set_paused(true);
            g_paused_by_window = true;
        } else if (!g_open && was_open && g_paused_by_window) {
            game->set_paused(false);
            g_paused_by_window = false;
        }
        was_open = g_open;
    }
#endif
    g_frames.add(ImGui::GetIO().DeltaTime * 1000.0f, static_cast<float>(g_rate.rate));
    // the pad's navigation (ImGui's SDL3 backend reads the gamepad) only while the window has the pad: else the game's
    ImGuiIO& io = ImGui::GetIO();
    if (g_open && g_pad_drives) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    if (g_stats) stats_overlay(game);
    rac::prof::view::overlay(profiler_options());
    if (!g_open) {
        native::look_hide();
        g_tab_step = 0;
        return;
    }
#ifdef RAC2_HAVE_GAME
    if (const int t = script_tab_take(); t >= 0 && t < static_cast<int>(std::size(kTabs))) g_tab = kTabs[t];  // (testing)
#endif
    if (g_tab_step != 0) {  // L1 / R1: the tab before / after the one shown
        const int n = static_cast<int>(std::size(kTabs));
        int i = 0;
        while (i < n && g_cur != kTabs[i]) ++i;
        g_tab = kTabs[((i < n ? i : 0) + g_tab_step + n) % n];
        g_tab_step = 0;
    }
    ImGui::SetNextWindowSize(ImVec2(760, 640), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(40, 110), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.88f);
    if (g_focus) {
        ImGui::SetNextWindowFocus();
        g_focus = false;
    }
    bool editing = false;
    if (ImGui::Begin("Debug tools (F2 / R3)", &g_open)) {
        if (ImGui::BeginTabBar("tabs")) {
            if (tab("Profiler")) {
                rac::prof::view::tab(profiler_options());
                ImGui::EndTabItem();
            }
            if (tab("Game")) {
                tab_game(game);
                ImGui::EndTabItem();
            }
            if (tab("Player")) {
                tab_player(game);
                ImGui::EndTabItem();
            }
            if (tab("Mobys")) {
                tab_mobys(game);
                ImGui::EndTabItem();
            }
            if (tab("Levels")) {
                tab_levels(game);
                ImGui::EndTabItem();
            }
            if (tab("Unlocks")) {
                tab_unlocks(game);
                ImGui::EndTabItem();
            }
            if (tab("Rendering")) {
                tab_rendering();
                ImGui::EndTabItem();
            }
            for (const char* name : {"Lights", "Textures"}) {
                if (!tab(name)) continue;
                if (!g_host.settings || !g_host.settings->materials_available(g_host.vulkan ? 0 : 1)) {
                    ImGui::TextWrapped("Lights and Textures require Vulkan, World Renderer Native and Enhanced graphics. "
                                       "Classic, OpenGL, DirectX 12 and the Vulkan facade do not draw materials.");
                } else {
#ifdef RAC2_LOOK_TOOLS
                    editing = true;
                    ImGui::TextDisabled("Surface Detail and Placed Lights previewed here. Player settings unchanged.");
                    native::look_draw(name[0] == 'T', *g_host.aspect);
#else
                    ImGui::TextDisabled("Requires the generated game and an engine with the look editor.");
#endif
                }
                ImGui::EndTabItem();
            }
            if (tab("Display")) {
                tab_display();
                ImGui::EndTabItem();
            }
            if (tab("Audio")) {
                tab_audio();
                ImGui::EndTabItem();
            }
            if (tab("Input")) {
                tab_input();
                ImGui::EndTabItem();
            }
            if (tab("Engine")) {
                tab_engine(game);
                ImGui::EndTabItem();
            }
            if (tab("Environment")) {
                tab_environment();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        g_tab.clear();  // (selected once)
    }
    ImGui::End();
    if (!editing) native::look_hide();
}

}  // namespace rac2::devtools
