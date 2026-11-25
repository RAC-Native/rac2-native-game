#include <runtime/mrp/tie_mrp.h>

#include <runtime/gs/gs_emu.h>
#include <runtime/mrp/world_assets.h>

#include <algorithm>
#include <cmath>

#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace rac2::mrp {

namespace {

std::mutex g_mu;
std::unordered_map<uint64_t, std::vector<std::unique_ptr<TieTemplate>>> g_templates;
uint32_t g_ids = 0;

uint64_t fnv(uint64_t h, const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

bool same(const TieTemplate& a, const TieTemplate& b) {
    if (a.verts.size() != b.verts.size() || a.skel != b.skel || a.slot != b.slot) return false;
    if (a.moby != b.moby || a.nocc != b.nocc || a.gv != b.gv || a.packets != b.packets) return false;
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
            pl.vidx.insert(pl.vidx.end(), seq.begin() + i0, seq.begin() + i0 + st.n);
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

const TieTemplate* tie_intern(TieTemplate&& t) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (const TieVertex& v : t.verts) {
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
    for (const auto& k : list)
        if (same(*k, t)) return k.get();
    t.id = ++g_ids;
    make_plan(t);
    if (world_native_on()) {  // (the world drawn natively: the geometry the class's exported packet's)
        WorldAssetRef r;
        if (world_asset_geometry(t, r)) t.asset_class = static_cast<int32_t>(r.id);
    }
    list.push_back(std::make_unique<TieTemplate>(std::move(t)));
    if (g_tie_intern_hook != nullptr) g_tie_intern_hook(*list.back());
    return list.back().get();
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
    for (const auto& k : list)
        if (same(*k, t)) return k.get();
    t.id = ++g_ids;
    make_moby_plan(t);
    list.push_back(std::make_unique<TieTemplate>(std::move(t)));
    return list.back().get();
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
    std::memcpy(out, t.skel.data(), t.skel.size());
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
        std::memcpy(out, t.skel.data(), t.skel.size());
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

void tie_triangles(const TieDraw& d, uint32_t group, uint64_t xyoffset, bool flat, std::vector<gs::Vertex>& out) {
    using namespace vun;
    const TieTemplate& t = *d.t;
    const TiePlan& pl = t.plan;
    out.clear();
    if (group >= pl.groups.size()) return;
    // (the template's vertices, once per instance)
    thread_local uint64_t last = 0;
    thread_local std::vector<gs::Vertex> vx;
    const float ox = static_cast<float>(xyoffset & 0xffff), oy = static_cast<float>((xyoffset >> 32) & 0xffff);
    if (t.moby && (last != d.serial || vx.size() != t.nocc * 2)) {  // (a moby chunk's: per occurrence, without ADC and with)
        last = d.serial;
        thread_local std::vector<uint32_t> oc;
        moby_occs(d, oc);
        vx.resize(t.nocc * 2);
        const std::vector<uint32_t>& col = tie_col(d);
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
            vx[t.nocc + i] = o;
            vx[t.nocc + i].fog = static_cast<uint8_t>((d.fog_adc >> 4) & 0xff);
        }
    } else if (!t.moby && (last != d.serial || vx.size() != t.verts.size())) {
        last = d.serial;
        vx.resize(t.verts.size());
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
        }
    }
    const TieGroup& g = pl.groups[group];
    const bool strip = (g.prim & 7) == 4;
    for (uint32_t s = g.strip_first; s < g.strip_first + g.strip_n; ++s) {
        const TieStrip& sp = pl.strips[s];
        const uint16_t* ix = &pl.vidx[sp.first];
        const uint32_t ntri = strip ? sp.n - 2 : sp.n / 3;
        for (uint32_t k = 0; k < ntri; ++k) {
            const uint32_t i = strip ? k : 3 * k;
            const size_t at = out.size();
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
