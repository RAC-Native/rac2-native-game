// The debug tools' window (openly invented, src/_devtools/README.md).
#include "dev_menu.h"

#include "dev_profiler.h"

#ifdef RAC2_HAVE_GAME
#include "host/game.h"
#endif
#include <platform/platform.h>
#include <profiler/host_profiler.h>

#include <imgui.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rac2::devtools {

namespace {

bool g_open = false;
std::string g_tab;  // (--debug-tools=<tab>, RAC2_DEBUG_TOOLS=<tab>: the window open on that tab at the start)

void tab_game(host::GameThread* game) {
    if (game == nullptr) {
        ImGui::TextDisabled("No game running (rac2-native <your image>.iso).");
        return;
    }
#ifdef RAC2_HAVE_GAME
    const prof::Summary m = prof::summarize(120);
    ImGui::Text("Vsync %llu", static_cast<unsigned long long>(game->vsyncs()));
    if (m.frames > 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("  %.1f vsyncs a second (59.94 on the console)", m.vsync_rate);
    } else {
        ImGui::SameLine();
        ImGui::TextDisabled("  (the speed: the Profiler tab)");
    }
    bool paused = game->paused();
    if (ImGui::Checkbox("Pause", &paused)) game->set_paused(paused);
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
        const char* const* names;  // by value (0, 1, 2)
    };
    static const char* const kTie[] = {"off (the generated port)", "on", "on, each packet checked against the program's"};
    static const char* const kOnOff[] = {"off", "on", "on"};
    static const char* const kMoby[] = {"off (the game's skinning)", "on", "off, checked against it (2, 3)"};
    static const char* const kMobyDraw[] = {"off (the packets kicked)", "on", "off, each packet checked against its record's"};
    static const char* const kRenderer[] = {"GS replica", "MRP frame (the shown frames: 3D with its own depth, 2D on top)", "MRP frame"};
    const char* const ren = std::getenv("RAC2_RENDERER");
    const int ren_v = ren != nullptr && std::string(ren) == "mrp" ? 1 : 0;
    const Path paths[] = {
        {"Renderer (docs/mrp-frame.md)", "RAC2_RENDERER=mrp", ren_v, kRenderer},
        {"Ties: drawn from templates and records", "RAC2_MRP_TIE", env_int("RAC2_MRP_TIE", 1), kTie},
        {"Ties: the vertices worked out on the GPU", "RAC2_MRP_TIE_GPU", env_int("RAC2_MRP_TIE_GPU", 1), kOnOff},
        {"Shrubs: drawn by the ties' path", "RAC2_MRP_SHRUB", env_int("RAC2_MRP_SHRUB", 1), kTie},
        {"Mobys: the hand port (start 0x00e)", "RAC2_VU1_MOBY", env_int("RAC2_VU1_MOBY", 1), kOnOff},
        {"Mobys: drawn from records, the vertices on the GPU", "RAC2_MRP_MOBY_DRAW", env_int("RAC2_MRP_MOBY_DRAW", 0), kMobyDraw},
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
            const int v = std::clamp(p.value, 0, 2);  // (RAC2_MRP_MOBY's 3 shown as its check, 2)
            if (v == 0) ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.25f, 1.0f), "%s", p.names[v]);
            else ImGui::TextUnformatted(p.names[v]);
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", p.var);
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("The sky and the effects still go through the GS replica (docs/mrp-roadmap.md).");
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

bool tab(const char* name) {
    const bool sel = g_tab == name;
    return ImGui::BeginTabItem(name, nullptr, sel ? ImGuiTabItemFlags_SetSelected : 0);
}

}  // namespace

void toggle() { g_open = !g_open; }
void open_at(const char* tab) {
    g_open = true;
    g_tab = tab != nullptr ? tab : "";
}
bool open() { return g_open; }

void draw(host::GameThread* game) {
    static bool env_done = false;
    if (!env_done) {
        env_done = true;
        if (const char* t = std::getenv("RAC2_DEBUG_TOOLS"); t != nullptr && *t != 0 && !g_open) open_at(t);
    }
    profiler_overlay();
    if (!g_open) return;
    ImGui::SetNextWindowSize(ImVec2(760, 640), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(40, 110), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.88f);
    if (ImGui::Begin("Debug tools (F2)", &g_open)) {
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
