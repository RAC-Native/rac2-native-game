#include "native/world_cast.h"
#include "native/world_draw.h"

#include <rac/gs_gpu/gs_device.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace rac2::native {

namespace {

uint32_t g_frame = 0;  // (the drawing's)

// RAC2_SUN_STATS=N: every N frames, what each map cost (1: 300; 0: never)
unsigned stats_every() {
    static const unsigned n = [] {
        const char* e = std::getenv("RAC2_SUN_STATS");
        const int v = e == nullptr ? 0 : std::atoi(e);
        return v == 1 ? 300u : static_cast<unsigned>(std::max(v, 0));
    }();
    return n;
}

}  // namespace

rac::level::CastFrames& cast_frames() {
    static auto* f = new rac::level::CastFrames;
    return *f;
}
void world_cast_frame(uint32_t id) { g_frame = id; }

struct WorldCaster::Impl {
    std::unique_ptr<rac::gpu::Device> device;
    std::unique_ptr<rac::level::LevelCaster> caster;  // (goes before the device)
    struct Cost {
        std::uint32_t times = 0;
        rac::level::LevelCaster::Stats level;
        std::uint64_t own_draws = 0, own_triangles = 0;
    };
    std::array<Cost, rac::look::kCascades> costs;
    unsigned frames = 0;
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
    i.caster = std::make_unique<rac::level::LevelCaster>(*i.device, scene_first(), rac::gs_gpu::kGsSlots, cast_frames());
}
WorldCaster::~WorldCaster() = default;

bool WorldCaster::begin(const void* cmd, int slot, bool fresh) {
    Impl& i = *p_;
    if (const unsigned every = stats_every(); every != 0 && i.frames++ == every) {
        for (std::size_t k = 0; k < i.costs.size(); ++k) {
            const Impl::Cost& c = i.costs[k];
            const std::uint64_t n = std::max(c.times, 1u);
            const auto each = [n](std::uint64_t v) { return static_cast<unsigned long long>(v / n); };
            std::fprintf(stderr, "[sun] map %zu, drawn in %u of %u frames, each time: the level %llu things and %llu mobys out of the view, %llu draws, %llu triangles; the game %llu draws, %llu triangles\n", k, c.times, every,
                         each(c.level.things), each(c.level.mobys), each(c.level.draws), each(c.level.triangles), each(c.own_draws), each(c.own_triangles));
        }
        i.costs = {}, i.frames = 1;
    }
    if (i.caster == nullptr) return false;
    std::string why;
    const bool casts = i.caster->begin(cmd, slot, fresh, g_frame, why);
    if (!why.empty()) std::fprintf(stderr, "[sun] does not cast: %s\n", why.c_str());
    return casts;
}

void WorldCaster::draw(const void* cmd, int slot, std::uint32_t depth, const rac::look::Cascade& c, int map) {
    Impl& i = *p_;
    if (i.caster == nullptr) return;
    i.caster->draw(cmd, slot, depth, c);
    const auto s = i.caster->take_stats();
    auto& sum = i.costs[static_cast<std::size_t>(map)].level;
    sum.things += s.things, sum.mobys += s.mobys, sum.draws += s.draws, sum.triangles += s.triangles;
}

void WorldCaster::drew(int map, std::size_t draws, std::uint64_t triangles) {
    Impl::Cost& cost = p_->costs[static_cast<std::size_t>(map)];
    ++cost.times, cost.own_draws += draws, cost.own_triangles += triangles;
}

}  // namespace rac2::native
