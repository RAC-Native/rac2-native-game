// The host's debug overlay: Dear ImGui over the frame, for development tools (FPS, GPU name, later more).
#pragma once

#include "render/renderer.h"

#include <SDL3/SDL_events.h>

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

private:
    render::Renderer& renderer_;
    bool ok_ = false;
    bool visible_ = true;
};

}  // namespace rac2::host
