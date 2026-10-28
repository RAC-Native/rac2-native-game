// The GS on the GPU: the replica's primitives drawn by the renderer's device (runtime/gs/gs_backend.h), on the game's
// thread; the window's thread shows the latest picture it published.
#pragma once

#include "render/renderer.h"

#include <runtime/gs/gs_backend.h>

#include <memory>
#include <string>

namespace rac2::render {

class GsRenderer : public gs::Backend {
public:
    // The latest picture published at a vsync (false: none yet, or the display is off).
    virtual bool picture(GpuPicture& out) = 0;
    // The resolution, n times the GS's (1..5), from any thread: taken at the next vsync (the frames the GPU holds go to the
    // local memory and come back at the new size).
    virtual void set_scale(int n) { (void)n; }
};

// The GS on the GPU of `renderer`, whichever its API: null when that API has none yet (Metal: the software GS draws), with
// the reason in `error` (src/render/gs_factory.cpp).
std::unique_ptr<GsRenderer> create_gpu_gs(Renderer& renderer, std::string& error);

// The Vulkan GS, on the device of `renderer` (a Vulkan renderer). RAC2_SCALE=<n> draws at n times the GS's
// resolution (set_scale changes it later). Null on failure, with the reason in `error`.
std::unique_ptr<GsRenderer> create_vulkan_gs(Renderer& renderer, std::string& error);

// The Vulkan GS on a device of its own, without a window (src/render/vk/vk_headless.cpp: rac2-boot RAC2_GPU_GS=1).
std::unique_ptr<GsRenderer> create_headless_vulkan_gs(std::string& error);

// The GS on `api`, on a device of its own without a window (rac2-boot RAC2_GPU_GS); null, with the reason, when this build
// has no such API.
std::unique_ptr<GsRenderer> create_headless_gs(Api api, std::string& error);

#ifdef __APPLE__
// The Metal GS (src/render/metal/metal_gs_device.mm), on the device and queue of `renderer` (a Metal renderer), or on a
// device of its own without a window (rac2-boot RAC2_GPU_GS=metal).
std::unique_ptr<GsRenderer> create_metal_gs(Renderer& renderer, std::string& error);
std::unique_ptr<GsRenderer> create_headless_metal_gs(std::string& error);
#endif

}  // namespace rac2::render
