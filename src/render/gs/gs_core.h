// The GS on the GPU's core: the engine's (rac::gs_gpu::create_gs_core), on any device (gs_device.h), with rac2's answers to what
// it asks of the game (gs_factory.cpp: the primitives' marks, the VU1 programs, the HUD's squeeze, the MRP's records).
#pragma once

#include "render/gs/gs_device.h"
#include "render/gs_renderer.h"

#include <rac/gs_gpu/gs_core.h>

#include <memory>
#include <string>

namespace rac2::render {

// The GS drawn by `device` (made, not initialised: the core does it), rac2's hooks set first. RAC2_SCALE=<n> draws at n times the
// GS's resolution (set_scale changes it later). Null on failure, with the reason in `error`.
std::unique_ptr<GsRenderer> make_gs_core(std::unique_ptr<GsDevice> device, std::string& error);

}  // namespace rac2::render
