#include "native/world_adapter.h"

#include "game/image_table.h"
#include "game/ovl/moby_draw.h"

#include <rac/scene/world_cull.h>
#if RAC2_HAS_NATIVE_DRAW
#include "native/world_draw.h"

#include <formats/mrp_textures.h>
#include <formats/mrp_world.h>

#include <runtime/gs/gs_emu.h>
#include <runtime/mrp/mrp_view.h>
#include <runtime/mrp/texture_assets.h>
#include <runtime/mrp/world_assets.h>
#endif

#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_runtime.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rac2::native {

using namespace rac::scene;
using rc::rd;

bool g_tie_check = false;

namespace {

bool wanted(std::string_view what) {
    static const char* e = std::getenv("RAC2_NATIVE_WORLD");
    return e != nullptr && e == what;
}

struct Level {
    std::vector<WorldClass> classes;
    std::vector<WorldInstance> instances;
    std::vector<Placement> placements;
    std::vector<uint32_t> records;                    // by instance: its record's address
    std::unordered_map<uint32_t, uint32_t> instance;  // the other way
    std::array<uint8_t, 128> zones{};
};
struct Choice {
    uint32_t record;
    uint8_t detail;
    bool morphs;
};
std::vector<Choice> g_chosen;

float f32(uint32_t at) { return std::bit_cast<float>(rd<uint32_t>(at)); }
Vec3 vec3(uint32_t at) { return {f32(at), f32(at + 4), f32(at + 8)}; }

// The ties as the game's cull reads them (world_tie_cull, L1 0x3611f8). A class: +0x10 its details' three distances, +0x20 its
// first instance's record, +0x3c flags (9: not drawn, 6: how it sways), +0x3e its instances, +0x80 its box's corners. A record
// (0x20 bytes): its bounding sphere, +0x10 its zone's groups, +0x11 the zone, +0x12 its placement's index, +0x1c its draw
// distance in sixteens, +0x1e flags (4: not drawn). A placement: a 4x4 matrix
void read_ties(const game::ImageTable& t, Level& l) {
    const auto& G = t.g;
    l = {};
    const uint32_t count = std::min(rd<uint32_t>(G.tie_class_n), 1024u), list = G.tie_end_queue, places = rd<uint32_t>(G.tie_inst_data);
    const float most = static_cast<float>(rd<uint32_t>(G.tie_word_c1c) >> 4) * 16.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t cls = rd<uint32_t>(list + 4 * i);
        const uint16_t flags = rd<uint16_t>(cls + 0x3c);
        WorldClass k;
        k.kind = WorldKind::Tie;
        k.hidden = (flags & 9) != 0;
        k.sway = static_cast<uint8_t>(flags >> 1 & 3);
        k.first_instance = static_cast<uint32_t>(l.instances.size());
        k.instance_count = rd<uint16_t>(cls + 0x3e);
        k.max_distance = most;
        for (uint32_t j = 0; j < 3; ++j) k.lod[j] = f32(cls + 0x10 + 4 * j);
        const float unit = f32(cls + 0x40) / 1024.0f;  // (the corners are in 1024ths of the class's scale, as its vertices)
        for (uint32_t j = 0; j < 8; ++j) {
            const Vec3 at = vec3(cls + 0x80 + 16 * j);
            k.box.corner[j] = {at.x * unit, at.y * unit, at.z * unit};
        }
        k.mesh = i;
        uint32_t at = rd<uint32_t>(cls + 0x20);
        for (uint32_t n = 0; n < k.instance_count; ++n, at += 0x20) {
            WorldInstance in;
            in.bounds = {vec3(at), f32(at + 12)};
            in.distance = static_cast<float>(rd<uint8_t>(at + 0x1c)) * 16.0f;
            in.zone = rd<uint8_t>(at + 0x11);
            in.zone_groups = (rd<uint8_t>(at + 0x1e) & 4) != 0 ? 0 : rd<uint8_t>(at + 0x10);
            const uint32_t m = places + 0x40u * rd<uint16_t>(at + 0x12);
            l.instance[at] = static_cast<uint32_t>(l.instances.size());
            l.records.push_back(at);
            l.instances.push_back(in);
            l.placements.push_back({vec3(m), vec3(m + 0x10), vec3(m + 0x20), vec3(m + 0x30)});
        }
        l.classes.push_back(k);
    }
    for (uint32_t i = 0; i < l.zones.size(); ++i) l.zones[i] = rd<uint8_t>(G.zone_masks + i);
}

