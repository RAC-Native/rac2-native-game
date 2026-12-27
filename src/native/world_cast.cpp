#include "native/world_cast.h"
#include "native/world_draw.h"

#include <rac/gs_gpu/gs_device.h>
#include <rac/level/level_drawer.h>
#include <rac/scene/shaders.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <span>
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

// Mostly see-through: under a quarter of the texels that show are solid (a leaf's soft edges leave it well over that)
bool see_through(const rac::formats::Texture& t) {
    if (t.mips.empty()) return false;
    std::array<bool, 256> shows{}, solid{};
    for (uint32_t i = 0; i < 256; ++i) {
        const uint32_t alpha = rac::formats::palette_colour(t, i) >> 24;  // (0x80: 1)
        shows[i] = alpha >= 0x08, solid[i] = alpha >= 0x78;
    }
    std::size_t seen = 0, whole = 0;
    for (const uint8_t i : t.mips[0]) seen += shows[i], whole += solid[i];
    return whole * 4 < seen;
}

// A shrub's mesh is a plane, and every place of its class lays it level
bool lies_flat(const rac::level::LevelModel& m, const rac::scene::WorldClass& c) {
    if (c.kind != rac::scene::WorldKind::Shrub || c.instance_count == 0) return false;
    std::array<float, 3> low, high;
    low.fill(1e30f), high.fill(-1e30f);
    const rac::scene::Mesh::Span& part = m.meshes[c.mesh].part[0];
    for (uint32_t r = part.first; r < part.first + part.count; ++r) {
        const rac::scene::Range& range = m.mesh.ranges[r];
        for (uint32_t i = 0; i < range.index_count; ++i) {
            const rac::scene::Vec3& p = m.mesh.vertices[m.mesh.indices[range.first_index + i] + static_cast<uint32_t>(range.vertex_base)].pos;
            const std::array<float, 3> at{p.x, p.y, p.z};
            for (std::size_t k = 0; k < 3; ++k) low[k] = std::min(low[k], at[k]), high[k] = std::max(high[k], at[k]);
        }
    }
    std::array<float, 3> size;
    for (std::size_t k = 0; k < 3; ++k) size[k] = high[k] - low[k];
    const auto thin = static_cast<std::size_t>(std::min_element(size.begin(), size.end()) - size.begin());
    if (!(size[thin] <= 0.02f * *std::max_element(size.begin(), size.end()))) return false;  // (an empty one too)
    for (uint32_t i = c.first_instance; i < c.first_instance + c.instance_count; ++i) {
        const rac::scene::Placement& p = m.placements[i];
        const rac::scene::Vec3& n = thin == 0 ? p.ax : thin == 1 ? p.ay : p.az;
        if (std::abs(n.z) < 0.9f * std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z)) return false;
    }
    return true;
}

}  // namespace

