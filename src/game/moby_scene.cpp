// The frame's moby scene (moby_draw.h): the draw observer's records, per frame.
#include "game/moby_draw.h"
#include "game/moby_native.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::game {

namespace {

std::vector<MobySceneEntry> g_scene, g_building;
bool g_stats = false;
uint64_t g_frames = 0, g_mobys = 0, g_far = 0, g_deferred = 0, g_record_qw = 0;

void on_draw(const MobyDraw& d) {
    MobySceneEntry e;
    e.draw = d;
    e.class_ptr = rc::rd<uint32_t>(d.moby + 0x24);
    e.flags = rc::rd<uint16_t>(d.moby + 0x34);
    e.state = rc::rd<uint8_t>(d.moby + 0x20);
    e.alpha = rc::rd<uint8_t>(d.moby + 0x23);
    for (uint32_t i = 0; i < 3; ++i) e.light_sets[i] = rc::rd<uint8_t>(d.moby + 0x38 + i);
    e.colour = rc::rd<uint32_t>(d.moby + 0x3c);
    for (uint32_t i = 0; i < 3; ++i) {
        const uint32_t u = rc::rd<uint32_t>(d.moby + 0x10 + 4 * i);
        std::memcpy(&e.pos[i], &u, 4);
    }
    const uint32_t s = rc::rd<uint32_t>(d.moby + 0x2c);
    std::memcpy(&e.scale, &s, 4);
    e.record.resize(size_t{d.qwords} * 16);
    for (uint32_t i = 0; i < d.qwords * 16; i += 4) {
        const uint32_t w = rc::rd<uint32_t>(d.spr_rec + i);
        std::memcpy(e.record.data() + i, &w, 4);
    }
    g_building.push_back(std::move(e));
    ++g_mobys;
    g_far += d.far_lod;
    g_deferred += d.deferred;
    g_record_qw += d.qwords;
}

}  // namespace

void moby_scene_init() {
    const char* v = std::getenv("RAC2_MOBY_SCENE");
    if (v == nullptr || *v == 0) return;
    g_stats = std::strcmp(v, "stats") == 0;
    g_moby_draw_observer = on_draw;
}

void moby_scene_begin_frame() {
    moby_native_begin_frame();
    if (g_moby_draw_observer != on_draw) return;
    g_scene.swap(g_building);
    g_building.clear();
    if (g_stats && ++g_frames % 300 == 0) {
        std::fprintf(stderr, "[moby-scene] %llu frames: %llu mobys drawn (%llu far, %llu deferred), %.1f per frame, records %.1f qw each; last frame %zu\n",
                     static_cast<unsigned long long>(g_frames), static_cast<unsigned long long>(g_mobys), static_cast<unsigned long long>(g_far),
                     static_cast<unsigned long long>(g_deferred), static_cast<double>(g_mobys) / 300.0,
                     g_mobys != 0 ? static_cast<double>(g_record_qw) / static_cast<double>(g_mobys) : 0.0, g_scene.size());
        g_mobys = g_far = g_deferred = g_record_qw = 0;
    }
}

const std::vector<MobySceneEntry>& moby_scene() { return g_scene; }

}  // namespace rac2::game
