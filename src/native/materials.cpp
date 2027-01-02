#include "native/materials.h"
#include "native/look_files.h"
#ifdef RAC2_LOOK_TOOLS
#include "native/look_tools.h"
#endif
#include "native/world_adapter.h"

#include "formats/mrp_mobys.h"
#include "formats/mrp_textures.h"
#include "formats/mrp_world.h"
#include "game/image_table.h"
#include "platform/platform.h"
#include "game/ovl/sun_look.h"

#include <rac/look/material_table.h>
#include <rac/look/scene.h>
#include <rac/look/sun.h>
#include <rac/mods/library.h>
#include <runtime/kernel/mods.h>
#include <runtime/mrp/texture_assets.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_ops.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cfenv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>
#include <unordered_map>

namespace rac2::native {
namespace {
namespace fs = std::filesystem;
namespace scene = rac::scene;
namespace level = rac::level;
namespace look = rac::look;
using rc::rd;
using Key = std::tuple<int, int, int>; // kind, class, local texture (ground: level index)
using Image = std::pair<int, uint64_t>; // class, hash of one decoded mip
struct Table {
    look::Look file;
    std::vector<uint32_t> ranges;
    std::vector<scene::Glow> world, mobys;
    std::map<Image, uint8_t> slots;
    std::vector<std::pair<size_t, look::Emit>> instances;
    std::multimap<int, look::Emit> machines;
    bool empty() const {
        return world.empty() && slots.empty() && file.lights.empty() && instances.empty() && machines.empty();
    }
};
struct Frame {
    uint32_t id = 0;
    std::shared_ptr<const Table> table;
    scene::SunLight sun;
    std::vector<scene::PointLight> points;
};
std::atomic<unsigned> options{};
std::mutex mutex;
std::array<Frame, level::WorldFrames::kMost * 2> queue;
std::shared_ptr<const Table> current; // renderer only
std::unique_ptr<MaterialData> data;
bool active = false;
std::unordered_map<uint64_t, uint64_t> hashes;

fs::path lights_dir() {
    const char* dir = std::getenv("RAC2_LIGHTS_DIR");
    fs::path root = "data/lights";
    if (dir && *dir) {
        root = dir;
    } else {
        std::error_code ec;
        const auto exe = platform::executable_path().parent_path();
        if (!fs::is_directory(root, ec)) root = exe / "data/lights";
        if (!fs::is_directory(root, ec)) root = exe.parent_path() / "data/lights";
    }
    return root;
}

std::vector<look::File> files(const char* name) {
    std::vector<look::File> out{{"game", (lights_dir() / name).string()}};
    const auto& mods = mods_library().list();
    for (auto i = mods.rbegin(); i != mods.rend(); ++i)
        if (i->active && !i->dir.empty()) out.push_back({i->folder, (i->dir / "look" / name).string()});
    return out;
}

void index_texture(Table& table, const formats::Texture& t, int cls, uint8_t slot) {
    std::vector<uint32_t> px;
    for (size_t m = 0; m < t.mips.size(); ++m) {
        px.clear();
        for (auto i : t.mips[m]) px.push_back(formats::palette_colour(t, i));
        const auto h = mrp::image_hash(std::max(1, static_cast<int>(t.width >> m)), std::max(1, static_cast<int>(t.height >> m)), px.data(), px.size());
        table.slots[{cls, h}] = slot;
    }
}

void load(Table& table, int number, const level::LevelModel& model, unsigned mode) {
    char name[32];
    std::snprintf(name, sizeof name, "level%02d.txt", number);
    auto& file = table.file;
    const auto root = mrp::assets_dir(), dir = root / ("level" + std::to_string(number));
    std::string error;
    std::vector<formats::MobyClass> mobys;
    // The editor already applied the classes and the mod layers to its snapshot.
    if (file.level_layers().empty()) {
        const int rounding = std::fegetround();
        std::fesetround(FE_TONEAREST);
        file.read(files(name), files("classes.txt"));
        std::fesetround(rounding);
        // A class's slots are local to its remap, even if the image also occurs on another level.
        if (std::any_of(file.classes_layers().begin(), file.classes_layers().end(),
                [](const auto& layer) { return !layer.bytes.empty(); })) {
            std::vector<int> ids;
            if (formats::read_mobys((dir / "mobys.mrpm").string(), mobys, error))
                for (const auto& m : mobys) ids.push_back(static_cast<int>(m.id));
            for (int i = 0; i < 64; ++i) ids.push_back(65536 + i);
            std::sort(ids.begin(), ids.end());
            file.apply_classes(ids);
        }
    }
    for (const auto& note : file.notes) std::fprintf(stderr, "[materials] %s\n", note.c_str());
    const bool lights = (mode & 2) != 0, detail = (mode & 1) != 0;
    if (!lights) file.lights.clear(), file.emits.clear();
    // sscanf also accepts infinities and NaNs. They must never reach tile bounds or the distance sort.
    const auto finite = [](const float (&v)[3]) {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    };
    const auto invalid = [&](const auto& l) {
        return !finite(l.col) || !std::isfinite(l.intensity) || !std::isfinite(l.flicker) ||
               !std::isfinite(l.radius) || l.radius <= 0;
    };
    const auto bad_lights = std::erase_if(file.lights, [&](const auto& l) { return invalid(l) || !finite(l.pos); });
    const auto bad_emits = std::erase_if(file.emits, [&](const auto& e) {
        return invalid(e) || !finite(e.off) || !finite(e.aim) || !std::isfinite(e.down) || !std::isfinite(e.cone);
    });
    if (bad_lights || bad_emits)
        std::fprintf(stderr, "[materials] %s: skipped %zu lights with invalid numbers or radius\n", name, bad_lights + bad_emits);
    std::map<Key, scene::Glow> world;
    std::vector<look::Surface> marks;
    for (const auto& s : file.surfaces) {
        const auto g = look::scene_glow(s, detail, lights);
        if (!std::isfinite(g.a) || !std::isfinite(g.b) || !std::isfinite(g.c) ||
            !std::isfinite(g.strength) || !std::isfinite(g.from)) {
            std::fprintf(stderr, "[materials] %s: skipped invalid surface on class %d tex %d\n", name, s.o_class, s.tex);
            continue;
        }
        if (g.material == scene::Material::Plain && g.strength <= 0) continue;
        if (s.kind == 3) marks.push_back(s);
        else world[{s.kind, s.o_class, s.tex}] = g;
    }
    if (!marks.empty()) {
        const auto shared = look::share_slots(marks);
        if (shared.dropped) std::fprintf(stderr, "[materials] %zu moby looks past the slot limit\n", shared.dropped);
        table.mobys.emplace_back();
        for (const auto& s : shared.list) table.mobys.push_back(look::scene_glow(s, detail, lights));
        if (mobys.empty()) formats::read_mobys((dir / "mobys.mrpm").string(), mobys, error);
        std::map<int, std::vector<formats::Texture>> textures;
        for (size_t i = 0; i < marks.size(); ++i) {
            const auto& s = marks[i];
            if (s.tex < 0 || !shared.slot[i]) continue;
            const int armor = s.o_class - 65536;
            int tex = s.tex;
            if (armor < 0) {
                const auto it = std::find_if(mobys.begin(), mobys.end(), [&](const auto& m) { return static_cast<int>(m.id) == s.o_class; });
                if (it == mobys.end() || tex >= 16) continue;
                tex = it->textures[static_cast<size_t>(tex)];
                if (tex == 255) continue;
            } else if (armor >= 64) continue;
            auto [it, fresh] = textures.try_emplace(std::max(-1, armor));
            if (fresh) {
                auto path = armor < 0 ? dir / "textures_moby.mrpt" : root / "armor" / ("textures_armor" + std::to_string(armor) + ".mrpt");
                if (!formats::read_textures(path.string(), it->second, error)) std::fprintf(stderr, "[materials] %s\n", error.c_str());
            }
            if (static_cast<size_t>(tex) < it->second.size())
                index_texture(table, it->second[static_cast<size_t>(tex)], armor < 0 ? s.o_class : -1, shared.slot[i]);
        }
    }
    for (const auto& e : file.emits) if (e.on && e.moby) table.machines.emplace(e.o_class, e);
    if (world.empty() && std::none_of(file.emits.begin(), file.emits.end(),
                                      [](const auto& e) { return e.on && !e.moby; })) return;
    formats::World source;
    if (!formats::read_world((dir / "world.mrpw").string(), source, error)) {
        std::fprintf(stderr, "[materials] %s\n", error.c_str());
        return;
    }
    const auto& mesh = model.mesh;
    size_t tie = 0, shrub = 0;
    for (const auto& c : model.classes) {
        const int kind = c.kind == scene::WorldKind::Tie ? 1 : c.kind == scene::WorldKind::Shrub ? 2 : 0;
        if ((kind == 1 && tie >= source.ties.size()) || (kind == 2 && shrub >= source.shrubs.size())) break;
        const int cls = kind == 1 ? static_cast<int>(source.ties[tie].id) : kind == 2 ? static_cast<int>(source.shrubs[shrub].id) : 0;
        const auto* remap = kind == 1 ? &source.ties[tie++].textures : kind == 2 ? &source.shrubs[shrub++].textures : nullptr;
        for (const auto& e : file.emits)
            if (e.on && !e.moby && kind == (e.shrub ? 2 : 1) && e.o_class == cls)
                for (uint32_t n = 0; n < c.instance_count; ++n) table.instances.emplace_back(c.first_instance + n, e);
        if (world.empty()) continue;
        std::map<uint32_t, uint32_t> bases;
        const size_t end = kind == 0 ? model.meshes.size() : c.mesh + 1;
        for (size_t m = c.mesh; m < end; ++m) for (const auto& part : model.meshes[m].part) {
            for (size_t r = part.first; r < part.first + part.count; ++r) {
                const auto array = mesh.textures[mesh.ranges[r].texture].array;
                auto [it, fresh] = bases.try_emplace(array, scene::kNoGlow);
                if (fresh) {
                    const auto& layers = mesh.arrays[array].layers;
                    for (size_t j = 0; j < layers.size(); ++j) {
                        const auto l = layers[j];
                        if (l.kind != static_cast<uint32_t>(kind)) continue;
                        int local = static_cast<int>(l.index);
                        if (remap) {
                            const auto at = std::find(remap->begin(), remap->end(), l.index);
                            if (at == remap->end() || *at == 255) continue;
                            local = static_cast<int>(at - remap->begin());
                        }
                        auto mark = world.find({kind, cls, local});
                        if (mark == world.end()) continue;
                        if (it->second == scene::kNoGlow) {
                            it->second = static_cast<uint32_t>(table.world.size());
                            table.world.resize(table.world.size() + layers.size());
                        }
                        table.world[it->second + j] = mark->second;
                    }
                }
                if (it->second != scene::kNoGlow) {
                    if (table.ranges.empty()) table.ranges.resize(mesh.ranges.size(), scene::kNoGlow);
                    table.ranges[r] = it->second;
                }
            }
        }
    }
}
}  // namespace

void materials_set(bool detail, bool lights) { options.store((detail ? 1u : 0u) | (lights ? 2u : 0u)); }

bool materials_marked() {
    if (look_files_in(lights_dir())) return true;
    const auto& mods = mods_library().list();
    return std::any_of(mods.begin(), mods.end(),
                       [](const auto& m) { return m.active && !m.dir.empty() && look_files_in(m.dir / "look"); });
}

void materials_put(const game::ImageTable& t, const rac::level::GcLevel& level, const rac::level::WorldFrame& f) {
    static std::weak_ptr<const rac::level::LevelModel> previous;
    static std::shared_ptr<Table> table;
    static unsigned loaded = 0;
    unsigned mode = options.load();
#ifdef RAC2_LOOK_TOOLS
    static std::shared_ptr<const look::Look> previous_edit;
    auto edit = look_frame(t, level, f, files);
    if (edit.visible) mode = 3;
    if (previous_edit != edit.preview) {
        previous_edit = edit.preview;
        table.reset();
        loaded = 0;
    }
#endif
    if (!mode) {
        if (loaded) {
            loaded = 0;
            table.reset();
        }
        return;
    }
    if (loaded != mode || previous.lock() != f.model) {
        int number = 0;
        if (std::sscanf(t.image, "level%d", &number) != 1) return;
        table = std::make_shared<Table>();
#ifdef RAC2_LOOK_TOOLS
        if (edit.preview) table->file = *edit.preview;
#endif
        load(*table, number, *f.model, mode);
        loaded = mode;
        previous = f.model;
        std::fprintf(stderr, "[materials] level%02d: %zu ranges, %zu object mips, %zu lights, %zu emitters\n",
                     number, table->ranges.size(), table->slots.size(), table->file.lights.size(), table->file.emits.size());
    }
    if (table->empty()) return;
    Frame frame;
    frame.table = table;
    frame.id = f.id;
    auto& sun = frame.sun;
    const auto key = game::hero_sun(t);
    sun.to_sun = sun.to_key = key.to; // the existing key cancels exactly, leaving the baked colours
    sun.weight = key.weight;
    sun.key_colour = {key.key[0], key.key[1], key.key[2]};
    sun.on = true;
    sun.clock = static_cast<float>(rc::kernel_vsyncs() % 60000) / 60.f;
    float sky[3];
    rac::look::reflection_sky(table->file.sky, sky);
    sun.sky = {sky[0], sky[1], sky[2]};
    auto& points = frame.points;
    for (const auto& l : table->file.lights)
        if (l.on) points.push_back(rac::look::point_light({l.pos[0], l.pos[1], l.pos[2]}, l.col, l.intensity, l.radius, l.flicker, sun.clock));
    for (const auto& [i, e] : table->instances)
        if (i < level.instances.size() && level.instances[i].zone_groups)
            points.push_back(rac::look::emitter_light(e, level.placements[i], sun.clock));
    if (!table->machines.empty()) {
        const auto vec = [](uint32_t a) {
            const auto fl = [](uint32_t p) { return std::bit_cast<float>(rd<uint32_t>(p)); };
            return rac::scene::Vec3{fl(a), fl(a + 4), fl(a + 8)};
        };
        uint32_t at = rd<uint32_t>(t.g.moby_list);
        for (int n = 0; n < 4096 && at >= 0x100000 && at <= 0x1ffff00; ++n, at += 0x100) {
            const auto state = rd<int8_t>(at + 0x20);
            if (state == -1) break;
            if (state < 0 || (rd<uint16_t>(at + 0x34) & 0x81) || !rd<uint8_t>(at + 0x36)) continue;
            auto [i, end] = table->machines.equal_range(rd<uint16_t>(at + 0xaa));
            for (; i != end; ++i) points.push_back(rac::look::emitter_light(i->second,
                {vec(at + 0xc0), vec(at + 0xd0), vec(at + 0xe0), vec(at + 0x10)}, sun.clock));
        }
    }
    if (points.size() > rac::scene::kMostPointLights) {
        auto distance = [&](const auto& p) {
            auto a = p.at, b = f.view.eye;
            return ((a.x-b.x)*(a.x-b.x) + (a.y-b.y)*(a.y-b.y) + (a.z-b.z)*(a.z-b.z)) / (p.radius*p.radius);
        };
        std::stable_sort(points.begin(), points.end(), [&](const auto& a, const auto& b) { return distance(a) < distance(b); });
        points.resize(rac::scene::kMostPointLights);
    }
    std::lock_guard lock(mutex);
    queue[f.id % queue.size()] = std::move(frame);
}

void materials_end() { active = false; }

void materials_begin(uint32_t id, const rac::scene::View& v, const rac::gs_gpu::SceneTarget& t,
                     rac::scene::WorldRenderer& renderer, rac::gpu::ShaderId lit) {
    Frame f;
    {
        std::lock_guard lock(mutex);
        auto& pending = queue[id % queue.size()];
        if (pending.id != id || !pending.table) return;
        f = std::move(pending);
        pending = {};
    }
    if (current != f.table) hashes.clear();
    current = f.table;
    if (!f.points.empty() || !current->world.empty())
        renderer.set_light(f.sun, lit, nullptr, f.points, current->world, current->ranges);
    if ((f.points.empty() && current->slots.empty()) || t.view_w <= 0 || t.view_h <= 0) return;
    if (!data) data = std::make_unique<MaterialData>();
    auto& d = *data;
    d.light = rac::scene::light_data(f.sun, v);
    d.light.texel[3] = static_cast<float>(f.points.size());
    rac::scene::point_data(f.points, v, d.points, true);
    std::copy(current->mobys.begin(), current->mobys.end(), d.surfaces);
    d.projection[0] = t.view_x + t.view_w / 2, d.projection[1] = t.view_y + t.view_h / 2;
    d.projection[2] = 2 / t.view_w, d.projection[3] = 2 / t.view_h;
    const auto ray = [&](int i, rac::scene::Vec3 axis, float scale) {
        const float k = scale * v.near_z;
        d.rays[i][0] = k * axis.x, d.rays[i][1] = k * axis.y, d.rays[i][2] = k * axis.z;
    };
    ray(0, v.right, v.tan_x), ray(1, v.up, -v.tan_y), ray(2, v.forward, 1);
    active = true;
}

const MaterialData* material_data() { return active ? data.get() : nullptr; }

uint16_t material_slot(int cls, const rac::gs::TexImage* image) {
    if (!active) return 0;
    if (image && !current->slots.empty() && !image->absent && !image->px.empty()) {
        if (hashes.size() > 8192) hashes.clear();
        auto [i, fresh] = hashes.try_emplace(image->id);
        if (fresh) i->second = mrp::image_hash(image->w, image->h, image->px.data(), image->px.size());
        // Armor has its own table. Only the hero and packets without a resolved pose can come from it.
        for (int c : {cls, -1}) {
            if (c == -1 && cls > 0) break;
            auto slot = current->slots.find({c, i->second});
            if (slot != current->slots.end()) return slot->second;
        }
    }
    return data->light.texel[3] != 0 ? 256 : 0;
}
}  // namespace rac2::native
