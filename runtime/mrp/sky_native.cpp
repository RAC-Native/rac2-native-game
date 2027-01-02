// See sky_native.h.
#include <runtime/mrp/sky_native.h>

#include <formats/sky.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_page_filter.h>
#include <runtime/mrp/mark_cache.h>
#include <runtime/mrp/texture_assets.h>

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>

namespace rac2::mrp {

struct SkyAsset {
    int level = -1;
    formats::Sky sky;
    std::vector<std::shared_ptr<const gs::TexImage>> tex;  // (the textures, the palette applied: RGBA, the GS's alpha)
};

namespace {

uint64_t bits(uint64_t v, int lo, int n) { return (v >> lo) & ((1ull << n) - 1); }

// (no lock: every caller is on the game's thread -- render_frame's notes, the DMA's sink asking for each VIF1 transfer, gpu_vsync;
// three locks a transfer were about 6 % of that thread)
struct Note {
    uint32_t first, end;
    uint64_t serial, vsync;
    uint64_t tag0, tag1;
    bool sent = false;
    std::shared_ptr<const SkyFrame> f;
};
std::vector<Note> g_notes;
uint64_t g_serial = 0, g_vsync = 0;
uint64_t g_gen = 0;    // (mark_cache.h: moved at each note, sent mark and vsync)
MarkCache g_cache;     // (the addresses no note covers on the pages they touch)
EePageFilter g_pages;  // (the pages g_notes touch: the sink's transfers outside them answered at once)
void pages() {
    g_pages.clear();
    for (const Note& n : g_notes) g_pages.add(n.first, n.end);
}

// the scan: the newest note covering `addr` not sent, still in its vsyncs, its first quadword unchanged; `lo` / `hi` the range around
// `addr` that no note's bounds cross
const Note* sky_scan(uint32_t addr, uint32_t& lo, uint32_t& hi, bool& covered) {
    lo = 0, hi = 0x04000000u;  // (the 64 MB: the EE's 32 and the host's lists above them)
    covered = false;
    const Note* found = nullptr;
    for (auto it = g_notes.rbegin(); it != g_notes.rend(); ++it) {
        mark_bounds(addr, it->first, it->end, lo, hi);
        if (addr < it->first || addr >= it->end) continue;
        covered = true;
        if (found == nullptr && !it->sent && it->vsync + 4 >= g_vsync && ee_read<uint64_t>(it->first) == it->tag0 &&
            ee_read<uint64_t>(it->first + 8) == it->tag1)
            found = &*it;
    }
    return found;
}

// the level's sky.mrps, checked against the sky in memory at `sky` (its shells' clusters: the vertex and triangle counts and the
// vertices' bytes): null when it is not that sky
std::shared_ptr<const SkyAsset> load(int level, uint32_t sky) {
    // (the game's thread only) by level and place: the asset, null when it is not that sky (kept: the check is made once). The assets
    // of the last two skies held -- the level's, the one before --, an older one's let go and read again if its level comes back (a
    // frame still drawn with it holds its own)
    struct Kept {
        std::shared_ptr<const SkyAsset> a;
        bool same = false;  // (checked against the memory once)
        uint64_t used = 0;
    };
    static std::map<std::pair<int, uint32_t>, Kept> cache;
    static uint64_t uses = 0;
    const auto key = std::make_pair(level, sky);
    const auto [it, fresh] = cache.try_emplace(key);
    Kept& kept = it->second;
    if (!fresh && (kept.a != nullptr || !kept.same)) {
        kept.used = ++uses;
        return kept.a;
    }
    const bool again = std::exchange(kept.same, false);  // (let go before: its check made then)
    std::shared_ptr<const SkyAsset>& out = kept.a;
    const std::filesystem::path dir = assets_dir();
    if (dir.empty() || level < 0) return out;
    auto a = std::make_shared<SkyAsset>();
    a->level = level;
    std::string error;
    const std::string path = (dir / ("level" + std::to_string(level)) / "sky.mrps").string();
    if (!formats::read_sky(path, a->sky, error)) {
        std::fprintf(stderr, "[mrp-sky] %s: %s (the replica draws the sky)\n", path.c_str(), error.c_str());
        return out;
    }
    // (the sky in memory: the shells' pointers at +0x20, a shell's cluster count, its clusters at +0x10, 0x20 each: the data, the
    // vertex and triangle counts, the vertices' offset in the data)
    const int16_t nshells = ee_read<int16_t>(sky + 6);
    bool same = nshells == static_cast<int16_t>(a->sky.shells.size());
    for (int16_t s = 0; same && s < nshells; ++s) {
        const uint32_t sh = ee_read<uint32_t>(sky + 0x20 + 4u * static_cast<uint32_t>(s));
        const formats::SkyShell& as = a->sky.shells[static_cast<size_t>(s)];
        same = ee_read<int32_t>(sh) == static_cast<int32_t>(as.clusters.size()) && ee_read<uint32_t>(sh + 4) == as.flags;
        for (size_t c = 0; same && c < as.clusters.size(); ++c) {
            const uint32_t ch = sh + 0x10 + 0x20 * static_cast<uint32_t>(c);
            const formats::SkyCluster& ac = as.clusters[c];
            const uint32_t data = ee_read<uint32_t>(ch + 0x10), vo = ee_read<uint16_t>(ch + 0x18);
            same = ee_read<int16_t>(ch + 0x14) == static_cast<int16_t>(ac.verts.size()) && ee_read<int16_t>(ch + 0x16) == static_cast<int16_t>(ac.tris.size());
            for (size_t v = 0; same && v < ac.verts.size(); ++v)
                for (int k = 0; k < 4; ++k)
                    same = same && ee_read<int16_t>(data + vo + 8 * static_cast<uint32_t>(v) + 2 * static_cast<uint32_t>(k)) == ac.verts[v][static_cast<size_t>(k)];
        }
    }
    if (!same && !again) {
        std::fprintf(stderr, "[mrp-sky] level %d: sky.mrps is not the sky in memory at %08x (the replica draws the sky)\n", level, sky);
        return out;
    }
    size_t tris = 0;
    for (const formats::SkyShell& s : a->sky.shells)
        for (const formats::SkyCluster& c : s.clusters) tris += c.tris.size();
    for (size_t i = 0; i < a->sky.textures.size(); ++i) {
        const formats::Texture& t = a->sky.textures[i];
        auto img = std::make_shared<gs::TexImage>();
        img->id = (1ull << 41) | static_cast<uint64_t>(level) << 8 | i;  // (apart from the decodes' and texture_assets.h's ids)
        img->w = t.width;
        img->h = t.height;
        img->px.resize(static_cast<size_t>(t.width) * t.height);
        for (size_t p = 0; p < img->px.size() && !t.mips.empty() && p < t.mips[0].size(); ++p) img->px[p] = formats::palette_colour(t, t.mips[0][p]);
        a->tex.push_back(std::move(img));
    }
    std::fprintf(stderr, "[mrp-sky] level %d: the sky from sky.mrps (%zu shells, %zu triangles, %zu textures)\n", level, a->sky.shells.size(), tris,
                 a->tex.size());
    out = std::move(a);
    kept.same = true;
    kept.used = ++uses;
    size_t held = 0;
    Kept* oldest = nullptr;
    for (auto& [k, v] : cache)
        if (v.a != nullptr) {
            ++held;
            if (oldest == nullptr || v.used < oldest->used) oldest = &v;
        }
    if (held > 2) oldest->a = nullptr;
    return out;
}

int log2_up(int v) {
    int l = 0;
    while ((1 << l) < v && l < 10) ++l;
    return l;
}

}  // namespace

bool sky_native_env() {
    const char* r = std::getenv("RAC2_RENDERER");
    if (r == nullptr || std::string(r) != "mrp") return false;
    const char* e = std::getenv("RAC2_MRP_SKY");
    return e == nullptr || (std::string(e) != "replica" && std::string(e) != "0");
}

bool sky_note(uint32_t first, uint32_t end, SkyFrame&& f, int level, uint32_t sky) {
    first &= 0x03ffffffu;
    end &= 0x03ffffffu;
    if (end <= first) return false;
    f.asset = load(level, sky);
    if (f.asset == nullptr) return false;
    for (auto it = f.shells.begin(); it != f.shells.end();)  // (a shell the asset has not: not drawn)
        it = it->index < f.asset->sky.shells.size() ? it + 1 : f.shells.erase(it);
    auto p = std::make_shared<const SkyFrame>(std::move(f));
    ++g_serial;
    ++g_gen;
    // (the packets are double-buffered: a note lasts while its memory is not written again, the last three frames)
    while (!g_notes.empty() && g_notes.front().serial + 3 <= g_serial) g_notes.erase(g_notes.begin());
    g_notes.push_back({first, end, g_serial, g_vsync, ee_read<uint64_t>(first), ee_read<uint64_t>(first + 8), false, std::move(p)});
    pages();
    return true;
}

std::shared_ptr<const SkyFrame> sky_at(uint32_t addr) {
    addr &= 0x03ffffffu;
    if (!g_pages.maybe(addr)) return nullptr;
    if (g_cache.find(g_gen, addr) != nullptr) {
        if (marks_check_on()) {
            uint32_t lo, hi;
            bool covered;
            marks_check(2, sky_scan(addr, lo, hi, covered) == nullptr);
        }
        return nullptr;
    }
    uint32_t lo, hi;
    bool covered;
    const Note* n = sky_scan(addr, lo, hi, covered);
    if (!covered) {
        MarkCache::Entry e;
        e.gen = g_gen, e.lo = lo, e.hi = hi;
        g_cache.put(e);
    }
    return n != nullptr ? n->f : nullptr;
}

void sky_done(const SkyFrame* f) {
    if (f == nullptr) return;
    ++g_gen;
    for (Note& n : g_notes)
        if (n.f.get() == f) n.sent = true;
}

void sky_vsync() {
    ++g_vsync;
    ++g_gen;
    while (!g_notes.empty() && g_notes.front().vsync + 4 < g_vsync) g_notes.erase(g_notes.begin());
    pages();
}

void sky_primitives(const SkyFrame& f, const gs::DrawState* textured, const gs::DrawState* flat, uint64_t xyoffset,
                    const std::vector<std::pair<uint64_t, std::shared_ptr<const gs::TexImage>>>& decodes,
                    const std::function<void(gs::Primitive&)>& out) {
    const SkyAsset& a = *f.asset;
    // each texture: the asset's, or the replica's decode where the game's texture is not the asset's this frame (the comparison kept by
    // the decode's id)
    std::vector<std::shared_ptr<const gs::TexImage>> tex = a.tex;
    static thread_local std::map<std::pair<uint64_t, size_t>, bool> same_as;  // (decode id, texture) -> the same pixels
    for (size_t i = 0; i < tex.size() && i < f.tex0.size(); ++i) {
        if (f.tex0[i] == 0) continue;
        for (const auto& [t0, img] : decodes) {
            if (t0 != f.tex0[i] || img == nullptr) continue;
            if (same_as.size() > 4096) same_as.clear();
            auto [it, fresh] = same_as.try_emplace(std::make_pair(img->id, i), false);
            if (fresh) {
                it->second = img->w == tex[i]->w && img->h == tex[i]->h && img->px == tex[i]->px;
                if (!it->second) std::fprintf(stderr, "[mrp-sky] texture %zu: the game's (%dx%d) is not sky.mrps's: drawn with the game's\n", i, img->w, img->h);
            }
            if (!it->second) tex[i] = img;
        }
    }
    const float offx = static_cast<float>(bits(xyoffset, 0, 16)) / 16.0f, offy = static_cast<float>(bits(xyoffset, 32, 16)) / 16.0f;
    gs::Primitive p;
    p.type = 3;
    p.clip = true;
    int open_tex = -2;  // the texture of the primitive being filled (-1 untextured; -2 none)
    auto flush = [&] {
        if (open_tex != -2 && !p.v.empty()) out(p);
        p.v.clear();
        open_tex = -2;
    };
    for (const SkyFrame::Shell& sh : f.shells) {
        const formats::SkyShell& s = a.sky.shells[sh.index];
        const gs::DrawState* st = sh.textured ? textured : flat;
        if (st == nullptr) continue;
        for (const formats::SkyCluster& c : s.clusters) {
            for (const std::array<uint8_t, 4>& tr : c.tris) {
                const int tx = sh.textured ? tr[3] : -1;
                if (sh.textured && static_cast<size_t>(tx) >= tex.size()) continue;
                if (tx != open_tex) {
                    flush();
                    open_tex = tx;
                    p.st = *st;
                    p.tex.reset();
                    if (tx >= 0) {
                        const gs::TexImage& t = *tex[static_cast<size_t>(tx)];
                        // (its own TEX0 this frame where the game set one, else the state's with its size)
                        if (static_cast<size_t>(tx) < f.tex0.size() && f.tex0[static_cast<size_t>(tx)] != 0) p.st.tex0 = f.tex0[static_cast<size_t>(tx)];
                        p.st.tex0 = (p.st.tex0 & ~(0xffull << 26)) | static_cast<uint64_t>(log2_up(t.w)) << 26 | static_cast<uint64_t>(log2_up(t.h)) << 30;
                        p.tex = tex[static_cast<size_t>(tx)];
                    }
                }
                // (the EE's choice of the triangles: one whose three vertices are all past one side of the clip volume -- x, y or z
                // against w, VCLIPW, the far side too: a shell past the far plane is left out -- is not drawn; the rest are, whole)
                float cv[3][4];
                uint32_t all = 0x3f;
                bool ok = true;
                for (int k = 0; k < 3; ++k) {
                    const size_t vi = tr[static_cast<size_t>(k)];
                    if (vi >= c.verts.size()) {
                        ok = false;
                        break;
                    }
                    const std::array<int16_t, 4>& v = c.verts[vi];
                    const float x = v[0], y = v[1], z = v[2];
                    for (int j = 0; j < 4; ++j) cv[k][j] = x * sh.m[0][j] + y * sh.m[1][j] + z * sh.m[2][j] + sh.m[3][j];
                    const float aw = std::fabs(cv[k][3]);
                    uint32_t fl = 0;
                    for (int j = 0; j < 3; ++j) fl |= (cv[k][j] > aw ? 1u : 0u) << (2 * j) | (cv[k][j] < -aw ? 2u : 0u) << (2 * j);
                    all &= fl;
                }
                if (!ok || all != 0) continue;
                for (int k = 0; k < 3; ++k) {
                    const size_t vi = tr[static_cast<size_t>(k)];
                    const std::array<int16_t, 4>& v = c.verts[vi];
                    const float* clip = cv[k];
                    float w = clip[3];
                    if (w == 0.0f || !std::isfinite(w)) w = 1e-7f;
                    gs::Vertex o;
                    // (GS pixels times w, XYOFFSET out: x / w is the pixel the EE's projection gives, unsnapped)
                    o.x = clip[0] * f.sx + (f.ox - offx) * w;
                    o.y = clip[1] * f.sy + (f.oy - offy) * w;
                    o.z = std::bit_cast<uint32_t>(w);
                    if (tx >= 0) {
                        const std::array<int16_t, 2>& t = vi < c.st.size() ? c.st[vi] : std::array<int16_t, 2>{0, 0};
                        // (the EE's ST: the halves zero-extended (PEXTLH), / 4096, Q 1 -- affine on the screen, as here: the shells'
                        // s t are laid out for it, Barlow's two cloud shells meet only so. RAC2_MRP_SKY_PERSPECTIVE=1, testing: over w)
                        static const bool persp = std::getenv("RAC2_MRP_SKY_PERSPECTIVE") != nullptr;
                        const float k = persp ? 1.0f / w : 1.0f;
                        o.s = static_cast<float>(static_cast<uint16_t>(t[0])) / 4096.0f * k;
                        o.t = static_cast<float>(static_cast<uint16_t>(t[1])) / 4096.0f * k;
                        o.q = k;
                        o.r = o.g = o.b = 0x80;
                        o.a = static_cast<uint8_t>(v[3] & 0xff);
                    } else {
                        // (an untextured shell: its s t words are its vertices' colours, RGBA)
                        uint8_t rgba[4] = {};
                        if (vi < c.st.size()) std::memcpy(rgba, c.st[vi].data(), 4);
                        o.r = rgba[0], o.g = rgba[1], o.b = rgba[2], o.a = rgba[3];
                        o.q = 1.0f / w;
                    }
                    p.v.push_back(o);
                }
            }
        }
        flush();  // (each shell a primitive of its own: the shells' order)
    }
    flush();
}

}  // namespace rac2::mrp
