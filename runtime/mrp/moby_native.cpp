// See moby_native.h.
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/tie_mrp.h>

#if defined(__aarch64__) || defined(__arm64__)
#include <sse2neon.h>  // (_mm_getcsr / _mm_setcsr: the FPCR's rounding and flush-to-zero)
#else
#include <emmintrin.h>
#include <xmmintrin.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace rac2::mrp {

MobyNativeAt g_moby_native_at = nullptr;

bool moby_native_on() {
    static const bool on = [] {
        const char* r = std::getenv("RAC2_RENDERER");
        if (r == nullptr || std::string(r) != "mrp" || moby_draw_mode() != 1 || moby_mode() != 1) return false;
        const char* e = std::getenv("RAC2_MRP_MOBYS");
        return e == nullptr || (std::string(e) != "replica" && std::string(e) != "0");
    }();
    return on;
}

MobyNativeMoby* moby_native_at(uint32_t a) { return g_moby_native_at != nullptr ? g_moby_native_at(a) : nullptr; }

namespace {
// (the VU1 stage's thread) the moby marked last and its next part
std::shared_ptr<const MobyNativeMoby> g_current, g_next;
uint32_t g_part = 0, g_before = 0;
uint32_t g_chunk = 0;  // (the starts since the current moby's mark: its chunks in the chain's order)
MobyNativeCounts g_counts;
}  // namespace

void moby_native_mark(MobyNativeMoby* m) {
    if (g_next != nullptr) {  // (a mark before the one waiting started: that one now)
        g_current = std::move(g_next);
        g_part = 0;
        g_chunk = 0;
    }
    g_before = m->starts_before;
    if (g_before != 0) {
        g_next.reset(m);
    } else {
        g_current.reset(m);
        g_part = 0;
        g_chunk = 0;
    }
    g_counts.marks.fetch_add(1, std::memory_order_relaxed);
}

const MobyNativeMoby* moby_native_start(uint32_t& part) {
    if (g_next != nullptr && g_before-- == 0) {
        g_current = std::move(g_next);
        g_part = 0;
        g_chunk = 0;
    }
    part = g_part;
    ++g_chunk;
    return g_current.get();
}

uint32_t moby_native_chunk() { return g_chunk - 1; }

void moby_native_cursor(std::shared_ptr<const MobyNativeMoby> m, uint32_t part, uint32_t chunk) {
    g_next.reset();
    g_before = 0;
    g_current = std::move(m);
    g_part = part;
    g_chunk = chunk;
}

void moby_native_matched() { ++g_part; }

MobyNativeCounts& moby_native_counts() { return g_counts; }

