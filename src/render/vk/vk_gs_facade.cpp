// The GS core's second device on Vulkan: the engine's facade (rac::gs_gpu::facade, rac-engine docs/gs-g6.md layer 2) over
// rac::gpu::Device on rac2's own device (rac::vk::create_gpu_device, the module vk_gpu_device on the loader's prototypes),
// with the facade's shaders built from rac2's (FacadeShaders.cmake). Chosen with RAC2_GS_DEVICE=facade (vk_gs_device.cpp's
// create_vulkan_gs); a file of its own because the facade's shader files have the names of rac2's.
#if RAC2_HAS_NATIVE_DRAW
#include "native/world_draw.h"
#endif

#include "render/gs/gs_device.h"
#include "render/vk/vk_context.h"

#include <rac/gs_gpu/gs_facade_device.h>
#include <rac/gs_gpu/gs_facade_shaders.h>
#include <rac/vk/gpu_vk_device.h>

#include <cstdio>
#include <memory>
#include <string>

namespace rac2::render {

// The engine's device on rac2's own
std::unique_ptr<rac::gpu::Device> create_engine_device(const VkContext& c) {
    rac::vk::GpuContext g;
    g.instance = c.instance;
    g.physical = c.physical;
    g.device = c.device;
    g.queue_family = c.queue_family;
    g.queue = c.queue;
    g.queue_mutex = c.queue_mutex;
    g.local_read = c.local_read;
    g.anisotropy = c.anisotropy;
    g.provoking_vertex = false;  // (rac2's device does not turn VK_EXT_provoking_vertex on)
    return rac::vk::create_gpu_device(g);
}

std::unique_ptr<GsDevice> create_facade_gs_device(const VkContext& c, std::string& error) {
    std::unique_ptr<rac::gpu::Device> dev = create_engine_device(c);
    if (!dev) {
        error = "RAC2_GS_DEVICE=facade: the engine's Vulkan device could not start";
        return nullptr;
    }
    std::fprintf(stderr, "[gs] the engine's facade device (RAC2_GS_DEVICE=facade)\n");
    std::vector<rac::gpu::ShaderBlob> shaders = rac::gs_gpu::facade::embedded_shaders();
#if RAC2_HAS_NATIVE_DRAW
    for (const rac::gpu::ShaderBlob& b : native::scene_shaders()) shaders.push_back(b);  // (the engine's world, src/native/world_draw.h)
#endif
#if RAC2_HAS_NATIVE_DRAW
    native::scene_ready(nullptr);
#endif
    return rac::gs_gpu::facade::make_device(std::move(dev), std::move(shaders));
}

}  // namespace rac2::render
