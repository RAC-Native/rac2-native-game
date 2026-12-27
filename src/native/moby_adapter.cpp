#include "native/moby_adapter.h"
#include "native/moby_cast.h"

#include "formats/mrp_mobys.h"
#include "formats/mrp_textures.h"
#include "game/ovl/moby_draw.h"

#include <runtime/recomp/rc_ops.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace rac2::native {

namespace {

using rc::rd;

constexpr float kReach = 400.0f;        // (from the eye: the cascades' own, rac/look/cascades.h)
constexpr uint32_t kMostMobys = 0x4000;  // (a list without its end)
constexpr float kNoLight[8][4] = {};

struct Pose {
    uint32_t cls = 0;
    std::vector<float> joints;
};
struct Mobys {
    std::shared_ptr<const rac::level::MobyModels> models;
    bool noting = false;
    std::unordered_set<uint32_t> drawn;            // this frame's
    std::unordered_map<uint32_t, uint32_t> records;  // by the skinning record's place: its moby
    std::unordered_map<uint32_t, Pose> poses;      // by moby, the last it was drawn with
    std::unordered_map<uint32_t, uint32_t> last;   // by class, a moby that has one
};
Mobys& mobys() {
    static Mobys m;
    return m;
}

game::MobyDrawObserver g_prev_draw = nullptr;
game::MobyPoseObserver g_prev_pose = nullptr;

void on_draw(const game::MobyDraw& d) {
    if (g_prev_draw != nullptr) g_prev_draw(d);
    Mobys& m = mobys();
    if (!m.noting) return;
    m.drawn.insert(d.moby);
    m.records[d.ring] = d.moby;
}

// (a record's joints are on the scratchpad, 0x40 bytes each: moby_draw.h)
void on_pose(uint32_t record) {
    if (g_prev_pose != nullptr) g_prev_pose(record);
    Mobys& m = mobys();
    if (!m.noting) return;
    const auto it = m.records.find(record);
    const int count = rd<int16_t>(record + 0x10);
    if (it == m.records.end() || count <= 0) return;
    Pose& p = m.poses[it->second];
    p.cls = rd<uint32_t>(it->second + 0x24);
    p.joints.resize(16 * static_cast<size_t>(std::min(count, 0x100)));
    for (size_t i = 0; i < p.joints.size(); ++i) p.joints[i] = std::bit_cast<float>(rd<uint32_t>(0x70000000u + 4 * static_cast<uint32_t>(i)));
    m.last[p.cls] = it->second;
}

// RAC2_SUN_MOBYS: 0 only what the game draws casts; 2 (testing) all of them, the drawn ones too
int wanted() {
    static const int v = [] {
        const char* e = std::getenv("RAC2_SUN_MOBYS");
        return e != nullptr ? std::atoi(e) : 1;
    }();
    return v;
}

}  // namespace

