// Level of Detail (rac1-native's mrp_lod, Options > Graphics > Level of Detail), the mobys' part: the far-mesh distances scaled
// while the moby draw loop decides (moby_draw.cpp), the game's memory untouched. (The world's: world_lod.cpp.)
//
// rac1-native scales the distances in EE memory inside a journal and runs the pass a second time (a shadow run). RC2's
// widened view works on the real pass instead (docs/widescreen.md: the pass culls with the widened projection, and a moby
// drawn only because of it gets +0x31 back as the 4:3 pass leaves it); the level of detail does the same, without writing
// the distances: the loop's registers hold the scaled ones where it has just read them.
//
// The loop (L1 0x30db30), per moby of the list (s8):
//   - the draw distance: v0 = min(+0x32, s7's low word) (0x30df04), << 10, made a float (vf19.y), less the moby's depth and
//     radius term (vf1.y): negative, the moby is culled (0x30dfc0: its +0x31 cleared); the rest (vftoi0) is its fade;
//   - the far mesh: +0x62 (at, 0x30e198) << 10 against the depth (capped by s7's high half): past it, the far mesh; +0x63
//     (t7) non-zero, the class's levels by +0x63 << 10 (0x30eec8).
// The second list the loop walks (0x30ec18, its own depths) keeps the game's distances.
//
// What a moby drawn only because of the scaled distance changes in the game's state: +0x31 (the moby pass's "drawn",
// which its updates read: their effects, sounds, random numbers), put back as the culled path leaves it (cleared). Its
// lighting colours (+0x80 ..) are the drawing's (docs/widescreen.md, "What still differs").
#include "game/moby_draw.h"
#include "game/ports.h"

#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::game {

using rc::rd;
using rc::wr;

namespace {

std::atomic<int> g_lod{[] {
    const char* e = std::getenv("RAC2_LOD");  // (0..100; Options > Graphics sets it otherwise)
    return e != nullptr ? std::clamp(std::atoi(e), 0, 100) : 0;
}()};

// the room the packet buffer must still have for a moby to be drawn past the game's distance: a moby's chain is a few KB, the
// loop stops at its limit (its own mobys after it then not drawn)
constexpr uint32_t kRoom = 0x40000;
// the mobys a pass draws past the game's distance at most (the skinning records' ring is sized for the game's frame)
constexpr int kMaxExtra = 96;
// "no limit": the distances' largest (<< 10 they stay below 2^31)
constexpr int32_t kFar = 0x1ffff;

struct Loop {
    float s = 1.0f;       // this pass's scale (lod_scale; 0 no limit)
    uint32_t moby = 0;    // the moby whose distance was scaled (0x30df04), its own distance
    int32_t own = 0;
    uint32_t extra = 0;   // the moby the game would cull by its distance, drawn (0x30df78)
    int extras = 0;       // this pass's
} g_loop;

struct Stats {
    uint64_t passes = 0, scaled = 0, extra = 0, room = 0, capped = 0, far_scaled = 0;
} g_st;

int32_t scaled(int32_t d, float s) {
    if (s == 0.0f) return kFar;
    const double v = static_cast<double>(d) * static_cast<double>(s);
    return v > kFar ? kFar : static_cast<int32_t>(v);
}

void report() {
    static const bool on = std::getenv("RAC2_LOD_STATS") != nullptr;
    if (!on) return;
    static uint64_t next = 600;
    if (rc::kernel_vsyncs() < next) return;
    next = rc::kernel_vsyncs() + 600;
    std::fprintf(stderr, "[lod] vsync %llu, level of detail %d: %llu passes, %llu mobys' distances scaled, %llu drawn past the game's distance, %llu far-mesh distances scaled; not extended: %llu for the packets' room, %llu past %d a pass\n",
                 static_cast<unsigned long long>(rc::kernel_vsyncs()), g_lod.load(std::memory_order_relaxed), static_cast<unsigned long long>(g_st.passes),
                 static_cast<unsigned long long>(g_st.scaled), static_cast<unsigned long long>(g_st.extra), static_cast<unsigned long long>(g_st.far_scaled),
                 static_cast<unsigned long long>(g_st.room), static_cast<unsigned long long>(g_st.capped), kMaxExtra);
    g_st = {};
}

}  // namespace

void set_lod(int v) { g_lod.store(std::clamp(v, 0, 100), std::memory_order_relaxed); }
int lod() { return g_lod.load(std::memory_order_relaxed); }

float lod_scale(int v) {
    if (v <= 0) return 1.0f;
    if (v >= 100) return 0.0f;
    return std::pow(16.0f, static_cast<float>(v) / 100.0f);
}

// orig: (host) the loop's start
void moby_lod_begin() {
    g_loop = {};
    g_loop.s = lod_scale(g_lod.load(std::memory_order_relaxed));
    if (g_loop.s != 1.0f) ++g_st.passes;
    report();
}

