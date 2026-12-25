#include "native/world_draw.h"

#include <rac/gs_gpu/gs_device.h>
#include <rac/level/level_drawer.h>
#include <rac/scene/shaders.h>
#include <runtime/recomp/rc_runtime.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <memory>
#include <optional>
#include <string>

namespace rac2::native {

namespace {

using rc::rd;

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

// The wind by frame: the game's thread puts, the drawing's takes
struct Winds {
    std::mutex m;
    rac::scene::Wind seen;
    std::array<std::pair<uint32_t, rac::scene::Wind>, rac::level::WorldFrames::kMost * 2> by{};
    size_t next = 0;
};
Winds& winds() {
    static Winds* w = new Winds;
    return *w;
}
rac::scene::Wind wind_of(uint32_t id) {
    Winds& w = winds();
    std::scoped_lock lock(w.m);
    for (const auto& [i, wind] : w.by)
        if (i == id) return wind;
    return w.seen;
}

}  // namespace

// orig: (host) the cull's two quadwords (0x3e00: the lean, the flutter, where the gusts lean to x and y; 0x3e10: how much of the lean
// comes and goes, the reach squared, its inverse, what the stiff take of it) and the game's clock (0x3e20), as rac::scene::Wind: the
// cull's sway (0x3618b0) is the engine's sway_of, the phase 0 (the cull's a3 >> 9, always 0 in RAC2)
void wind_seen(uint32_t spr) {
    const auto f = [&](uint32_t o) { return std::bit_cast<float>(rd<uint32_t>(spr + o)); };
    rac::scene::Wind w;
    w.lean = f(0x3e00);
    w.flutter = -f(0x3e04);  // (the cull's sines, 0x3d00, are the negative ones: -127 sin(2 pi i / 256); the gusts' product of two
                              // keeps its sign, the flutter's cosine and sine turn)
    w.gust_x = f(0x3e08);
    w.gust_y = f(0x3e0c);
    w.gusts = f(0x3e10);
    w.reach = f(0x3e14) > 0 ? std::sqrt(f(0x3e14)) : 0.0f;
    w.stiff = f(0x3e1c);
    w.time = static_cast<float>(rd<uint32_t>(spr + 0x3e20) & 511u);  // (the sway's angles turn over 512)
    Winds& ws = winds();
    std::scoped_lock lock(ws.m);
    ws.seen = w;
}

rac::scene::Wind wind_now() {
    Winds& w = winds();
    std::scoped_lock lock(w.m);
    return w.seen;
}

void wind_put(uint32_t id) {
    Winds& w = winds();
    std::scoped_lock lock(w.m);
    w.by[w.next] = {id, w.seen};
    w.next = (w.next + 1) % w.by.size();
}

rac::level::WorldFrames& world_frames() {
    static rac::level::WorldFrames f;
    return f;
}

rac::gpu::ShaderId scene_first() { return kFirst; }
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
    if (!d.drawer->begin_frame(t.slot, f->frame.model, f->relit(), wind_of(id), error, f->moved)) {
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
