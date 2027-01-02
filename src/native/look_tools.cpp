// The debug menu reads only the snapshot made on the game thread. The renderer
// takes the resulting look through materials.cpp's normal per-frame queue.
#include "native/look_tools.h"
#include "native/moby_cast.h"
#include "formats/mrp_mobys.h"
#include "formats/mrp_textures.h"
#include "formats/mrp_world.h"
#include "game/image_table.h"

#include <rac/look/tabs.h>
#include <runtime/mrp/texture_assets.h>
#include <runtime/recomp/rc_ops.h>

#include <atomic>
#include <bit>
#include <cstdio>
#include <mutex>

namespace rac2::native {
namespace {
namespace look = rac::look;
namespace scene = rac::scene;
namespace level = rac::level;
using rc::rd;

std::mutex guard;
std::atomic<bool> requested{};
look::Tabs tabs;
Edits edits;
bool refresh = false;

void open(int number, const level::LevelModel& model, Files& files) {
    const auto root = mrp::assets_dir(), dir = root / ("level" + std::to_string(number));
    auto& cat = tabs.catalog;
    formats::World source;
    std::string error;
    formats::read_world((dir / "world.mrpw").string(), source, error);
    size_t tie = 0, shrub = 0;
    for (const auto& c : model.classes) {
        look::Catalog::Class row{};
        if (c.kind == scene::WorldKind::Tie) {
            if (tie >= source.ties.size()) break;
            const auto& t = source.ties[tie++];
            row = {1, static_cast<int>(t.id), t.textures};
        } else if (c.kind == scene::WorldKind::Shrub) {
            if (shrub >= source.shrubs.size()) break;
            const auto& s = source.shrubs[shrub++];
            row = {2, static_cast<int>(s.id), s.textures};
        }
        cat.world.push_back(row);
        cat.bank(row.kind, row.id, model.textures->of[row.kind], row.kind ? &row.slots : nullptr);
    }
    std::vector<int> ids;
    std::vector<formats::MobyClass> mobys;
    std::vector<level::MobySource> sources;
    auto textures = std::make_shared<level::OwnTextures>();
    auto& images = textures->of[level::kMobys];
    formats::read_textures((dir / "textures_moby.mrpt").string(), images, error);
    formats::read_mobys((dir / "mobys.mrpm").string(), mobys, error);
    for (const auto& m : mobys) {
        const int id = static_cast<int>(m.id);
        ids.push_back(id);
        cat.mobys[id] = {3, id, m.textures};
        cat.bank(3, id, images, &m.textures);
        level::MobySource s;
        if (moby_source(m, s, error)) sources.push_back(std::move(s));
    }
    cat.models = level::make_moby_models(sources, textures);
    for (int i = 0; i < 64; ++i) {
        std::vector<formats::Texture> bank;
        if (formats::read_textures((root / "armor" / ("textures_armor" + std::to_string(i) + ".mrpt")).string(), bank, error)) {
            ids.push_back(65536 + i);
            cat.bank(3, 65536 + i, bank);
        }
    }
    char name[32];
    std::snprintf(name, sizeof name, "level%02d.txt", number);
    tabs.doc.open(files(name), files("classes.txt"), ids);
    tabs.number = number;
}

void snapshot(const game::ImageTable& t, const level::GcLevel& level, const level::WorldFrame& f) {
    auto& p = tabs.picture;
    p.model = f.model;
    p.view = f.view;
    p.view.zones = {};
    p.places = level.placements;
    p.draws = f.list;
    p.instances.clear();
    for (size_t j = 0; j < tabs.catalog.world.size(); ++j) {
        const auto& row = tabs.catalog.world[j];
        const auto& c = level.classes[j];
        if (!row.kind) continue;
        for (size_t i = c.first_instance; i < c.first_instance + c.instance_count; ++i)
            if (level.instances[i].zone_groups) p.instances.push_back({row.kind, row.id, p.places[i], 1, {}});
    }
    const auto fl = [](uint32_t a) { return std::bit_cast<float>(rd<uint32_t>(a)); };
    const auto vec = [&](uint32_t a) { return scene::Vec3{fl(a), fl(a + 4), fl(a + 8)}; };
    p.hero = vec(0x189e20 + 0x80);
    uint32_t at = rd<uint32_t>(t.g.moby_list);
    for (int n = 0; n < 4096 && at >= 0x100000 && at <= 0x1ffff00; ++n, at += 0x100) {
        const auto state = rd<int8_t>(at + 0x20);
        if (state == -1) break;
        if (state < 0 || (rd<uint16_t>(at + 0x34) & 0x81) || !rd<uint8_t>(at + 0x36)) continue;
        scene::Sphere b{{fl(at) / 1024, fl(at + 4) / 1024, fl(at + 8) / 1024}, fl(at + 12) / 1024};
        p.instances.push_back(
            {3, rd<uint16_t>(at + 0xaa), {vec(at + 0xc0), vec(at + 0xd0), vec(at + 0xe0), vec(at + 0x10)}, fl(at + 0x2c) / 1024, b});
    }
}
} // namespace

void look_draw(bool textures, float aspect) {
    std::lock_guard lock(guard);
    requested = true;
    refresh |= tabs.draw(textures, aspect);
}

void look_hide() {
    requested = false;
}

Edits look_frame(const game::ImageTable& t, const level::GcLevel& level, const level::WorldFrame& f, Files& files) {
    const bool visible = requested.load();
    if (!visible && !edits.preview) return {};
    std::lock_guard lock(guard);
    int number = -1;
    if (std::sscanf(t.image, "level%d", &number) != 1) return {};
    if (tabs.number != number || (!visible && !tabs.doc.dirty())) {
        tabs = {};
        edits = {};
        if (!visible) return {};
        open(number, *f.model, files);
    }
    if (visible) snapshot(t, level, f);
    if (refresh || visible != edits.visible) {
        edits = {tabs.scene_look(visible), visible};
        refresh = false;
    }
    return edits;
}
} // namespace rac2::native
