#pragma once

#include <rac/level/world_frames.h>
#include <rac/scene/light.h>
#include <rac/gs_gpu/gs_hooks.h>

namespace rac2::game { struct ImageTable; }
namespace rac2::native {

// The game thread publishes the lighting with the same id as the queued world.
void materials_put(const game::ImageTable&, const rac::level::GcLevel&, const rac::level::WorldFrame&);
void materials_begin(uint32_t id, const rac::scene::View&, const rac::gs_gpu::SceneTarget&, rac::scene::WorldRenderer&, rac::gpu::ShaderId lit);
void materials_end();
uint16_t material_slot(int cls, const rac::gs::TexImage* image);

// Three std430 storage bindings, all in one slot-local buffer.
struct MaterialData {
    rac::scene::PointData points;
    alignas(256) rac::scene::LightData light;
    alignas(256) rac::scene::Glow surfaces[256];
    float projection[4]; // screen centre, inverse half size
    float rays[3][4];    // right, down, forward, scaled by the depth numerator
};
const MaterialData* material_data();
}  // namespace rac2::native
