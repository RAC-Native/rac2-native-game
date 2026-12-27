// The level's own geometry and its mobys in the sun's maps (docs/mrp-sun.md): the ground, the ties, the shrubs and what the view does not take
// of the mobys cast from the engine's models (rac/level/casters.h), whether the view sees them or not. Two sides, as world_draw.h's: the game's
// thread reads the level and hands each frame over by the number of its sun (level_adapter.cpp); the drawing's, inside VkGsDevice::sun_shadows,
// takes it and draws. Without a level (a front, assets not found, no memory) what casts is the frame's own draws, as before.
#ifndef RAC2_NATIVE_WORLD_CAST_H
#define RAC2_NATIVE_WORLD_CAST_H

#include <cstdint>

namespace rac2::game {
struct ImageTable;
}

#if RAC2_HAS_NATIVE_DRAW
#include <rac/facade/gpu_device.h>
#include <rac/level/casters.h>

#include <cstddef>
#include <memory>
#endif

namespace rac2::native {

#if RAC2_HAS_NATIVE_DRAW
// ---- the game's thread ----
// Before the frame's sun (sun_look_frame) is made: the level loaded if it is another, read again. True: its geometry is on the GPU, so
// the world the game draws need not cast (the mark kForgetWorld)
// (`shines` false: no sun where the hero is, so no shadows this frame. Another level is loaded all the same, not when he walks out; nothing else is read)
bool world_cast_begin(const game::ImageTable& t, bool shines);
void world_cast_put(uint32_t id, uint32_t moby_list);  // the frame, by its sun's number (without mrp::kSunMark); the address of the game's list of mobys

rac::level::CastFrames& cast_frames();  // from that side to this

// ---- the drawing's ----
void world_cast_frame(uint32_t id);  // (the core asks for that sun: the shadows that follow are its frame's)

// The engine's LevelCaster on a device of its own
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
#else
inline bool world_cast_begin(const game::ImageTable&, bool) { return false; }
inline void world_cast_put(uint32_t, uint32_t) {}
inline void world_cast_frame(uint32_t) {}
#endif

}  // namespace rac2::native

#endif
