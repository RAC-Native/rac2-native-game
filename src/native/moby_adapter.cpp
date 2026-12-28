#include "native/moby_adapter.h"
#include "native/moby_cast.h"

#include "formats/mrp_mobys.h"
#include "formats/mrp_textures.h"
#include "game/ovl/moby_draw.h"

#include <rac/level/gc_casters.h>
#include <runtime/recomp/rc_ops.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rac2::native {

namespace {

using rc::rd;

struct Mobys {
    rac::level::GcMobyCasters casters;
    std::unordered_map<uint32_t, uint32_t> records;  // by the skinning record's place: its moby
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
    if (!m.casters.noting()) return;
    m.casters.drawn(d.moby);
    m.records[d.ring] = d.moby;
}

// (a record's joints are on the scratchpad, 0x40 bytes each: moby_draw.h)
void on_pose(uint32_t record) {
    if (g_prev_pose != nullptr) g_prev_pose(record);
    Mobys& m = mobys();
    if (!m.casters.noting()) return;
    const auto it = m.records.find(record);
    const int count = rd<int16_t>(record + 0x10);
    if (it == m.records.end() || count <= 0) return;
    static std::vector<float> joints;
    joints.resize(16 * static_cast<size_t>(std::min(count, 0x100)));
    for (size_t i = 0; i < joints.size(); ++i) joints[i] = std::bit_cast<float>(rd<uint32_t>(0x70000000u + 4 * static_cast<uint32_t>(i)));
    m.casters.posed(it->second, rd<uint32_t>(it->second + 0x24), joints);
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
    m.casters.load(nullptr), m.records.clear();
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
    m.casters.load(rac::level::casting_mobys(std::move(sources), std::move(textures)));
    std::fprintf(stderr, "[sun] the mobys cast: %zu classes of %zu, read in %.0f ms\n", read, meshes, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    static const bool once = [] {  // (behind whoever listens already)
        g_prev_draw = std::exchange(game::g_moby_draw_observer, on_draw);
        g_prev_pose = std::exchange(game::g_moby_pose_observer, on_pose);
        return true;
    }();
    (void)once;
}

void moby_cast_begin() {
    mobys().records.clear();
    mobys().casters.begin();
}

void moby_cast_put(std::span<const uint8_t> memory, uint32_t list, const rac::scene::View& v, rac::level::CastFrame& out) {
    rac::level::MobyRules rules;
    rules.all = wanted() > 1;
    mobys().casters.put(memory, rd<uint32_t>(list), v, rules, out);
}

}  // namespace rac2::native
