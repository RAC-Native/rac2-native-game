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
// The engine's native renderers', at their ids after the GS's own
std::vector<rac::gpu::ShaderBlob> scene_shaders();
void scene_prepare(uint32_t id, const rac::gs_gpu::SceneTarget& t);
void scene_draw(uint32_t id, const rac::gs_gpu::SceneTarget& t);

}  // namespace rac2::native

#endif
