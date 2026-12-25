#include "native/world_cast.h"
#include "native/world_draw.h"

#include <rac/gs_gpu/gs_device.h>
#include <rac/level/level_drawer.h>
#include <rac/scene/shaders.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <utility>

namespace rac2::native {

namespace {

// The frames' levels, by number: as many as can wait (WorldFrames)
struct Levels {
    std::mutex m;
    std::array<CastLevel, rac::level::WorldFrames::kMost * 2> by;
};
Levels& levels() {
    static Levels* l = new Levels;
    return *l;
}

std::atomic<bool> g_wanted{false};
std::atomic<const rac::level::LevelModel*> g_ready{nullptr};
uint32_t g_frame = 0;  // (the drawing's)

}  // namespace

void cast_level_put(CastLevel l) {
    Levels& all = levels();
    const std::scoped_lock lock(all.m);
    std::swap(all.by[l.id % all.by.size()], l);
}
bool world_cast_wanted() { return g_wanted.load(std::memory_order_relaxed); }
bool world_cast_ready(const rac::level::LevelModel* m) { return m != nullptr && g_ready.load(std::memory_order_acquire) == m; }
void world_cast_frame(uint32_t id) { g_frame = id; }

rac::scene::CastView cast_view(const rac::look::Cascade& c) {
    // (the rows of its matrix: the sun's axes over the half side, over the depth of the box; its third, toward the sun, goes down)
    const float* m = c.clip.m;
    const float deep = -0.5f * (c.side + c.back);
    rac::scene::CastView v;
    v.right = {m[0] * c.side, m[4] * c.side, m[8] * c.side};
    v.up = {m[1] * c.side, m[5] * c.side, m[9] * c.side};
    v.to_sun = {m[2] * deep, m[6] * deep, m[10] * deep};
    const auto at = [&](float r, float u, float s) { return r * c.middle.x + u * c.middle.y + s * c.middle.z; };
    v.at = {at(v.right.x, v.up.x, v.to_sun.x), at(v.right.y, v.up.y, v.to_sun.y), at(v.right.z, v.up.z, v.to_sun.z)};
    v.side = c.side, v.towards = c.back, v.away = c.side;
    v.rows_up = true;
    return v;
}

struct WorldCaster::Impl {
    std::unique_ptr<rac::gpu::Device> device;
    std::unique_ptr<rac::level::LevelDrawer> drawer;  // (goes before the device)
    std::optional<rac::level::WorldFrames::Taken> now;
    CastLevel level;
    std::shared_ptr<const rac::level::LevelModel> loaded;
    std::vector<rac::scene::Moved> owed;  // (moved in a frame drawn in a slot that already had one: the next slot's)
    rac::scene::DrawList list;
    Stats stats;
    bool failed = false;
};

WorldCaster::WorldCaster(std::unique_ptr<rac::gpu::Device> device) : p_(std::make_unique<Impl>()) {
    Impl& i = *p_;
    std::string error = "no device";
    const std::vector<rac::gpu::ShaderBlob> shaders = scene_shaders();
    rac::gpu::ShaderTable table;
    table.blobs = shaders.data(), table.count = static_cast<std::uint32_t>(shaders.size());
    if (device == nullptr || !device->init(table, rac::gs_gpu::kGsSlots, error)) {
        std::fprintf(stderr, "[sun] the level does not cast, only what the game draws: %s\n", error.c_str());
        return;
    }
    i.device = std::move(device);
    i.drawer = std::make_unique<rac::level::LevelDrawer>(*i.device, scene_first(), rac::gs_gpu::kGsSlots);
}
WorldCaster::~WorldCaster() {
    g_wanted = false, g_ready = nullptr;
}
const WorldCaster::Stats& WorldCaster::stats() const { return p_->stats; }

bool WorldCaster::begin(const void* cmd, int slot, bool fresh) {
    Impl& i = *p_;
    static const bool tell = std::getenv("RAC2_SUN_STATS") != nullptr;
    static unsigned frames = 0;
    if (tell && ++frames % 300 == 0) std::fprintf(stderr, "[sun] the last frame: %u maps, %u things of the level's, %u draws\n", i.stats.maps, i.stats.things, i.stats.draws);
    i.stats = {};
    i.now.reset();
    if (i.drawer == nullptr) return false;
    g_wanted.store(true, std::memory_order_relaxed);
    i.now = world_frames().take(g_frame);
    {
        Levels& all = levels();
        const std::scoped_lock lock(all.m);
        CastLevel& l = all.by[g_frame % all.by.size()];
        if (i.now && l.id == g_frame) std::swap(i.level, l);
        else i.now.reset();
    }
    if (!i.now || i.now->frame.model == nullptr) {
        i.now.reset();
        return false;
    }
    const auto& model = i.now->frame.model;
    if (model != i.loaded) i.owed.clear();
    i.owed.insert(i.owed.end(), i.now->moved.begin(), i.now->moved.end());
    if (!fresh) {  // (the slot's buffers are being read: another level waits for the next)
        if (model != i.loaded) i.now.reset();
        return i.now.has_value();
    }
    std::string error;
    i.device->begin_external(cmd, slot, true);
    const bool good = i.drawer->begin_frame(slot, model, {}, i.level.wind, error, i.owed);
    i.device->end_external();
    i.owed.clear();
    if (!good) {
        if (!error.empty()) std::fprintf(stderr, "[sun] the level does not cast: %s\n", error.c_str());
        i.now.reset(), i.loaded.reset();
        g_ready.store(nullptr, std::memory_order_release);
        return false;
    }
    i.loaded = model;
    g_ready.store(model.get(), std::memory_order_release);
    return true;
}

void WorldCaster::draw(const void* cmd, int slot, std::uint32_t depth, const rac::look::Cascade& c) {
    Impl& i = *p_;
    if (!i.now) return;
    const rac::scene::CastView map = cast_view(c);
    const rac::scene::WorldLevel level{i.level.classes, i.level.instances, {}, i.loaded->boxes, 0};
    rac::scene::cull_casters(level, i.now->frame.view, map, i.list);
    i.device->begin_external(cmd, slot, false);
    if (i.device->join_rendering(0, depth, 0)) {
        const auto before = i.drawer->stats().draws;
        i.drawer->renderer().cast(map, i.now->frame.view, i.list, rac::scene::scene_shader_ids(scene_first()).cast);
        i.device->leave_rendering();
        i.stats.draws += i.drawer->stats().draws - before;
        i.stats.things += i.list.visible;
        ++i.stats.maps;
    }
    i.device->end_external();
}

}  // namespace rac2::native