std::size_t leave_out_light(rac::level::LevelModel& m, const Glows& glows) {
    using rac::scene::WorldKind;
    std::map<std::pair<uint32_t, uint32_t>, bool> known;  // (by the texture's kind and number)
    const auto clear = [&](uint32_t array, uint32_t layer) {
        if (array >= m.mesh.arrays.size() || layer >= m.mesh.arrays[array].layers.size() || m.textures == nullptr) return false;
        const auto [kind, index] = m.mesh.arrays[array].layers[layer];
        if (kind >= m.textures->of.size() || index >= m.textures->of[kind].size()) return false;
        const auto [it, fresh] = known.insert({{kind, index}, false});
        if (fresh) it->second = see_through(m.textures->of[kind][index]);
        return it->second;
    };
    constexpr uint32_t kLayer = (1u << rac::scene::kLayerBits) - 1, kColour = 0x7fffffff;  // (scene::moved_layer, scene::vertex_colour)
    std::size_t out = 0;
    for (uint32_t k = 0; k < m.classes.size(); ++k) {
        const rac::scene::WorldClass& c = m.classes[k];
        const bool ground = c.kind == WorldKind::Terrain, flat = lies_flat(m, c);
        for (uint32_t mesh = c.mesh; mesh < c.mesh + (ground ? c.instance_count : 1); ++mesh)
            for (const rac::scene::Mesh::Span& part : m.meshes[mesh].part)
                for (uint32_t r = part.first; r < part.first + part.count; ++r) {
                    rac::scene::Range& range = m.mesh.ranges[r];
                    if (range.surface != rac::scene::Surface::Cutout) continue;
                    const uint32_t array = m.mesh.textures[range.texture].array;
                    uint32_t* const from = m.mesh.indices.data() + range.first_index;
                    uint32_t kept = 0;
                    for (uint32_t i = 0; i + 2 < range.index_count; i += 3) {
                        const auto vertex = [&](uint32_t j) { return from[i + j] + static_cast<uint32_t>(range.vertex_base); };
                        bool light = flat;
                        if (!light) light = clear(array, (ground ? m.mesh.terrain[vertex(0)].layer : m.mesh.vertices[vertex(0)].layer) & kLayer);
                        if (!light && c.kind == WorldKind::Tie && glows) {
                            light = true;
                            for (uint32_t j = 0; j < 3 && light; ++j) light = glows(k, m.mesh.vertices[vertex(j)].colours & kColour);
                        }
                        if (light) ++out;
                        else std::copy_n(from + i, 3, from + kept), kept += 3;
                    }
                    range.index_count = kept;
                    if (kept == 0) range.surface = rac::scene::Surface::Blend;  // (the maps pass over it)
                }
    }
    return out;
}

Merged merge_solid(rac::level::LevelModel& m) {
    using rac::scene::Range;
    using rac::scene::Surface;
    constexpr uint32_t kLayer = (1u << rac::scene::kLayerBits) - 1;
    auto& mesh = m.mesh;
    Merged done;

    // The ranges: a part's solid ones as one, then what is cut out, each as it was
    std::vector<uint32_t> indices;
    std::vector<Range> ranges;
    indices.reserve(mesh.indices.size());
    std::map<std::pair<uint32_t, uint32_t>, rac::scene::Mesh::Span> moved;  // (details may share theirs)
    for (rac::scene::Mesh& one : m.meshes)
        for (rac::scene::Mesh::Span& part : one.part) {
            if (part.count == 0) continue;
            const auto [it, fresh] = moved.insert({{part.first, part.count}, {}});
            if (fresh) {
                const auto put = [&](const Range& from) {
                    for (uint32_t i = 0; i < from.index_count; ++i) indices.push_back(mesh.indices[from.first_index + i] + static_cast<uint32_t>(from.vertex_base));
                };
                const auto first = static_cast<uint32_t>(ranges.size());
                const std::span<const Range> old{mesh.ranges.data() + part.first, part.count};
                Range solid;
                solid.first_index = static_cast<uint32_t>(indices.size());
                for (const Range& r : old)
                    if (r.surface == Surface::Opaque || r.surface == Surface::Add) put(r), solid.texture = r.texture, ++done.before;
                solid.index_count = static_cast<uint32_t>(indices.size()) - solid.first_index;
                if (solid.index_count != 0) ranges.push_back(solid);
                for (const Range& r : old) {
                    if (r.surface != Surface::Cutout) continue;
                    Range cut = r;
                    cut.first_index = static_cast<uint32_t>(indices.size()), cut.vertex_base = 0;
                    put(r), ranges.push_back(cut), ++done.before;
                }
                it->second = {first, static_cast<uint32_t>(ranges.size()) - first};
            }
            part = it->second;
        }
    mesh.indices = std::move(indices), mesh.ranges = std::move(ranges);
    done.after = mesh.ranges.size();

    // The textures: the layers that something cut out reads. A vertex may be read with two arrays, by one number: then it is made twice
    std::set<uint32_t> ground;
    for (const rac::scene::WorldClass& c : m.classes)
        if (c.kind == rac::scene::WorldKind::Terrain)
            for (uint32_t k = c.mesh; k < c.mesh + c.instance_count; ++k)
                for (const auto& part : m.meshes[k].part)
                    for (uint32_t r = part.first; r < part.first + part.count; ++r) ground.insert(r);
    std::vector<std::map<uint32_t, uint32_t>> layers(mesh.arrays.size());  // (by array: the old number, the new one)
    const auto renumber = [&](auto& all, bool terrain) {
        constexpr uint32_t kNone = ~0u;
        const auto old = all;
        std::vector<uint32_t> owner(all.size(), kNone);
        std::map<std::pair<uint32_t, uint32_t>, uint32_t> again;  // (by the vertex and its second array)
        for (uint32_t r = 0; r < mesh.ranges.size(); ++r) {
            const Range& range = mesh.ranges[r];
            if (range.surface != Surface::Cutout || ground.contains(r) != terrain) continue;
            const uint32_t array = mesh.textures[range.texture].array;
            for (uint32_t i = range.first_index; i < range.first_index + range.index_count; ++i) {
                uint32_t& v = mesh.indices[i];
                if (owner[v] == array) continue;
                auto vertex = old[v];
                vertex.layer = (vertex.layer & ~kLayer) | layers[array].insert({vertex.layer & kLayer, static_cast<uint32_t>(layers[array].size())}).first->second;
                if (owner[v] == kNone) {
                    owner[v] = array, all[v] = vertex;
                    continue;
                }
                const auto [it, fresh] = again.insert({{v, array}, static_cast<uint32_t>(all.size())});
                if (fresh) all.push_back(vertex);
                v = it->second;
            }
        }
    };
    renumber(mesh.vertices, false), renumber(mesh.terrain, true);
    for (std::size_t a = 0; a < mesh.arrays.size(); ++a) {
        auto& array = mesh.arrays[a];
        done.layers_before += array.layers.size();
        std::vector<rac::level::MeshBuilder::Layer> left(layers[a].size());
        for (const auto& [was, is] : layers[a]) left[is] = array.layers[was];
        if (left.empty()) array.w = array.h = 8, left.push_back({rac::level::kKinds, 0});  // (an array is never empty)
        else done.layers_after += left.size();
        array.layers = std::move(left);
    }
    return done;
}

