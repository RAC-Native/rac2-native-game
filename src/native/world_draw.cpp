#include "native/world_draw.h"
#if RAC2_MATERIALS
#include "native/materials.h"
#endif

#include <rac/gs_gpu/gs_device.h>
#include <rac/level/level_drawer.h>
#include <rac/scene/shaders.h>
#include <runtime/recomp/rc_runtime.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace rac2::native {

namespace {

using rc::rd;

constexpr rac::gpu::ShaderId kFirst = 64;  // (the GS's facade has 1 .. 17)

// The drawing's: one thread's, the one that gives the core its primitives
struct Drawing {
    rac::gpu::Device* device = nullptr;
    std::unique_ptr<rac::level::LevelDrawer> drawer;
    std::optional<rac::level::WorldFrames::Taken> now;
    SceneHost* host = nullptr;
    bool open = false;  // (the host's commands are the engine's device's: scene_begin)
};
std::atomic<bool> g_possible{false};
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

// The same for the projection's Z
static std::mutex g_z_mutex;
static std::array<std::pair<uint32_t, SceneZ>, rac::level::WorldFrames::kMost * 2> g_z{};
static size_t g_z_next = 0;

void scene_z_put(uint32_t id, const SceneZ& z) {
    std::scoped_lock lock(g_z_mutex);
    g_z[g_z_next] = {id, z};
    g_z_next = (g_z_next + 1) % g_z.size();
}

bool scene_z(uint32_t id, double& at_far, double& per_q) {
    std::scoped_lock lock(g_z_mutex);
    for (const auto& [i, z] : g_z)
        if (i == id && z.per_q > 0) return at_far = z.at_far, per_q = z.per_q, true;
    return false;
}

rac::level::WorldFrames& world_frames() {
    static rac::level::WorldFrames f;
    return f;
}

rac::gpu::ShaderId scene_first() { return kFirst; }
std::vector<rac::gpu::ShaderBlob> scene_shaders() { return rac::scene::scene_shaders(kFirst); }

void scene_ready(SceneHost* host) {
    drawing().host = host;
    g_possible.store(true, std::memory_order_release);
}
bool scene_possible() { return g_possible.load(std::memory_order_acquire); }
void scene_gone() {
    g_possible.store(false, std::memory_order_release);
    Drawing& d = drawing();
    d.now.reset(), d.drawer.reset();
    d.device = nullptr, d.host = nullptr, d.open = false;
}

void scene_prepare(uint32_t id, const rac::gs_gpu::SceneTarget& t) {
#if RAC2_MATERIALS
    materials_end();
#endif
    Drawing& d = drawing();
    d.now.reset();
    if (std::exchange(d.open, false)) d.host->scene_end();  // (the scene before had no picture to go to)
    if (t.device == nullptr || t.slot < 0 || t.slot >= rac::gs_gpu::kGsSlots) return;
    if (d.device == nullptr) {
        const rac::scene::SceneShaders ids = rac::scene::scene_shader_ids(kFirst);
        d.device = t.device;
        d.drawer = std::make_unique<rac::level::LevelDrawer>(*d.device, ids.world, rac::gs_gpu::kGsSlots);
        d.drawer->renderer().set_shine(ids.shine);
    }
    std::optional<rac::level::WorldFrames::Taken> f = world_frames().take(id);
    if (d.host != nullptr) d.host->scene_begin(), d.open = true;  // (the core sets the viewport on the engine's device before scene_draw)
    if (!f || f->frame.model == nullptr) return;
    std::string error;
    if (!d.drawer->begin_frame(t.slot, f->frame.model, f->relit(), wind_of(id), error, f->moved)) {
        if (!error.empty()) std::fprintf(stderr, "[native-world] %s\n", error.c_str());
        return;
    }
    d.now = std::move(f);
}

static void draw_now(Drawing& d, const rac::gs_gpu::SceneTarget& t) {
    rac::scene::View v = d.now->frame.view;
    v.near_z *= t.near_z;  // (the target's depth: near_z over the GS's w)
#if RAC2_MATERIALS
    if (d.host) materials_begin(d.now->frame.id, v, t, d.drawer->renderer(), rac::scene::scene_shader_ids(kFirst).lit);
#endif
    // The target's view begins the half pixel of the GS inside the picture that its vertices are moved by, and a viewport clips what it
    // draws at its sides: the picture's first columns and rows had no world. The same view, wider about its middle, over all of it
    const float over_x = std::max(t.view_x, 0.0f), over_y = std::max(t.view_y, 0.0f);
    v.tan_x *= (t.view_w + 2 * over_x) / t.view_w, v.tan_y *= (t.view_h + 2 * over_y) / t.view_h;
    t.device->set_viewport(t.view_x - over_x, t.view_y - over_y, t.view_w + 2 * over_x, t.view_h + 2 * over_y, 0, 1);
    d.drawer->draw(v, d.now->frame.list);
}

void scene_draw(uint32_t, const rac::gs_gpu::SceneTarget& t) {
    Drawing& d = drawing();
    const bool joined = d.host == nullptr || (d.open && d.host->scene_join());
    if (joined && d.now) draw_now(d, t);
    if (std::exchange(d.open, false)) d.host->scene_end();
}

}  // namespace rac2::native
