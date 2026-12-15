#include "native/world_draw.h"

#include <rac/gs_gpu/gs_device.h>
#include <rac/level/level_drawer.h>
#include <rac/scene/shaders.h>

#include <cstdio>
#include <memory>
#include <optional>
#include <string>

namespace rac2::native {

namespace {

constexpr rac::gpu::ShaderId kFirst = 64;  // (the GS's facade has 1 .. 17)

// The drawing's: one thread's, the one that gives the core its primitives
struct Drawing {
    rac::gpu::Device* device = nullptr;
    std::unique_ptr<rac::level::LevelDrawer> drawer;
    std::optional<rac::level::WorldFrames::Taken> now;
};
Drawing& drawing() {
    static Drawing* d = new Drawing;  // (never destroyed: the device goes before the program's statics do)
    return *d;
}

}  // namespace

rac::level::WorldFrames& world_frames() {
    static rac::level::WorldFrames f;
    return f;
}

std::vector<rac::gpu::ShaderBlob> scene_shaders() { return rac::scene::scene_shaders(kFirst); }

void scene_prepare(uint32_t id, const rac::gs_gpu::SceneTarget& t) {
    Drawing& d = drawing();
    d.now.reset();
    if (t.device == nullptr || t.slot < 0 || t.slot >= rac::gs_gpu::kGsSlots) return;
    if (d.device == nullptr) {
        const rac::scene::SceneShaders ids = rac::scene::scene_shader_ids(kFirst);
        d.device = t.device;
        d.drawer = std::make_unique<rac::level::LevelDrawer>(*d.device, ids.world, rac::gs_gpu::kGsSlots);
        d.drawer->renderer().set_shine(ids.shine);
    }
    std::optional<rac::level::WorldFrames::Taken> f = world_frames().take(id);
    if (!f || f->frame.model == nullptr) return;
    std::string error;
    if (!d.drawer->begin_frame(t.slot, f->frame.model, f->relit(), {}, error, f->moved)) {
        if (!error.empty()) std::fprintf(stderr, "[native-world] %s\n", error.c_str());
        return;
    }
    d.now = std::move(f);
}

void scene_draw(uint32_t, const rac::gs_gpu::SceneTarget& t) {
    Drawing& d = drawing();
    if (!d.now) return;
    rac::scene::View v = d.now->frame.view;
    v.near_z *= t.near_z;  // (the target's depth: near_z over the GS's w)
    d.drawer->draw(v, d.now->frame.list);
}

}  // namespace rac2::native
