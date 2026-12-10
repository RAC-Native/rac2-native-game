// The frame's moby scene (moby_draw.h): the draw observer's records, per frame.
#include "game/ovl/moby_draw.h"
#include "game/ovl/moby_native.h"

#include <runtime/mrp/moby_native.h>
#include <runtime/recomp/rc_port_check.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::game {

namespace {

std::vector<MobySceneEntry> g_scene, g_building;
size_t g_next_pose = 0;  // (the skinning walks the ring in the draw loop's order: the entry expected next)
bool g_stats = false;
bool g_installed = false;  // (the scene's observers installed: moby_native_init then puts its own in front, calling them)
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

// the entry of the record at `rec` in the frame being built, or null
MobySceneEntry* entry_of(uint32_t rec) {
    if (g_next_pose < g_building.size() && g_building[g_next_pose].draw.ring == rec) return &g_building[g_next_pose];
    for (size_t i = g_building.size(); i-- > 0;)
        if (g_building[i].draw.ring == rec) {
            g_next_pose = i;
            return &g_building[i];
        }
    return nullptr;
}

void on_pose(uint32_t rec) {
    MobySceneEntry* e = entry_of(rec);
    if (e == nullptr) return;
    ++g_next_pose;
    const int16_t n = rc::rd<int16_t>(rec + 0x10);
    const uint32_t count = n <= 0 ? 1u : std::min<uint32_t>(static_cast<uint32_t>(n), 0x4000u / 0x40u);  // (none: one identity matrix; at most the scratchpad's)
    e->joints.resize(size_t{count} * 16);
    for (uint32_t i = 0; i < count * 16; ++i) {
        const uint32_t u = rc::rd<uint32_t>(0x70000000u + 4 * i);
        std::memcpy(&e->joints[i], &u, 4);
    }
}

}  // namespace

uint32_t MobySkip::next(uint32_t rec) {
    // (the entry the pose observer just found: the draw loop's record is `qwords` quadwords and the next follows it)
    for (size_t i = g_next_pose; i-- > 0 && i + 2 >= g_next_pose;)
        if (g_building[i].draw.ring == rec) {
            // (a record the MRP cannot draw without its skinning is skinned, and so is the one before a record it cannot draw: such
            // a record reads VU0 matrices or vertices the one before wrote -- level 4's crates' pieces)
            const uint32_t next = rec + g_building[i].draw.qwords * 16;
            if (!moby_native_record_drawable(rec) || (rc::rd<uint16_t>(next) != 0 && !moby_native_record_drawable(next))) {
                ++kept_drawable;
                return 0;
            }
            if (!verify) moby_native_skipped(rec);
            return next;
        }
    ++unknown;
    return 0;
}

void MobySkip::checked(uint32_t predicted, uint32_t actual) {
    if (predicted == actual) ++ok;
    else if (bad++ < 5) std::fprintf(stderr, "[moby-skip] the next record: predicted %08x, the skinning's %08x\n", predicted, actual);
}

