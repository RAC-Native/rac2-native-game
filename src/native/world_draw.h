// The world drawn by the engine's renderer inside the GS's picture: the bodies of rac::gs_gpu::Hooks::scene_prepare and scene_draw
// (src/render/gs_factory.cpp), and the shaders the GS's facade device needs for them (src/render/vk/vk_gs_facade.cpp). What is
// drawn comes through world_frames(), which the game's side fills.
#ifndef RAC2_NATIVE_WORLD_DRAW_H
#define RAC2_NATIVE_WORLD_DRAW_H

#include "native/world_frames.h"

#include <rac/gs_gpu/gs_hooks.h>

#include <cstdint>
#include <vector>

namespace rac2::native {

WorldFrames& world_frames();
// WorldRenderer's, at their ids after the GS's own
std::vector<rac::gpu::ShaderBlob> scene_shaders();
void scene_prepare(uint32_t id, const rac::gs_gpu::SceneTarget& t);
void scene_draw(uint32_t id, const rac::gs_gpu::SceneTarget& t);

// A texture's mips from the first, R G B A with 255 = 1 for its alpha, added to `out`; a level it lacks is the one above by halves
uint32_t mips_of(uint32_t w, uint32_t h);
void add_texels(const formats::Texture& t, uint32_t mips, std::vector<uint32_t>& out);

}  // namespace rac2::native

#endif