void moby_cast_load(const std::filesystem::path& dir) {
    Mobys& m = mobys();
    m = {};
    if (wanted() == 0) return;
    const auto from = std::chrono::steady_clock::now();
    std::vector<formats::MobyClass> classes;
    std::vector<rac::formats::Texture> textures;
    std::string error;
    if (!formats::read_mobys((dir / "mobys.mrpm").string(), classes, error) || !formats::read_textures((dir / "textures_moby.mrpt").string(), textures, error)) {
        std::fprintf(stderr, "[sun] the mobys cast only while the game draws them: %s\n", error.c_str());
        return;
    }
    std::vector<rac::level::MobySource> sources;
    size_t meshes = 0;
    for (const formats::MobyClass& c : classes) {
        rac::level::MobySource s;
        meshes += c.decoded && c.high_count != 0;
        if (moby_source(c, s, error)) sources.push_back(std::move(s));
    }
    const size_t read = sources.size();
    m.models = moby_casters(std::move(sources), std::move(textures));
    std::fprintf(stderr, "[sun] the mobys cast: %zu classes of %zu, read in %.0f ms\n", read, meshes, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    static const bool once = [] {  // (behind whoever listens already)
        g_prev_draw = std::exchange(game::g_moby_draw_observer, on_draw);
        g_prev_pose = std::exchange(game::g_moby_pose_observer, on_pose);
        return true;
    }();
    (void)once;
}

void moby_cast_begin() {
    Mobys& m = mobys();
    m.drawn.clear(), m.records.clear();
    m.noting = m.models != nullptr;
}

void moby_cast_put(std::span<const uint8_t> memory, uint32_t list, const rac::scene::View& v, CastLevel& out) {
    Mobys& m = mobys();
    if (!std::exchange(m.noting, false)) return;
    out.moby_models = m.models;
    uint32_t at = rd<uint32_t>(list);
    for (uint32_t n = 0; n < kMostMobys && at >= 0x100000 && at + 0x100 <= memory.size(); ++n, at += 0x100) {
        const auto state = static_cast<int8_t>(rd<uint8_t>(at + 0x20));
        if (state == -1) break;
        if (state < 0) continue;
        // (what the draw loop, moby_draw.cpp, never draws wherever the view is: hidden by its flags, of no group of its zone's, with no distance;
        // and faded so far that the alpha test keeps none of it)
        if ((rd<uint16_t>(at + 0x34) & 0x81u) != 0 || rd<uint8_t>(at + 0x36) == 0 || rd<int16_t>(at + 0x32) <= 0 || rd<uint8_t>(at + 0x23) < 0x60) continue;
        if (rd<int16_t>(at + 0x7c) < 0) continue;  // (only some of its class's packets: a broken thing's pieces)
        const uint32_t cls = rd<uint32_t>(at + 0x24);
        const auto* model = cls != 0 ? m.models->find(rd<uint16_t>(at + 0xaa)) : nullptr;
        if (model == nullptr || model->high < 0) continue;

        rac::scene::Object o = rac::level::moby_object(memory, at, model->high, kNoLight, {}, out.joints);
        const auto length = [](const rac::scene::Vec3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); };
        const float away = length({o.bounds.centre.x - v.eye.x, o.bounds.centre.y - v.eye.y, o.bounds.centre.z - v.eye.z});
        // (one that was never near enough to be updated may have no place yet)
        if (!(o.bounds.radius > 0.0f) || !(length(o.place.ax) > 0.0f) || !(away - o.bounds.radius < kReach)) continue;
        const bool drawn = m.drawn.contains(at);
        if (drawn && wanted() < 2 && wholly_seen(v, o.bounds)) continue;

        if (model->joints != 0) {
            auto pose = m.poses.find(at);
            if (pose == m.poses.end() || pose->second.cls != cls) {  // (not drawn yet: as another of its class was)
                const auto other = m.last.find(cls);
                pose = other != m.last.end() ? m.poses.find(other->second) : m.poses.end();
                if (pose != m.poses.end() && pose->second.cls != cls) pose = m.poses.end();
            }
            if (pose != m.poses.end()) {
                o.first_joint = static_cast<uint32_t>(out.joints.size());
                o.joint_count = static_cast<uint16_t>(pose->second.joints.size() / 16);
                const std::vector<float>& r = pose->second.joints;
                for (size_t j = 0; j < r.size(); j += 16) out.joints.push_back({{r[j], r[j + 1], r[j + 2]}, {r[j + 4], r[j + 5], r[j + 6]}, {r[j + 8], r[j + 9], r[j + 10]}, {r[j + 12], r[j + 13], r[j + 14]}});
            } else if (model->joints > 1) {
                continue;  // (what moves has no pose to stand in until one of its class is drawn; with one joint, as it was made)
            }
        }
        if (model->low >= 0 && away > static_cast<float>(rd<uint8_t>(at + 0x62))) o.model = static_cast<uint32_t>(model->low);
        o.opacity = 1.0f;
        out.mobys.push_back(o);
    }
}

}  // namespace rac2::native