void moby_scene_init() {
    const char* v = std::getenv("RAC2_MOBY_SCENE");
    const char* skip = std::getenv("RAC2_MOBY_SKIP");
    // (the default: the skinning skipped when the MRP draws the mobys natively, RAC2_MOBY_SKIP=0 keeps it; the texture slots stay,
    // the native chunks' textures are the class packets' TEX0; not with RAC2_MRP_MOBYS_CLIP=0, whose generated 0x00a reads the
    // skinned vertices: with the skinning skipped it clipped stale ones, the picture full of huge polygons)
    const char* clip = std::getenv("RAC2_MRP_MOBYS_CLIP");
    const bool clip_off = clip != nullptr && std::atoi(clip) == 0;
    // (nor when the port checker checks a port that skinning runs inside: the skip leaves the chains' vertices unwritten, which the
    // generated function writes -- the GS-only output, proved apart -- and the calls compared differed there: docs/image-table.md)
    bool checked = false;
    for (const char* f : {"moby_skin_all", "moby_joints", "moby_pass", "moby_pass_end", "render_frame"}) checked = checked || rc::port_check_wanted(f);
    if (checked && (skip == nullptr || *skip == 0) && mrp::moby_native_on())
        std::fprintf(stderr, "[moby-skip] the skinning kept: the port checker compares the skinning's output (RAC2_MOBY_SKIP=1 skips it anyway)\n");
    const bool by_default = (skip == nullptr || *skip == 0) && mrp::moby_native_on() && !clip_off && !checked;
    if (by_default) skip = "1";
    if (skip != nullptr && *skip != 0 && std::strcmp(skip, "0") != 0) {
        const char* parts = std::getenv("RAC2_MOBY_SKIP_PARTS");
        const unsigned p = parts != nullptr ? static_cast<unsigned>(std::strtoul(parts, nullptr, 16)) : by_default ? 1u : 3u;
        // (the skinning's part only when the GS path does not draw the moby chains -- the MRP drawing the mobys,
        // RAC2_MRP_MOBYS=native --: the replica's VU1 moby program otherwise reads vertices never written, and its
        // primitives grew the process past 40 GB)
        const bool mobys_native = mrp::moby_native_on();
        g_moby_skip.skinning = (p & 1) != 0 && mobys_native;
        if ((p & 1) != 0 && !mobys_native)
            std::fprintf(stderr, "[moby-skip] the skinning kept: the moby chains are the replica's (RAC2_MRP_MOBYS=native skips it)\n");
        g_moby_skip.slots = (p & 2) != 0;
        g_moby_skip.verify = std::strcmp(skip, "verify") == 0;
        std::fprintf(stderr, "[moby-skip] the skinning %s, the texture slots %s%s\n", g_moby_skip.skinning ? "skipped" : "kept",
                     g_moby_skip.slots && !g_moby_skip.verify ? "skipped" : "kept", g_moby_skip.verify ? " (verify: the skinning runs, its next record checked)" : "");
        if (g_moby_skip.verify) g_moby_skip.slots = false;
        std::atexit([] {
            std::fprintf(stderr, "[moby-skip] records skipped %llu (%llu with a shadow mesh), skinned %llu (the MRP cannot draw it or the next) and %llu (its shadow mesh "
                                 "not the reference's); next records: %llu right, %llu wrong, %llu unknown (the skinning ran)\n",
                         static_cast<unsigned long long>(g_moby_skip.skipped), static_cast<unsigned long long>(g_moby_skip.shadows),
                         static_cast<unsigned long long>(g_moby_skip.kept_drawable), static_cast<unsigned long long>(g_moby_skip.kept_shadow),
                         static_cast<unsigned long long>(g_moby_skip.ok),
                         static_cast<unsigned long long>(g_moby_skip.bad), static_cast<unsigned long long>(g_moby_skip.unknown));
        });
    } else if (v == nullptr || *v == 0) {
        return;
    }
    g_stats = v != nullptr && std::strcmp(v, "stats") == 0;
    g_moby_draw_observer = on_draw;
    g_moby_pose_observer = on_pose;
    g_installed = true;
}

void moby_scene_begin_frame() {
    moby_native_begin_frame();
    // (0.1: solid 60; RAC2_MOBY_SCENE_FRAME, 1 by default) a frame begun whenever the scene's observers are installed. The test was the
    // draw observer itself, which moby_native_init replaces with its own (calling the scene's): with the MRP's native mobys no frame
    // began, the scene kept every moby drawn since the level's start (about 70 a vsync on level 13: 65,536 entries by vsync 5,224) and
    // each doubling of it copied 6 .. 12 MB on the game's thread (level 13's 25 .. 30 ms frames at 4,349 and 5,224). 0: as before
    static const bool by_install = [] {
        const char* e = std::getenv("RAC2_MOBY_SCENE_FRAME");
        return e == nullptr || std::atoi(e) != 0;
    }();
    if (by_install ? !g_installed : g_moby_draw_observer != on_draw) return;
    g_scene.swap(g_building);
    g_building.clear();
    g_next_pose = 0;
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