void cast_level_put(CastLevel l) {
    Levels& all = levels();
    const std::scoped_lock lock(all.m);
    std::swap(all.by[l.id % all.by.size()], l);
}
bool world_cast_wanted() { return g_wanted.load(std::memory_order_relaxed); }
bool world_cast_ready(const rac::level::LevelModel* m) { return m != nullptr && g_ready.load(std::memory_order_acquire) == m; }
void world_cast_frame(uint32_t id) { g_frame = id; }

// (called as native::cast_view: engines after 0.1.29 have the same function in rac/look/cascades.h, and a call without the namespace
// finds both. This one goes away with the first pin that has the engine's)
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

namespace {
// Whether a thing can be told in a cascade's map, by its sphere (keep_casters)
class Tells {
public:
    Tells(const rac::scene::View& v, const rac::look::Cascade& c)
        : eye_(v.eye), more_(0.1f * c.side), least_(4.0f * 2.0f * c.side / static_cast<float>(std::max(c.texels, 1))), most_(rac::look::kCascadeSplits[rac::look::kCascades - 1]) {
        const Vec3 to_sun = native::cast_view(c).to_sun;
        const auto plane = [&](const Vec3& side, float across, float ahead) {
            Vec3 n{side.x * across + v.forward.x * ahead, side.y * across + v.forward.y * ahead, side.z * across + v.forward.z * ahead};
            const float l = std::sqrt(dot(n, n));
            n = {n.x / l, n.y / l, n.z / l};
            return Plane{n, dot(n, to_sun) >= 0.0f};
        };
        planes_ = {plane(v.right, 1, v.tan_x), plane(v.right, -1, v.tan_x), plane(v.up, 1, v.tan_y), plane(v.up, -1, v.tan_y), plane(v.right, 0, 1)};
    }
    bool operator()(const rac::scene::Sphere& s) const {
        if (s.radius < 0.5f * least_ || s.radius > most_) return false;
        const Vec3 at{s.centre.x - eye_.x, s.centre.y - eye_.y, s.centre.z - eye_.z};
        return std::none_of(planes_.begin(), planes_.end(), [&](const Plane& p) { return p.follows && dot(p.in, at) < -s.radius - more_; });
    }

private:
    using Vec3 = rac::scene::Vec3;
    struct Plane {
        Vec3 in;       // toward the view's inside, unit; all go through the eye
        bool follows;  // a shadow comes no nearer to the inside the farther it falls
    };
    static float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    Vec3 eye_;
    float more_, least_, most_;
    std::array<Plane, 5> planes_;
};

// A list with only the items that `keep` takes, its groups after them. How many
template <class List, class Keep>
uint32_t keep_items(List& list, Keep keep) {
    uint32_t kept = 0;
    for (auto& g : list.groups) {
        const uint32_t first = kept;
        for (uint32_t i = g.first; i < g.first + g.count; ++i)
            if (keep(list.items[i])) list.items[kept++] = list.items[i];
        g.first = first, g.count = kept - first;
    }
    list.items.resize(kept);
    std::erase_if(list.groups, [](const auto& g) { return g.count == 0; });
    return kept;
}
}  // namespace