// The view the frame is drawn with: the camera's block (+0x00 the world's axes in the view, x y and the depth; +0x140 the eye) and
// the projection's (+0xa0 the near plane in 1024ths, +0xb0 the tangents: the real picture's while the frame is drawn, docs/widescreen.md)
View read_view(const game::ImageTable& t, const Level& l) {
    const uint32_t cam = t.g.camera, proj = t.g.projection;
    const Vec3 x = vec3(cam), y = vec3(cam + 0x10), z = vec3(cam + 0x20);
    View v;
    v.right = {x.x, y.x, z.x};
    v.up = {-x.y, -y.y, -z.y};  // (the game's y goes down the screen)
    v.forward = {x.z, y.z, z.z};
    v.eye = vec3(cam + 0x140);
    v.near_z = f32(proj + 0xa0) / 1024.0f;
    v.tan_x = f32(proj + 0xb0);
    v.tan_y = f32(proj + 0xb4);
    const float s = game::lod_scale(game::lod());
    v.draw_distance = s;
    v.lod_distance = s == 0.0f ? 4.0f : std::min(s, 4.0f);  // (world_lod.cpp's kClassMax)
    v.zones = l.zones;
    // the fog (camera_fog, camera.cpp): the colour, the two distances in 1024ths, what is left of a thing's colour at each in 255ths
    const uint32_t fog = t.g.fog_params;
    v.fog_colour = {static_cast<float>(rd<uint8_t>(fog)) / 255.0f, static_cast<float>(rd<uint8_t>(fog + 1)) / 255.0f, static_cast<float>(rd<uint8_t>(fog + 2)) / 255.0f};
    v.fog_near = f32(fog + 4) / 1024.0f;
    v.fog_far = std::max(f32(fog + 8) / 1024.0f, v.fog_near + 1.0f / 1024.0f);
    v.fog_near_clear = std::clamp(f32(fog + 0xc) / 255.0f, 0.0f, 1.0f);
    v.fog_far_clear = std::clamp(f32(fog + 0x10) / 255.0f, 0.0f, 1.0f);
    return v;
}

struct Totals {
    uint64_t frames = 0, same_frames = 0, same = 0, missing = 0, extra = 0, detail = 0, morph = 0;
} g_sum;

}  // namespace

void tie_cull_begin() {
    static const bool check = wanted("check");
    g_tie_check = check;
    g_chosen.clear();
}

void tie_note(uint32_t record, int detail, bool morphs) { g_chosen.push_back({record, static_cast<uint8_t>(detail), morphs}); }

