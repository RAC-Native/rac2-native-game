// The debug tools' window (openly invented, src/_devtools/README.md).
#include "dev_menu.h"

#include "dev_profiler.h"

#include "host/settings.h"
#ifdef RAC2_HAVE_GAME
#include "host/game.h"
#include <runtime/iop/snd989_iop.h>
#include <runtime/ipu/movie_hw.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/recomp/rc_gpu.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/recomp/rc_runtime.h>
#endif
#include <platform/platform.h>
#include <profiler/host_profiler.h>

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace rac2::devtools {

namespace {

bool g_open = false;
std::string g_tab;  // (--debug-tools=<tab>, RAC2_DEBUG_TOOLS=<tab>, L1 / R1: the window on that tab at its next draw)
std::string g_cur;  // the tab shown
HostView g_host;
bool g_focus = false;            // (the window opened: focused, so that the pad's navigation starts in it)
bool g_pad_drives = true;        // the pad drives the window while it is open (the game gets no buttons)
bool g_pause_when_open = false;  // the game held while the window is open
bool g_stats = false;  // the stats overlay
std::uint16_t g_prev_buttons = 0;
// R3 opens and closes the window: off unless asked for (RAC2_DEBUG_R3=1, the Game tab), so that the game keeps its R3
bool g_r3 = [] {
    const char* v = std::getenv("RAC2_DEBUG_R3");
    return v != nullptr && *v != 0 && *v != '0';
}();
bool g_was_owned = false;  // the window had the pad last frame
bool g_held = false;       // the window just opened or closed: the game gets no buttons until every one is let go
int g_tab_step = 0;   // L1 / R1 pressed: the tab before / after

// The tabs in the order shown (L1 / R1 go through them).
constexpr const char* kTabs[] = {"Profiler", "Game", "Rendering", "Display", "Audio", "Input", "Engine", "Environment"};

// The disc's level numbers (core 0x1a79f0, the current level: rc_iop.cpp's warp), as host/progress.cpp names them.
#ifdef RAC2_HAVE_GAME
bool g_paused_by_window = false;

constexpr const char* kLevels[27] = {
    "Aranos",          "Oozla",  "Maktar Nebula", "Endako", "Barlow",     "Feltzin System",   "Notak",
    "Siberius",        "Tabora", "Dobbo",         "Hrugis Cloud", "Joba", "Todano",          "Boldan",
    "Aranos (prison)", "Gorn",   "Snivelak",      "Smolg",  "Damosel",    "Grelbin",          "Yeedil",
    "Insomniac Museum", "Dobbo orbit", "Damosel orbit", "Ship Shack", "Wupash Nebula", "Jamming Array",
};

constexpr std::uint32_t kCurrentLevel = 0x1a79f0;
// the game's 52 sound slots (0x70 bytes from 0x1886d0, every level; the state byte at +4: game.cpp RAC2_PCM_STATS)
constexpr std::uint32_t kSoundSlots = 0x1886d0, kSoundSlot = 0x70;
constexpr int kSoundSlotCount = 52;

template <typename T>
T ee(std::uint32_t a) {
    const void* p = ee_ram_ptr_const(a);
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

// The MRP's paths (docs/mrp.md) as this run has them: each is read once, when the game starts, from its RAC2_* variable
// (shown, not changed here: the paths are switched at the start, as rac2-native's own code reads them).
void tab_rendering() {
    auto env_int = [](const char* name, int dflt) {
        const char* v = std::getenv(name);
        return v != nullptr && *v != 0 ? std::atoi(v) : dflt;
    };
    struct Path {
        const char* what;
        const char* var;
        int value;
        const char* const* names;  // by value (0 .. top)
        int top = 2;
    };
    static const char* const kTie[] = {"off (the generated port)", "on", "on, each packet checked against the program's"};
    static const char* const kOnOff[] = {"off", "on", "on"};
    static const char* const kMoby[] = {"off (the game's skinning)", "on", "off, checked against it (2, 3)"};
    static const char* const kMobyDraw[] = {"off (the packets kicked)", "on", "off, each packet checked against its record's",
                                               "on, each chunk's primitives checked against its packets'"};
    const Path paths[] = {
        {"Ties: drawn from templates and records", "RAC2_MRP_TIE", env_int("RAC2_MRP_TIE", 1), kTie},
        {"Ties: the vertices worked out on the GPU", "RAC2_MRP_TIE_GPU", env_int("RAC2_MRP_TIE_GPU", 1), kOnOff},
        {"Shrubs: drawn by the ties' path", "RAC2_MRP_SHRUB", env_int("RAC2_MRP_SHRUB", 1), kTie},
        {"Mobys: the hand port (start 0x00e)", "RAC2_VU1_MOBY", env_int("RAC2_VU1_MOBY", 1), kOnOff},
        {"Mobys: drawn from records, the vertices on the GPU", "RAC2_MRP_MOBY_DRAW", env_int("RAC2_MRP_MOBY_DRAW", 1), kMobyDraw, 3},
        {"Tfrags: drawn from records (MRP phase 1)", "RAC2_MRP_TFRAG", env_int("RAC2_MRP_TFRAG", 0), kTie},
        {"Mobys: the skinning by the MRP's reference, not the EE / VU0", "RAC2_MRP_MOBY", env_int("RAC2_MRP_MOBY", 0), kMoby},
        {"VU1 hand ports (all)", "RAC2_VU1_HAND", env_int("RAC2_VU1_HAND", 1), kOnOff},
        {"GS: triangles of one state as one run", "RAC2_GS_RUNS", env_int("RAC2_GS_RUNS", 1), kOnOff},
        {"GS: a VU program's triangle tags at once", "RAC2_PACKED_TRIS", env_int("RAC2_PACKED_TRIS", 1), kOnOff},
    };
    ImGui::TextDisabled("The MRP's paths in this run (docs/mrp.md). Each is set at the start by its variable:");
    if (ImGui::BeginTable("mrp", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch, 2.4f);
        ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableSetupColumn("Variable", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableHeadersRow();
        for (const Path& p : paths) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(p.what);
            ImGui::TableNextColumn();
            const int v = std::clamp(p.value, 0, p.top);  // (RAC2_MRP_MOBY's 3 shown as its check, 2)
            if (v == 0) ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.25f, 1.0f), "%s", p.names[v]);
            else ImGui::TextUnformatted(p.names[v]);
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", p.var);
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("The sky and the effects still go through the GS replica (docs/mrp-roadmap.md).");
    ImGui::SeparatorText("The GS");
    ImGui::Text("%s", std::getenv("RAC2_SOFT_GS") != nullptr ? "The software GS (RAC2_SOFT_GS=1, the reference)"
                                                              : "The Vulkan GS (the GPU; RAC2_SOFT_GS=1: the software GS)");
#ifdef RAC2_HAVE_GAME
    ImGui::Text("Primitives drawn since the start: %llu", static_cast<unsigned long long>(rc::gpu_primitives()));
#endif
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
    if (const host::Settings* s = g_host.settings; s != nullptr) {
        ImGui::SeparatorText("Settings (Options > Graphics, F1's overlay)");
        static const char* const kAa[] = {"off", "FXAA"};
        static const char* const kScreens[] = {"the window's", "4:3"};
        static const char* const kHuds[] = {"4:3 (the original)", "16:9", "21:9", "Fit Screen"};
        ImGui::Text("Resolution %dx (%dx%d)", s->scale, 640 * s->scale, 448 * s->scale);
        ImGui::Text("Anti-aliasing %s", kAa[std::clamp(s->aa, 0, 1)]);
        ImGui::Text("Screen %s   HUD %s", kScreens[std::clamp(s->screen, 0, 1)], kHuds[std::clamp(s->hud, 0, 3)]);
        const int cap = s->fps_cap_value(), applied = s->fps_cap_applied();
        ImGui::Text("V-Sync %s   frame cap %s (applied: %s)", s->vsync != 0 ? "on" : "off", cap == 0 ? "none" : std::to_string(cap).c_str(),
                    applied == 0 ? "none" : std::to_string(applied).c_str());
        ImGui::Text("Vibration %s", s->vibration != 0 ? "on" : "off");
    }
    ImGui::TextDisabled("They are changed in the game's pause menu (Options, square: Graphics) or the F1 overlay.");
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
    ImGui::Text("Sounds playing %d   SPU2 voices sounding %d", snd989_iop_active_sounds(), snd989_iop_live_voices());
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
                        "the game gets no buttons. The game's own menus filter the pad on the game's thread (Options, square).");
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

}  // namespace

void set_host(const HostView& view) { g_host = view; }

void toggle() {
    g_open = !g_open;
    g_focus = g_open;
}
void open_at(const char* tab) {
    g_open = true;
    g_focus = true;
    g_tab = tab != nullptr ? tab : "";
}
bool open() { return g_open; }

bool pad_owned(std::uint16_t buttons) {
    auto pressed = [&](std::uint16_t b) { return (buttons & b) != 0 && (g_prev_buttons & b) == 0; };
    bool toggled = false;
#ifdef RAC2_HAVE_GAME
    if (g_r3 && pressed(rc::kPadR3)) {
        toggle();
        toggled = true;
    }
    const bool owned = g_open && g_pad_drives;
    if (owned && pressed(rc::kPadL1)) g_tab_step = -1;
    if (owned && pressed(rc::kPadR1)) g_tab_step = 1;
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
    // the pad's navigation (ImGui's SDL3 backend reads the gamepad) only while the window has the pad: else the game's
    ImGuiIO& io = ImGui::GetIO();
    if (g_open && g_pad_drives) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    if (g_stats) stats_overlay(game);
    profiler_overlay();
    if (!g_open) {
        g_tab_step = 0;
        return;
    }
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
    if (ImGui::Begin("Debug tools (F2 / R3)", &g_open)) {
        if (ImGui::BeginTabBar("tabs")) {
            if (tab("Profiler")) {
                tab_profiler();
                ImGui::EndTabItem();
            }
            if (tab("Game")) {
                tab_game(game);
                ImGui::EndTabItem();
            }
            if (tab("Rendering")) {
                tab_rendering();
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
}

}  // namespace rac2::devtools
