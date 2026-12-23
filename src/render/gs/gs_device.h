// The GS on the GPU in two halves: the core (the engine's rac::gs_gpu, rac-engine src/rac/gs_gpu/gs_core.cpp) holds the GS's
// semantics, and a device, one per graphics API (vk/vk_gs_device.cpp, metal/metal_gs_device.mm), owns the GPU's objects and
// records the few operations the core asks of it: the module's seam (rac-engine src/rac/gs_gpu/gs_device.h), its names here.
#pragma once

#include <rac/gs_gpu/gs_device.h>

namespace rac2::render {
using namespace rac::gs_gpu;  // (GsDevice, GsCaps, GsDrawKey, the pipelines' bits...: rac2's own names, its namespace's own first)
}  // namespace rac2::render
