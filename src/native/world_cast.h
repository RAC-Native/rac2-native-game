// The level's own geometry in the sun's maps (docs/mrp-sun.md): the ground, the ties and the shrubs cast from the engine's model of the
// level (rac::level, rac::scene::cull_casters), whether the view sees them or not. Two sides, as world_draw.h's: the game's thread reads
// the level and hands each frame over by the number of its sun (level_adapter.cpp); the drawing's, inside VkGsDevice::sun_shadows,
// takes it and draws. Without a level (a front, assets not found, no memory) what casts is the frame's own draws, as before.
#ifndef RAC2_NATIVE_WORLD_CAST_H
#define RAC2_NATIVE_WORLD_CAST_H

#include <cstdint>

namespace rac2::game {
struct ImageTable;
}

#if RAC2_HAS_NATIVE_DRAW
#include <rac/facade/gpu_device.h>
#include <rac/level/gc_mobys.h>
#include <rac/level/world_frames.h>
#include <rac/look/cascades.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#endif

namespace rac2::native {

#if RAC2_HAS_NATIVE_DRAW
// ---- the game's thread ----
// Before the frame's sun (sun_look_frame) is made: the level loaded if it is another, read again. True: its geometry is on the GPU, so
// the world the game draws need not cast (the mark kForgetWorld)
// (`shines` false: no sun where the hero is, so no shadows this frame. Another level is loaded all the same, not when he walks out; nothing else is read)
bool world_cast_begin(const game::ImageTable& t, bool shines);
void world_cast_put(uint32_t id, uint32_t moby_list);  // the frame, by its sun's number (without mrp::kSunMark); the address of the game's list of mobys

// ---- the drawing's ----
void world_cast_frame(uint32_t id);  // (the core asks for that sun: the shadows that follow are its frame's)

// A cascade of the engine's fit as the box its casters are looked for in
rac::scene::CastView cast_view(const rac::look::Cascade& c);

// Out of cull_casters' list for that cascade, what the game has hidden (a tie's or a shrub's own flag, which its scripts set: the outside of
// Maktar's arena, over its floor), and what cannot be told in the picture: a thing whose shadow falls all outside the view (a little
// more than it: the far maps serve two frames), one of less than four of the map's texels, and one wider than all the shadows reach (a sky
// built round the level, which would hide the sun from all of it)
void keep_casters(rac::scene::DrawList& list, const std::vector<rac::scene::WorldInstance>& instances, const rac::scene::View& v, const rac::look::Cascade& c);
// The same of the mobys' list
void keep_casters(rac::scene::ObjectList& list, const std::vector<rac::scene::Object>& objects, const rac::scene::View& v, const rac::look::Cascade& c);

class WorldCaster {
public:
    explicit WorldCaster(std::unique_ptr<rac::gpu::Device> device);  // (init not called yet; null: it never casts)
    ~WorldCaster();
    // Outside a rendering, in `cmd`, a slot's commands; `fresh`: its first time since the slot was begun. False: nothing of the level's
    // to draw this frame
    bool begin(const void* cmd, int slot, bool fresh);
    // Inside a depth-only rendering of format `depth` the caller began, its viewport and scissor set: what falls in the cascade
    void draw(const void* cmd, int slot, std::uint32_t depth, const rac::look::Cascade& c, int map);
    // The frame's own draws in that map, for what RAC2_SUN_STATS tells
    void drew(int map, std::size_t draws, std::uint64_t triangles);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// (what level_adapter.cpp fills, and the tests)
struct CastLevel {
    uint32_t id = 0;
    std::vector<rac::scene::WorldClass> classes;      // as the game has them that frame: their distances, what is hidden
    std::vector<rac::scene::WorldInstance> instances;
    rac::scene::Wind wind;
    // The mobys that do not cast from the frame's own draws (moby_cast.h), and their poses
    std::shared_ptr<const rac::level::MobyModels> moby_models;
    std::vector<rac::scene::Object> mobys;
    std::vector<rac::scene::Placement> joints;
};
void cast_level_put(CastLevel l);
// Out of a model made for the maps alone, of what is cut out by its texture's alpha: what lets the light through or gives its own, and marks
// lying flat. The solid, and what an alpha test cuts (leaves, grates), stay:
// - what draws with a texture under a quarter solid of what can be seen of it: a window's glass, a beam of light;
// - what glows: every vertex of a triangle has a colour the light does not change, as `glows` says of a class and a colour of its instances';
// - a shrub with no thickness whose places all lie level: a mark over the floor.
// How many triangles
using Glows = std::function<bool(uint32_t cls, uint32_t colour)>;
std::size_t leave_out_light(rac::level::LevelModel& m, const Glows& glows);
// Then, for a map's draws, which ask nothing of what is solid but its place: the solid ranges of each part of a mesh made one, whatever
// their textures, and the textures nothing cut out reads left out of the arrays. How many ranges and layers there were and are
struct Merged {
    std::size_t before = 0, after = 0, layers_before = 0, layers_after = 0;
};
Merged merge_solid(rac::level::LevelModel& m);
bool world_cast_wanted();                               // some shadows were drawn, by a device that can cast the level
bool world_cast_ready(const rac::level::LevelModel* m);  // it is on the GPU
#else
inline bool world_cast_begin(const game::ImageTable&, bool) { return false; }
inline void world_cast_put(uint32_t, uint32_t) {}
inline void world_cast_frame(uint32_t) {}
#endif

}  // namespace rac2::native

#endif
