// The host's debug overlay: see debug_overlay.h.
#include "host/debug_overlay.h"

#include <imgui.h>
#include <imgui_impl_sdl3.h>

namespace rac2::host {

DebugOverlay::DebugOverlay(SDL_Window* window, render::Renderer& renderer) : renderer_(renderer) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // no imgui.ini written into the working directory
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    if (!ImGui_ImplSDL3_InitForVulkan(window)) return;
    if (!renderer_.imgui_init()) {
        ImGui_ImplSDL3_Shutdown();
        return;
    }
    ok_ = true;
}

DebugOverlay::~DebugOverlay() {
    if (ok_) {
        renderer_.imgui_shutdown();
        ImGui_ImplSDL3_Shutdown();
    }
    ImGui::DestroyContext();
}

bool DebugOverlay::process_event(const SDL_Event& e) {
    if (!ok_) return false;
    ImGui_ImplSDL3_ProcessEvent(&e);
    return ImGui::GetIO().WantCaptureKeyboard;
}

void DebugOverlay::build_frame() {
    if (!ok_) return;
    renderer_.imgui_new_frame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (visible_) {
        ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.7f);
        ImGui::Begin("rac2-native", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::Text("%.1f FPS (%.2f ms)", static_cast<double>(io.Framerate),
                    io.Framerate > 0 ? 1000.0 / static_cast<double>(io.Framerate) : 0.0);
        const std::string_view gpu = renderer_.device_name();
        ImGui::Text("GPU: %.*s", static_cast<int>(gpu.size()), gpu.data());
        ImGui::TextDisabled("F1 overlay, F11 / Cmd+Enter fullscreen, Esc quit");
        ImGui::End();
    }
    ImGui::Render();
}

}  // namespace rac2::host