// orig: (host) 0x30df04, after pminw v0,v0,s7: v0's low word the moby's draw distance
void moby_lod_dist(Ctx& c) {
    g_loop.moby = 0;
    g_loop.extra = 0;
    // (testing, RAC2_LOD_MOBY_DIST=1: the draw distance too -- the game's state then differs: on level 1, two more calls of rand at
    // vsync 4,007 from the level's own code, with no moby drawn past the game's distance; the fade, vf3.y, is the distance less the
    // depth. rac1-native's shadow run, the pass again in a journal, would keep it: not done)
    static const bool dist_on = [] {
        const char* e = std::getenv("RAC2_LOD_MOBY_DIST");
        return e != nullptr && std::atoi(e) != 0;
    }();
    if (g_loop.s == 1.0f || !dist_on) return;
    const uint32_t m = c.r32(30);
    const int32_t own = static_cast<int32_t>(c.gpr[2].lo);
    // (a moby whose class is not loaded, +0x24 0, keeps the game's distance: drawn, the loop would walk a null class's packets, as
    // rac1-native found; a distance of 0 or less, never drawn)
    if (own <= 0 || rd<uint32_t>(m + 0x24) == 0) return;
    const uint32_t cur = c.r32(29), limit = static_cast<uint32_t>(c.gpr[29].hi);  // (sp: the cursor, its high half the limit)
    if (limit < cur || limit - cur < kRoom) {
        ++g_st.room;
        return;
    }
    if (g_loop.extras >= kMaxExtra) {
        ++g_st.capped;
        return;
    }
    const int32_t d = scaled(own, g_loop.s);
    c.gpr[2].lo = (c.gpr[2].lo & 0xffffffff00000000ull) | static_cast<uint32_t>(d);
    g_loop.moby = m;
    g_loop.own = own;
    ++g_st.scaled;
}

// orig: (host) 0x30df78, after vsub.xy vf3,vf19,vf1: the game's own test, its distance less vf1.y, as the VU subtracts
void moby_lod_test(Ctx& c) {
    if (g_loop.moby == 0 || g_loop.moby != c.r32(30)) return;
    const VUState& s = rc::vu0_sync();
    using namespace vun;
    if ((s.vf[3].u[1] & 0x80000000u) != 0) return;  // (culled at the scaled distance too)
    FlagRegs f;
    const uint32_t own = u_of(static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>(g_loop.own) << 10)) * 1.0f);  // (vitof0, 0x30df20)
    const uint32_t r = macw(f, 1, cop(own) - cop(s.vf[1].u[1]));
    if ((r & 0x80000000u) != 0) g_loop.extra = g_loop.moby;
}

// orig: (host) the drawn path's join (after the side test's rc::moby_side_out): a moby drawn only past the game's distance,
// +0x31 as the game's culled path leaves it
void moby_lod_out(Ctx& c) {
    const uint32_t m = c.r32(30);
    if (g_loop.extra != 0 && g_loop.extra == m) {
        wr<uint8_t>(m + 0x31u, 0);
        ++g_loop.extras;
        ++g_st.extra;
    }
    g_loop.extra = 0;
}

// orig: (host) the culled path, the list's end: nothing pending
void moby_lod_reset() {
    g_loop.moby = 0;
    g_loop.extra = 0;
}

// orig: (host) 0x30e198, after lbu at,0x62(s8): at the far mesh's distance, t7 the class levels' (+0x63, 0: none)
void moby_lod_far(Ctx& c) {
    if (g_loop.s == 1.0f || (lod_parts() & 1u) == 0) return;
    // (the nearer meshes are larger packets, and other textures to upload: past the room, the game's distances -- the loop
    // stops 64 KB before the buffer's end, what the frame's texture uploads after it have; at Maximum on level 17 the mobys
    // filled it and the uploads' chain ran past the buffer's end, the GIF data then garbage -- a freeze, then length_error)
    const uint32_t cur = c.r32(29), limit = static_cast<uint32_t>(c.gpr[29].hi);  // (sp: the cursor, its high half the limit)
    if (limit < cur || limit - cur < kRoom) {
        ++g_st.room;
        return;
    }
    const int32_t at = static_cast<int32_t>(c.gpr[1].lo), t7 = static_cast<int32_t>(c.gpr[15].lo);
    // (0: the far mesh at any distance, kept)
    if (at > 0) c.gpr[1].lo = static_cast<uint64_t>(static_cast<int64_t>(scaled(at, g_loop.s)));
    if (t7 > 0) c.gpr[15].lo = static_cast<uint64_t>(static_cast<int64_t>(scaled(t7, g_loop.s)));
    ++g_st.far_scaled;
}

}  // namespace rac2::game