void tie_cull_end(const game::ImageTable& t) {
    if (!g_tie_check) return;
    g_tie_check = false;
    static Level l;
    static DrawList got;
    read_ties(t, l);
    WorldLevel w;
    w.classes = l.classes;
    w.instances = l.instances;
    w.placements = l.placements;
    const View v = read_view(t, l);
    cull_world(w, v, got);

    std::vector<int> game(l.instances.size(), -1), ours(l.instances.size(), -1);  // detail * 2 + (it morphs)
    uint32_t unknown = 0;
    for (const Choice& c : g_chosen) {
        const auto it = l.instance.find(c.record);
        if (it == l.instance.end()) ++unknown;
        else game[it->second] = c.detail * 2 + (c.morphs ? 1 : 0);
    }
    for (const Group& g : got.groups)
        for (uint32_t i = g.first; i < g.first + g.count; ++i) ours[got.items[i].instance] = static_cast<int>(g.part) * 2 + (got.items[i].morph > 0.0f ? 1 : 0);
    uint32_t same = 0, missing = 0, extra = 0, detail = 0, morph = 0;
    int first = -1;
    for (size_t i = 0; i < game.size(); ++i) {
        const int a = game[i], b = ours[i];
        if (a == b) {
            same += a >= 0;
            continue;
        }
        if (b < 0) ++missing;
        else if (a < 0) ++extra;
        else if (a / 2 != b / 2) ++detail;
        else ++morph;
        if (first < 0) first = static_cast<int>(i);
    }
    ++g_sum.frames;
    g_sum.same_frames += first < 0 && unknown == 0;
    g_sum.same += same, g_sum.missing += missing, g_sum.extra += extra, g_sum.detail += detail, g_sum.morph += morph;

    static std::array<uint32_t, 5> last{};
    const std::array<uint32_t, 5> now{missing, extra, detail, morph, unknown};
    const bool report = g_sum.frames % 600 == 1;
    if (now == last && !report) return;
    static uint32_t lines = 0;
    const bool differs = now != last;
    last = now;
    if (differs && ++lines <= 200) {
        std::fprintf(stderr, "[native-world] vsync %llu %s: ties the same %u, the game's alone %u, the engine's alone %u, another detail %u, morph or not %u, unknown %u",
                     static_cast<unsigned long long>(rc::kernel_vsyncs()), t.image, same, missing, extra, detail, morph, unknown);
        if (first >= 0) {
            const WorldInstance& in = l.instances[static_cast<size_t>(first)];
            const Vec3 d{in.bounds.centre.x - v.eye.x, in.bounds.centre.y - v.eye.y, in.bounds.centre.z - v.eye.z};
            auto dot = [&](const Vec3& a) { return a.x * d.x + a.y * d.y + a.z * d.z; };
            size_t c = 0;
            while (c + 1 < l.classes.size() && l.classes[c + 1].first_instance <= static_cast<uint32_t>(first)) ++c;
            const WorldClass& k = l.classes[c];
            std::fprintf(stderr, "; first: class %zu record %08x game %d engine %d, in the view %g %g %g radius %g, its distance %g, details %g %g %g", c,
                         l.records[static_cast<size_t>(first)], game[static_cast<size_t>(first)], ours[static_cast<size_t>(first)], dot(v.right), dot(v.up), dot(v.forward),
                         in.bounds.radius, in.distance, k.lod[0], k.lod[1], k.lod[2]);
        }
        std::fputc('\n', stderr);
    }
    if (report)
        std::fprintf(stderr, "[native-world] %llu frames, %llu the same; ties the same %llu, the game's alone %llu, the engine's alone %llu, another detail %llu, morph or not %llu; %zu classes, %zu instances, tangents %g %g, near %g\n",
                     static_cast<unsigned long long>(g_sum.frames), static_cast<unsigned long long>(g_sum.same_frames), static_cast<unsigned long long>(g_sum.same),
                     static_cast<unsigned long long>(g_sum.missing), static_cast<unsigned long long>(g_sum.extra), static_cast<unsigned long long>(g_sum.detail),
                     static_cast<unsigned long long>(g_sum.morph), l.classes.size(), l.instances.size(), v.tan_x, v.tan_y, v.near_z);
}

// ---- drawn by the engine ----

bool g_tie_draw = false;

