// The GS on the GPU: the replica's primitives drawn by the renderer's device (runtime/gs/gs_backend.h), on the game's
// thread; the window's thread shows the latest picture it published.
#pragma once

#include "render/renderer.h"

#include <runtime/gs/gs_backend.h>

#include <rac/gs_gpu/gs_renderer.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace rac2::render {

// The GS on the GPU: the engine's core's interface (rac-engine src/rac/gs_gpu/gs_renderer.h), its stats and the textures' detail
using rac::gs_gpu::GsRenderer;
using rac::gs_gpu::GsStats;
using rac::gs_gpu::g_gs_stats;
using rac::gs_gpu::g_tex_detail;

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
