// The engine's profiler (rac::prof, rac-engine's rac/profiler/host_profiler.h) under RAC2's short name `prof`, as
// src/platform/platform.h forwards rac::platform: RAC2's code says prof::Zone, prof::kGameCode ... inside namespace rac2.
// The stall dump (rac::stall) and the sampler are included by name where they are used.
#pragma once
#include <rac/profiler/host_profiler.h>
namespace rac2 {
namespace prof = ::rac::prof;
}