#if RAC2_HAS_NATIVE_DRAW
namespace {

// The level as it is drawn, the game's thread's
struct Drawn {
    std::string image;
    uint64_t key = 0;       // the classes, their instances and where they are: another, another level
    std::shared_ptr<const WorldModel> model;  // null: the level is the game's to draw
    std::vector<TieColours> colours;          // by class (the light keeps their addresses)
    std::vector<uint32_t> class_of;           // by instance
    TieLight light;
    Level level;            // as read this frame
    WorldFrame frame;       // begun by the pass, put when the lighting is over
    bool begun = false;
    uint32_t last = 0;      // the scenes' numbers
};
Drawn& drawn() {
    static Drawn d;
    return d;
}

bool draw_wanted() {
    static const bool on = [] {
        if (!wanted("draw")) return false;
        const char* device = std::getenv("RAC2_GS_DEVICE");
        if (device == nullptr || std::string_view(device) != "facade" || !mrp::world_native_on()) {
            std::fprintf(stderr, "[native-world] RAC2_NATIVE_WORLD=draw needs RAC2_GS_DEVICE=facade and the native world: the game's ties drawn\n");
            return false;
        }
        gs::set_scene_marker(rac::gs_gpu::kScene);
        return true;
    }();
    return on;
}

uint64_t key_of(const game::ImageTable& t, const Level& l) {
    uint64_t h = 0xcbf29ce484222325ull;
    const auto add = [&](uint64_t v) { h = (h ^ v) * 0x100000001b3ull; };
    add(rd<uint32_t>(t.g.tie_inst_data));
    for (uint32_t i = 0; i < l.classes.size(); ++i) {
        const uint32_t cls = rd<uint32_t>(t.g.tie_end_queue + 4 * i);
        add(cls), add(rd<uint32_t>(cls + 0x20)), add(l.classes[i].instance_count);
        for (uint32_t k = 0; k < 4; ++k) add(rd<uint32_t>(cls + 0x50 + 4 * k));
    }
    return h;
}

// The asset that is the class at `cls`: the same distances, scale and sphere, the one in the same place first
// (by its scale and bounding sphere: its detail distances in memory are the Level of Detail option's, not the disc's)
const formats::TieClass* asset_of(const std::vector<formats::TieClass>& all, size_t place, uint32_t cls) {
    const auto same = [&](const formats::TieClass& c) {
        return !(c.lods[0].empty() && c.lods[1].empty() && c.lods[2].empty()) && c.scale == f32(cls + 0x40) && c.bsphere[0] == f32(cls + 0x50) && c.bsphere[1] == f32(cls + 0x54) &&
               c.bsphere[2] == f32(cls + 0x58) && c.bsphere[3] == f32(cls + 0x5c);
    };
    if (place < all.size() && same(all[place])) return &all[place];
    const auto at = std::find_if(all.begin(), all.end(), same);
    return at != all.end() ? &*at : nullptr;
}

// The model of the level read in d.level; false, with why, when it cannot be drawn
bool make_model(const game::ImageTable& t, Drawn& d, std::string& error) {
    int number = 0;
    if (std::sscanf(t.image, "level%d", &number) != 1) return error = "not a level", false;
    const std::filesystem::path dir = mrp::assets_dir() / ("level" + std::to_string(number));
    formats::World world;
    auto textures = std::make_shared<std::vector<formats::Texture>>();
    if (!formats::read_world((dir / "world.mrpw").string(), world, error)) return false;
    if (!formats::read_textures((dir / "textures_tie.mrpt").string(), *textures, error)) return false;
    const auto* ram = static_cast<const uint8_t*>(ee_ram_ptr_read(0x100000));  // (address 0 is a null pointer)
    if (ram == nullptr) return error = "no memory", false;
    ram -= 0x100000;
    const std::span<const uint8_t> data(ram, 0x2000000);

    auto m = std::make_shared<WorldModel>();
    const Level& l = d.level;
    m->classes = l.classes, m->instances = l.instances, m->placements = l.placements;
    m->textures = textures;
    m->mesh.set_textures(*textures);
    m->meshes.resize(l.classes.size());
    d.colours.resize(l.classes.size());
    d.class_of.assign(l.instances.size(), 0);
    size_t moved = 0;
    for (uint32_t i = 0; i < l.classes.size(); ++i) {
        const uint32_t cls = rd<uint32_t>(t.g.tie_end_queue + 4 * i);
        const WorldClass& k = l.classes[i];
        const formats::TieClass* asset = asset_of(world.ties, i, cls);
        if (asset == nullptr && !k.hidden && k.instance_count != 0) return error = "class " + std::to_string(i) + " is not in the assets", false;
        if (asset != nullptr) {
            moved += asset != world.ties.data() + i;
            // its textures' GS writes, 5 quadwords each: CLAMP_1's way across and down
            std::array<uint8_t, 16> clamp{};
            const uint32_t packets = rd<uint32_t>(cls + 0x1c), count = std::min<uint32_t>(rd<uint8_t>(cls + 0xf), clamp.size());
            for (uint32_t q = 0; q < count * 5; ++q) {
                const uint32_t at = packets + 16 * q;
                if (rd<uint8_t>(at + 8) != 0x08) continue;
                const uint32_t v = rd<uint32_t>(at);
                clamp[q / 5] = static_cast<uint8_t>(((v & 3) == 1 ? 1 : 0) | ((v >> 2 & 3) == 1 ? 2 : 0));
            }
            if (!read_tie_colours(data, cls, 0, *asset, d.colours[i]) || !m->mesh.add_tie(*asset, d.colours[i], clamp, m->meshes[i]))
                return error = "class " + std::to_string(i) + "'s colours are not its vertices'", false;
        }
        for (uint32_t n = k.first_instance; n < k.first_instance + k.instance_count; ++n) {
            m->instances[n].colours = d.light.add(d.colours[i]);
            d.class_of[n] = i;
        }
    }
    m->colours = d.light.table();
    std::fprintf(stderr, "[native-world] %s: %zu classes of ties (%zu elsewhere in the assets), %zu instances, %zu vertices, %zu colours, %zu texture arrays\n", t.image,
                 l.classes.size(), moved, l.instances.size(), m->mesh.vertices.size(), m->colours.size(), m->mesh.arrays.size());
    d.model = std::move(m);
    return true;
}

// What was never lit has no colours yet: left out (the engine's view may take a tie the game's cull, which says what is lit, does not)
size_t leave_unlit(const TieLight& light, DrawList& list) {
    DrawList out;
    for (const Group& g : list.groups) {
        Group n = g;
        n.first = static_cast<uint32_t>(out.items.size());
        for (uint32_t i = g.first; i < g.first + g.count; ++i)
            if (light.lit(list.items[i].instance)) out.items.push_back(list.items[i]);
        n.count = static_cast<uint32_t>(out.items.size()) - n.first;
        if (n.count != 0) out.groups.push_back(n);
    }
    const size_t left = list.items.size() - out.items.size();
    out.tested = list.tested, out.visible = list.visible;
    list = std::move(out);
    return left;
}

}  // namespace

