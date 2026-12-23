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
#include "game/ovl/moby_draw.h"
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
#include <unordered_map>

namespace rac2::game {

using rc::rd;
using rc::wr;

namespace {

std::atomic<int> g_lod{[] {
    const char* e = std::getenv("RAC2_LOD");  // (0..100; Options > Graphics sets it otherwise)
    return e != nullptr ? std::clamp(std::atoi(e), 0, 100) : 0;
}()};

// the room the packet buffer must still have for a moby to be drawn past the game's distance: a moby's chain is a few KB, the
// loop stops at its limit (its own mobys after it then not drawn) -- but only before a moby: one moby's chain can be tens of KB
// (level 17: 62 KB past the limit), and the 64 KB the game keeps after the limit is the texture uploads'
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
    uint64_t passes = 0, scaled = 0, extra = 0, room = 0, capped = 0, far_scaled = 0, stopped = 0;
    uint32_t game_max = 0, lod_max = 0, big_max = 0, left_min = 0xffffffffu;  // (the room budget's: bytes)
} g_st;

// The room budget (RAC2_LOD_ROOM, on by default; 0: kRoom alone, as before). kRoom alone let the scaled mobys take the room
// the mobys after them still need: once less than kRoom is left, those are drawn at the game's distances, but on level 17 at
// Maximum they then needed more than that (778 KB in one pass; one moby's chain up to 62 KB), ran the loop 62 KB past its
// limit and the texture uploads past the buffer's end (docs/mrp-performance.md, "Level 17's stall at vsync 4,662"). A fixed
// room on the cursor cannot know what the rest of the pass needs; the budget takes it from the previous pass. Each moby's
// bytes at the game's distances are kept (by its address) when it is drawn at them; a scaled one counts what it was last seen
// at them, its scaled bytes while never seen (more: the nearer mesh). A moby is scaled only while the room left keeps, besides
// kRoom, what the previous pass's mobys needed at the game's distances after the same point (the previous pass's sum less this
// pass's so far): the pass's mobys and their order change little from one frame to the next, kRoom the margin for what does
// -- and the estimate does not depend on what was scaled, so the decisions do not swing from one frame to the next. A pass
// that still ended within kRoom / 4 of its limit scales nothing for the next kCool vsyncs; a pass after a gap (a load, the
// first) scales nothing. (A moby scaled by RAC2_LOD_MOBY_DIST alone, testing, counts as at the game's distances.)
bool room_budget() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_LOD_ROOM");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
constexpr uint64_t kCool = 60;
// The backstop (with the budget): from a pass's first scaled moby on, the loop's own limit (sp's high half) lowered by
// kBackstop, so that the game's check before each moby stops the pass with room for one more moby's chain (62 KB at most
// seen), the shadows' pass after the loop and the texture uploads (the 64 KB the game keeps past the limit). The budget's
// estimate comes from the previous pass: a cut to a heavier view (level 17, vsync 4,483: 940 KB of scaled mobys after a light
// pass) can still take the room the rest needs; the mobys after the lowered limit are then not drawn that frame (as the game
// does at its own limit) instead of the buffer overrun.
constexpr uint32_t kBackstop = 0x20000;
// (a gap this long between passes: a load, a cut -- what was kept forgotten, the next pass scales nothing)
constexpr uint64_t kGap = 30;

// the bytes the pass's mobys put in the packet buffer, each moby's counted from its far-mesh hook (moby_lod_far: a moby
// drawn) to the next one's, the last one's to the loop's end (with the shadows' pass)
struct Use {
    bool main = false;         // the moby pass's own loop (a3 1), not a level's list (moby_draw_list)
    uint32_t last = 0;         // the cursor at the last moby's hook
    uint32_t last_moby = 0;    // that moby
    bool last_scaled = false;  // its distances scaled
    uint32_t game = 0, lod = 0, big = 0;  // bytes: mobys at the game's distances, mobys scaled; the largest moby
    uint32_t est = 0;          // bytes the pass's mobys so far would have needed at the game's distances
    uint32_t limit = 0;        // the loop's own limit (sp's high half at the start)
    bool lowered = false;      // the backstop's limit set
} g_use;
uint32_t g_tail = 0;           // the previous main pass's `est` at its end (0xffffffff: unknown)
uint64_t g_last_pass = 0, g_cool_until = 0;
uint32_t g_pass_start = 0, g_pass_scaled = 0;  // (the last main pass's cursor at its start, its scaled bytes: the near-end line's)
std::unordered_map<uint32_t, uint32_t> g_game_bytes;  // a moby's bytes when last drawn at the game's distances

void use_moby(uint32_t cur, uint32_t moby) {
    if (g_use.last != 0 && cur >= g_use.last) {
        const uint32_t n = cur - g_use.last;
        uint32_t e = n;
        if (g_use.main && g_use.last_moby != 0) {
            if (!g_use.last_scaled) {
                g_game_bytes[g_use.last_moby] = n;
            } else if (const auto it = g_game_bytes.find(g_use.last_moby); it != g_game_bytes.end()) {
                e = it->second;
            }
        }
        (g_use.last_scaled ? g_use.lod : g_use.game) += n;
        g_use.est += e;
        g_use.big = std::max(g_use.big, n);
    }
    g_use.last = cur;
    g_use.last_moby = moby;
    g_use.last_scaled = false;
}

// whether a moby may be drawn past the game's distances: the room left past its cursor
bool room_ok(uint32_t cur, uint32_t limit) {
    if (g_use.lowered) limit = g_use.limit;  // (the backstop's lowering not counted twice)
    if (limit < cur || limit - cur < kRoom) return false;
    if (!room_budget()) return true;
    if (!g_use.main || g_tail == 0xffffffffu || rc::kernel_vsyncs() < g_cool_until) return false;
    const uint32_t rest = g_tail > g_use.est ? g_tail - g_use.est : 0;
    return limit - cur - kRoom >= rest;
}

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
    std::fprintf(stderr, "[lod] vsync %llu, level of detail %d: %llu passes, %llu mobys' distances scaled, %llu drawn past the game's distance, %llu far-mesh distances scaled; not extended: %llu for the packets' room, %llu past %d a pass; a pass's bytes at most: %u at the game's distances, %u scaled, %u one moby; the least left before the limit %u; passes stopped by the backstop %llu\n",
                 static_cast<unsigned long long>(rc::kernel_vsyncs()), g_lod.load(std::memory_order_relaxed), static_cast<unsigned long long>(g_st.passes),
                 static_cast<unsigned long long>(g_st.scaled), static_cast<unsigned long long>(g_st.extra), static_cast<unsigned long long>(g_st.far_scaled),
                 static_cast<unsigned long long>(g_st.room), static_cast<unsigned long long>(g_st.capped), kMaxExtra, g_st.game_max, g_st.lod_max,
                 g_st.big_max, g_st.left_min, static_cast<unsigned long long>(g_st.stopped));
    g_st = {};
}

}  // namespace

