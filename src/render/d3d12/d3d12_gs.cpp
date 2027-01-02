// The GS core's device on Direct3D 12: the engine's facade (rac-engine docs/gs-g6.md layer 2) over its rac::gpu::Device on
// Direct3D 12, on the window's device and queue. The shaders are the facade's on Vulkan: the same SPIR-V, whose DXIL was made when
// the game was built (rac_d3d12_gpu_shaders). In the library of vk_gs_facade.cpp: the facade's shader files have the names of rac2's.
#include "render/d3d12/d3d12_renderer.h"
#include "render/gs/gs_device.h"

#if RAC2_HAS_NATIVE_DRAW
#include "native/world_draw.h"
#endif

#include <rac/d3d12/gpu_d3d12_device.h>
#include <rac/gs_gpu/gs_facade_device.h>
#include <rac/gs_gpu/gs_facade_shaders.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace rac2_d3d12_gs {
void register_d3d12_gpu_shaders();
}

namespace rac2::render {

std::unique_ptr<GsDevice> create_d3d12_gs_device(const D3d12Context& c, std::string& error) {
    rac2_d3d12_gs::register_d3d12_gpu_shaders();
    rac::d3d12::GpuContext g;
    g.device = c.device;
    g.queue = c.queue;
    g.queue_mutex = c.queue_mutex;
    std::unique_ptr<rac::gpu::Device> dev = rac::d3d12::create_gpu_device(g);
    if (!dev) {
        error = "the engine's Direct3D 12 device could not start";
        return nullptr;
    }
    std::vector<rac::gpu::ShaderBlob> shaders = rac::gs_gpu::facade::embedded_shaders();
#if RAC2_HAS_NATIVE_DRAW
    for (const rac::gpu::ShaderBlob& b : native::scene_shaders()) shaders.push_back(b);  // (the engine's world, src/native/world_draw.h)
#endif
    return rac::gs_gpu::facade::make_device(std::move(dev), std::move(shaders));
}

}  // namespace rac2::render
