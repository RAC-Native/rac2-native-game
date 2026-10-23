#include <runtime/mrp/tie_mrp.h>

#include <runtime/gs/gs_emu.h>

#include <algorithm>
#include <cmath>

#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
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

}  // namespace

TieSink g_tie_sink = nullptr;

int tie_mode() {
    static const int mode = std::getenv("RAC2_MRP_TIE") != nullptr ? std::atoi(std::getenv("RAC2_MRP_TIE")) : 1;
    return mode;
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
    list.push_back(std::make_unique<TieTemplate>(std::move(t)));
    return list.back().get();
}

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
    if (last != d.serial || vx.size() != t.verts.size()) {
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
            out.push_back(vx[ix[i]]);
            out.push_back(vx[ix[i + 1]]);
            out.push_back(vx[ix[i + 2]]);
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
