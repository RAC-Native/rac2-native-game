// The level handed to the engine's native renderer by its `level` module (rac-engine docs/native-level.md): where this game's
// variables are, which of the assets' textures its classes use, and a frame's view, colours and list (world_adapter.h).
#include "native/moby_adapter.h"
#include "native/world_adapter.h"
#include "native/world_cast.h"
#include "native/world_draw.h"

#include "formats/mrp_textures.h"
#include "formats/mrp_world.h"
#include "game/image_table.h"
#include "game/ovl/moby_draw.h"
#include "game/ports.h"

#include <rac/formats/level_core.h>
#include <rac/formats/terrain.h>
#include <rac/formats/wad_lz.h>
#include <rac/io/iso9660.h>
#include <rac/level/gc_level.h>

#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/mrp/sun_look.h>
#include <runtime/mrp/texture_assets.h>
#include <runtime/mrp/world_chain.h>
#include <runtime/recomp/rc_gpu.h>
#include <runtime/recomp/rc_iop.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_ops.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rac2::native {

using rac::scene::WorldKind;
using rc::rd;

bool g_tie_draw = false;

namespace {

float f32(uint32_t at) { return std::bit_cast<float>(rd<uint32_t>(at)); }

// The level as it is drawn, the game's thread's
struct Drawn {
    std::string image;
    rac::level::GcTables tables;
    rac::level::GcLevel level;
    SceneZ z;
    bool tried = false, good = false;  // (the level loaded; false: it is the game's to draw)
    unsigned again = 0;                // (its ground is none of the disc's, half read perhaps: the frames before it is tried again)
    unsigned kinds = 0;                // this frame's (Kinds, world_adapter.h)
    rac::level::WorldFrame frame;      // begun by the ties' pass, put when the lighting is over
    bool begun = false;
    bool caught_up = false;            // the colours the game lit while the engine did not draw have been read
    uint32_t last = 0;                 // the scenes' numbers
};
Drawn& drawn() {
    static Drawn d;
    return d;
}

std::atomic<bool> g_player{false};  // (world_draw_set)

unsigned wanted() {
    static const char* const said = std::getenv("RAC2_NATIVE_WORLD");
    static const uint64_t flip = []() -> uint64_t {  // (testing: at this vsync the choice is turned over, as the player does in a level)
        const char* f = std::getenv("RAC2_NATIVE_WORLD_FLIP");
        return f != nullptr ? std::strtoull(f, nullptr, 10) : 0;
    }();
    bool on = said != nullptr ? std::string_view(said) == "draw" : g_player.load(std::memory_order_relaxed);
    if (flip != 0 && rc::kernel_vsyncs() >= flip) on = !on;
    if (!on) return 0;
    static const unsigned kinds = []() -> unsigned {
        if (!scene_possible() || !mrp::world_native_on()) {
            std::fprintf(stderr, "[native-world] the engine's world needs the GS drawn on Vulkan and the native world: the game's world drawn\n");
            return 0;
        }
        gs::set_scene_marker(rac::gs_gpu::kScene);
        const char* k = std::getenv("RAC2_NATIVE_WORLD_KINDS");  // (testing: kTies, kShrubs, kGround added up)
        return k != nullptr ? static_cast<unsigned>(std::atoi(k)) & kAllKinds : kAllKinds;
    }();
    return kinds;
}

// The EE's memory as the module reads it, from address 0 (which is a null pointer here)
std::span<const uint8_t> memory() {
    const auto* ram = static_cast<const uint8_t*>(ee_ram_ptr_read(0x100000));
    if (ram == nullptr) return {};
    return {ram - 0x100000, 0x2000000};
}

rac::level::GcTables tables_of(const game::ImageTable& t) {
    const auto& g = t.g;
    rac::level::GcTables k;
    k.tie_count = g.tie_class_n, k.tie_classes = g.tie_end_queue, k.tie_places = g.tie_inst_data, k.tie_most = g.tie_word_c1c;
    k.tie_instances = 0;  // (a class's +0x20 is its first instance's address)
    k.tie_colours = g.tie_classes_p, k.tie_mirror = g.tie_vec_b, k.tie_matrices = g.tie_vec_a;
    k.shrub_count = g.shrub_class_n, k.shrub_classes = g.shrub_classes, k.shrub_places = g.shrub_inst, k.shrub_colours = g.shrub_colours;
    k.shrub_most = g.shrub_inst_end, k.shrub_corners = g.depth_range1 + 0xd0;
    k.shrub_cutout = 0.25f;  // (the shrubs' pass: TEST 5320b, alpha >= 0x20 of 0x80)
    k.tie_cutout = 1.0f;     // (the ties' pass: TEST 5180b, alpha >= 0x80 of 0x80; under it the colour alone is written)
    k.terrain = g.tfrag_entries, k.terrain_count = g.tfrag_entry_n, k.terrain_lods = g.tfrag_qword, k.terrain_most = g.tfrag_word;
    k.zones = g.zone_masks, k.camera = g.camera, k.projection = g.projection;
    k.fog_colour = g.fog_params, k.fog_step = 1, k.fog_range = g.fog_params + 4, k.fog_clear = g.fog_params + 0xc;
    return k;
}

// This game's texture file as the module takes it
bool read_textures(const std::filesystem::path& path, std::vector<rac::formats::Texture>& out, std::string& error) {
    if (!formats::read_textures(path.string(), out, error)) return false;
    for (size_t i = 0; i < out.size(); ++i) out[i].index = static_cast<uint32_t>(i);
    return true;
}

// Some levels have two or three grounds, read one over the other as the hero goes from one part to the next (docs/formats/disc.md: the
// level WAD's three "chunks", the first of them the core's own), and the assets have the core's alone. `have`: that one. The textures'
// names of the one in memory, told by its chunks' spheres; false when it is none of them
bool ground_of(int number, std::span<const uint8_t> ram, const rac::level::GcTables& t, const std::vector<formats::TfragEntry>& have,
               std::vector<std::vector<uint32_t>>& names, std::string& error) {
    constexpr size_t kEntry = 0x40, kSphere = 16;
    const uint32_t at = rd<uint32_t>(t.terrain), count = rd<uint32_t>(t.terrain_count);
    if (count == 0) return true;
    if (at + kEntry * count > ram.size()) return error = "its ground is past the memory", false;
    const auto same = [&](size_t n, auto sphere) {
        if (n != count) return false;
        for (size_t i = 0; i < n; ++i)
            if (std::memcmp(ram.data() + at + kEntry * i, sphere(i), kSphere) != 0) return false;
        return true;
    };
    if (same(have.size(), [&](size_t i) { return have[i].header.data(); })) return true;
    const rac::io::IsoImage* disc = rc::iop_disc();
    const rac::io::IsoFile* wad = disc != nullptr ? disc->find("G/LEVEL" + std::to_string(number) + ".WAD") : nullptr;
    std::vector<uint8_t> head, packed, block;
    if (wad == nullptr || !disc->read(wad->lba, rac::io::kIsoSector, head) || head.size() < 0x60) return error = "its other grounds could not be read", false;
    const auto word = [](const std::vector<uint8_t>& b, size_t o) {
        uint32_t v = 0;
        if (o + 4 <= b.size()) std::memcpy(&v, b.data() + o, 4);
        return v;
    };
    for (size_t k = 0; k < 3; ++k) {
        const uint32_t from = word(head, 0x30 + 8 * k), sectors = word(head, 0x34 + 8 * k);
        if (sectors == 0 || (uint64_t{from} + sectors) * rac::io::kIsoSector > uint64_t{wad->size} + rac::io::kIsoSector) continue;
        if (!disc->read(wad->lba + from, uint64_t{sectors} * rac::io::kIsoSector, packed)) continue;
        const uint32_t in = word(packed, 0);  // (then its collision's)
        if (in >= packed.size() || !rac::formats::is_wad_lz(packed.data() + in, packed.size() - in) ||
            !rac::formats::wad_lz_decompress(packed.data() + in, packed.size() - in, block))
            continue;
        const size_t table = word(block, 0), n = word(block, 4);
        if (n != count || table + kEntry * n > block.size() || !same(n, [&](size_t i) { return block.data() + table + kEntry * i; })) continue;
        std::vector<rac::formats::TerrainChunk> chunks;
        if (!rac::formats::read_terrain(block, 0, true, chunks, error)) return false;
        names.clear();
        for (const rac::formats::TerrainChunk& c : chunks) names.push_back(c.names);
        return true;
    }
    return error = "its ground is none of the disc's", false;
}

// The level's textures, and which ones its classes use, from the assets the setup made
bool source_of(const std::filesystem::path& dir, int number, std::span<const uint8_t> ram, const rac::level::GcTables& tables, rac::level::GcSource& out, bool& ground, std::string& error) {
    formats::World world;
    if (!formats::read_world((dir / "world.mrpw").string(), world, error)) return false;
    out.textures = std::make_shared<rac::level::OwnTextures>();
    auto& of = out.textures->of;
    if (!read_textures(dir / "textures_tfrag.mrpt", of[rac::level::kTerrain], error) ||
        !read_textures(dir / "textures_tie.mrpt", of[rac::level::kTies], error) ||
        !read_textures(dir / "textures_shrub.mrpt", of[rac::level::kShrubs], error))
        return false;
    for (const formats::TieClass& c : world.ties) out.ties.push_back(c.textures);
    for (const formats::ShrubClass& c : world.shrubs) {
        out.shrubs.push_back(c.textures);
        auto& names = out.shrub_names.emplace_back();
        for (const auto& packet : c.tex0) {  // (on the disc a TEX0's place holds the class's local texture)
            auto& own = names.emplace_back();
            for (const uint64_t v : packet) own.push_back(static_cast<uint8_t>(v));
        }
    }
    for (const formats::TfragEntry& e : world.tfrags) {
        if (e.index >= out.chunk_names.size()) out.chunk_names.resize(size_t{e.index} + 1);
        out.chunk_names[e.index] = e.textures;
    }
    ground = ground_of(number, ram, tables, world.tfrags, out.chunk_names, error);
    return ground;
}

// Another level than the one tried last, or its ground has changed
bool is_due(Drawn& d, const game::ImageTable& t, std::span<const uint8_t> ram, const rac::level::GcTables& tables) {
    if (!d.tried || d.image != t.image) return true;
    if (d.good) return d.level.is_other(ram, tables);
    return d.again != 0 && --d.again == 0;
}

// `cast`: for the sun's maps alone (world_cast_begin)
bool load(const game::ImageTable& t, Drawn& d, bool cast = false) {
    std::string error;
    rac::level::GcSource source;
    int number = 0;
    if (std::sscanf(t.image, "level%d", &number) != 1) return false;  // (a front: the game's, as ever)
    const auto ram = memory();
    bool good = !ram.empty();
    if (!good) error = "no memory";
    bool ground = true;
    good = good && source_of(mrp::assets_dir() / ("level" + std::to_string(number)), number, ram, d.tables, source, ground, error);
    d.again = ground ? 0 : 60;
    if (good && !cast) {  // the far shrubs' pictures: in the GS's memory since the level was loaded (all the game sent before this taken first)
        rc::gpu_drain();
        rac::level::far_pictures(ram, {gs::gs_global().vram(), size_t{4} << 20}, d.tables, source);
    }
    good = good && d.level.load(ram, d.tables, std::move(source), error);
    if (!good) {
        std::fprintf(stderr, cast ? "[sun] %s: only what the game draws casts: %s\n" : "[native-world] %s: the game's world drawn: %s\n", t.image, error.c_str());
        return false;
    }
    if (cast) {
        moby_cast_load(mrp::assets_dir() / ("level" + std::to_string(number)));
        return true;
    }
    const auto& m = *d.level.model;
    std::fprintf(stderr, "[native-world] %s: %zu classes, %zu instances, %zu + %zu vertices, %zu colours, %zu left out%s%s\n", t.image, d.level.classes.size(), d.level.instances.size(),
                 m.mesh.vertices.size(), m.mesh.terrain.size(), m.colours.size(), d.level.left_out.size(), d.level.left_out.empty() ? "" : ", the first: ",
                 d.level.left_out.empty() ? "" : d.level.left_out.front().c_str());
    return true;
}

unsigned bit(WorldKind k) { return k == WorldKind::Tie ? kTies : k == WorldKind::Shrub ? kShrubs : kGround; }

// How far things are drawn and in which detail: the option's
void distances(rac::scene::View& v) {
    const float s = game::lod_scale(game::lod());
    v.draw_distance = s;
    v.lod_distance = s == 0.0f ? 4.0f : std::min(s, 4.0f);  // (world_lod.cpp's kClassMax)
}

// The kinds the game draws, out of the list
void keep(rac::scene::DrawList& list, const std::vector<rac::scene::WorldClass>& classes, unsigned kinds) {
    if (kinds == kAllKinds) return;
    std::erase_if(list.groups, [&](const rac::scene::Group& g) { return (kinds & bit(classes[g.cls].kind)) == 0; });
}

// The level that casts, the game's thread's: another than the drawn one, which the facade's device alone draws
Drawn& casting() {
    static Drawn d;
    return d;
}

// The model as the maps want it: every colour's alpha whole and a little more, so that filtering does not eat the edges of what is cut
// out (the game lights only what it sees: the others' colours would leave no leaves), nothing that mirrors, nothing that is light itself.
// How many triangles are left out for that; then its solid parts made one draw each
size_t for_maps(rac::level::GcLevel& level, Merged& merged) {
    auto m = std::make_shared<rac::level::LevelModel>(*level.model);
    for (size_t i = m->mesh.moves ? size_t{16} * rac::level::MeshBuilder::kMatrices : 0; i < m->colours.size(); ++i) m->colours[i] |= 0xa0000000u;
    m->shines.clear(), m->mesh.shine_vertices.clear(), m->mesh.shine_indices.clear(), m->mesh.shine_ranges.clear();
    // (what a tie's class gives the one colour of its own, in place of its instances' lit ones, glows: lamps, holograms, signs)
    const size_t out = leave_out_light(*m, [&](uint32_t cls, uint32_t colour) {
        const rac::scene::WorldClass& c = m->classes[cls];
        if (c.instance_count == 0) return false;
        const rac::formats::TieClass& tie = level.tie_class(level.tie_class_of(c.first_instance));
        constexpr uint16_t kSpecial = rac::formats::kTieSpecialColour;
        if (tie.colours > kSpecial || colour >= tie.mixes.size()) return false;  // (one with that many has its own there)
        const auto& of = tie.mixes[colour].of;
        return std::all_of(of.begin(), of.end(), [](uint16_t i) { return i == kSpecial; });
    });
    merged = merge_solid(*m);
    level.model = std::move(m);
    return out;
}

}  // namespace