void keep_casters(rac::scene::DrawList& list, const std::vector<rac::scene::WorldInstance>& instances, const rac::scene::View& v, const rac::look::Cascade& c) {
    const Tells tells(v, c);
    list.visible = keep_items(list, [&](const rac::scene::Item& i) {
        const rac::scene::WorldInstance& in = instances[i.instance];
        return in.zone_groups != 0 && tells(in.bounds);  // (none: the game does not draw it, wherever the view is; cull_casters lets it cast)
    });
}

void keep_casters(rac::scene::ObjectList& list, const std::vector<rac::scene::Object>& objects, const rac::scene::View& v, const rac::look::Cascade& c) {
    const Tells tells(v, c);
    keep_items(list, [&](uint32_t i) { return tells(objects[i].bounds); });
}

struct WorldCaster::Impl {
    std::unique_ptr<rac::gpu::Device> device;
    std::unique_ptr<rac::level::LevelDrawer> drawer;  // (goes before the device)
    std::optional<rac::level::WorldFrames::Taken> now;
    CastLevel level;
    std::shared_ptr<const rac::level::LevelModel> loaded;
    std::vector<rac::scene::Moved> owed;  // (moved in a frame drawn in a slot that already had one: the next slot's)
    rac::scene::DrawList list;
    std::unique_ptr<rac::level::MobyDrawer> moby_drawer;  // (goes before the device)
    std::vector<rac::scene::Object> mobys;  // what the slot's buffers hold
    std::vector<rac::scene::Placement> joints;
    rac::scene::ObjectList moby_list;
    // What the maps cost, over some frames (RAC2_SUN_STATS)
    struct Cost {
        std::uint32_t times = 0;
        std::uint64_t things = 0, mobys = 0, draws = 0, triangles = 0, own_draws = 0, own_triangles = 0;
    };
    std::array<Cost, rac::look::kCascades> costs;
    unsigned frames = 0;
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
    const rac::scene::SceneShaders ids = rac::scene::scene_shader_ids(scene_first());
    i.moby_drawer = std::make_unique<rac::level::MobyDrawer>(*i.device, ids.world, ids.object, rac::gs_gpu::kGsSlots);
}
WorldCaster::~WorldCaster() {
    g_wanted = false, g_ready = nullptr;
}

