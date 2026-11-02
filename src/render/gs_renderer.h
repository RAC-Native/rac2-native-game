// The GS on the GPU: the replica's primitives drawn by the renderer's device (runtime/gs/gs_backend.h), on the game's
// thread; the window's thread shows the latest picture it published.
#pragma once

#include "render/renderer.h"

#include <runtime/gs/gs_backend.h>

#include <atomic>
#include <cstdint>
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
    // The window's picture box in pixels, from any thread (the MRP's frame, RAC2_RENDERER=mrp, is drawn at that size).
    virtual void set_output_size(int w, int h) { (void)w, (void)h; }
    // The 3D's share of that box (Options > Graphics > Render Resolution, 0.5 .. 2), from any thread: the MRP draws its 3D at the box
    // times it and its 2D at the box (docs/mrp-sky-fx-hud.md, "The 2D")
    virtual void set_render_scale(float pc) { (void)pc; }
    // The MRP's textures (Options > Graphics > Texture Detail), from any thread: true the full ones (every exported mip, the
    // level from the screen), false the GS's (RAC2_MRP_MIP=faithful wins).
    virtual void set_full_textures(bool on) { (void)on; }
    // The MRP's ambient occlusion (Options > Graphics > Ambient Occlusion, docs/mrp-ao.md), from any thread: 0 off, 1 MXAO, 2 MXAO 1/2;
    // its intensity in percent (RAC2_AO / RAC2_AO_INTENSITY win)
    virtual void set_ambient_occlusion(int mode, int intensity) { (void)mode, (void)intensity; }
};

// (the debug tools' Rendering tab, src/_devtools) the Vulkan GS's counts over its last 60 vsyncs, published at every 60th
// whatever RAC2_GPU_STATS says (which prints them too), and the MRP frame's over its last 300 (RAC2_MRP_STATS prints them).
struct GsStats {
    std::atomic<std::uint64_t> vsync{0}, prims{0}, draws{0}, tex_up{0}, copies{0}, fetches{0}, downloads{0}, textures{0}, targets{0};
    std::atomic<std::uint64_t> fence_us{0}, lock_us{0};
    std::atomic<std::uint64_t> mrp_vsync{0}, mrp_draws{0}, mrp_3d{0}, mrp_eez{0}, mrp_again{0}, mrp_replica{0};
};
extern GsStats g_gs_stats;
// (the debug tools) the textures' detail, live: 0 as the GS has them (TEX1's mip levels and filters), 1 the base level only
// (as RAC2_NO_MIP), 2 the base level, nearest (as RAC2_NEAREST too).
extern std::atomic<int> g_tex_detail;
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
