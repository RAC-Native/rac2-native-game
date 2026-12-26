// The mobys in the sun's maps (docs/mrp-sun.md): the game draws, poses and sends only the mobys its view takes, so one behind the eye, past the
// view's side or past its own draw distance had no shadow. Here each casts from its class's model (the engine's rac::level::MobyModels) and the
// pose it was last drawn with. This is the part that knows nothing of the running game; moby_adapter.cpp reads its mobys, world_cast.cpp draws.
#ifndef RAC2_NATIVE_MOBY_CAST_H
#define RAC2_NATIVE_MOBY_CAST_H

#if RAC2_HAS_NATIVE_DRAW
#include <rac/facade/scene.h>
#include <rac/level/gc_mobys.h>
#include <rac/level/world_frames.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rac2::formats {
struct MobyClass;
}

namespace rac2::native {

// A class of the setup's asset (mobys.mrpm) as the engine reads one. False, with why: it cannot be, or it has no mesh of its own (the hero)
bool moby_source(const formats::MobyClass& c, rac::level::MobySource& out, std::string& error);

// The classes' models for the maps alone: what is solid asks nothing but its place, so it is one draw a mesh and its textures stay out; a
// texture that no texel of passes the mobys' alpha test hides nothing. Null: no classes
std::shared_ptr<const rac::level::MobyModels> moby_casters(std::vector<rac::level::MobySource> classes, std::vector<rac::formats::Texture> textures);

// A moby the game drew casts from the frame's own draws, unless some of it is out of the view: what the clipping leaves out casts nothing
bool wholly_seen(const rac::scene::View& v, const rac::scene::Sphere& s);

}  // namespace rac2::native
#endif

#endif