namespace {
// RAC2_SUN_STATS: every how many frames with shadows to tell; 1: 300; 0: never
unsigned stats_every() {
    static const unsigned n = [] {
        const char* e = std::getenv("RAC2_SUN_STATS");
        const int v = e == nullptr ? 0 : std::atoi(e);
        return v == 1 ? 300u : static_cast<unsigned>(std::max(v, 0));
    }();
    return n;
}
}  // namespace

bool WorldCaster::begin(const void* cmd, int slot, bool fresh) {
    Impl& i = *p_;
    if (const unsigned every = stats_every(); every != 0 && i.frames++ == every) {
        for (std::size_t k = 0; k < i.costs.size(); ++k) {
            const Impl::Cost& c = i.costs[k];
            const std::uint64_t n = std::max(c.times, 1u);
            std::fprintf(stderr, "[sun] map %zu, drawn in %u of %u frames, each time: the level %llu things and %llu mobys out of the view, %llu draws, %llu triangles; the game %llu draws, %llu triangles\n", k, c.times, every,
                         static_cast<unsigned long long>(c.things / n), static_cast<unsigned long long>(c.mobys / n), static_cast<unsigned long long>(c.draws / n), static_cast<unsigned long long>(c.triangles / n),
                         static_cast<unsigned long long>(c.own_draws / n), static_cast<unsigned long long>(c.own_triangles / n));
        }
        i.costs = {}, i.frames = 1;
    }
    i.now.reset();
    if (i.drawer == nullptr) return false;
    g_wanted.store(true, std::memory_order_relaxed);
    i.now = cast_frames().take(g_frame);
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
    i.mobys.clear(), i.joints.clear();
    if (good && i.level.moby_models != nullptr && !i.level.mobys.empty()) {
        std::string why;
        i.mobys.swap(i.level.mobys), i.joints.swap(i.level.joints);
        if (!i.moby_drawer->begin_frame(slot, i.level.moby_models, i.mobys, i.joints, why)) i.mobys.clear();
        if (!why.empty()) std::fprintf(stderr, "[sun] the mobys out of the view do not cast: %s\n", why.c_str());
    }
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

void WorldCaster::draw(const void* cmd, int slot, std::uint32_t depth, const rac::look::Cascade& c, int number) {
    Impl& i = *p_;
    if (!i.now) return;
    const rac::scene::CastView map = native::cast_view(c);
    const rac::scene::WorldLevel level{i.level.classes, i.level.instances, {}, i.loaded->boxes, 0};
    rac::scene::cull_casters(level, i.now->frame.view, map, i.list);
    keep_casters(i.list, i.level.instances, i.now->frame.view, c);
    i.device->begin_external(cmd, slot, false);
    if (i.device->join_rendering(0, depth, 0)) {
        const auto before = i.drawer->stats();
        i.drawer->renderer().cast(map, i.now->frame.view, i.list, rac::scene::scene_shader_ids(scene_first()).cast);
        Impl::Cost& cost = i.costs[static_cast<std::size_t>(number)];
        if (!i.mobys.empty()) {
            const auto& view = i.now->frame.view;
            rac::scene::cull_casters(i.mobys, view, map, i.moby_list);
            keep_casters(i.moby_list, i.mobys, view, c);
            auto& renderer = i.moby_drawer->renderer();
            const auto was = renderer.stats();
            renderer.cast(map, view, i.moby_list, rac::scene::scene_shader_ids(scene_first()).cast);
            cost.draws += renderer.stats().draws - was.draws, cost.triangles += renderer.stats().triangles - was.triangles;
            cost.mobys += i.moby_list.items.size();
        }
        i.device->leave_rendering();
        cost.draws += i.drawer->stats().draws - before.draws, cost.triangles += i.drawer->stats().triangles - before.triangles;
        cost.things += i.list.visible;
    }
    i.device->end_external();
}

void WorldCaster::drew(int map, std::size_t draws, std::uint64_t triangles) {
    Impl::Cost& cost = p_->costs[static_cast<std::size_t>(map)];
    ++cost.times, cost.own_draws += draws, cost.own_triangles += triangles;
}

}  // namespace rac2::native
