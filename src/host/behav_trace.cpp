// See behav_trace.h. The addresses: docs/verify.md, "What a frame holds" (src/_devtools/README.md's, the images' table's).
#include "host/behav_trace.h"

#include "game/image_table.h"

#include <runtime/iop/snd989_iop.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/recomp/rc_runtime.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace rac2::host {

namespace {

constexpr char kMagic[4] = {'R', '2', 'B', 'T'};
constexpr uint32_t kVersion = 1;

// (core: the same in every level) docs/verify.md
constexpr uint32_t kCurrentLevel = 0x001a79f0u, kBolts = 0x001a79f8u;
constexpr uint32_t kImpurePtr = 0x00133e74u, kReentRandNext = 0x58u;  // (newlib's rand: src/game/lib/libc.cpp)
constexpr uint32_t kHero = 0x00189e20u;  // (the player block: +0x80 position, +0x90 angles, +0xf0 velocity, +0x2290 his moby,
                                         // +0x24b4 the item in hand, +0x24cc the nanotech)
constexpr uint32_t kAmmo = 0x00139688u;  // (a word by the item's number)
constexpr uint32_t kItems = 0x38u;

// (per level: src/_devtools/rc2_addresses.inc) the projection's view (+0xb0 / +0xb4 its tangents), the mobys' first / last words
struct LevelAddr {
    uint32_t view, next;
    int32_t exit_gp;
    uint32_t mobys;
};
constexpr LevelAddr kLevelAddr[27] = {
#include "_devtools/rc2_addresses.inc"
};

struct SoundEvent {
    uint32_t id = 0;
    int32_t reply = 0;
    uint32_t a[6] = {};
};

struct MobySnap {
    int16_t cls = 0, uid = -1;
    uint16_t slot = 0, flags = 0;
    int8_t state = 0, group = 0;
    uint8_t anim[4] = {};
    float pos[3] = {}, rot[3] = {};
    float scale = 0, anim_pos = 0;
};

std::FILE* g_file = nullptr;
std::vector<SoundEvent> g_sounds;
std::vector<MobySnap> g_mobys;
std::vector<uint8_t> g_out;

template <typename T>
T rd(uint32_t a) {
    return ee_read<T>(a);
}
bool in_ram(uint32_t a, uint32_t n) { return a >= 0x00100000u && a < 0x02000000u && n <= 0x02000000u - a; }

template <typename T>
void put(T v) {
    uint8_t b[sizeof(T)];
    std::memcpy(b, &v, sizeof(T));  // (little-endian hosts: the file is little-endian)
    g_out.insert(g_out.end(), b, b + sizeof(T));
}
void put_f3(uint32_t a) {
    for (uint32_t k = 0; k < 3; ++k) put(rd<uint32_t>(a + 4 * k));  // (a float's bits)
}

// (snd989_iop's command server: a command that starts, stops or pauses a sound or a stream; the game's IOP, not the mirror)
void on_sound(uint32_t id, const uint32_t* a, int32_t reply) {
    SoundEvent e;
    e.id = id;
    e.reply = reply;
    std::memcpy(e.a, a, sizeof e.a);
    g_sounds.push_back(e);
}

// the level's index of the overlay loaded now: 0 .. 26, -1 the front end, -2 none
int32_t overlay_index() {
    const char* n = rc::overlay_name();
    if (n == nullptr) return -2;
    if (std::strncmp(n, "level", 5) == 0) return std::atoi(n + 5);
    return -1;
}

}  // namespace

void behav_trace_init() {
    if (g_file != nullptr) return;
    const char* path = std::getenv("RAC2_BEHAV_TRACE");
    if (path == nullptr || *path == 0) return;
    g_file = std::fopen(path, "wb");
    if (g_file == nullptr) {
        std::fprintf(stderr, "[behav-trace] %s: cannot write it\n", path);
        return;
    }
    g_out.clear();
    g_out.insert(g_out.end(), kMagic, kMagic + 4);
    put<uint32_t>(kVersion);
    put<uint32_t>(0);  // (flags)
    put<uint32_t>(0);  // (reserved)
    std::fwrite(g_out.data(), 1, g_out.size(), g_file);
    snd989_set_trace_hook(on_sound);
    std::fprintf(stderr, "[behav-trace] R2BT v%u into %s\n", kVersion, path);
}

void behav_trace_shutdown() {
    snd989_set_trace_hook(nullptr);
    if (g_file != nullptr) {
        std::fclose(g_file);
        g_file = nullptr;
    }
}

bool behav_trace_active() { return g_file != nullptr; }