uint32_t tie_draw(const game::ImageTable& t) {
    g_tie_draw = false;
    if (!draw_wanted()) return 0;
    Drawn& d = drawn();
    d.begun = false;
    read_ties(t, d.level);
    const uint64_t key = key_of(t, d.level);
    if (key != d.key || d.image != t.image) {
        const uint32_t last = d.last;
        Level level = std::move(d.level);
        d = {};
        d.last = last, d.key = key, d.image = t.image, d.level = std::move(level);
        world_frames().clear();
        std::string error;
        if (!make_model(t, d, error)) std::fprintf(stderr, "[native-world] %s: the game's ties drawn: %s\n", t.image, error.c_str());
    }
    if (d.model == nullptr) return 0;
    WorldLevel w;
    w.classes = d.level.classes, w.instances = d.level.instances, w.placements = d.level.placements;
    d.frame = {};
    d.frame.id = ++d.last != 0 ? d.last : ++d.last;
    d.frame.model = d.model;
    d.frame.view = read_view(t, d.level);
    cull_world(w, d.frame.view, d.frame.list);
    // the GS's w of a point over its depth in the view: the w column of the ties' matrix (the camera's +0x80)
    const uint32_t m = t.g.camera + 0x80;
    d.frame.w_scale = std::sqrt(f32(m + 0x0c) * f32(m + 0x0c) + f32(m + 0x1c) * f32(m + 0x1c) + f32(m + 0x2c) * f32(m + 0x2c));
    if (!(d.frame.w_scale > 0.0f)) d.frame.w_scale = 1.0f;
    d.frame.zones.assign(d.level.zones.begin(), d.level.zones.end());
    d.frame.view.zones = {};  // (d.level's: the frame's own copy when it is drawn)
    d.begun = g_tie_draw = true;
    return d.frame.id;
}

void tie_lit_note(uint32_t record, uint32_t spr) {
    Drawn& d = drawn();
    const auto it = d.level.instance.find(record);
    if (it == d.level.instance.end()) return;
    const uint32_t count = d.colours[d.class_of[it->second]].count;
    std::array<uint32_t, kSpecialColour + 1u> own;
    for (uint32_t i = 0; i < count; ++i) own[i] = rd<uint32_t>(spr + 0x2000 + 4 * i);
    const uint32_t special = rd<uint32_t>(spr + 0x2000 + 4 * kSpecialColour);
    const bool has = rd<uint32_t>(spr + 0xf90) != 0 && (rd<uint8_t>(record + 0x1e) & 2) != 0;
    d.light.light(it->second, {own.data(), count}, has ? &special : nullptr);
}

void tie_draw_end() {
    if (!g_tie_draw) return;
    g_tie_draw = false;
    Drawn& d = drawn();
    if (!d.begun) return;
    d.begun = false;
    const size_t drawn_now = d.frame.list.items.size(), left = leave_unlit(d.light, d.frame.list);
    static uint64_t frames = 0;
    if (frames++ % 600 == 0)
        std::fprintf(stderr, "[native-world] vsync %llu: %zu ties drawn by the engine, %zu never lit left out; fog %g..%g clear %g..%g, near %g, w %g\n",
                     static_cast<unsigned long long>(rc::kernel_vsyncs()), drawn_now - left, left, d.frame.view.fog_near, d.frame.view.fog_far, d.frame.view.fog_near_clear,
                     d.frame.view.fog_far_clear, d.frame.view.near_z, d.frame.w_scale);
    world_frames().put(std::move(d.frame), d.light);
}
#else
uint32_t tie_draw(const game::ImageTable&) { return 0; }
void tie_lit_note(uint32_t, uint32_t) {}
void tie_draw_end() {}
#endif

}  // namespace rac2::native
