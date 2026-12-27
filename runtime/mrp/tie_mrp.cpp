#include <runtime/mrp/tie_mrp.h>

#include <runtime/gs/gs_emu.h>
#include <runtime/mem_stats.h>
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/world_assets.h>

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>

#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_map>

namespace rac2::mrp {

namespace {

std::mutex g_mu;
// (never destroyed: what holds a template gives its pin back at the exit)
auto& g_templates = *new std::unordered_map<uint64_t, std::vector<TieOwner>>;
std::unordered_map<uint64_t, std::vector<const TieTemplate*>> g_geos;  // (the first template of each geometry, by geo_hash)
uint32_t g_ids = 0;

// ---- how long they are kept (template_life.h) ----
std::vector<TieTemplate*> g_ring;  // (under g_mu) those that may be let go, looked at a few a frame, in turn
size_t g_hand = 0;                 // (under g_mu)
std::atomic<uint32_t> g_clock{0};  // (the frames with a record drawn, in kUnit's)
std::atomic<bool> g_drew{false};   // (a record came since the last frame)
struct Counts {
    std::atomic<uint64_t> made{0}, retired{0}, restored{0}, freed{0}, held_bytes{0}, freed_bytes{0}, geometries{0}, geometry_bytes{0};
} g_counts;
uint32_t tpl_keep() {
    static const uint32_t n = [] {
        const char* e = std::getenv("RAC2_MRP_TPL_KEEP");
        return e != nullptr ? static_cast<uint32_t>(std::clamp(std::atol(e), 0l, 100000000l)) : 3600u;
    }();
    return n;
}
// (the clock's step: a template's stamp is written once a step, not once a frame)
uint32_t tpl_unit() { return tpl_keep() >= 640 ? 64 : 1; }
// a template's own bytes, not its geometry's
uint64_t own_bytes(const TieTemplate& t) {
    return sizeof(TieTemplate) + t.patch.size() * sizeof t.patch[0] + t.plan.ad.size() * sizeof t.plan.ad[0] +
           t.group_tex.size() * (sizeof t.group_tex[0] + sizeof t.group_tex_found[0]);
}
uint64_t geometry_bytes(const TieTemplate& t) {
    return t.verts.size() * sizeof(TieVertex) + t.skel.size() + t.slot.size() * 4 + t.plan.strips.size() * sizeof(TieStrip) + t.plan.vidx.size() * 2 +
           t.plan.groups.size() * sizeof(TieGroup) + t.gv.size() * 2 + t.packets.size() * 4;
}

uint64_t fnv(uint64_t h, const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

template <class T>
bool same_bytes(const Shared<T>& a, const Shared<T>& b) {
    static_assert(std::has_unique_object_representations_v<T>);
    return a.size() == b.size() && (a.data() == b.data() || a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}
// the quadwords of `b`'s packet that are not `a`'s skeleton's: their low 8 bytes into `patch`; false: more than those differ
bool skel_diff(const TieTemplate& a, const TieTemplate& b, std::vector<std::pair<uint32_t, uint64_t>>& patch) {
    patch.clear();
    if (a.skel.size() != b.skel.size()) return false;
    const uint8_t *x = a.skel.data(), *y = b.skel.data();
    for (size_t i = 0; i + 16 <= a.skel.size(); i += 16) {
        if (std::memcmp(x + i, y + i, 16) == 0) continue;
        if (std::memcmp(x + i + 8, y + i + 8, 8) != 0) return false;
        uint64_t v;
        std::memcpy(&v, y + i, 8);
        patch.emplace_back(static_cast<uint32_t>(i / 16), v);
    }
    return true;
}

// (`a` kept, `b` just made: its skeleton whole)
bool same(const TieTemplate& a, const TieTemplate& b) {
    if (a.verts.size() != b.verts.size() || !same_bytes(a.slot, b.slot)) return false;
    if (a.moby != b.moby || a.nocc != b.nocc || !same_bytes(a.gv, b.gv) || !same_bytes(a.packets, b.packets)) return false;
    std::vector<std::pair<uint32_t, uint64_t>> d;
    if (!skel_diff(a, b, d) || d != a.patch) return false;
    for (size_t i = 0; i < a.verts.size(); ++i) {
        const TieVertex &x = a.verts[i], &y = b.verts[i];
        if (std::memcmp(x.pos, y.pos, 16) != 0 || std::memcmp(x.delta, y.delta, 16) != 0 || std::memcmp(x.stq, y.stq, 16) != 0 || x.morph != y.morph)
            return false;
    }
    return true;
}

float opf(uint32_t u) { return vun::cop(u); }

// the packet's tags read as the GS reads them: A+D tags, vertex tags with PRE (triangles or a strip); otherwise not ok
void make_plan(TieTemplate& t) {
    TiePlan& pl = t.plan;
    const size_t nq = t.slot.size();
    TieGroup* g = nullptr;
    bool new_group = true;
    uint32_t ad_start = 0;  // (the A+D writes since the last group's)
    for (size_t q = 0; q < nq;) {
        uint64_t lo, hi;
        std::memcpy(&lo, &t.skel[q * 16], 8);
        std::memcpy(&hi, &t.skel[q * 16 + 8], 8);
        const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg = ((lo >> 60) & 15) != 0 ? (lo >> 60) & 15 : 16;
        const bool pre = ((lo >> 46) & 1) != 0;
        const uint64_t prim = (lo >> 47) & 0x7ff;
        bool ad = flg == 0 && !pre;  // (an A+D tag: every register A+D)
        for (uint32_t r = 0; r < nreg && ad; ++r) ad = ((hi >> (4 * r)) & 0xf) == 0xe;
        if (ad) {
            if (q + 1 + nloop * nreg > nq) return;
            for (uint32_t k = 1; k <= nloop * nreg; ++k) {
                uint64_t d;
                std::memcpy(&d, &t.skel[(q + k) * 16], 8);
                const uint32_t a = t.skel[(q + k) * 16 + 8];
                if (a == 0x00) return;  // (PRIM by A+D: not here)
                pl.ad.emplace_back(a, d);
            }
            new_group = true;
            q += 1 + nloop * nreg;
        } else if (flg == 0 && nreg == 3 && (hi & 0xfff) == 0x412 && pre && ((prim & 7) == 3 || (prim & 7) == 4) && nloop >= 3) {
            if (q + 1 + 3ull * nloop > nq) return;
            if (new_group || g->prim != prim) {
                pl.groups.emplace_back();
                g = &pl.groups.back();
                g->ad_first = ad_start;
                g->ad_n = static_cast<uint32_t>(pl.ad.size()) - ad_start;
                ad_start = static_cast<uint32_t>(pl.ad.size());
                g->strip_first = static_cast<uint32_t>(pl.strips.size());
                g->prim = prim;
                new_group = false;
            }
            TieStrip st;
            st.first = static_cast<uint32_t>(pl.vidx.size());
            st.n = nloop;
            for (uint32_t k = 0; k < nloop; ++k) {
                const int32_t s0 = t.slot[q + 1 + k * 3];
                if (s0 < 0 || s0 % 3 != 0 || t.slot[q + 2 + k * 3] != s0 + 1 || t.slot[q + 3 + k * 3] != s0 + 2) return;
                pl.vidx.push_back(static_cast<uint16_t>(s0 / 3));
            }
            pl.strips.push_back(st);
            ++g->strip_n;
            q += 1 + 3ull * nloop;
        } else {
            return;
        }
        if (((lo >> 15) & 1) != 0 && q < nq) return;  // (EOP before the end)
    }
    if (pl.groups.empty()) return;
    // (A+D writes after the last strips: not here)
    if (ad_start != pl.ad.size()) return;
    // each group's bounds
    for (TieGroup& gr : pl.groups) {
        bool first_p = true, first_m = true, first_s = true;
        for (uint32_t s = gr.strip_first; s < gr.strip_first + gr.strip_n; ++s)
            for (uint32_t k = pl.strips[s].first; k < pl.strips[s].first + pl.strips[s].n; ++k) {
                const TieVertex& v = t.verts[pl.vidx[k]];
                float* lo = v.morph ? gr.mlo : gr.plo;
                float* hi = v.morph ? gr.mhi : gr.phi;
                bool& first = v.morph ? first_m : first_p;
                for (int c = 0; c < 3; ++c) {
                    const float x = opf(v.pos[c]);
                    lo[c] = first ? x : std::min(lo[c], x);
                    hi[c] = first ? x : std::max(hi[c], x);
                    if (v.morph) {
                        const float dd = opf(v.delta[c]);
                        gr.dlo[c] = first ? dd : std::min(gr.dlo[c], dd);
                        gr.dhi[c] = first ? dd : std::max(gr.dhi[c], dd);
                    }
                }
                first = false;
                const float sq = std::fabs(opf(v.stq[2]));
                gr.sqlo = first_s ? sq : std::min(gr.sqlo, sq);
                gr.sqhi = first_s ? sq : std::max(gr.sqhi, sq);
                first_s = false;
            }
        gr.has_p = !first_p;
        gr.has_m = !first_m;
    }
    pl.ok = true;
}


// a moby chunk's packets read as the GS reads them: A+D tags, vertex tags (PRE: the queue anew; else going on with the last
// tag's vertices); a strip's (or a list's) triangles those whose third vertex has no ADC, as runs of strips. Otherwise not ok
void make_moby_plan(TieTemplate& t) {
    TiePlan& pl = t.plan;
    TieGroup* g = nullptr;
    bool new_group = true;
    uint32_t ad_start = 0;
    std::vector<uint16_t> seq;  // (the vertices since the last PRE: occurrence | ADC << 15)
    bool pend = false;          // (an A+D tag's PRE: PRIM `pend_prim` written, no vertices since)
    uint64_t pend_prim = 0;
    auto flush = [&]() {
        if (g == nullptr || seq.empty()) return;
        const bool strip = (g->prim & 7) == 4;
        const uint32_t n = static_cast<uint32_t>(seq.size());
        const uint32_t ntri = strip ? (n >= 3 ? n - 2 : 0) : n / 3;
        uint32_t run0 = 0, run_n = 0;
        auto end_run = [&]() {
            if (run_n == 0) return;
            TieStrip st;
            st.first = static_cast<uint32_t>(pl.vidx.size());
            st.n = strip ? run_n + 2 : 3 * run_n;
            const uint32_t i0 = strip ? run0 : 3 * run0;
            pl.vidx.append(seq.begin() + i0, seq.begin() + i0 + st.n);
            pl.strips.push_back(st);
            ++g->strip_n;
            run_n = 0;
        };
        for (uint32_t k = 0; k < ntri; ++k) {
            const uint32_t i = strip ? k : 3 * k;
            if ((seq[i + 2] & 0x8000u) != 0) {
                end_run();
                continue;
            }
            if (run_n == 0) run0 = k;
            ++run_n;
        }
        end_run();
        seq.clear();
    };
    uint32_t q = 0;
    for (const uint32_t pq : t.packets) {
        const uint32_t end = q + pq;
        if (end > t.slot.size()) return;
        while (q < end) {
            uint64_t lo, hi;
            std::memcpy(&lo, &t.skel[q * 16], 8);
            std::memcpy(&hi, &t.skel[q * 16 + 8], 8);
            const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg = ((lo >> 60) & 15) != 0 ? (lo >> 60) & 15 : 16;
            if (t.slot[q] >= 0 || (t.slot[q] == -2 && nreg > 8)) return;  // (a tag: the registers' words known)
            const bool pre = ((lo >> 46) & 1) != 0;
            const uint64_t prim = (lo >> 47) & 0x7ff;
            bool ad = flg == 0;
            for (uint32_t r = 0; r < nreg && ad; ++r) ad = ((hi >> (4 * r)) & 0xf) == 0xe;
            if (ad) {
                if (q + 1 + nloop * nreg > end) return;
                if (pre) {  // (PRIM by the tag: the queue anew, the vertices after it of this PRIM)
                    flush();
                    pend = true;
                    pend_prim = prim;
                    new_group = true;
                }
                for (uint32_t k = 1; k <= nloop * nreg; ++k) {
                    if (t.slot[q + k] >= 0) return;
                    uint64_t d;
                    std::memcpy(&d, &t.skel[(q + k) * 16], 8);
                    const uint32_t a = t.skel[(q + k) * 16 + 8];
                    if (a == 0x00) return;  // (PRIM by A+D: not here)
                    pl.ad.emplace_back(a, d);
                }
                if (nloop * nreg != 0) {
                    flush();
                    new_group = true;
                }
                q += 1 + nloop * nreg;
            } else if (flg == 0 && nreg == 3 && (hi & 0xfff) == 0x412) {
                if (q + 1 + 3ull * nloop > end) return;
                if (pre || pend) {
                    const uint64_t pr = pre ? prim : pend_prim;
                    if ((pr & 7) != 3 && (pr & 7) != 4) return;
                    flush();
                    pend = false;
                    if (new_group || g->prim != pr) {
                        pl.groups.emplace_back();
                        g = &pl.groups.back();
                        g->ad_first = ad_start;
                        g->ad_n = static_cast<uint32_t>(pl.ad.size()) - ad_start;
                        ad_start = static_cast<uint32_t>(pl.ad.size());
                        g->strip_first = static_cast<uint32_t>(pl.strips.size());
                        g->prim = pr;
                        new_group = false;
                    }
                } else if (new_group || g == nullptr) {
                    return;  // (the vertices going on with a queue from before the chunk, or after A+D writes)
                }
                for (uint32_t k = 0; k < nloop; ++k) {
                    const int32_t s0 = t.slot[q + 1 + k * 3];
                    if (s0 < 0 || s0 % 3 != 0 || t.slot[q + 2 + k * 3] != s0 + 1 || t.slot[q + 3 + k * 3] != s0 + 2) return;
                    seq.push_back(t.gv[static_cast<size_t>(s0 / 3)]);
                }
                q += 1 + 3 * nloop;
            } else {
                return;
            }
            if (((lo >> 15) & 1) != 0 && q != end) return;  // (EOP before the packet's end)
        }
    }
    flush();
    if (pl.groups.empty() || ad_start != pl.ad.size() || pend) return;
    pl.ok = true;
}

}  // namespace

TieSink g_tie_sink = nullptr;
TieInternHook g_tie_intern_hook = nullptr;
MobySink g_moby_sink = nullptr;
MobyBatch g_moby_batch = nullptr;
bool g_moby_fill_later = false;
MobyChunkHook g_moby_chunk_hook = nullptr;

int moby_draw_mode() {
    static const int mode = std::getenv("RAC2_MRP_MOBY_DRAW") != nullptr ? std::atoi(std::getenv("RAC2_MRP_MOBY_DRAW")) : 1;
    return mode;
}

int tie_mode() {
    static const int mode = std::getenv("RAC2_MRP_TIE") != nullptr ? std::atoi(std::getenv("RAC2_MRP_TIE")) : 1;
    return mode;
}
bool world_native_on() {
    static const bool on = [] {
        const char* r = std::getenv("RAC2_RENDERER");
        if (r == nullptr || std::string(r) != "mrp") return false;
        const char* e = std::getenv("RAC2_MRP_WORLD");
        return e == nullptr || (std::string(e) != "replica" && std::string(e) != "0");
    }();
    return on;
}
int shrub_mode() {
    static const int mode = std::getenv("RAC2_MRP_SHRUB") != nullptr ? std::atoi(std::getenv("RAC2_MRP_SHRUB")) : 1;
    return mode;
}

namespace {
// (under g_mu, its plan made, the template about to be kept) its geometry the first one's that has the same: the vectors shared, the
// packet's registers that are not its skeleton's in `patch`
void share_geometry(TieTemplate& tm) {
    const TieTemplate& t = tm;
    uint64_t h = fnv(0x9ae16a3b2f90404full, t.slot.data(), t.slot.size() * 4);
    h = fnv(h, t.gv.data(), t.gv.size() * 2);
    h = fnv(h, t.packets.data(), t.packets.size() * 4);
    h = fnv(h, &t.nocc, 4);
    for (const TieVertex& v : t.verts) {
        h = fnv(h, v.pos, 16);
        h = fnv(h, v.delta, 16);
        h = fnv(h, v.stq, 16);
        h = fnv(h, &v.morph, 4);
    }
    auto& list = g_geos[h];
    std::vector<std::pair<uint32_t, uint64_t>> patch;
    for (const TieTemplate* g : list) {
        if (g->moby != t.moby || g->nocc != t.nocc || g->plan.ok != t.plan.ok || g->plan.ad.size() != t.plan.ad.size()) continue;
        if (!same_bytes(g->slot, t.slot) || !same_bytes(g->gv, t.gv) || !same_bytes(g->packets, t.packets) || !same_bytes(g->verts, t.verts)) continue;
        // (the plan: the groups' bounds are their vertices')
        if (!same_bytes(g->plan.strips, t.plan.strips) || !same_bytes(g->plan.vidx, t.plan.vidx) || g->plan.groups.size() != t.plan.groups.size()) continue;
        bool ok = true;
        for (size_t i = 0; i < t.plan.groups.size() && ok; ++i) {
            const TieGroup &a = g->plan.groups[i], &b = t.plan.groups[i];
            ok = a.ad_first == b.ad_first && a.ad_n == b.ad_n && a.strip_first == b.strip_first && a.strip_n == b.strip_n && a.prim == b.prim;
        }
        if (!ok || !skel_diff(*g, t, patch)) continue;
        tm.geo = g;
        tm.verts = g->verts;
        tm.slot = g->slot;
        tm.gv = g->gv;
        tm.packets = g->packets;
        tm.skel = g->skel;
        tm.patch.assign(patch.begin(), patch.end());  // (its own size, no more)
        tm.plan.strips = g->plan.strips;
        tm.plan.vidx = g->plan.vidx;
        tm.plan.groups = g->plan.groups;
        tm.plan.ad.shrink_to_fit();
        return;
    }
    tm.geo = &tm;
    list.push_back(&tm);
}

const TieTemplate* keep(std::vector<TieOwner>& list, TieTemplate&& t) {
    list.emplace_back(new TieTemplate(std::move(t)));
    TieTemplate& k = *list.back();
    share_geometry(k);
    k.life.used.store(g_clock.load(std::memory_order_relaxed), std::memory_order_relaxed);
    if (k.geo != &k) {
        g_ring.push_back(&k);
    } else {
        g_counts.geometries.fetch_add(1, std::memory_order_relaxed);
        g_counts.geometry_bytes.fetch_add(geometry_bytes(k), std::memory_order_relaxed);
    }
    g_counts.made.fetch_add(1, std::memory_order_relaxed);
    g_counts.held_bytes.fetch_add(own_bytes(k), std::memory_order_relaxed);
    return &k;
}
// (under g_mu) the template of `list` with `t`'s contents, as if drawn now; null: none
const TieTemplate* find_kept(const std::vector<TieOwner>& list, const TieTemplate& t) {
    for (const auto& k : list)
        if (same(*k, t)) {
            k->life.used.store(g_clock.load(std::memory_order_relaxed), std::memory_order_relaxed);
            return k.get();
        }
    return nullptr;
}
}  // namespace

// ---- how long they are kept (template_life.h) ----

void (*g_tie_forget)(const TieDead& dead) = nullptr;
void (*g_shrub_forget)(const TieDead& dead) = nullptr;

void TieDelete::operator()(TieTemplate* t) const { delete t; }

TiePin::TiePin(const TieTemplate* t) : t_(t) {
    if (t_ != nullptr) t_->life.pins.fetch_add(1, std::memory_order_relaxed);
}
TiePin::~TiePin() {
    if (t_ != nullptr) t_->life.pins.fetch_sub(1, std::memory_order_relaxed);
}

void KnownTemplates::learn(uint64_t key, const TieTemplate* t, uint32_t start) {
    std::lock_guard<std::mutex> lock(m_);
    if (t->life.retired) return;
    if (all_.emplace(key, Known{t, start}).second) t->life.keys.push_back(key);
}
KnownTemplates::Known KnownTemplates::at(uint64_t key) const {
    std::lock_guard<std::mutex> lock(m_);
    const auto it = all_.find(key);
    return it != all_.end() ? it->second : Known{};
}
size_t KnownTemplates::size() const {
    std::lock_guard<std::mutex> lock(m_);
    return all_.size();
}
size_t KnownTemplates::bytes() const {
    std::lock_guard<std::mutex> lock(m_);
    return 2 * mem_of_nodes(all_);  // (mine_ is the game's thread's: taken as large as all_)
}
KnownTemplates::Known KnownTemplates::known(uint64_t key) {
    const auto it = mine_.find(key);
    if (it != mine_.end()) return it->second;
    const Known k = at(key);
    if (k.t != nullptr) mine_.emplace(key, k);
    return k;
}

void TemplateGrave::reap(uint64_t done) {
    while (!q_.empty() && q_.front().made <= done) {
        tie_free(std::move(q_.front().dead));
        q_.pop_front();
    }
}

TieCounts tie_counts() {
    const auto get = [](const std::atomic<uint64_t>& a) { return a.load(std::memory_order_relaxed); };
    TieCounts c;
    c.freed = get(g_counts.freed);
    c.made = get(g_counts.made);
    c.retired = get(g_counts.retired), c.restored = get(g_counts.restored);
    c.held = c.made - c.freed;
    c.held_bytes = get(g_counts.held_bytes), c.freed_bytes = get(g_counts.freed_bytes);
    c.geometries = get(g_counts.geometries), c.geometry_bytes = get(g_counts.geometry_bytes);
    return c;
}

void tie_used(const TieTemplate& t) {
    const uint32_t now = g_clock.load(std::memory_order_relaxed);
    if (t.life.used.load(std::memory_order_relaxed) != now) t.life.used.store(now, std::memory_order_relaxed);
    if (!g_drew.load(std::memory_order_relaxed)) g_drew.store(true, std::memory_order_relaxed);
}

bool tie_old(const TieTemplate& t) {
    if (tpl_keep() == 0) return false;
    // (signed: a stamp may be of a step this thread has not seen yet)
    const int32_t age = static_cast<int32_t>(g_clock.load(std::memory_order_relaxed) - t.life.used.load(std::memory_order_relaxed));
    return age > static_cast<int32_t>(tpl_keep() / tpl_unit());
}

std::unique_ptr<TieDead> tie_retire() {
    if (!g_drew.exchange(false, std::memory_order_relaxed)) return nullptr;
    static uint64_t frames = 0;
    ++frames;
    g_clock.store(static_cast<uint32_t>(frames / tpl_unit()), std::memory_order_relaxed);
    static const uint64_t stats = [] {
        const char* e = std::getenv("RAC2_MRP_TPL_STATS");
        return e != nullptr ? static_cast<uint64_t>(std::max(std::atol(e), 0l)) : uint64_t{0};
    }();
    if (stats != 0 && frames % stats == 0) {
        const TieCounts c = tie_counts();
        std::fprintf(stderr, "[mrp-templates] frame %" PRIu64 ": %" PRIu64 " held (%" PRIu64 " KB), %" PRIu64 " made, %" PRIu64 " freed (%" PRIu64
                             " KB), %" PRIu64 " on their way out, %" PRIu64 " put back; %" PRIu64 " geometries (%" PRIu64 " KB)\n",
                     frames, c.held, c.held_bytes >> 10, c.made, c.freed, c.freed_bytes >> 10, c.retired - c.restored - c.freed, c.restored, c.geometries,
                     c.geometry_bytes >> 10);
    }
    if (tpl_keep() == 0) return nullptr;
    std::unique_lock<std::mutex> lock(g_mu, std::try_to_lock);
    if (!lock.owns_lock()) return nullptr;  // (the VU1 stage making one: the next frame)
    std::unique_ptr<TieDead> dead;
    for (size_t n = std::min<size_t>(g_ring.size(), 64); n != 0 && !g_ring.empty(); --n) {
        if (g_hand >= g_ring.size()) g_hand = 0;
        TieTemplate* t = g_ring[g_hand];
        if (!tie_old(*t) || t->life.pins.load(std::memory_order_relaxed) != 0) {
            ++g_hand;
            continue;
        }
        g_ring[g_hand] = g_ring.back();
        g_ring.pop_back();
        const auto at = g_templates.find(t->hash);
        auto& list = at->second;
        const auto it = std::find_if(list.begin(), list.end(), [t](const auto& x) { return x.get() == t; });
        if (dead == nullptr) dead = std::make_unique<TieDead>();
        dead->push_back(std::move(*it));
        list.erase(it);
        if (list.empty()) g_templates.erase(at);
    }
    if (dead != nullptr) g_counts.retired.fetch_add(dead->size(), std::memory_order_relaxed);
    return dead;
}

void tie_vu_forget(TieDead& dead) {
    const auto pinned = std::partition(dead.begin(), dead.end(), [](const auto& t) { return t->life.pins.load(std::memory_order_relaxed) == 0; });
    if (pinned != dead.end()) {
        std::lock_guard<std::mutex> lock(g_mu);
        for (auto it = pinned; it != dead.end(); ++it) {
            g_ring.push_back(it->get());
            (*it)->life.used.store(g_clock.load(std::memory_order_relaxed), std::memory_order_relaxed);
            g_templates[(*it)->hash].push_back(std::move(*it));
            g_counts.restored.fetch_add(1, std::memory_order_relaxed);
        }
        dead.erase(pinned, dead.end());
    }
    if (g_tie_forget != nullptr) g_tie_forget(dead);
    if (g_shrub_forget != nullptr) g_shrub_forget(dead);
}

void tie_free(std::unique_ptr<TieDead> dead) {
    if (dead == nullptr) return;
    uint64_t bytes = 0;
    for (const auto& t : *dead) bytes += own_bytes(*t);
    const size_t n = dead->size();
    dead.reset();
    g_counts.freed.fetch_add(n, std::memory_order_relaxed);
    g_counts.held_bytes.fetch_sub(bytes, std::memory_order_relaxed);
    g_counts.freed_bytes.fetch_add(bytes, std::memory_order_relaxed);
}

const TieTemplate* tie_intern(TieTemplate&& t) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (const TieVertex& v : std::as_const(t.verts)) {
        h = fnv(h, v.pos, 16);
        h = fnv(h, v.delta, 16);
        h = fnv(h, v.stq, 16);
        h = fnv(h, &v.morph, 4);
    }
    h = fnv(h, t.skel.data(), t.skel.size());
    h = fnv(h, t.slot.data(), t.slot.size() * 4);
    t.hash = h;
    std::lock_guard<std::mutex> lock(g_mu);
    auto& list = g_templates[h];
    if (const TieTemplate* k = find_kept(list, t)) return k;
    t.id = ++g_ids;
    make_plan(t);
    if (world_native_on()) {  // (the world drawn natively: the geometry the class's exported packet's)
        WorldAssetRef r;
        if (world_asset_geometry(t, r)) t.asset_class = static_cast<int32_t>(r.id);
    }
    const TieTemplate* k = keep(list, std::move(t));
    if (g_tie_intern_hook != nullptr) g_tie_intern_hook(*k);
    return k;
}

const TieTemplate* moby_intern(TieTemplate&& t) {
    uint64_t h = 0x84222325cbf29ce4ull;
    h = fnv(h, t.skel.data(), t.skel.size());
    h = fnv(h, t.slot.data(), t.slot.size() * 4);
    h = fnv(h, t.gv.data(), t.gv.size() * 2);
    h = fnv(h, t.packets.data(), t.packets.size() * 4);
    h = fnv(h, &t.nocc, 4);
    t.moby = true;
    t.hash = h;
    std::lock_guard<std::mutex> lock(g_mu);
    auto& list = g_templates[h];
    if (const TieTemplate* k = find_kept(list, t)) return k;
    t.id = ++g_ids;
    make_moby_plan(t);
    return keep(list, std::move(t));
}

namespace {
// a moby chunk's occurrences worked out: per occurrence ST's s t q, XYZF2's x y z (FTOI4)
void moby_occs(const TieDraw& d, std::vector<uint32_t>& out) {
    const size_t n = d.t->nocc;
    out.resize(n * 6);
    for (size_t i = 0; i < n && i * 8 + 8 <= d.mv.size(); ++i) {
        const uint32_t* v = &d.mv[i * 8];
        moby_vertex(d.m, d.off, d.num, static_cast<uint8_t>(v[3]), _mm_loadu_si128(reinterpret_cast<const __m128i*>(v)),
                    _mm_loadu_si128(reinterpret_cast<const __m128i*>(v + 4)), &out[i * 6], &out[i * 6 + 3]);
    }
}
}  // namespace

void tie_expand(const TieInstance& in, uint8_t* out) {
    using namespace vun;
    const TieTemplate& t = *in.t;
    t.skel_copy(out);
    const I4 f = _mm_set1_epi32(static_cast<int>(in.factor));
    const size_t nq = t.slot.size();
    // (each vertex's three quadwords, then put at its slots)
    thread_local std::vector<uint32_t> vq;
    vq.resize(t.verts.size() * 8);
    for (size_t i = 0; i < t.verts.size(); ++i) {
        const TieVertex& v = t.verts[i];
        I4 pos = _mm_loadu_si128(reinterpret_cast<const __m128i*>(v.pos));
        if (v.morph) pos = tie_morph(pos, _mm_loadu_si128(reinterpret_cast<const __m128i*>(v.delta)), f);
        I4 st;
        tie_vertex(in.m, in.fog, pos, _mm_loadu_si128(reinterpret_cast<const __m128i*>(v.stq)), st, &vq[i * 8 + 4]);
        alignas(16) uint32_t s4[4];
        _mm_store_si128(reinterpret_cast<__m128i*>(s4), st);
        vq[i * 8 + 0] = s4[0];
        vq[i * 8 + 1] = s4[1];
        vq[i * 8 + 2] = s4[2];
        vq[i * 8 + 3] = 0;
    }
    for (size_t q = 0; q < nq; ++q) {
        const int32_t s = t.slot[q];
        if (s < 0) continue;
        const size_t v = static_cast<size_t>(s) / 3, k = static_cast<size_t>(s) % 3;
        uint8_t* d = out + q * 16;
        if (k == 0) std::memcpy(d, &vq[v * 8], 16);
        else if (k == 1) std::memcpy(d, &in.col[v * 4], 16);
        else std::memcpy(d, &vq[v * 8 + 4], 16);
    }
}

void tie_expand(const TieDraw& d, uint8_t* out) {
    if (d.t->moby) {
        const TieTemplate& t = *d.t;
        t.skel_copy(out);
        thread_local std::vector<uint32_t> oc;
        moby_occs(d, oc);
        const std::vector<uint32_t>& col = tie_col(d);
        for (size_t q = 0; q < t.slot.size(); ++q) {
            const int32_t s = t.slot[q];
            if (s < 0) continue;
            const uint32_t g = t.gv[static_cast<size_t>(s) / 3], o = g & 0x7fffu;
            uint32_t w[4];
            switch (s % 3) {
            case 0: w[0] = oc[o * 6], w[1] = oc[o * 6 + 1], w[2] = oc[o * 6 + 2], w[3] = 0; break;
            case 1:
                for (int k = 0; k < 4; ++k) w[k] = (col[o] >> (8 * k)) & 0xff;
                break;
            default: w[0] = oc[o * 6 + 3], w[1] = oc[o * 6 + 4], w[2] = oc[o * 6 + 5], w[3] = (g & 0x8000u) != 0 ? d.fog_adc : d.fog; break;
            }
            std::memcpy(out + q * 16, w, 16);
        }
        return;
    }
    thread_local TieInstance in;
    in.m = d.m;
    in.t = d.t;
    in.factor = d.factor;
    in.fog = d.fog;
    in.col.resize(d.col.size() * 4);
    for (size_t i = 0; i < d.col.size(); ++i)
        for (int k = 0; k < 4; ++k) in.col[i * 4 + static_cast<size_t>(k)] = (d.col[i] >> (8 * k)) & 0xff;
    tie_expand(in, out);
}

bool tie_w_bounds(const TieDraw& d, const TieGroup& g, double& lo, double& hi) {
    using vun::f_of;
    if (d.t->moby) return false;  // (a moby chunk's: every level)
    const double r[4] = {f_of(tie_lane(d.m.r0, 3)), f_of(tie_lane(d.m.r1, 3)), f_of(tie_lane(d.m.r2, 3)), f_of(tie_lane(d.m.r3c, 3))};
    bool any = false;
    auto box = [&](const double* blo, const double* bhi) {
        double a = r[3], b = r[3];
        for (int c = 0; c < 3; ++c) {
            const double x = r[c] * blo[c], y = r[c] * bhi[c];
            a += std::min(x, y);
            b += std::max(x, y);
        }
        lo = any ? std::min(lo, a) : a;
        hi = any ? std::max(hi, b) : b;
        any = true;
    };
    if (g.has_p) {
        const double blo[3] = {g.plo[0], g.plo[1], g.plo[2]}, bhi[3] = {g.phi[0], g.phi[1], g.phi[2]};
        box(blo, bhi);
    }
    if (g.has_m) {
        const double f = f_of(d.factor);
        double blo[3], bhi[3];
        for (int c = 0; c < 3; ++c) {
            const double x = f * g.mlo[c], y = f * g.mhi[c];
            blo[c] = std::min(x, y) + g.dlo[c];
            bhi[c] = std::max(x, y) + g.dhi[c];
        }
        box(blo, bhi);
    }
    if (!any || !std::isfinite(lo) || !std::isfinite(hi)) return false;
    const double m = (std::fabs(lo) + std::fabs(hi)) * 1e-4 + 1e-30;
    lo -= m;
    hi += m;
    return lo > 0.0 || hi < 0.0;
}

namespace {
// a moby chunk's occurrences' |Q| (ST's q only; a NaN as infinity)
void moby_occ_q(const TieDraw& d, std::vector<float>& oq) {
    const TieTemplate& t = *d.t;
    oq.assign(t.nocc, 0.0f);
    for (size_t i = 0; i < t.nocc && i * 8 + 8 <= d.mv.size(); ++i) {
        const uint32_t* v = &d.mv[i * 8];
        const uint8_t fl = static_cast<uint8_t>(v[3]);
        float q;
        moby_through(d.m, d.num, fl, _mm_loadu_si128(reinterpret_cast<const __m128i*>(v)), q);
        const float a = std::fabs(vun::f_of(moby_stq_q(_mm_loadu_si128(reinterpret_cast<const __m128i*>(v + 4)), fl, q)));
        oq[i] = std::isnan(a) ? std::numeric_limits<float>::infinity() : a;
    }
}
// group `g`'s least and greatest of `oq`; false: no vertices
bool group_q(const TiePlan& pl, const TieGroup& g, const std::vector<float>& oq, float& amin, float& amax) {
    float lo = std::numeric_limits<float>::infinity(), hi = 0.0f;
    bool any = false;
    for (uint32_t s = g.strip_first; s < g.strip_first + g.strip_n; ++s) {
        const TieStrip& sp = pl.strips[s];
        for (uint32_t k = sp.first; k < sp.first + sp.n; ++k) {
            const uint32_t o = pl.vidx[k] & 0x7fffu;
            if (o >= oq.size()) continue;
            lo = std::min(lo, oq[o]);
            hi = std::max(hi, oq[o]);
            any = true;
        }
    }
    amin = lo, amax = hi;
    return any;
}
}  // namespace

bool moby_group_q_early() {
    static const bool on = std::getenv("RAC2_MRP_MOBY_GROUP_Q") == nullptr || std::atoi(std::getenv("RAC2_MRP_MOBY_GROUP_Q")) != 0;
    return on;
}

void moby_groups_q(const TieDraw& d, std::vector<float>& out) {
    out.clear();
    if (d.t == nullptr || !d.t->moby || d.t->plan.groups.empty()) return;
    // (none when no group can be mipmapped -- its A+D list writes TEX1 for its first group and MXL 0 in every TEX1 --: the GS stage then
    // never asks; moby_native_fill's rule)
    const TiePlan& tp = d.t->plan;
    bool first = false, mxl = false;
    for (size_t i = 0; i < tp.ad.size(); ++i) {
        const auto& [reg, v] = tp.ad[i];
        if (reg != 0x14 && reg != 0x15) continue;
        if (i >= tp.groups[0].ad_first && i < tp.groups[0].ad_first + tp.groups[0].ad_n) first = true;
        mxl = mxl || ((v >> 2) & 7) != 0;
    }
    if (first && !mxl) return;
    thread_local std::vector<float> oq;
    moby_occ_q(d, oq);
    const TiePlan& pl = d.t->plan;
    out.resize(pl.groups.size() * 2);
    for (size_t g = 0; g < pl.groups.size(); ++g)
        if (!group_q(pl, pl.groups[g], oq, out[g * 2], out[g * 2 + 1])) out[g * 2] = 1.0f, out[g * 2 + 1] = 0.0f;
}

bool moby_group_q(const TieDraw& d, uint32_t group, float& amin, float& amax) {
    const TieTemplate& t = *d.t;
    const TiePlan& pl = t.plan;
    if (!t.moby || group >= pl.groups.size()) return false;
    if (d.group_q.size() == pl.groups.size() * 2) {  // (worked out where the record was handed on)
        amin = d.group_q[group * 2], amax = d.group_q[group * 2 + 1];
        return amax >= amin;
    }
    // (the occurrences' |Q|, once per chunk)
    thread_local uint64_t last = 0;
    thread_local std::vector<float> oq;
    if (last != d.serial || oq.size() != t.nocc) {
        last = d.serial;
        moby_occ_q(d, oq);
    }
    return group_q(pl, pl.groups[group], oq, amin, amax);
}

namespace {
// A world vertex before its divide: the world drawn natively keeps the instances that cross the camera's plane or the view's sides,
// and tie.vert hands their clip vectors on for the GPU to clip. Made here their triangles are clipped here: divided as they are, a
// vertex behind the camera lands anywhere and the GS's 16 bits wrap -- a triangle across the whole screen.
struct ClipVertex {
    float c[4];   // x y z w
    float st[3];  // s t q
    float rgba[4];
    uint8_t fog;
};
constexpr float kNearW = 0.125f;             // (the MRP's near plane: gs_core.cpp kMrpDepth)
constexpr float kGsSide = 65535.0f / 16.0f;  // (X and Y, 12.4)
constexpr int kClipPlanes = 5;
float clip_distance(const ClipVertex& v, int plane) {
    switch (plane) {
        case 0: return v.c[3] - kNearW;
        case 1: return v.c[0];
        case 2: return kGsSide * v.c[3] - v.c[0];
        case 3: return v.c[1];
        default: return kGsSide * v.c[3] - v.c[1];
    }
}
bool clip_inside(const ClipVertex& v) {
    for (int p = 0; p < kClipPlanes; ++p)
        if (!(clip_distance(v, p) >= 0.0f)) return false;
    return v.c[2] >= 0.0f && v.c[2] < 16777216.0f * v.c[3];  // (and its Z in XYZF2's 24 bits)
}
// The GS's Z from w: Z = a + b / w through the world's projection. A record of the game's clipping chain (chain b: the instances that
// cross the view's planes) has the clipper's z in its rows, z = w - 2 -- tie.vert does not read it, but the drawing takes a triangle
// whose Z is not its Q's for another projection's and puts it at its Z's depth: the far plane, behind everything.
struct WorldZ {
    double a = -478.0, b = 16776000.0;  // (level 7's; from each record of the other chain after)
};
WorldZ z_of_rows(const TieRows& m) {
    alignas(16) float r[4][4];
    _mm_store_si128(reinterpret_cast<__m128i*>(r[0]), m.r0);
    _mm_store_si128(reinterpret_cast<__m128i*>(r[1]), m.r1);
    _mm_store_si128(reinterpret_cast<__m128i*>(r[2]), m.r2);
    _mm_store_si128(reinterpret_cast<__m128i*>(r[3]), m.r3c);
    int i = 0;
    for (int k = 1; k < 3; ++k)
        if (std::fabs(r[k][3]) > std::fabs(r[i][3])) i = k;
    if (r[i][3] == 0.0f) return {0.0, 0.0};
    WorldZ z;
    z.a = static_cast<double>(r[i][2]) / r[i][3];
    z.b = r[3][2] - z.a * r[3][3];
    return z;
}
// A moby's clipping chunk (0x00a's: some of its vertices may lie behind the camera): tie_main.glsl clips it by the program's box, the
// clip vector times B+650 against its w. Made here its triangles are cut by the same planes, for the same reason as the world's
struct MobyClipVertex {
    float c[4];    // the clip vector
    float st[3];   // s t q, before Q
    float rgba[4];
    float fog;
    float d[7];    // the distances from the planes: in front of the camera, then the box's sides (all linear in c)
    bool twice;    // (s t q times Q twice)
};
struct MobyClip {
    float num, off[4];
    uint32_t fog_least;
    bool fog_vertex;
};
void moby_clip_vertex(const TieDraw& d, const float k[4], const uint32_t* v, uint32_t rgba, float fog, MobyClipVertex& o) {
    using namespace vun;
    float q;
    const uint8_t flags = static_cast<uint8_t>(v[3]);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(o.c), moby_through(d.m, d.num, flags, _mm_loadu_si128(reinterpret_cast<const __m128i*>(v)), q));
    for (int l = 0; l < 3; ++l) o.st[l] = static_cast<float>(static_cast<int32_t>(v[4 + l])) / 4096.0f;
    for (int l = 0; l < 4; ++l) o.rgba[l] = static_cast<float>((rgba >> (8 * l)) & 0xff);
    o.fog = fog;
    o.twice = (flags & kMobyQTwice) != 0;
    const float num = f_of(d.num), aw = (num * k[3] < 0.0f ? -1.0f : 1.0f) * o.c[3] * k[3];
    o.d[0] = o.c[3] / num - 1e-6f;
    for (int l = 0; l < 3; ++l) {
        o.d[1 + 2 * l] = aw - o.c[l] * k[l];
        o.d[2 + 2 * l] = aw + o.c[l] * k[l];
    }
}
bool moby_clip_inside(const MobyClipVertex& v) {
    for (const float x : v.d)
        if (!(x >= 0.0f)) return false;
    return true;
}
// (0x00a's fog: the vertex's w plus the offset's, between the least and 255)
float moby_clip_fog(const MobyClip& m, float w) { return std::min(std::max(w + m.off[3], vun::f_of(m.fog_least)), 255.0f); }
void clip_moby_triangle(const MobyClipVertex* const tri[3], const MobyClip& m, float ox, float oy, std::vector<gs::Vertex>& out) {
    constexpr int kPlanes = 7;
    MobyClipVertex a[3 + kPlanes], b[3 + kPlanes];
    int n = 3;
    for (int i = 0; i < 3; ++i) a[i] = *tri[i];
    for (int p = 0; p < kPlanes && n >= 3; ++p) {
        int c = 0;
        for (int i = 0; i < n; ++i) {
            const MobyClipVertex &u = a[i], &v = a[(i + 1) % n];
            if (u.d[p] >= 0.0f) b[c++] = u;
            if ((u.d[p] >= 0.0f) == (v.d[p] >= 0.0f)) continue;
            const float t = u.d[p] / (u.d[p] - v.d[p]);
            auto mix = [t](float x, float y) { return x + (y - x) * t; };
            MobyClipVertex& w = b[c++];
            for (int l = 0; l < 4; ++l) w.c[l] = mix(u.c[l], v.c[l]), w.rgba[l] = mix(u.rgba[l], v.rgba[l]);
            for (int l = 0; l < 3; ++l) w.st[l] = mix(u.st[l], v.st[l]);
            for (int l = 0; l < kPlanes; ++l) w.d[l] = mix(u.d[l], v.d[l]);
            w.d[p] = 0.0f;
            w.fog = mix(u.fog, v.fog);
            w.twice = u.twice;
        }
        n = c;
        std::copy(b, b + c, a);
    }
    if (n < 3) return;
    gs::Vertex o[3 + kPlanes];
    for (int i = 0; i < n; ++i) {
        const MobyClipVertex& v = a[i];
        const float q = m.num / v.c[3], sq = v.twice ? q * q : q;
        o[i].x = (std::clamp(v.c[0] * q + m.off[0], 0.0f, kGsSide) * 16.0f - ox) / 16.0f;
        o[i].y = (std::clamp(v.c[1] * q + m.off[1], 0.0f, kGsSide) * 16.0f - oy) / 16.0f;
        o[i].z = static_cast<uint32_t>(std::clamp(v.c[2] * q + m.off[2], 0.0f, 16777215.0f));
        o[i].s = v.st[0] * sq;
        o[i].t = v.st[1] * sq;
        o[i].q = v.st[2] * sq;
        o[i].r = static_cast<uint8_t>(v.rgba[0] + 0.5f);
        o[i].g = static_cast<uint8_t>(v.rgba[1] + 0.5f);
        o[i].b = static_cast<uint8_t>(v.rgba[2] + 0.5f);
        o[i].a = static_cast<uint8_t>(v.rgba[3] + 0.5f);
        o[i].fog = static_cast<uint8_t>(m.fog_vertex ? moby_clip_fog(m, v.c[3]) : v.fog);
    }
    for (int i = 1; i + 1 < n; ++i) {
        out.push_back(o[0]);
        out.push_back(o[i]);
        out.push_back(o[i + 1]);
    }
}
// the triangle clipped, its fan pushed to `out`
void clip_triangle(const ClipVertex* const tri[3], float ox, float oy, std::vector<gs::Vertex>& out) {
    ClipVertex a[3 + kClipPlanes], b[3 + kClipPlanes];
    int n = 3;
    for (int i = 0; i < 3; ++i) a[i] = *tri[i];
    for (int p = 0; p < kClipPlanes && n >= 3; ++p) {
        int m = 0;
        for (int i = 0; i < n; ++i) {
            const ClipVertex &u = a[i], &v = a[(i + 1) % n];
            const float du = clip_distance(u, p), dv = clip_distance(v, p);
            if (du >= 0.0f) b[m++] = u;
            if ((du >= 0.0f) == (dv >= 0.0f)) continue;
            const float t = du / (du - dv);
            ClipVertex& w = b[m++];
            for (int k = 0; k < 4; ++k) w.c[k] = u.c[k] + (v.c[k] - u.c[k]) * t;
            for (int k = 0; k < 3; ++k) w.st[k] = u.st[k] + (v.st[k] - u.st[k]) * t;
            for (int k = 0; k < 4; ++k) w.rgba[k] = u.rgba[k] + (v.rgba[k] - u.rgba[k]) * t;
            w.fog = u.fog;
        }
        n = m;
        std::copy(b, b + m, a);
    }
    if (n < 3) return;
    gs::Vertex o[3 + kClipPlanes];
    for (int i = 0; i < n; ++i) {
        const float q = 1.0f / std::max(a[i].c[3], kNearW);
        o[i].x = (std::clamp(a[i].c[0] * q, 0.0f, kGsSide) * 16.0f - ox) / 16.0f;
        o[i].y = (std::clamp(a[i].c[1] * q, 0.0f, kGsSide) * 16.0f - oy) / 16.0f;
        // (not cut to XYZF2's 24 bits: the drawing takes a triangle whose Q is not what its Z says for another projection's, and its
        // depth from Z then -- near the camera Z passes them)
        o[i].z = static_cast<uint32_t>(std::clamp(a[i].c[2] * q, 0.0f, 4294967040.0f));
        o[i].s = a[i].st[0] * q;
        o[i].t = a[i].st[1] * q;
        o[i].q = a[i].st[2] * q;
        o[i].r = static_cast<uint8_t>(a[i].rgba[0] + 0.5f);
        o[i].g = static_cast<uint8_t>(a[i].rgba[1] + 0.5f);
        o[i].b = static_cast<uint8_t>(a[i].rgba[2] + 0.5f);
        o[i].a = static_cast<uint8_t>(a[i].rgba[3] + 0.5f);
        o[i].fog = a[i].fog;
    }
    for (int i = 1; i + 1 < n; ++i) {
        out.push_back(o[0]);
        out.push_back(o[i]);
        out.push_back(o[i + 1]);
    }
}
}  // namespace

void tie_triangles(const TieDraw& d, uint32_t group, uint64_t xyoffset, bool flat, std::vector<gs::Vertex>& out) {
    using namespace vun;
    const TieTemplate& t = *d.t;
    const TiePlan& pl = t.plan;
    out.clear();
    if (group >= pl.groups.size()) return;
    // (the template's vertices, once per instance)
    thread_local uint64_t last = 0;
    thread_local std::vector<gs::Vertex> vx;
    // (the world's drawn natively: the vertices before the divide, and whether each is in front of the camera and in the GS's window)
    // (not under RAC2_MRP_TIE_VERIFY, which compares the GS's positions corner by corner)
    static const bool verify = std::getenv("RAC2_MRP_TIE_VERIFY") != nullptr;
    const bool native = !t.moby && !verify && world_native_on();
    thread_local std::vector<ClipVertex> cv;
    thread_local std::vector<uint8_t> in;
    // (a moby's clipping chunk: its vertices before the divide too, and the triangles 0x00a does not draw left out, as the GPU's draw does)
    const MobyNativeChunk* const chunk = t.moby && !verify && d.native != nullptr && d.native->clip ? d.native.get() : nullptr;
    const bool mclip = chunk != nullptr && !chunk->inside && std::isfinite(f_of(d.num)) && f_of(d.num) != 0.0f;
    thread_local std::vector<MobyClipVertex> mv;
    MobyClip mc{};
    if (chunk != nullptr) {
        mc.num = f_of(d.num);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(mc.off), d.off);
        mc.fog_least = chunk->fog_least;
        mc.fog_vertex = chunk->fog_vertex;
    }
    const float ox = static_cast<float>(xyoffset & 0xffff), oy = static_cast<float>((xyoffset >> 32) & 0xffff);
    if (t.moby && (last != d.serial || vx.size() != t.nocc * 2)) {  // (a moby chunk's: per occurrence, without ADC and with)
        last = d.serial;
        thread_local std::vector<uint32_t> oc;
        moby_occs(d, oc);
        vx.resize(t.nocc * 2);
        const std::vector<uint32_t>& col = tie_col(d);
        float k[4] = {};
        if (chunk != nullptr) {
            for (int l = 0; l < 4; ++l) k[l] = f_of(chunk->clip_scale[l]);
            mv.resize(t.nocc), in.resize(t.nocc);
        }
        for (size_t i = 0; i < t.nocc; ++i) {
            gs::Vertex& o = vx[i];
            o = gs::Vertex{};
            o.s = f_of(oc[i * 6]);
            o.t = f_of(oc[i * 6 + 1]);
            o.q = f_of(oc[i * 6 + 2]);
            const uint32_t c = col[i];
            o.r = c & 0xff;
            o.g = (c >> 8) & 0xff;
            o.b = (c >> 16) & 0xff;
            o.a = (c >> 24) & 0xff;
            o.x = (static_cast<float>(oc[i * 6 + 3] & 0xffff) - ox) / 16.0f;
            o.y = (static_cast<float>(oc[i * 6 + 4] & 0xffff) - oy) / 16.0f;
            o.z = (oc[i * 6 + 5] >> 4) & 0xffffff;
            o.fog = static_cast<uint8_t>((d.fog >> 4) & 0xff);
            if (chunk != nullptr) {
                moby_clip_vertex(d, k, &d.mv[i * 8], c, o.fog, mv[i]);
                in[i] = moby_clip_inside(mv[i]);
                if (mc.fog_vertex) o.fog = static_cast<uint8_t>(moby_clip_fog(mc, mv[i].c[3]));
            }
            vx[t.nocc + i] = o;
            if (chunk == nullptr || !mc.fog_vertex) vx[t.nocc + i].fog = static_cast<uint8_t>((d.fog_adc >> 4) & 0xff);
        }
    } else if (!t.moby && (last != d.serial || vx.size() != t.verts.size())) {
        last = d.serial;
        vx.resize(t.verts.size());
        thread_local WorldZ world_z;
        bool clipper_z = false;
        if (native) {
            cv.resize(t.verts.size()), in.resize(t.verts.size());
            const WorldZ z = z_of_rows(d.m);
            clipper_z = !(z.b > 65536.0);
            if (!clipper_z) world_z = z;
        }
        const I4 f = _mm_set1_epi32(static_cast<int>(d.factor));
        for (size_t i = 0; i < t.verts.size(); ++i) {
            const TieVertex& v = t.verts[i];
            I4 pos = _mm_loadu_si128(reinterpret_cast<const __m128i*>(v.pos));
            if (v.morph) pos = tie_morph(pos, _mm_loadu_si128(reinterpret_cast<const __m128i*>(v.delta)), f);
            I4 st;
            alignas(16) uint32_t xyzf[4];
            tie_vertex(d.m, d.fog, pos, _mm_loadu_si128(reinterpret_cast<const __m128i*>(v.stq)), st, xyzf);
            alignas(16) uint32_t s4[4];
            _mm_store_si128(reinterpret_cast<__m128i*>(s4), st);
            gs::Vertex& o = vx[i];
            o = gs::Vertex{};
            o.s = f_of(s4[0]);
            o.t = f_of(s4[1]);
            o.q = f_of(s4[2]);
            const uint32_t c = i < d.col.size() ? d.col[i] : 0;
            o.r = c & 0xff;
            o.g = (c >> 8) & 0xff;
            o.b = (c >> 16) & 0xff;
            o.a = (c >> 24) & 0xff;
            o.x = (static_cast<float>(xyzf[0] & 0xffff) - ox) / 16.0f;
            o.y = (static_cast<float>(xyzf[1] & 0xffff) - oy) / 16.0f;
            o.z = (xyzf[2] >> 4) & 0xffffff;
            o.fog = static_cast<uint8_t>((xyzf[3] >> 4) & 0xff);
            if (native) {
                ClipVertex& k = cv[i];
                _mm_storeu_si128(reinterpret_cast<__m128i*>(k.c), tie_clip(d.m, pos));
                for (int c2 = 0; c2 < 3; ++c2) k.st[c2] = copf(f_of(v.stq[c2]));
                k.rgba[0] = o.r, k.rgba[1] = o.g, k.rgba[2] = o.b, k.rgba[3] = o.a;
                k.fog = o.fog;
                if (clipper_z) {
                    k.c[2] = static_cast<float>(world_z.a * k.c[3] + world_z.b);
                    o.z = static_cast<uint32_t>(std::clamp(k.c[2] / std::max(k.c[3], kNearW), 0.0f, 16777215.0f));
                }
                in[i] = clip_inside(k);
            }
        }
    }
    const TieGroup& g = pl.groups[group];
    const bool strip = (g.prim & 7) == 4;
    const std::vector<uint32_t>* const cull = chunk != nullptr && !chunk->cull.empty() ? &chunk->cull : nullptr;
    uint32_t tri_at = 0;  // (the triangle's place in the plan, the cull bits' order)
    if (cull != nullptr)
        for (uint32_t gi = 0; gi < group; ++gi) {
            const TieGroup& h = pl.groups[gi];
            for (uint32_t s = h.strip_first; s < h.strip_first + h.strip_n; ++s) tri_at += (h.prim & 7) == 4 ? pl.strips[s].n - 2 : pl.strips[s].n / 3;
        }
    for (uint32_t s = g.strip_first; s < g.strip_first + g.strip_n; ++s) {
        const TieStrip& sp = pl.strips[s];
        const uint16_t* ix = &pl.vidx[sp.first];
        const uint32_t ntri = strip ? sp.n - 2 : sp.n / 3;
        for (uint32_t k = 0; k < ntri; ++k) {
            const uint32_t i = strip ? k : 3 * k;
            const size_t at = out.size();
            if (cull != nullptr) {
                const uint32_t x = tri_at++;
                if (x / 32 < cull->size() && (((*cull)[x / 32] >> (x % 32)) & 1u) != 0) continue;
            }
            if (mclip) {
                const uint16_t j[3] = {static_cast<uint16_t>(ix[i] & 0x7fffu), static_cast<uint16_t>(ix[i + 1] & 0x7fffu), static_cast<uint16_t>(ix[i + 2] & 0x7fffu)};
                if (!(in[j[0]] && in[j[1]] && in[j[2]])) {
                    MobyClipVertex v[3] = {mv[j[0]], mv[j[1]], mv[j[2]]};
                    if (flat)
                        for (int l = 0; l < 2; ++l) std::copy(v[2].rgba, v[2].rgba + 4, v[l].rgba);
                    const MobyClipVertex* const tri[3] = {&v[0], &v[1], &v[2]};
                    clip_moby_triangle(tri, mc, ox, oy, out);
                    continue;
                }
            }
            if (native && !(in[ix[i]] && in[ix[i + 1]] && in[ix[i + 2]])) {
                ClipVertex v[3] = {cv[ix[i]], cv[ix[i + 1]], cv[ix[i + 2]]};
                if (flat)
                    for (int j = 0; j < 2; ++j) std::copy(v[2].rgba, v[2].rgba + 4, v[j].rgba);
                const ClipVertex* const tri[3] = {&v[0], &v[1], &v[2]};
                clip_triangle(tri, ox, oy, out);
                continue;
            }
            // (a moby chunk's: occurrence | ADC << 15)
            auto at_ = [&](uint16_t v) -> const gs::Vertex& { return t.moby ? vx[(v & 0x7fffu) + ((v & 0x8000u) != 0 ? t.nocc : 0)] : vx[v]; };
            out.push_back(at_(ix[i]));
            out.push_back(at_(ix[i + 1]));
            out.push_back(at_(ix[i + 2]));
            if (flat)
                for (size_t j = at; j < at + 2; ++j) {
                    out[j].r = out[at + 2].r;
                    out[j].g = out[at + 2].g;
                    out[j].b = out[at + 2].b;
                    out[j].a = out[at + 2].a;
                }
        }
    }
}

}  // namespace rac2::mrp