void behav_trace_frame(uint64_t vsync) {
    if (g_file == nullptr) return;
    const int32_t ovl = overlay_index();
    const game::ImageTable* t = game::image_table();
    const LevelAddr* la = ovl >= 0 && ovl < 27 ? &kLevelAddr[ovl] : nullptr;

    // the live mobys (rac1's layout: 0x100 bytes from the first to the last, state +0x20 -1 ends them, below 0 not live)
    g_mobys.clear();
    if (la != nullptr) {
        const uint32_t first = rd<uint32_t>(la->mobys), last = rd<uint32_t>(la->mobys + 4);
        if (in_ram(first, 0x100) && in_ram(last, 0x100) && last >= first && (last - first) / 0x100u < 8192) {
            uint16_t slot = 0;
            for (uint32_t m = first; m <= last; m += 0x100, ++slot) {
                const int8_t st = rd<int8_t>(m + 0x20);
                if (st == -1) break;
                if (st < 0) continue;
                MobySnap s;
                s.cls = rd<int16_t>(m + 0xaa);
                s.uid = rd<int16_t>(m + 0xb2);
                s.slot = slot;
                s.flags = rd<uint16_t>(m + 0x34);
                s.state = st;
                s.group = rd<int8_t>(m + 0x21);
                for (uint32_t k = 0; k < 4; ++k) s.anim[k] = rd<uint8_t>(m + 0x40 + k);  // (the frames, the animations)
                for (uint32_t k = 0; k < 3; ++k) {
                    uint32_t u = rd<uint32_t>(m + 0x10 + 4 * k);
                    std::memcpy(&s.pos[k], &u, 4);
                    u = rd<uint32_t>(m + 0xf0 + 4 * k);
                    std::memcpy(&s.rot[k], &u, 4);
                }
                uint32_t u = rd<uint32_t>(m + 0x2c);
                std::memcpy(&s.scale, &u, 4);
                u = rd<uint32_t>(m + 0x44);
                std::memcpy(&s.anim_pos, &u, 4);
                g_mobys.push_back(s);
            }
            std::sort(g_mobys.begin(), g_mobys.end(), [](const MobySnap& a, const MobySnap& b) {
                const bool ad = a.uid < 0, bd = b.uid < 0;  // (those with a uid first, by it; the spawned ones by slot)
                if (ad != bd) return !ad;
                if (!ad && a.uid != b.uid) return a.uid < b.uid;
                if (a.slot != b.slot) return a.slot < b.slot;
                return a.cls < b.cls;
            });
        }
    }

    g_out.clear();
    // the frame's header
    put<uint64_t>(vsync);
    put<uint32_t>(t != nullptr ? rd<uint32_t>(t->g.frame_counter) : 0);
    put<int32_t>(rd<int32_t>(kCurrentLevel));
    put<int32_t>(ovl);
    put<int32_t>(t != nullptr ? rd<int32_t>(t->g.game_mode) : -1);
    const uint32_t reent = rd<uint32_t>(kImpurePtr);
    put<uint32_t>(in_ram(reent, 0x60) ? rd<uint32_t>(reent + kReentRandNext) : 0);
    put<int32_t>(rd<int32_t>(kBolts));
    // the hero
    put_f3(kHero + 0x80);
    put_f3(kHero + 0x90);
    put_f3(kHero + 0xf0);
    put<uint32_t>(rd<uint32_t>(kHero + 0x24cc));
    const uint32_t item = rd<uint32_t>(kHero + 0x24b4);
    put<uint32_t>(item);
    put<uint32_t>(item < kItems ? rd<uint32_t>(kAmmo + item * 4) : 0);
    const uint32_t hm = rd<uint32_t>(kHero + 0x2290);
    const bool hero_moby = la != nullptr && in_ram(hm, 0x100);
    put<int8_t>(hero_moby ? rd<int8_t>(hm + 0x20) : -1);
    for (uint32_t k = 0; k < 4; ++k) put<uint8_t>(hero_moby ? rd<uint8_t>(hm + 0x40 + k) : 0);
    put<uint8_t>(0);
    put<uint16_t>(0);
    put<uint32_t>(hero_moby ? rd<uint32_t>(hm + 0x44) : 0);
    // the camera: its position, the world-to-view rows (three, xyz), the view's tangents
    const uint32_t cam = t != nullptr ? t->g.camera : 0;
    if (cam != 0) {
        put_f3(cam + 0x140);
        for (uint32_t r = 0; r < 3; ++r) put_f3(cam + 0x10 * r);
    } else {
        for (int k = 0; k < 12; ++k) put<uint32_t>(0);
    }
    put<uint32_t>(la != nullptr ? rd<uint32_t>(la->view + 0xb0) : 0);
    put<uint32_t>(la != nullptr ? rd<uint32_t>(la->view + 0xb4) : 0);
    put<uint32_t>(static_cast<uint32_t>(g_mobys.size()));
    put<uint32_t>(static_cast<uint32_t>(g_sounds.size()));
    // the mobys (48 bytes each)
    for (const MobySnap& s : g_mobys) {
        put(s.cls), put(s.uid), put(s.slot), put(s.flags), put(s.state), put(s.group);
        for (const uint8_t a : s.anim) put(a);
        put<uint16_t>(0);
        for (const float f : s.pos) put(f);
        for (const float f : s.rot) put(f);
        put(s.scale), put(s.anim_pos);
    }
    // the sound commands (32 bytes each)
    for (const SoundEvent& e : g_sounds) {
        put(e.id), put(e.reply);
        for (const uint32_t a : e.a) put(a);
    }
    std::fwrite(g_out.data(), 1, g_out.size(), g_file);
    g_sounds.clear();
}

}  // namespace rac2::host
