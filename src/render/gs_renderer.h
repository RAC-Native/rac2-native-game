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
    // The resolution, n times the GS's (1..4), from any thread: taken at the next vsync (the frames the GPU holds go to the
    // local memory and come back at the new size).
    virtual void set_scale(int n) { (void)n; }
    // The window's picture box in pixels, from any thread (the MRP's frame, RAC2_RENDERER=mrp, is drawn at that size).
    virtual void set_output_size(int w, int h) { (void)w, (void)h; }
    // The MRP's textures (Options > Graphics > Texture Detail), from any thread: true the full ones (every exported mip, the
    // level from the screen), false the GS's (RAC2_MRP_MIP=faithful wins).
    virtual void set_full_textures(bool on) { (void)on; }
};

// The Vulkan GS, on the device of `renderer` (a Vulkan renderer). RAC2_SCALE=<n> draws at n times the GS's
// resolution (set_scale changes it later). Null on failure, with the reason in `error`.
std::unique_ptr<GsRenderer> create_vulkan_gs(Renderer& renderer, std::string& error);

// The Vulkan GS on a device of its own, without a window (src/render/vk/vk_headless.cpp: rac2-boot RAC2_GPU_GS=1).
std::unique_ptr<GsRenderer> create_headless_vulkan_gs(std::string& error);

}  // namespace rac2::render
