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