namespace {
// a native chunk's occurrences skinned (and, `colours`, lit) as the shader does it, into `mv` / `col` (TieDraw::mv's layout)
void skin_into(const TieDraw& d, std::vector<uint32_t>& mv, std::vector<uint32_t>& col, bool colours) {
    const MobyNativeChunk* c = d.native.get();
    if (c == nullptr || c->skin == nullptr || c->skin->normals == nullptr) return;
    const MobyNativeSkin& k = *c->skin;
    // (the EE's rounding while this runs: toward zero, denormals flushed -- MXCSR RC 11, FTZ, DAZ -- as the game's thread runs the
    // reference, moby_mrp.cpp)
    const unsigned csr = _mm_getcsr();
    _mm_setcsr((csr & ~0x6000u) | 0x6000u | 0x8040u);
    const uint32_t nj = static_cast<uint32_t>(k.joints.size() / 16);
    const size_t n = std::min(mv.size() / 8, c->geom().size() / 8);
    for (size_t i = 0; i < n; ++i) {
        const uint32_t* g = &c->geom()[i * 8];
        if ((g[3] & MobyNativeSlot::kFromMemory) != 0) continue;
        const uint32_t nn = (g[3] >> 16) & 15;
        const uint32_t jt[3] = {g[4] & 0xff, (g[4] >> 8) & 0xff, (g[4] >> 16) & 0xff};
        // (four lanes, each lane's operations the scalar ones in their order: the matrix's rows, M[j0] w0 + M[j1] w1 (+ M[j2] w2),
        // then ((R0 x + R1 y) + R2 z) + R3 truncated to 16 bits)
        auto row = [&](uint32_t j, int r) { return j < nj ? _mm_loadu_ps(&k.joints[j * 16 + 4 * r]) : _mm_setzero_ps(); };
        __m128 rw[4];
        if (nn == 1) {
            for (int r = 0; r < 4; ++r) rw[r] = row(jt[0], r);
        } else {
            const __m128 w0 = _mm_set1_ps(static_cast<float>(g[5] & 0xff) * (1.0f / 4096.0f) * 16.0f);
            const __m128 w1 = _mm_set1_ps(static_cast<float>((g[5] >> 8) & 0xff) * (1.0f / 4096.0f) * 16.0f);
            const __m128 w2 = _mm_set1_ps(static_cast<float>((g[5] >> 16) & 0xff) * (1.0f / 4096.0f) * 16.0f);
            for (int r = 0; r < 4; ++r) {
                __m128 a = _mm_add_ps(_mm_mul_ps(row(jt[0], r), w0), _mm_mul_ps(row(jt[1], r), w1));
                if (nn == 3) a = _mm_add_ps(a, _mm_mul_ps(row(jt[2], r), w2));
                rw[r] = a;
            }
        }
        __m128 a = _mm_mul_ps(rw[0], _mm_set1_ps(static_cast<float>(static_cast<int32_t>(g[0]))));
        a = _mm_add_ps(a, _mm_mul_ps(rw[1], _mm_set1_ps(static_cast<float>(static_cast<int32_t>(g[1])))));
        a = _mm_add_ps(a, _mm_mul_ps(rw[2], _mm_set1_ps(static_cast<float>(static_cast<int32_t>(g[2])))));
        alignas(16) int32_t pi[4];
        _mm_store_si128(reinterpret_cast<__m128i*>(pi), _mm_cvttps_epi32(_mm_add_ps(a, rw[3])));
        for (int l = 0; l < 3; ++l) mv[i * 8 + l] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(pi[l])));
        if (!colours || i >= col.size()) continue;
        float m[16];
        for (int r = 0; r < 4; ++r) _mm_storeu_ps(&m[4 * r], rw[r]);
        if (((g[3] >> 20) & 1) != 0) {
            col[i] = k.flat;
            continue;
        }
        const float* ta = &(*k.normals)[2 * (g[3] & 0xff)];
        const float* te = &(*k.normals)[2 * ((g[3] >> 8) & 0xff)];
        const float nx = ta[0] * te[0], ny = ta[1] * te[0], nw = te[1];
        float nv[3];
        for (int l = 0; l < 3; ++l) {
            float a = m[0 + l] * nx;
            a = a + m[4 + l] * ny;
            nv[l] = a + m[8 + l] * nw;
        }
        float len2 = nv[0] * nv[0] + nv[1] * nv[1];
        len2 = len2 + nv[2] * nv[2];
        const float qn = len2 > 0.0f ? 1.0f / std::sqrt(len2) : 3.4028235e38f;
        float dd[4];
        for (int l = 0; l < 4; ++l) {
            float a = k.light[0][l] * nv[0];
            a = a + k.light[1][l] * nv[1];
            dd[l] = a + k.light[2][l] * nv[2];
            dd[l] = std::max(dd[l], dd[l] * -std::fabs(k.light[6][l]));
        }
        uint32_t out = 0;
        for (int l = 0; l < 4; ++l) {
            float a = k.light[3][l] * dd[0];
            a = a + k.light[4][l] * dd[1];
            a = a + k.light[5][l] * dd[2];
            const float cc = (a == 0.0f ? 0.0f : a * qn) + k.light[7][l] * 1.0f;
            uint32_t bits;
            std::memcpy(&bits, &cc, 4);
            const int32_t pr = std::clamp(static_cast<int32_t>(static_cast<int16_t>(bits & 0xffff)) * 0x80, -32768, 32767);
            out |= static_cast<uint32_t>((pr >> 7) & 0xff) << (8 * l);
        }
        col[i] = out;
    }
    _mm_setcsr(csr);
}
}  // namespace

void moby_native_cpu(const TieDraw& d, std::vector<uint32_t>& mv, std::vector<uint32_t>& col) {
    mv = d.mv;
    col = d.col;
    skin_into(d, mv, col, true);
}

