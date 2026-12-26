// The sun of a RAC2 zone, from the level's light sets (docs/mrp-sun.md): the engine's (rac/look/sun.h, RAC1's), and how strong its shadows
// and rays are by how bright its light is. The engine's weight is the light's share of its own set alone: a set with one dim light, an
// evening's or a room's, has all of it. RAC1 names its rooms by hand (data/lights); RAC2 has the sets only.
#pragma once

#include <rac/look/sun.h>

#include <algorithm>

namespace rac2::game {

// Its light's brightest channel: none of the sun up to kSunDim, all of it from kSunBright. The planets' days hold 0.68 to 0.99, Oozla's
// evening 0.47, Barlow's second set 0.37
inline constexpr float kSunDim = 0.4f, kSunBright = 0.8f;

// Under it nobody can tell the sun's shadows and rays (the engine's core draws no shadows from it down): a doorway leaves a
// 256th or two of the day's light on who has walked in
inline constexpr float kSunLeast = 0.02f;
inline float sun_seen(float weight) { return weight > kSunLeast ? weight : 0.0f; }

inline float sun_strength(const rac::look::Sun& s) {
    if (!s.ok) return 0.0f;
    return s.weight * std::clamp((std::max({s.key[0], s.key[1], s.key[2]}) - kSunDim) / (kSunBright - kSunDim), 0.0f, 1.0f);
}

// rac::look::level_sun's arguments
inline rac::look::Sun zone_sun(const float* sets, unsigned a, unsigned b, float blend) {
    using namespace rac::look;
    if (a >= kLightSets) a = 0;  // (as level_sun)
    if (b >= kLightSets) b = a;
    if (a == kLightSets - 1) a = b = 0;
    // (the first set is the outdoors' on most levels; where it is dark -- Maktar, Smolg -- the zone's own say where the sun is too)
    const bool turn = !(sun_strength(set_sun(sets)) > 0.0f);
    Sun r = level_sun(sets, a, b, blend, turn);
    const float wa = sun_strength(set_sun(sets + kLightSetFloats * a)), wb = sun_strength(set_sun(sets + kLightSetFloats * b));
    r.weight = wa + (wb - wa) * blend;
    return r;
}

}  // namespace rac2::game
