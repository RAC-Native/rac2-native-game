#include <runtime/mrp/world_assets.h>

#include <formats/mrp_textures.h>
#include <formats/mrp_world.h>
#include <runtime/kernel/mods.h>
#include <runtime/mrp/texture_assets.h>
#include <runtime/mrp/tie_mrp.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace rac2::mrp {

namespace {

std::filesystem::path g_dir;
std::unordered_map<uint64_t, WorldAssetRef> g_index;  // a packet's content -> where it is (the first level's wins)
std::atomic<bool> g_ready{false};
std::mutex g_mu;  // (the loaded levels; the counts)
std::map<uint8_t, std::unique_ptr<formats::World>> g_loaded;
std::atomic<uint64_t> g_found{0}, g_missed{0}, g_differ{0};
std::map<uint16_t, formats::TextureFile> g_textures;  // (kind << 8 | level: the level's tie / shrub textures, those drawn)

std::filesystem::path level_file(int l) { return g_dir / ("level" + std::to_string(l)) / "world.mrpw"; }

void build() {
    size_t packets = 0, files = 0;
    std::error_code ec;
    for (int l = 0; l <= 30; ++l) {
        if (!std::filesystem::is_regular_file(level_file(l), ec)) continue;
        formats::World w;
        std::string error;
        if (!formats::read_world(level_file(l).string(), w, error)) continue;
        ++files;
        for (size_t c = 0; c < w.ties.size(); ++c)
            for (uint8_t lod = 0; lod < 3; ++lod)
                for (size_t k = 0; k < w.ties[c].lods[lod].size(); ++k) {
                    const WorldAssetRef r{static_cast<uint8_t>(l), 0, lod, static_cast<uint16_t>(c), static_cast<uint16_t>(k), w.ties[c].id};
                    g_index.emplace(formats::tie_packet_key(w.ties[c].lods[lod][k]), r);
                    ++packets;
                }
        for (size_t c = 0; c < w.shrubs.size(); ++c)
            for (size_t k = 0; k < w.shrubs[c].packets.size(); ++k) {
                const WorldAssetRef r{static_cast<uint8_t>(l), 1, 0, static_cast<uint16_t>(c), static_cast<uint16_t>(k), w.shrubs[c].id};
                g_index.emplace(formats::tie_packet_key(w.shrubs[c].packets[k]), r);
                ++packets;
            }
    }
    std::fprintf(stderr, "[mrp-world] the world's assets: %zu tie and shrub packets (%zu distinct) from %zu levels\n", packets, g_index.size(), files);
    g_ready.store(true, std::memory_order_release);
}

// a template's key as the exporter's (asset_check.cpp's template_key): its vertices, then its plan's strips
uint64_t key_of(const TieTemplate& t) {
    formats::TieClassPacket p;
    p.verts.reserve(t.verts.size());
    for (const TieVertex& v : t.verts) {
        formats::TieClassVertex x;
        std::memcpy(x.pos, v.pos, 16);
        std::memcpy(x.delta, v.delta, 16);
        std::memcpy(x.stq, v.stq, 16);
        x.morph = static_cast<uint8_t>(v.morph);
        p.verts.push_back(x);
    }
    for (const TieStrip& s : t.plan.strips) {
        formats::TieClassStrip st;
        st.vidx.assign(t.plan.vidx.begin() + s.first, t.plan.vidx.begin() + s.first + s.n);
        p.strips.push_back(std::move(st));
    }
    return formats::tie_packet_key(p);
}

}  // namespace

bool world_assets_start() {
    static std::once_flag once;
    static bool ok = false;
    std::call_once(once, [] {
        g_dir = assets_dir();
        if (g_dir.empty()) return;
        ok = true;
        std::thread(build).detach();
    });
    return ok;
}

