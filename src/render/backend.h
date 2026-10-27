// The renderer's backend: which graphics API draws, the window it needs and the renderer made on it.
#pragma once

#include "render/renderer.h"

#include <SDL3/SDL_video.h>

#include <memory>
#include <string>

namespace rac2::render {

// The API this run draws with: RAC2_RENDERER=metal (macOS) or =vulkan (a build with Vulkan: elsewhere always, on macOS
// when MoltenVK was found, cmake's RAC2_VULKAN) when set, else default_api().
Api choose_api();
// Its name, for logs ("Vulkan", "Metal").
const char* api_name(Api api);
// The SDL window flag the API needs (SDL_WINDOW_VULKAN, SDL_WINDOW_METAL), for SDL_CreateWindow.
SDL_WindowFlags window_flags(Api api);
// The renderer drawing into `window` (made with window_flags(api)). Null on failure, with the reason in `error`.
std::unique_ptr<Renderer> create_renderer(Api api, SDL_Window* window, std::string& error);

}  // namespace rac2::render
