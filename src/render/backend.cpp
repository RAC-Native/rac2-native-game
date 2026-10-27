// The renderer's backend (src/render/backend.h).
#include "render/backend.h"

#include "render/vk/vk_renderer.h"
#ifdef __APPLE__
#include "render/metal/metal_renderer.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::render {

Api choose_api() {
    const char* v = std::getenv("RAC2_RENDERER");
    if (v == nullptr || *v == 0 || std::strcmp(v, "vulkan") == 0) return Api::Vulkan;
#ifdef __APPLE__
    if (std::strcmp(v, "metal") == 0) return Api::Metal;
#endif
    std::fprintf(stderr, "rac2-native: RAC2_RENDERER=%s is not a renderer here (vulkan%s): Vulkan draws\n", v,
#ifdef __APPLE__
                 ", metal"
#else
                 ""
#endif
    );
    return Api::Vulkan;
}

const char* api_name(Api api) { return api == Api::Metal ? "Metal" : "Vulkan"; }

SDL_WindowFlags window_flags(Api api) { return api == Api::Metal ? SDL_WINDOW_METAL : SDL_WINDOW_VULKAN; }

std::unique_ptr<Renderer> create_renderer(Api api, SDL_Window* window, std::string& error) {
#ifdef __APPLE__
    if (api == Api::Metal) return create_metal_renderer(window, error);
#endif
    (void)api;
    return create_vulkan_renderer(window, error);
}

}  // namespace rac2::render
