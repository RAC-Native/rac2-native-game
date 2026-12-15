#include "native/world_adapter.h"

#include "game/image_table.h"
#include "game/ovl/moby_draw.h"

#include <rac/scene/world_cull.h>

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

}  // namespace rac2::native
