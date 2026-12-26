// The world drawn by the engine's renderer inside the GS's picture: the bodies of rac::gs_gpu::Hooks::scene_prepare and scene_draw
// (src/render/gs_factory.cpp), and the shaders the GS's facade device needs for them (src/render/vk/vk_gs_facade.cpp). What is
// drawn comes through world_frames(), which the game's side fills (level_adapter.cpp).
#ifndef RAC2_NATIVE_WORLD_DRAW_H
#define RAC2_NATIVE_WORLD_DRAW_H

#include <rac/gs_gpu/gs_hooks.h>
#include <rac/level/world_frames.h>

#include <cstdint>
#include <vector>

namespace rac2::native {

// The game's frames for the scene's markers, by their numbers. A frame's view.near_z: 1 over the GS's w of a point at depth 1 (the
// near plane is the target's: scene_draw)
rac::level::WorldFrames& world_frames();
// The same for the sun's maps (world_cast.h). Apart: what a frame changed goes to the one that takes it, and the two have each a level of its own
rac::level::WorldFrames& cast_frames();
// The engine's native renderers', at their ids after the GS's own
std::vector<rac::gpu::ShaderBlob> scene_shaders();
rac::gpu::ShaderId scene_first();  // (the first one's)
void scene_prepare(uint32_t id, const rac::gs_gpu::SceneTarget& t);
void scene_draw(uint32_t id, const rac::gs_gpu::SceneTarget& t);
// The GS's Z at w in the projection of the game's frame `id`, at_far + per_q / w (rac::gs_gpu::Hooks::scene_z): the game's side puts it
struct SceneZ {
    double at_far = 0, per_q = 0;
};
void scene_z_put(uint32_t id, const SceneZ& z);
bool scene_z(uint32_t id, double& at_far, double& per_q);
// A GS device with commands of its own (rac2's Vulkan one), which the engine's device joins to draw the scene; the facade's is the
// engine's already and has none
struct SceneHost {
    virtual ~SceneHost() = default;
    virtual void scene_begin() = 0;  // outside a rendering: its command buffer is the engine's device's from here
    virtual bool scene_join() = 0;   // inside the target's rendering: the engine's device draws into it
    virtual void scene_end() = 0;    // the command buffer is its own again
};
// The device that draws the GS can have the world's scene (null `host`: the facade's); `scene_gone`: it goes, and what was made on it
void scene_ready(SceneHost* host);
bool scene_possible();
void scene_gone();
// The wind the ties' cull swayed them by (its scratchpad copy: world_tie_cull, L1 0x361300), taken by the game's frame `id` as the
// level adapter hands it over, and given to the drawing of that frame
#if defined(RAC2_HAS_NATIVE_DRAW)
void wind_seen(uint32_t spr);
#else
inline void wind_seen(uint32_t) {}  // (a build without the engine-drawn world, macOS: nothing takes the wind)
#endif
void wind_put(uint32_t id);
rac::scene::Wind wind_now();  // (the last one seen)

}  // namespace rac2::native

#endif
