// The GS on the GPU for the renderer's API (src/render/gs_renderer.h).
#include "render/gs_renderer.h"

namespace rac2::render {

std::unique_ptr<GsRenderer> create_gpu_gs(Renderer& renderer, std::string& error) {
    switch (renderer.api()) {
    case Api::Vulkan:
        return create_vulkan_gs(renderer, error);
    case Api::Metal:
        error = "Metal has no GS on the GPU yet";
        return nullptr;
    }
    error = "unknown graphics API";
    return nullptr;
}

}  // namespace rac2::render
