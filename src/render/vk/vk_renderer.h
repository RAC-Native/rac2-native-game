// The Vulkan backend of the renderer (on macOS optional, MoltenVK: cmake's RAC2_VULKAN): only its factory is public.
#pragma once

#include "render/renderer.h"

#include <memory>
#include <string>

struct SDL_Window;

namespace rac2::render {

// Creates a Vulkan renderer drawing into `window` (made with SDL_WINDOW_VULKAN). Null on failure, with the
// reason in `error`. RAC2_VK_VALIDATION=1 in the environment turns on the Khronos validation layer when it
// is installed.
std::unique_ptr<Renderer> create_vulkan_renderer(SDL_Window* window, std::string& error);

}  // namespace rac2::render
