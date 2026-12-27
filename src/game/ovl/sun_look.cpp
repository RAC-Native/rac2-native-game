// The frame's view and sun, read from the game as it draws the frame (sun_look.h): the camera's block, the fog's, and the level's light
// sets with the hero's own of them, turned into one sun (sun_zone.h, on the engine's rac/look/sun.h).
#include "game/ovl/sun_look.h"

#include "game/image_table.h"
#include "game/ovl/sun_zone.h"
#include "native/world_cast.h"

#include <runtime/mrp/sun_look.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_ops.h>

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>

namespace rac2::game {

namespace {
using rc::rd;

float f32(uint32_t at) { return std::bit_cast<float>(rd<uint32_t>(at)); }

// The sun where the hero is: his moby's two light sets and the way between them (+0x38, +0x39, +0x3a); none (a front): the level's own
rac::look::Sun hero_sun(const ImageTable& t) {
    float sets[rac::look::kLightSets * rac::look::kLightSetFloats];
    for (uint32_t i = 0; i < std::size(sets); ++i) sets[i] = f32(t.g.light_block + 4 * i);
    const uint32_t hero = rd<uint32_t>(t.g.debug_pos + 0x2290);
    if (hero < 0x100000 || hero >= 0x2000000 - 0x100) return zone_sun(sets, 0, 0, 0.0f);
    return zone_sun(sets, rd<uint8_t>(hero + 0x38), rd<uint8_t>(hero + 0x39), static_cast<float>(rd<uint8_t>(hero + 0x3a)) / 256.0f);
}

rac::look::SunEase g_ease;
uint32_t g_last = 0;  // the last sun's number
}  // namespace

bool sun_look_step(const ImageTable& t) {
    static const ImageTable* of = nullptr;
    const rac::look::Sun sun = hero_sun(t);
    if (of != &t) g_ease.set(sun, sun.to);  // (another level's: at once)
    else g_ease.step(sun, sun.to);
    of = &t;
    const bool shines = sun_seen(g_ease.weight) > 0.0f;
    static const bool tell = std::getenv("RAC2_SUN_STATS") != nullptr;
    static int told = -1;
    if (tell && told != static_cast<int>(shines)) std::fprintf(stderr, shines ? "[sun] on where the hero is\n" : "[sun] none where the hero is: no maps, no rays from here\n");
    told = shines;
    return shines;
}

bool sun_shadows_drawn() {
    const uint32_t drawn = mrp::g_look_shadowed.load(std::memory_order_relaxed);
    return drawn != 0 && g_last - drawn <= 8;  // (the drawing is up to a few frames behind)
}

uint32_t sun_look_frame(const ImageTable& t) {
    const rac::look::SunEase& ease = g_ease;

    mrp::SunFrame f;
    g_last = g_last + 1 >= mrp::kSunMark ? 1 : g_last + 1;
    f.id = g_last;
    const uint32_t cam = t.g.camera, fog = t.g.fog_params;
    for (uint32_t i = 0; i < 3; ++i) {  // (+0x00, +0x10, +0x20: the world's axes in the view)
        f.right[i] = f32(cam + 0x10 * i), f.down[i] = f32(cam + 0x10 * i + 4), f.ahead[i] = f32(cam + 0x10 * i + 8);
        f.eye[i] = f32(cam + 0x140 + 4 * i);
    }
    f.near_z = f32(t.g.projection + 0xa0) / 1024.0f;
    f.fog_near = f32(fog + 4) / 1024.0f;
    f.fog_far = f32(fog + 8) / 1024.0f;
    f.clear_near = std::clamp(f32(fog + 0xc) / 255.0f, 0.0f, 1.0f);
    f.clear_far = std::clamp(f32(fog + 0x10) / 255.0f, 0.0f, 1.0f);
    f.to[0] = ease.to.x, f.to[1] = ease.to.y, f.to[2] = ease.to.z;
    f.weight = sun_seen(ease.weight);
    std::copy(ease.key, ease.key + 3, f.key);
    f.away = ease.key[3];
    mrp::sun_frame_put(f);
    native::world_cast_put(g_last, t.g.moby_list);
    return mrp::kSunMark | g_last;
}

}  // namespace rac2::game
