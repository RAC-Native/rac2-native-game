// Level of Detail (rac1-native's mrp_lod), the world's part: the tie pass's cull (world_tie.cpp) decides with its distances
// scaled where it has just read them -- the loop's registers --, the game's memory untouched (the mobys': moby_lod.cpp).
//
// The tie cull (L1 0x3611f8), as rac1-native's 0x295fa0: per class (s0) its LOD distances at +0x10 (vf16.xyz, floats: near,
// mid, far; scaled at most kClassMax), per instance (its 0x20-byte record) its draw distance at +0x1c (a byte), the minimum with the pass's (s1), << 4
// against the depth (vf4.y after vitof0). The shrub cull (L1 0x350e30), as rac1-native's 0x286f10: per instance (its 0x20-byte
// record) its draw distance at +0x10 (a float, compared as an integer: positive), the minimum with the pass's (t7), against the
// depth; its fade near it follows. Scaled by lod_scale(): no limit at 100 (the distances' largest).
#include "game/moby_draw.h"
#include "game/ports.h"

#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace rac2::game {

namespace {
float g_s = 1.0f;  // (this pass's scale)
// (testing, RAC2_LOD_PARTS=<hex>: 1 the mobys' far meshes, 2 the ties' classes, 4 the ties' instances, 8 the shrubs'; all by default)
unsigned parts() {
    static const unsigned p = [] {
        const char* e = std::getenv("RAC2_LOD_PARTS");
        return e != nullptr ? static_cast<unsigned>(std::strtoul(e, nullptr, 16)) : 0xfu;
    }();
    return p;
}
constexpr float kFarF = 1.0e6f;
// (the classes' LOD distances scaled at most this much: more instances at their nearest level than the tie program's batches hold
// sent VU1's tie program into a loop on Aranos at x16 and x32 (vsync 4,500), not at x8; RAC2_LOD_CLASS_MAX, testing)
const float kClassMax = [] {
    const char* e = std::getenv("RAC2_LOD_CLASS_MAX");
    return e != nullptr ? static_cast<float>(std::atof(e)) : 4.0f;
}();
constexpr int64_t kFarTie = 0xfffff;  // (<< 4 it stays below 2^31)
}  // namespace

unsigned lod_parts() { return parts(); }

// orig: (host) the tie cull's start, the shrub cull's
void world_lod_tie_begin() { g_s = lod_scale(lod()); }
void world_lod_shrub_begin() { g_s = lod_scale(lod()); }

// orig: (host) 0x35116c, after pminw v0,v0,t7: v0's low word the instance's draw distance (a float's bits)
void world_lod_shrub_inst(Ctx& c) {
    if (g_s == 1.0f || (parts() & 8u) == 0) return;
    float d;
    const uint32_t bits = static_cast<uint32_t>(c.gpr[2].lo);
    std::memcpy(&d, &bits, 4);
    if (!(d > 0.0f)) return;
    d = g_s == 0.0f ? kFarF : std::min(d * g_s, kFarF);
    uint32_t nb;
    std::memcpy(&nb, &d, 4);
    c.gpr[2].lo = (c.gpr[2].lo & 0xffffffff00000000ull) | nb;
}

// orig: (host) 0x361474, after lqc2 vf16,0x10(s0): the class's LOD distances
void world_lod_tie_class(Ctx&) {
    if (g_s == 1.0f || (parts() & 2u) == 0) return;
    VUState& s = rc::vu0_sync();
    for (int i = 0; i < 3; ++i) {
        float d;
        std::memcpy(&d, &s.vf[16].u[i], 4);
        if (!(d > 0.0f)) continue;
        // (the three kept apart as they were: the cull divides by their differences, the morph between two levels)
        d *= g_s == 0.0f ? kClassMax : std::min(g_s, kClassMax);
        std::memcpy(&s.vf[16].u[i], &d, 4);
    }
}

// orig: (host) 0x3614b0, after pminw v0,v0,s1: v0's low word the instance's draw distance
void world_lod_tie_inst(Ctx& c) {
    if (g_s == 1.0f || (parts() & 4u) == 0) return;
    const int64_t d = static_cast<int32_t>(c.gpr[2].lo);
    if (d <= 0) return;
    const int64_t v = g_s == 0.0f ? kFarTie : std::min<int64_t>(static_cast<int64_t>(static_cast<double>(d) * g_s), kFarTie);
    c.gpr[2].lo = (c.gpr[2].lo & 0xffffffff00000000ull) | static_cast<uint32_t>(v);
}

}  // namespace rac2::game
