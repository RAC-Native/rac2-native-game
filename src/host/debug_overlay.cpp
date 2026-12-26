// The host's debug overlay: see debug_overlay.h.
#include "host/debug_overlay.h"

#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <algorithm>

namespace rac2::host {

DebugOverlay::DebugOverlay(SDL_Window* window, render::Renderer& renderer) : renderer_(renderer) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // no imgui.ini written into the working directory
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    const bool platform = renderer_.api() == render::Api::Metal   ? ImGui_ImplSDL3_InitForMetal(window)
                          : renderer_.api() == render::Api::D3D12 ? ImGui_ImplSDL3_InitForD3D(window)
                                                                  : ImGui_ImplSDL3_InitForVulkan(window);
    if (!platform) return;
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
    for (const auto& h : hooks_) h();
    if (visible_) {
        ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.7f);
        ImGui::Begin("rac2-native", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::Text("%.1f FPS (%.2f ms)", static_cast<double>(io.Framerate),
                    io.Framerate > 0 ? 1000.0 / static_cast<double>(io.Framerate) : 0.0);
        const std::string_view gpu = renderer_.device_name();
        ImGui::Text("GPU: %.*s", static_cast<int>(gpu.size()), gpu.data());
        if (settings_ != nullptr) {
            ImGui::Separator();
            // the 3D's resolution: the picture's times n percent, or the PS2's (Options > Graphics > Render Resolution)
            static const char* const kScales[] = {"Original", "50%", "75%", "100%", "125%", "150%", "175%", "200%"};
            int i = std::clamp(settings_->render_scale, 0, Settings::kRenderScaleCount - 1);
            ImGui::SetNextItemWidth(200.0f);
            if (ImGui::Combo("Render Resolution", &i, kScales, Settings::kRenderScaleCount)) {
                settings_->render_scale = i;
                if (on_change_) on_change_();
            }
            static const char* const kAa[] = {"Off", "FXAA"};
            int a = std::clamp(settings_->aa, 0, 1);
            ImGui::SetNextItemWidth(200.0f);
            if (ImGui::Combo("Anti-aliasing", &a, kAa, 2)) {
                settings_->aa = a;
                if (on_change_) on_change_();
            }
            static const char* const kAspects[] = {"4:3 (the original)", "16:9", "Fill Screen"};
            int sc = std::clamp(settings_->aspect, 0, 2);
            ImGui::SetNextItemWidth(200.0f);
            if (ImGui::Combo("Aspect Ratio", &sc, kAspects, 3)) {
                settings_->aspect = sc;
                if (on_change_) on_change_();
            }
            static const char* const kFits[] = {"Black Bars", "Stretch"};
            int ft = std::clamp(settings_->fit, 0, 1);
            ImGui::SetNextItemWidth(200.0f);
            if (ImGui::Combo("Fit to Screen", &ft, kFits, 2)) {
                settings_->fit = ft;
                if (on_change_) on_change_();
            }
            static const char* const kHuds[] = {"4:3 (the original)", "16:9", "21:9", "32:9", "Fit Screen"};
            const int hd = std::clamp(settings_->hud, 0, 4);
            ImGui::SetNextItemWidth(200.0f);
            if (ImGui::BeginCombo("HUD", kHuds[hd])) {
                for (int k = 0; k < 5; ++k) {
                    // (the values this picture shows as Fit Screen's left out, but the one chosen)
                    if (k != hd && aspect_ != nullptr && !Settings::hud_supported(k, *aspect_)) continue;
                    if (ImGui::Selectable(kHuds[k], k == hd) && k != hd) {
                        settings_->hud = k;
                        if (on_change_) on_change_();
                    }
                    if (k == hd) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            static const char* const kFovs[] = {"75%", "80%", "85%", "90%", "95%", "100%", "105%", "110%", "115%", "120%", "130%", "140%", "150%"};
            int fv = std::clamp(settings_->fov, 0, Settings::kFovCount - 1);
            ImGui::SetNextItemWidth(200.0f);
            if (ImGui::Combo("Field of View", &fv, kFovs, Settings::kFovCount)) {
                settings_->fov = fv;
                if (on_change_) on_change_();
            }
            static const char* const kLods[] = {"Original", "Low", "Medium", "High", "Maximum"};
            int ld = std::clamp(settings_->lod, 0, Settings::kLodCount - 1);
            ImGui::SetNextItemWidth(200.0f);
            if (ImGui::Combo("Level of Detail", &ld, kLods, Settings::kLodCount)) {
                settings_->lod = ld;
                if (on_change_) on_change_();
            }
            bool v = settings_->vibration != 0;
            if (ImGui::Checkbox("Vibration", &v)) {
                settings_->vibration = v ? 2 : 0;
                if (on_change_) on_change_();
            }
        }
        ImGui::TextDisabled("F1 overlay, F11 / Cmd+Enter fullscreen, Esc pause");
        ImGui::TextDisabled("In the game: pause, Options > Graphics");
        ImGui::End();
    }
    ImGui::Render();
}

}  // namespace rac2::host
