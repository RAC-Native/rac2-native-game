// The host's overlay: Dear ImGui over the frame -- FPS, GPU name and the settings (the resolution, the anti-aliasing).
#pragma once

#include "host/settings.h"
#include "render/renderer.h"

#include <SDL3/SDL_events.h>

#include <functional>
#include <vector>

struct SDL_Window;

namespace rac2::host {

// Owns the ImGui context and its SDL3 platform backend; the GPU side lives behind the renderer.
class DebugOverlay {
public:
    DebugOverlay(SDL_Window* window, render::Renderer& renderer);
    ~DebugOverlay();
    DebugOverlay(const DebugOverlay&) = delete;
    DebugOverlay& operator=(const DebugOverlay&) = delete;

    bool ok() const { return ok_; }
    // Feeds one SDL event to ImGui. True when ImGui wants the keyboard, so the host should not act on keys.
    bool process_event(const SDL_Event& e);
    // Builds this frame's UI and finishes it (ImGui::Render); the renderer draws it in end_frame().
    void build_frame();
    void toggle() { visible_ = !visible_; }
    // The settings the overlay shows and changes; `on_change` hears each change (to apply and save it).
    // `aspect`: the picture's shape (main.cpp window_aspect), for the HUD values it shows differently (Settings::hud_supported).
    void set_settings(Settings* settings, std::function<void()> on_change, const float* aspect = nullptr) {
        settings_ = settings;
        on_change_ = std::move(on_change);
        aspect_ = aspect;
    }
    // What else draws with ImGui each frame, the overlay hidden or not (the game's graphics menu, the debug tools), in
    // the order added.
    void add_draw_hook(std::function<void()> hook) { hooks_.push_back(std::move(hook)); }

private:
    render::Renderer& renderer_;
    bool ok_ = false;
    bool visible_ = false;  // (F1 shows it: the game's own Options > Graphics is the settings' place, as rac1-native's)
    Settings* settings_ = nullptr;
    std::function<void()> on_change_;
    const float* aspect_ = nullptr;
    std::vector<std::function<void()>> hooks_;
};

}  // namespace rac2::host
