// The renderer's backend: which graphics API draws, the window it needs and the renderer made on it.
#pragma once

#include "render/renderer.h"

#include <SDL3/SDL_video.h>

#include <memory>
#include <string>

namespace rac2::render {

// The API this run draws with: RAC2_RENDERER=metal (macOS), =vulkan (Linux, Windows) or =d3d12 (Windows, a build with it) when
// set; else Direct3D 12 where the player chose it (`want_d3d12`: Options > Display > Renderer) and the build has it; else
// default_api().
Api choose_api(bool want_d3d12);
// Its name, for logs ("Vulkan", "Metal", "Direct3D 12").
const char* api_name(Api api);
// The SDL window flag the API needs (SDL_WINDOW_VULKAN, SDL_WINDOW_METAL; Direct3D 12: none), for SDL_CreateWindow.
SDL_WindowFlags window_flags(Api api);
// The renderer drawing into `window` (made with window_flags(api)). Null on failure, with the reason in `error`.
std::unique_ptr<Renderer> create_renderer(Api api, SDL_Window* window, std::string& error);

}  // namespace rac2::render