bool world_asset_geometry(TieTemplate& t, WorldAssetRef& ref) {
    if (t.moby || !t.plan.ok || !world_assets_start()) return false;
    // (the index is built in a few seconds from the start; a template is interned once)
    for (int i = 0; i < 3000 && !g_ready.load(std::memory_order_acquire); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (!g_ready.load(std::memory_order_acquire)) return false;
    const auto it = g_index.find(key_of(t));
    if (it == g_index.end()) {
        if (++g_missed <= 8) std::fprintf(stderr, "[mrp-world] a template (%zu vertices, %zu strips) is none of the exported packets: its VU1 memory's\n",
                                          t.verts.size(), t.plan.strips.size());
        return false;
    }
    ref = it->second;
    std::lock_guard<std::mutex> lock(g_mu);
    auto& w = g_loaded[ref.level];
    if (w == nullptr) {
        if (g_loaded.size() > 3) {  // (the levels met last kept: the one played, the front end's)
            for (auto i = g_loaded.begin(); i != g_loaded.end(); ++i)
                if (i->first != ref.level) {
                    g_loaded.erase(i);
                    break;
                }
        }
        auto nw = std::make_unique<formats::World>();
        std::string error;
        if (!formats::read_world(level_file(ref.level).string(), *nw, error)) {
            g_loaded.erase(ref.level);
            ++g_missed;
            return false;
        }
        w = std::move(nw);
    }
    const formats::TieClassPacket& p = ref.kind == 0 ? w->ties[ref.cls].lods[ref.lod][ref.packet] : w->shrubs[ref.cls].packets[ref.packet];
    if (p.verts.size() != t.verts.size()) {
        ++g_missed;
        return false;
    }
    bool differ = false;
    for (size_t i = 0; i < p.verts.size(); ++i) {
        TieVertex& v = t.verts[i];
        const formats::TieClassVertex& a = p.verts[i];
        differ |= std::memcmp(v.pos, a.pos, 12) != 0 || std::memcmp(v.stq, a.stq, 12) != 0 || v.morph != a.morph ||
                  (a.morph != 0 && std::memcmp(v.delta, a.delta, 12) != 0);
        std::memcpy(v.pos, a.pos, 12);
        std::memcpy(v.delta, a.delta, 12);
        std::memcpy(v.stq, a.stq, 12);
        v.morph = a.morph;
    }
    // the groups' textures: a group's first strip's, through the class's remap (the class's local texture -> the level's)
    const std::array<uint8_t, 16>& remap = ref.kind == 0 ? w->ties[ref.cls].textures : w->shrubs[ref.cls].textures;
    t.group_tex.assign(t.plan.groups.size(), 0);
    for (size_t g = 0; g < t.plan.groups.size(); ++g) {
        const TieGroup& gr = t.plan.groups[g];
        if (gr.strip_n == 0 || gr.strip_first >= p.strips.size()) continue;
        uint32_t local = p.strips[gr.strip_first].texture;
        if (ref.kind == 1) {  // (a shrub's strip: the packet's texture prim it follows, whose TEX0 on the disc holds the class's local texture)
            const auto& t0 = w->shrubs[ref.cls].tex0;
            if (ref.packet >= t0.size() || local >= t0[ref.packet].size()) continue;
            local = static_cast<uint32_t>(t0[ref.packet][local] & 0x3fff);
        }
        if (local >= remap.size() || remap[local] == 0xff) continue;
        t.group_tex[g] = (static_cast<uint32_t>(ref.kind) << 24 | static_cast<uint32_t>(ref.level) << 16 | remap[local]) + 1;
    }
    if (differ && ++g_differ <= 8) std::fprintf(stderr, "[mrp-world] a template's exported vertices differ from its VU1 memory's (level %u class %u)\n", ref.level, ref.cls);
    const uint64_t n = ++g_found;
    if ((n & (n - 1)) == 0 && n >= 64)
        std::fprintf(stderr, "[mrp-world] %llu templates from the assets, %llu not found, %llu whose vertices differed\n", static_cast<unsigned long long>(n),
                     static_cast<unsigned long long>(g_missed.load()), static_cast<unsigned long long>(g_differ.load()));
    return true;
}

const formats::Texture* world_group_texture_find(const TieTemplate& t, uint32_t group, uint64_t& id);

const formats::Texture* world_group_texture(const TieTemplate& t, uint32_t group, uint64_t& id) {
    if (group >= t.group_tex.size() || t.group_tex[group] == 0) return nullptr;
    // (found once per template and group -- the textures are never freed --: the lock below each group drawn was 8 % of the drawing
    // thread on level 1, shared with the templates' geometry the VU1 stage asks for)
    if (t.group_tex_found.size() != t.group_tex.size()) t.group_tex_found.assign(t.group_tex.size(), {nullptr, UINT64_MAX});
    auto& found = t.group_tex_found[group];
    if (found.second != UINT64_MAX) {
        id = found.second;
        return static_cast<const formats::Texture*>(found.first);
    }
    const formats::Texture* tx = world_group_texture_find(t, group, id);
    found = {tx, tx != nullptr ? id : 0};
    return tx;
}

const formats::Texture* world_group_texture_find(const TieTemplate& t, uint32_t group, uint64_t& id) {
    const uint32_t k = t.group_tex[group] - 1;
    const uint16_t file = static_cast<uint16_t>(k >> 16);  // (kind << 8 | level)
    const uint32_t index = k & 0xffff;
    std::lock_guard<std::mutex> lock(g_mu);
    auto tex = g_textures.find(file);
    if (tex == g_textures.end()) {
        const std::string rel = "level" + std::to_string(file & 0xff) + ((file >> 8) == 0 ? "/textures_tie.mrpt" : "/textures_shrub.mrpt");
        tex = g_textures.try_emplace(file, mods_file("textures", "mrp/" + rel, (g_dir / rel).string())).first;  // (a mod's in its place, docs/mods.md)
    }
    std::string error;
    const formats::Texture* tx = tex->second.get(index, error);
    if (!error.empty()) std::fprintf(stderr, "[mrp-world] %s\n", error.c_str());
    if (tx == nullptr) return nullptr;
    id = 1ull << 40 | static_cast<uint64_t>(file) << 16 | index;  // (bit 40: apart from texture_assets.h's ids, file << 16 | index, in VkGs's keys)
    return tx;
}

void world_asset_counts(uint64_t& found, uint64_t& missed) {
    found = g_found.load();
    missed = g_missed.load();
}

}  // namespace rac2::mrp