void moby_native_fill(TieDraw& d) {
    const MobyNativeChunk* c = d.native.get();
    if (c == nullptr || c->skin == nullptr) return;
    uint8_t lit = 0;
    const bool alpha = light_alpha(c->skin->light, lit);
    // (the positions only where a group may be mipmapped -- the GS stage picks its levels by the vertices' Q --: the chunk's A+D list
    // writes TEX1 with MXL above 0, or its first group's writes no TEX1 -- the state before the chunk's --)
    bool mip = true;
    if (d.t != nullptr && alpha && !d.t->plan.groups.empty()) {
        const TieGroup& g0 = d.t->plan.groups[0];
        bool first = false, mxl = false;
        for (size_t i = 0; i < d.t->plan.ad.size(); ++i) {
            const auto& [reg, v] = d.t->plan.ad[i];
            if (reg != 0x14 && reg != 0x15) continue;
            if (i >= g0.ad_first && i < g0.ad_first + g0.ad_n) first = true;
            mxl = mxl || ((v >> 2) & 7) != 0;
        }
        mip = !first || mxl;
    }
    if (mip || !alpha) skin_into(d, d.mv, d.col, !alpha);  // (the colours lit only where the alpha depends on the normal: not met)
    if (!alpha) return;
    const size_t n = std::min(d.col.size(), c->geom().size() / 8);
    for (size_t i = 0; i < n; ++i) {
        const uint32_t g3 = c->geom()[i * 8 + 3];
        if ((g3 & MobyNativeSlot::kFromMemory) != 0) continue;  // (the record's own)
        const uint32_t a = ((g3 >> 20) & 1) != 0 ? c->skin->flat >> 24 : lit;
        d.col[i] = (d.col[i] & 0x00ffffffu) | a << 24;
    }
}

void moby_native_fill_check(const TieDraw& d) {
    static std::atomic<uint64_t> occ{0}, bad{0};
    static const bool once = (std::atexit([] {
                                  std::fprintf(stderr, "[mrp-mobys] fill check: %llu occurrences, %llu different\n", static_cast<unsigned long long>(occ.load()),
                                               static_cast<unsigned long long>(bad.load()));
                              }),
                              true);
    (void)once;
    if (d.native == nullptr || d.native->skipped) return;
    thread_local std::vector<uint32_t> mv, col;
    mv = d.mv, col = d.col;
    skin_into(d, mv, col, true);
    const size_t n = std::min(mv.size() / 8, d.native->geom().size() / 8);
    for (size_t i = 0; i < n; ++i) {
        if ((d.native->geom()[i * 8 + 3] & MobyNativeSlot::kFromMemory) != 0) continue;
        ++occ;
        if (std::memcmp(&mv[i * 8], &d.mv[i * 8], 12) != 0 || (i < col.size() && col[i] != d.col[i])) {
            if (bad++ < 10)
                std::fprintf(stderr, "[mrp-mobys] fill check: occurrence %zu: %d %d %d %08x, the skinning's %d %d %d %08x\n", i, static_cast<int>(mv[i * 8]),
                             static_cast<int>(mv[i * 8 + 1]), static_cast<int>(mv[i * 8 + 2]), col[i], static_cast<int>(d.mv[i * 8]), static_cast<int>(d.mv[i * 8 + 1]),
                             static_cast<int>(d.mv[i * 8 + 2]), d.col[i]);
        }
    }
}

void moby_native_report() {
    const MobyNativeCounts& c = g_counts;
    static std::atomic<bool> said{false};
    if (c.chunks.load() == 0 || said.exchange(true)) return;
    std::fprintf(stderr,
                 "[mrp-mobys] %llu marks; %llu chunks: %llu drawn natively (%llu of them clipping starts), left to the records: %llu outside a "
                 "marked moby, %llu of a moby without its pose (a shadow mesh's record, or not skinned), %llu past its parts, %llu a part not resolved, %llu no template; "
                 "%llu occurrences not sent by their part (VU1's memory's); %llu not drawn (the skinning skipped, not resolved); a skipped moby's chunks "
                 "past its parts %llu, between them %llu; parts sent again %llu; clipping chunks drawn from the chain's vertices %llu (%llu with a vertex to clip, %llu with triangles 0x00a's clipper rejects, %llu its back faces)\n",
                 static_cast<unsigned long long>(c.marks.load()), static_cast<unsigned long long>(c.chunks.load()),
                 static_cast<unsigned long long>(c.native.load()), static_cast<unsigned long long>(c.clip.load()),
                 static_cast<unsigned long long>(c.no_moby.load()), static_cast<unsigned long long>(c.no_pose.load()),
                 static_cast<unsigned long long>(c.no_part.load()),
                 static_cast<unsigned long long>(c.unresolved.load()), static_cast<unsigned long long>(c.no_template.load()),
                 static_cast<unsigned long long>(c.from_memory.load()), static_cast<unsigned long long>(c.dropped.load()),
                 static_cast<unsigned long long>(c.past_skipped.load()), static_cast<unsigned long long>(c.other_skipped.load()),
                 static_cast<unsigned long long>(c.repeats.load()), static_cast<unsigned long long>(c.clip_data.load()), static_cast<unsigned long long>(c.clip_clipped.load()),
                 static_cast<unsigned long long>(c.clip_culled.load()), static_cast<unsigned long long>(c.clip_backface.load()));
}

}  // namespace rac2::mrp
