// See sky_native.h.
#include <runtime/mrp/sky_native.h>

#include <formats/sky.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_page_filter.h>
#include <runtime/mrp/mark_cache.h>
#include <runtime/mrp/texture_assets.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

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
    lo = 0, hi = 0x02000000u;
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
    static std::map<std::pair<int, uint32_t>, std::shared_ptr<const SkyAsset>> cache;  // (the game's thread only)
    const auto key = std::make_pair(level, sky);
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    std::shared_ptr<const SkyAsset>& out = cache[key];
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
    if (!same) {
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
        for (size_t p = 0; p < img->px.size() && !t.mips.empty() && p < t.mips[0].size(); ++p) img->px[p] = t.palette[t.mips[0][p]];
        a->tex.push_back(std::move(img));
    }
    std::fprintf(stderr, "[mrp-sky] level %d: the sky from sky.mrps (%zu shells, %zu triangles, %zu textures)\n", level, a->sky.shells.size(), tris,
                 a->tex.size());
    out = std::move(a);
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
    first &= 0x01ffffffu;
    end &= 0x01ffffffu;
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
    addr &= 0x01ffffffu;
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

namespace {
// (RAC2_MRP_SKY_CULL, 1 by default; 0: every triangle drawn, as before) a shell's triangle that a later shell's opaque triangles cover
// wholly is not drawn: every pixel it would write is written again with the later one's colour alone. On level 22 the last shell covers
// the screen with an opaque texture, faded only where its vertices' alpha is below 128
bool sky_cull_on() {
    static const bool on = std::getenv("RAC2_MRP_SKY_CULL") == nullptr || std::atoi(std::getenv("RAC2_MRP_SKY_CULL")) != 0;
    return on;
}
// every texel's alpha 0x80 (the texture's raw alpha; its filtered value is then 128 too)
bool tex_opaque(const gs::TexImage& t) {
    thread_local std::map<uint64_t, bool> known;
    auto [it, fresh] = known.try_emplace(t.id, true);
    if (fresh) {
        if (known.size() > 4096) known.clear(), known.emplace(t.id, true), it = known.find(t.id);
        for (const uint32_t c : t.px)
            if ((c >> 24) != 0x80) {
                it->second = false;
                break;
            }
        if (t.px.empty()) it->second = false;
    }
    return it->second;
}
// a state whose fragments of As 128 write their colour whatever is there: no blend, or (A - B) * C + D with A Cs, B Cd, C As, D Cd; every
// colour bit written; the alpha test passing 128; no destination alpha test
bool sky_opaque_state(const gs::DrawState& st) {
    if (bits(st.frame, 32, 24) != 0) return false;  // (FBMSK: the colour's bits kept)
    if (bits(st.test, 14, 1) != 0) return false;    // (DATE)
    if (bits(st.test, 0, 1) != 0) {
        const uint64_t atst = bits(st.test, 1, 3), aref = bits(st.test, 4, 8);
        const bool pass = atst == 1 || (atst == 5 && aref <= 128) || (atst == 6 && aref < 128) || (atst == 3 && aref >= 128) || (atst == 2 && aref > 128) ||
                          (atst == 4 && aref == 128) || (atst == 7 && aref != 128);
        if (!pass) return false;
    }
    if (bits(st.prim, 6, 1) == 0) return true;  // (ABE off)
    return bits(st.alpha, 0, 8) == 0x44;        // (A Cs, B Cd, C As, D Cd)
}
// a state whose triangles leave nothing but their colour: no depth written
bool sky_droppable_state(const gs::DrawState& st) { return bits(st.test, 16, 1) == 0 || bits(st.zbuf, 32, 1) != 0; }
// the textured and the flat shells drawn to the same target and scissor
bool sky_same_area(const gs::DrawState&, const gs::DrawState* a, const gs::DrawState* b) {
    return a == nullptr || b == nullptr || (bits(a->frame, 0, 9) == bits(b->frame, 0, 9) && a->scissor == b->scissor && a->xyoffset == b->xyoffset);
}
std::atomic<uint64_t> g_cull_tris{0}, g_cull_dropped{0}, g_cull_opaque{0}, g_cull_droppable{0}, g_cull_tiles{0};
// (sky_primitives) per triangle of the frame, last shell first: a droppable triangle whose box's tiles are all covered by the opaque triangles
// of the shells after its own is marked in `drop`. GS pixels (x / w), tiles of 8 x 8 over [-1024, 1024). A tile is covered when the tile,
// grown by 0.05 of a GS pixel on every side -- far more than the GPU's own rounding of the vertices --, lies inside the union of those
// opaque triangles: each one is cut away from it (convex pieces, clipped by its edges) until nothing is left (pieces under 1e-9 square GS
// pixels: the rounding along an edge two triangles share, which the GPU fills from one or the other). Triangles with a vertex at w <= 0
// neither cover nor are dropped
template <class Shell, class Verts, class Opaque, class Droppable>
void sky_cull(size_t n, Shell shell, Verts verts, Opaque opaque, Droppable droppable, std::vector<uint8_t>& drop) {
    constexpr int kTile = 8, kGrid = 256;
    constexpr double kOrigin = -1024.0, kMargin = 0.05, kSliver = 1e-9;
    struct Tri {
        double x[3], y[3];
    };
    thread_local std::vector<Tri> opq;                            // (the opaque triangles of the shells after the current one)
    thread_local std::vector<std::vector<uint32_t>> lists;        // (per tile: those whose box meets it)
    thread_local std::vector<uint32_t> list_gen, known_gen;       // (the frame a tile's list is of; the round its answer is of)
    thread_local std::vector<uint8_t> known;                      // (1 covered, 2 not)
    thread_local uint32_t gen = 0, round = 0;
    if (lists.empty()) {
        lists.resize(static_cast<size_t>(kGrid) * kGrid);
        list_gen.assign(lists.size(), 0);
        known_gen.assign(lists.size(), 0);
        known.assign(lists.size(), 0);
    }
    ++gen;
    opq.clear();
    auto project = [](const gs::Vertex* v, double X[3], double Y[3]) {
        for (int k = 0; k < 3; ++k) {
            const float w = std::bit_cast<float>(v[k].z);
            if (!(w > 0.0f) || !std::isfinite(w)) return false;
            X[k] = static_cast<double>(v[k].x) / w, Y[k] = static_cast<double>(v[k].y) / w;
            if (!std::isfinite(X[k]) || !std::isfinite(Y[k])) return false;
        }
        return true;
    };
    auto tile_of = [&](double c) { return static_cast<int>(std::floor((c - kOrigin) / kTile)); };
    using Poly = std::vector<std::pair<double, double>>;
    // the part of `in` on the side of the line a x + b y + c where the value is >= 0 (keep) or < 0 (!keep)
    auto clip = [](const Poly& in, double a, double b, double c, bool keep, Poly& out) {
        out.clear();
        const size_t m = in.size();
        for (size_t i = 0; i < m; ++i) {
            const auto& p = in[i];
            const auto& q = in[(i + 1) % m];
            double dp = a * p.first + b * p.second + c, dq = a * q.first + b * q.second + c;
            if (!keep) dp = -dp, dq = -dq;
            if (dp >= 0) out.push_back(p);
            if ((dp >= 0) != (dq >= 0)) {
                const double t = dp / (dp - dq);
                out.emplace_back(p.first + t * (q.first - p.first), p.second + t * (q.second - p.second));
            }
        }
    };
    auto area = [](const Poly& p) {
        double s = 0;
        for (size_t i = 0; i < p.size(); ++i) {
            const auto& u = p[i];
            const auto& v = p[(i + 1) % p.size()];
            s += u.first * v.second - v.first * u.second;
        }
        return std::fabs(s) * 0.5;
    };
    auto covered = [&](int tx, int ty) {
        const size_t t = static_cast<size_t>(ty) * kGrid + static_cast<size_t>(tx);
        if (known_gen[t] == round) return known[t] == 1;
        known_gen[t] = round;
        known[t] = 2;
        if (list_gen[t] != gen || lists[t].empty()) return false;
        const double xa = kOrigin + tx * kTile - kMargin, xb = xa + kTile + 2 * kMargin;
        const double ya = kOrigin + ty * kTile - kMargin, yb = ya + kTile + 2 * kMargin;
        thread_local std::vector<Poly> left, next;
        thread_local Poly piece, rest, tmp;
        left.assign(1, Poly{{xa, ya}, {xb, ya}, {xb, yb}, {xa, yb}});
        for (const uint32_t oi : lists[t]) {
            const Tri& o = opq[oi];
            const double ar = (o.x[1] - o.x[0]) * (o.y[2] - o.y[0]) - (o.y[1] - o.y[0]) * (o.x[2] - o.x[0]);
            const double sg = ar > 0 ? 1.0 : -1.0;
            next.clear();
            for (const Poly& pg : left) {
                rest = pg;
                for (int k = 0; k < 3 && rest.size() >= 3; ++k) {  // (each edge: the part outside it stays; the inside goes on)
                    const int m = (k + 1) % 3;
                    const double a = -(o.y[m] - o.y[k]) * sg, b = (o.x[m] - o.x[k]) * sg, c = -(a * o.x[k] + b * o.y[k]);
                    clip(rest, a, b, c, false, piece);
                    if (piece.size() >= 3 && area(piece) > kSliver) next.push_back(piece);
                    clip(rest, a, b, c, true, tmp);
                    rest.swap(tmp);
                }
            }
            left.swap(next);
            if (left.empty()) break;
        }
        if (left.empty()) known[t] = 1;
        return left.empty();
    };
    uint64_t dropped = 0;
    size_t i = n;
    while (i > 0) {
        size_t b = i;
        const uint32_t sh = shell(i - 1);
        while (b > 0 && shell(b - 1) == sh) --b;
        ++round;
        if (round == 0) std::fill(known_gen.begin(), known_gen.end(), 0u), round = 1;
        if (!opq.empty()) {
            for (size_t j = b; j < i; ++j) {  // (against the shells after this one)
                if (!droppable(j)) continue;
                ++g_cull_droppable;
                double X[3], Y[3];
                if (!project(verts(j), X, Y)) continue;
                const int x0 = tile_of(std::min({X[0], X[1], X[2]}) - kMargin), x1 = tile_of(std::max({X[0], X[1], X[2]}) + kMargin);
                const int y0 = tile_of(std::min({Y[0], Y[1], Y[2]}) - kMargin), y1 = tile_of(std::max({Y[0], Y[1], Y[2]}) + kMargin);
                if (x0 < 0 || y0 < 0 || x1 >= kGrid || y1 >= kGrid) continue;
                bool all = true;
                for (int ty = y0; ty <= y1 && all; ++ty)
                    for (int tx = x0; tx <= x1; ++tx)
                        if (!covered(tx, ty)) {
                            all = false;
                            break;
                        }
                if (all) drop[j] = 1, ++dropped;
            }
        }
        for (size_t j = b; j < i; ++j) {  // (this shell's opaque triangles: listed in the tiles their boxes meet)
            if (!opaque(j)) continue;
            ++g_cull_opaque;
            Tri o;
            if (!project(verts(j), o.x, o.y)) continue;
            const double ar = (o.x[1] - o.x[0]) * (o.y[2] - o.y[0]) - (o.y[1] - o.y[0]) * (o.x[2] - o.x[0]);
            if (std::fabs(ar) < 1e-9) continue;
            const uint32_t oi = static_cast<uint32_t>(opq.size());
            opq.push_back(o);
            const int x0 = std::max(0, tile_of(std::min({o.x[0], o.x[1], o.x[2]}) - kMargin)), x1 = std::min(kGrid - 1, tile_of(std::max({o.x[0], o.x[1], o.x[2]}) + kMargin));
            const int y0 = std::max(0, tile_of(std::min({o.y[0], o.y[1], o.y[2]}) - kMargin)), y1 = std::min(kGrid - 1, tile_of(std::max({o.y[0], o.y[1], o.y[2]}) + kMargin));
            for (int ty = y0; ty <= y1; ++ty)
                for (int tx = x0; tx <= x1; ++tx) {
                    const size_t t = static_cast<size_t>(ty) * kGrid + static_cast<size_t>(tx);
                    if (list_gen[t] != gen) list_gen[t] = gen, lists[t].clear();
                    lists[t].push_back(oi);
                    ++g_cull_tiles;
                }
        }
        i = b;
    }
    g_cull_tris += n;
    g_cull_dropped += dropped;
    static const bool stats = std::getenv("RAC2_MRP_SKY_STATS") != nullptr;
    static std::atomic<uint64_t> frames{0};
    if (stats && ++frames % 600 == 0)
        std::fprintf(stderr, "[mrp-sky] cull: %llu of %llu triangles hidden by a later shell (last 600 frames; %llu opaque, %llu droppable, %llu tile entries)\n",
                     (unsigned long long)g_cull_dropped.exchange(0), (unsigned long long)g_cull_tris.exchange(0), (unsigned long long)g_cull_opaque.exchange(0),
                     (unsigned long long)g_cull_droppable.exchange(0), (unsigned long long)g_cull_tiles.exchange(0));
}
}  // namespace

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
    // the frame's triangles, in order (the shell, the texture, the vertices), then those a later shell hides left out (sky_cull), then
    // handed on as primitives: a shell's run of one texture each
    struct Tri {
        uint32_t shell;
        int tx;
        gs::Vertex v[3];
    };
    thread_local std::vector<Tri> tris;
    tris.clear();
    for (uint32_t shi = 0; shi < f.shells.size(); ++shi) {
        const SkyFrame::Shell& sh = f.shells[shi];
        const formats::SkyShell& s = a.sky.shells[sh.index];
        const gs::DrawState* st = sh.textured ? textured : flat;
        if (st == nullptr) continue;
        for (const formats::SkyCluster& c : s.clusters) {
            for (const std::array<uint8_t, 4>& tr : c.tris) {
                const int tx = sh.textured ? tr[3] : -1;
                if (sh.textured && static_cast<size_t>(tx) >= tex.size()) continue;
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
                Tri& out_t = tris.emplace_back();
                out_t.shell = shi, out_t.tx = tx;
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
                    out_t.v[k] = o;
                }
            }
        }
    }
    thread_local std::vector<uint8_t> drop;
    drop.assign(tris.size(), 0);
    if (sky_cull_on()) {
        auto state = [&](uint32_t shi) { return f.shells[shi].textured ? textured : flat; };
        sky_cull(tris.size(), [&](size_t i) { return tris[i].shell; }, [&](size_t i) { return tris[i].v; },
                 [&](size_t i) {  // (a fragment of triangle i is the triangle's colour whatever was there: As 128 through (A - B) * As + D -- Cs --, or no blend)
                     const Tri& t = tris[i];
                     const gs::DrawState& st = *state(t.shell);
                     if (t.v[0].a != 0x80 || t.v[1].a != 0x80 || t.v[2].a != 0x80) return false;
                     if (t.tx >= 0) {
                         const size_t ti = static_cast<size_t>(t.tx);
                         const uint64_t t0 = ti < f.tex0.size() && f.tex0[ti] != 0 ? f.tex0[ti] : st.tex0;  // (as drawn, below)
                         if (bits(t0, 35, 2) != 0 || bits(t0, 34, 1) == 0) return false;  // (modulate, TCC: As = Av x At / 128)
                         if (!tex_opaque(*tex[static_cast<size_t>(t.tx)])) return false;
                     }
                     return sky_opaque_state(st);
                 },
                 [&](size_t i) { return sky_droppable_state(*state(tris[i].shell)) && sky_same_area(*state(tris[i].shell), textured, flat); }, drop);
    }
    gs::Primitive p;
    p.type = 3;
    p.clip = true;
    int open_tex = -2;  // the texture of the primitive being filled (-1 untextured; -2 none)
    uint32_t open_shell = UINT32_MAX;
    auto flush = [&] {
        if (open_tex != -2 && !p.v.empty()) out(p);
        p.v.clear();
        open_tex = -2;
    };
    for (size_t i = 0; i < tris.size(); ++i) {
        const Tri& t = tris[i];
        if (t.shell != open_shell) {
            flush();  // (each shell a primitive of its own: the shells' order)
            open_shell = t.shell;
        }
        if (drop[i] != 0) continue;
        const SkyFrame::Shell& sh = f.shells[t.shell];
        const gs::DrawState* st = sh.textured ? textured : flat;
        const int tx = t.tx;
        if (tx != open_tex) {
            flush();
            open_tex = tx;
            p.st = *st;
            p.tex.reset();
            if (tx >= 0) {
                const gs::TexImage& ti = *tex[static_cast<size_t>(tx)];
                // (its own TEX0 this frame where the game set one, else the state's with its size)
                if (static_cast<size_t>(tx) < f.tex0.size() && f.tex0[static_cast<size_t>(tx)] != 0) p.st.tex0 = f.tex0[static_cast<size_t>(tx)];
                p.st.tex0 = (p.st.tex0 & ~(0xffull << 26)) | static_cast<uint64_t>(log2_up(ti.w)) << 26 | static_cast<uint64_t>(log2_up(ti.h)) << 30;
                p.tex = tex[static_cast<size_t>(tx)];
            }
        }
        for (int k = 0; k < 3; ++k) p.v.push_back(t.v[k]);
    }
    flush();
}


}  // namespace rac2::mrp
