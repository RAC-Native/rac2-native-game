// rac2-native's entry point: the host shell (SDL3 window, the renderer, the event loop). No game logic.
#include "host/debug_overlay.h"
#include "render/vk/vk_renderer.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

namespace rac2::host {
namespace {

struct Options {
    long frames = -1;  // --frames N: render N frames, then exit 0 (non-interactive checks); -1 runs until quit
};

bool parse_args(int argc, char** argv, Options& opt) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            char* end = nullptr;
            opt.frames = std::strtol(argv[++i], &end, 10);
            if (!end || *end || opt.frames < 0) return false;
        } else {
            return false;
        }
    }
    return true;
}

void toggle_fullscreen(SDL_Window* window) {
    const bool fullscreen = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
    SDL_SetWindowFullscreen(window, !fullscreen);
}

int run(const Options& opt) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "rac2-native: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    // 640x448 (the game's NTSC frame) doubled.
    SDL_Window* window = SDL_CreateWindow("Ratchet & Clank: Going Commando — rac2-native", 1280, 896,
                                          SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) {
        std::fprintf(stderr, "rac2-native: SDL_CreateWindow: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    int status = 0;
    {
        std::string error;
        std::unique_ptr<render::Renderer> renderer = render::create_vulkan_renderer(window, error);
        if (!renderer) {
            std::fprintf(stderr, "rac2-native: Vulkan: %s\n", error.c_str());
            status = 1;
        } else {
            std::fprintf(stderr, "rac2-native: GPU %.*s\n", static_cast<int>(renderer->device_name().size()),
                         renderer->device_name().data());
            DebugOverlay overlay(window, *renderer);
            if (!overlay.ok()) std::fprintf(stderr, "rac2-native: the debug overlay failed to start\n");

            long frames = 0;
            bool running = true;
            while (running && (opt.frames < 0 || frames < opt.frames)) {
                SDL_Event e;
                while (SDL_PollEvent(&e)) {
                    const bool imgui_keys = overlay.process_event(e);
                    switch (e.type) {
                    case SDL_EVENT_QUIT:
                    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running = false; break;
                    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: renderer->resize(e.window.data1, e.window.data2); break;
                    case SDL_EVENT_KEY_DOWN:
                        if (imgui_keys || e.key.repeat) break;
                        if (e.key.key == SDLK_ESCAPE) running = false;
                        else if (e.key.key == SDLK_F11 || (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_GUI)))
                            toggle_fullscreen(window);
                        else if (e.key.key == SDLK_F1) overlay.toggle();
                        break;
                    default: break;
                    }
                }
                if (!running) break;
                if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
                    SDL_Delay(16);  // nothing to present into; do not spin
                    continue;
                }
                if (!renderer->begin_frame()) continue;  // swapchain rebuilt or not drawable: try again
                overlay.build_frame();
                renderer->clear({0.08f, 0.10f, 0.16f, 1.0f});
                renderer->draw_test_triangle({0.95f, 0.55f, 0.10f, 1.0f});
                renderer->end_frame();
                ++frames;
            }
        }
    }  // the overlay and the renderer go before the window

    SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}

}  // namespace
}  // namespace rac2::host

int main(int argc, char** argv) {
    rac2::host::Options opt;
    if (!rac2::host::parse_args(argc, argv, opt)) {
        std::fprintf(stderr, "usage: rac2-native [--frames N]\n");
        return 2;
    }
    return rac2::host::run(opt);
}