bool world_cast_begin(const game::ImageTable& t, bool shines) {
    Drawn& d = casting();
    d.begun = false;
    if (!world_cast_wanted()) return false;
    const auto ram = memory();
    if (ram.empty()) return false;
    const rac::level::GcTables tables = tables_of(t);
    if (is_due(d, t, ram, tables)) {
        const auto from = std::chrono::steady_clock::now();
        d.image = t.image, d.tables = tables, d.tried = true;
        cast_frames().clear();
        d.good = load(t, d, true);
        if (d.good) {
            Merged merged;
            const size_t light = for_maps(d.level, merged);
            std::fprintf(stderr, "[sun] %s casts: %zu classes, %zu instances, %zu left out, %zu triangles that are light or let it through, %zu ranges in %zu, %zu textures of %zu, read in %.0f ms\n", t.image, d.level.classes.size(), d.level.instances.size(),
                         d.level.left_out.size(), light, merged.before, merged.after, merged.layers_after, merged.layers_before, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
        }
    }
    if (!d.good || !shines) return false;
    d.level.refresh(ram, d.tables);
    d.begun = true;
    moby_cast_begin();
    return world_cast_ready(d.level.model.get());
}

void world_cast_put(uint32_t id, uint32_t moby_list) {
    Drawn& d = casting();
    if (!d.begun) return;
    d.begun = false;
    const auto ram = memory();
    rac::level::WorldFrame f;
    f.id = id;
    f.model = d.level.model;
    f.view = rac::level::read_view(ram, d.tables, d.level);
    distances(f.view);
    CastLevel cast{id, d.level.classes, d.level.instances, wind_now(), {}, {}, {}};
    moby_cast_put(ram, moby_list, f.view, cast);
    cast_level_put(std::move(cast));
    cast_frames().put(std::move(f), d.level);
}

void world_draw_set(bool on) { g_player.store(on, std::memory_order_relaxed); }

void world_begin(const game::ImageTable& t, unsigned passes) {
    Drawn& d = drawn();
    d.kinds = 0, d.begun = false, g_tie_draw = false;
    const unsigned kinds = wanted() & passes;
    if ((passes & kTies) == 0) return;  // (the scene is drawn in the ties' place)
    if (kinds == 0) {
        d.caught_up = false;
        return;
    }
    const auto ram = memory();
    if (ram.empty()) return;
    const rac::level::GcTables tables = tables_of(t);
    if (is_due(d, t, ram, tables)) {
        d.image = t.image, d.tables = tables, d.tried = true;
        world_frames().clear();
        d.good = load(t, d), d.caught_up = false;
    }
    if (d.good) d.kinds = kinds;
}

bool world_engines(unsigned kind) { return (drawn().kinds & kind) != 0; }

// The GS's Z over 1 / w in the projection's block: its Z and w columns (+0xe8, +0xec), its last row's Z (+0xf8), what the programs divide
// by w (+0x60) and what they add (+0x58); half a unit less, as they cut the fraction off. The ground's own vertices give the same
static SceneZ z_of(uint32_t projection) {
    const double w = f32(projection + 0xec), over = f32(projection + 0x60);
    if (w == 0) return {};
    return {f32(projection + 0x58) + f32(projection + 0xe8) / w * over - 0.5, f32(projection + 0xf8)};
}

uint32_t tie_draw(const game::ImageTable& t) {
    Drawn& d = drawn();
    if (d.kinds == 0) return 0;
    const auto ram = memory();
    d.level.refresh(ram, d.tables);
    d.frame = {};
    d.frame.id = ++d.last != 0 ? d.last : ++d.last;
    d.frame.model = d.level.model;
    d.frame.view = rac::level::read_view(ram, d.tables, d.level);
    distances(d.frame.view);
    cull_world(d.level.world(), d.frame.view, d.frame.list);
    keep(d.frame.list, d.level.classes, d.kinds);
    // the GS's w of a point over its depth in the view: the w column of the ties' matrix (the camera's +0x80), which takes 1024ths
    const uint32_t m = t.g.camera + 0x80;
    const float w = std::sqrt(f32(m + 0x0c) * f32(m + 0x0c) + f32(m + 0x1c) * f32(m + 0x1c) + f32(m + 0x2c) * f32(m + 0x2c));
    d.frame.view.near_z = w > 0.0f ? 1.0f / (1024.0f * w) : 1.0f;
    scene_z_put(d.frame.id, d.z = z_of(t.g.projection));
    d.begun = g_tie_draw = true;
    return d.frame.id;
}

// The ties in the list the game has never lit, and what it says of each: its place among the lit colours (ffff: none), its detail
static void tell_unlit(const Drawn& d) {
    std::vector<uint32_t> records;  // in the instances' order
    for (uint32_t c = 0; c < rd<uint32_t>(d.tables.tie_count); ++c) {
        const uint32_t cls = rd<uint32_t>(d.tables.tie_classes + 4 * c);
        for (uint32_t n = 0; n < rd<uint16_t>(cls + 0x3e); ++n) records.push_back(rd<uint32_t>(cls + 0x20) + 0x20 * n);
    }
    for (const rac::scene::Group& g : d.frame.list.groups) {
        if (d.level.classes[g.cls].kind != WorldKind::Tie) continue;
        for (uint32_t i = g.first; i < g.first + g.count; ++i) {
            const uint32_t tie = d.frame.list.items[i].instance;
            if (tie >= records.size() || d.level.colours.lit(tie, static_cast<uint32_t>(g.part))) continue;
            const uint32_t r = records[tie];
            std::fprintf(stderr, "[native-world]   never lit: tie %u (%d) class %u part %u: slot %04x flags %02x detail %02x class flags %04x colours %zu\n", tie, d.level.tie_at(r), g.cls,
                         static_cast<unsigned>(g.part), rd<uint16_t>(r + 0x14), rd<uint8_t>(r + 0x1e), rd<uint8_t>(r + 0x1f),
                         rd<uint16_t>(rd<uint32_t>(d.tables.tie_classes + 4 * g.cls) + 0x3c), static_cast<size_t>(d.level.tie_class(d.level.tie_class_of(tie)).colours));
        }
    }
}

void tie_lit_note(uint32_t record, uint32_t spr) {
    Drawn& d = drawn();
    const int32_t tie = d.level.tie_at(record);
    if (tie < 0) return;
    constexpr uint32_t kSpecial = rac::formats::kTieSpecialColour;
    std::array<uint32_t, kSpecial + 1u> own;
    const uint32_t count = std::min<uint32_t>(static_cast<uint32_t>(d.level.tie_class(d.level.tie_class_of(static_cast<uint32_t>(tie))).colours), kSpecial + 1u);  // (a class can have all 512 its own)
    for (uint32_t i = 0; i < count; ++i) own[i] = rd<uint32_t>(spr + 0x2000 + 4 * i);
    const uint32_t special = rd<uint32_t>(spr + 0x2000 + 4 * kSpecial);
    const bool has = rd<uint32_t>(spr + 0xf90) != 0;  // (the class gives one: to all its instances, those with +0x1e's 2 their own)
    d.level.colours.light(static_cast<uint32_t>(tie), {own.data(), count}, has ? &special : nullptr);
}

void tie_draw_end() {
    if (!g_tie_draw) return;
    g_tie_draw = false;
    Drawn& d = drawn();
    if (!d.begun) return;
    d.begun = false;
    d.level.colours.update(memory());
    // The game lights a tie once and keeps its colours: chosen in the middle of a level, those already lit never pass tie_lit_note
    if (!d.caught_up) {
        const uint32_t lit = d.level.read_lit(memory(), d.tables);
        d.caught_up = true;
        std::fprintf(stderr, "[native-world] vsync %llu: %u ties the game had lit already\n", static_cast<unsigned long long>(rc::kernel_vsyncs()), lit);
    }
    static uint64_t frames = 0;
    const bool tell = frames++ % 600 == 0;
    if (tell) tell_unlit(d);
    const size_t left = d.level.leave_unlit(d.frame.list);
    if (tell) {
        std::array<uint32_t, 3> n{};
        for (const rac::scene::Group& g : d.frame.list.groups) n[static_cast<size_t>(d.level.classes[g.cls].kind)] += g.count;
        std::fprintf(stderr, "[native-world] vsync %llu: the engine draws %u ties, %u shrubs, %u chunks; %zu never lit left out; %zu ties of the level moved since it was loaded; Z = %.1f + %.6g q\n",
                     static_cast<unsigned long long>(rc::kernel_vsyncs()), n[0], n[1], n[2], left, d.level.all_moved().size(), d.z.at_far, d.z.per_q);
    }
    wind_put(d.frame.id);
    world_frames().put(std::move(d.frame), d.level);
}

}  // namespace rac2::native
