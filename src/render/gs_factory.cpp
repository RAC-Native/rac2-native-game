// The GS on the GPU for the renderer's API, or headless on a given one (src/render/gs_renderer.h).
#include "render/gs_renderer.h"

namespace rac2::render {

std::unique_ptr<GsRenderer> create_gpu_gs(Renderer& renderer, std::string& error) {
    switch (renderer.api()) {
    case Api::Vulkan:
#if RAC2_HAVE_VULKAN
        return create_vulkan_gs(renderer, error);
#else
        error = "this build has no Vulkan";
        return nullptr;
#endif
    case Api::Metal:
#ifdef __APPLE__
        return create_metal_gs(renderer, error);
#else
        error = "Metal is macOS's";
        return nullptr;
#endif
    }
    error = "unknown graphics API";
    return nullptr;
}

std::unique_ptr<GsRenderer> create_headless_gs(Api api, std::string& error) {
    switch (api) {
    case Api::Vulkan:
#if RAC2_HAVE_VULKAN
        return create_headless_vulkan_gs(error);
#else
        error = "this build has no Vulkan";
        return nullptr;
#endif
    case Api::Metal:
#ifdef __APPLE__
        return create_headless_metal_gs(error);
#else
        error = "Metal is macOS's";
        return nullptr;
#endif
    }
    error = "unknown graphics API";
    return nullptr;
}

}  // namespace rac2::render
