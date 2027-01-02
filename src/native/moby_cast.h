// The setup's asset of the mobys' classes as the engine's module reads them (docs/mrp-sun.md): for the ones that cast into the sun's maps
// while the view does not take them (rac/level/casters.h, gc_casters.h; moby_adapter.cpp).
#ifndef RAC2_NATIVE_MOBY_CAST_H
#define RAC2_NATIVE_MOBY_CAST_H

#if RAC2_HAS_NATIVE_DRAW
#include <rac/level/gc_mobys.h>

#include <string>

namespace rac2::formats {
struct MobyClass;
}

namespace rac2::native {

// A class of the setup's asset (mobys.mrpm) as the engine reads one. False, with why: it cannot be, or it has no mesh of its own (the hero)
bool moby_source(const formats::MobyClass& c, rac::level::MobySource& out, std::string& error);

}  // namespace rac2::native
#endif

#endif