void moby_lod_last_pass(uint32_t& start, uint32_t& scaled_bytes) {
    start = g_pass_start;
    scaled_bytes = g_pass_scaled;
}

void set_lod(int v) { g_lod.store(std::clamp(v, 0, 100), std::memory_order_relaxed); }
int lod() { return g_lod.load(std::memory_order_relaxed); }

float lod_scale(int v) {
    if (v <= 0) return 1.0f;
    if (v >= 100) return 0.0f;
    return std::pow(16.0f, static_cast<float>(v) / 100.0f);
}

// orig: (host) the loop's start: a3 1 the moby pass's own loop; the packet cursor and the loop's limit
void moby_lod_begin(uint32_t a3, uint32_t cur, uint32_t limit) {
    g_loop = {};
    g_loop.s = lod_scale(g_lod.load(std::memory_order_relaxed));
    if (g_loop.s != 1.0f) ++g_st.passes;
    g_use = {};
    g_use.main = a3 == 1;
    g_use.last = cur;
    g_use.limit = limit;
    if (g_use.main) g_pass_start = cur;
    if (g_use.main) {
        const uint64_t v = rc::kernel_vsyncs();
        if (g_last_pass == 0 || v - g_last_pass > kGap) {
            g_tail = 0xffffffffu;
            g_game_bytes.clear();
        }
        g_last_pass = v;
    }
    report();
}

// orig: (host) the loop's end (0x30eb38): the packet cursor
void moby_lod_end(uint32_t cur) {
    // (what follows the last moby, the shadows' pass among it, with its bytes)
    use_moby(cur, 0);
    if (!g_use.main) return;
    g_tail = g_use.est;
    g_pass_scaled = g_use.lod;
    g_st.game_max = std::max(g_st.game_max, g_use.game);
    g_st.lod_max = std::max(g_st.lod_max, g_use.lod);
    g_st.big_max = std::max(g_st.big_max, g_use.big);
    const uint32_t left = g_use.limit > cur ? g_use.limit - cur : 0;
    if (g_use.lowered && cur > g_use.limit - kBackstop) ++g_st.stopped;
    g_st.left_min = std::min(g_st.left_min, left);
    // (scaled mobys, and the pass ended within kRoom / 4 of its limit: none scaled for a while)
    if (g_use.lod != 0 && left < kRoom / 4 && room_budget()) g_cool_until = rc::kernel_vsyncs() + kCool;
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
    if (!room_ok(cur, limit)) {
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
    const uint32_t cur = c.r32(29), limit = static_cast<uint32_t>(c.gpr[29].hi);  // (sp: the cursor, its high half the limit)
    use_moby(cur, c.r32(30));
    if (g_loop.s == 1.0f || (lod_parts() & 1u) == 0) return;
    // (the nearer meshes are larger packets, and other textures to upload: past the room, the game's distances -- the loop
    // stops 64 KB before the buffer's end, what the frame's texture uploads after it have; at Maximum on level 17 the mobys
    // filled it and the uploads' chain ran past the buffer's end, the GIF data then garbage -- a freeze, then length_error)
    if (!room_ok(cur, limit)) {
        ++g_st.room;
        return;
    }
    const int32_t at = static_cast<int32_t>(c.gpr[1].lo), t7 = static_cast<int32_t>(c.gpr[15].lo);
    // (0: the far mesh at any distance, kept)
    if (at > 0) c.gpr[1].lo = static_cast<uint64_t>(static_cast<int64_t>(scaled(at, g_loop.s)));
    if (t7 > 0) c.gpr[15].lo = static_cast<uint64_t>(static_cast<int64_t>(scaled(t7, g_loop.s)));
    if (at > 0 || t7 > 0) {
        g_use.last_scaled = true;
        if (room_budget() && g_use.main && !g_use.lowered && g_use.limit > kBackstop) {
            c.gpr[29].hi = (c.gpr[29].hi & 0xffffffff00000000ull) | (g_use.limit - kBackstop);
            g_use.lowered = true;
        }
    }
    ++g_st.far_scaled;
}

}  // namespace rac2::game
