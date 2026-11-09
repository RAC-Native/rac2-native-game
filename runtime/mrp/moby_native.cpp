// See moby_native.h.
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/tie_mrp.h>

#if defined(__aarch64__) || defined(__arm64__)
#include <sse2neon.h>  // (_mm_getcsr / _mm_setcsr: the FPCR's rounding and flush-to-zero)
#else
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
MobyNativeCounts g_counts;
}  // namespace

void moby_native_mark(MobyNativeMoby* m) {
    if (g_next != nullptr) {  // (a mark before the one waiting started: that one now)
        g_current = std::move(g_next);
        g_part = 0;
    }
    g_before = m->starts_before;
    if (g_before != 0) {
        g_next.reset(m);
    } else {
        g_current.reset(m);
        g_part = 0;
    }
    g_counts.marks.fetch_add(1, std::memory_order_relaxed);
}

const MobyNativeMoby* moby_native_start(uint32_t& part) {
    if (g_next != nullptr && g_before-- == 0) {
        g_current = std::move(g_next);
        g_part = 0;
    }
    part = g_part;
    return g_current.get();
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
    auto joint = [&](uint32_t j, int r, int l) { return j < nj ? k.joints[j * 16 + 4 * r + l] : 0.0f; };
    const size_t n = std::min(mv.size() / 8, c->geom.size() / 8);
    for (size_t i = 0; i < n; ++i) {
        const uint32_t* g = &c->geom[i * 8];
        if ((g[3] & MobyNativeSlot::kFromMemory) != 0) continue;
        const uint32_t nn = (g[3] >> 16) & 15;
        const uint32_t jt[3] = {g[4] & 0xff, (g[4] >> 8) & 0xff, (g[4] >> 16) & 0xff};
        float m[16];
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) {
                if (nn == 1) {
                    m[4 * r + l] = joint(jt[0], r, l);
                    continue;
                }
                float a = joint(jt[0], r, l) * (static_cast<float>(g[5] & 0xff) * (1.0f / 4096.0f) * 16.0f);
                a = a + joint(jt[1], r, l) * (static_cast<float>((g[5] >> 8) & 0xff) * (1.0f / 4096.0f) * 16.0f);
                if (nn == 3) a = a + joint(jt[2], r, l) * (static_cast<float>((g[5] >> 16) & 0xff) * (1.0f / 4096.0f) * 16.0f);
                m[4 * r + l] = a;
            }
        const float bp[3] = {static_cast<float>(static_cast<int32_t>(g[0])), static_cast<float>(static_cast<int32_t>(g[1])), static_cast<float>(static_cast<int32_t>(g[2]))};
        for (int l = 0; l < 3; ++l) {
            float a = m[0 + l] * bp[0];
            a = a + m[4 + l] * bp[1];
            a = a + m[8 + l] * bp[2];
            mv[i * 8 + l] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(static_cast<int32_t>(a + m[12 + l]))));
        }
        if (!colours || i >= col.size()) continue;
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
    const size_t n = std::min(d.col.size(), c->geom.size() / 8);
    for (size_t i = 0; i < n; ++i) {
        const uint32_t g3 = c->geom[i * 8 + 3];
        if ((g3 & MobyNativeSlot::kFromMemory) != 0) continue;  // (the record's own)
        const uint32_t a = ((g3 >> 20) & 1) != 0 ? c->skin->flat >> 24 : lit;
        d.col[i] = (d.col[i] & 0x00ffffffu) | a << 24;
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
                 "past its parts %llu, between them %llu; parts sent again %llu\n",
                 static_cast<unsigned long long>(c.marks.load()), static_cast<unsigned long long>(c.chunks.load()),
                 static_cast<unsigned long long>(c.native.load()), static_cast<unsigned long long>(c.clip.load()),
                 static_cast<unsigned long long>(c.no_moby.load()), static_cast<unsigned long long>(c.no_pose.load()),
                 static_cast<unsigned long long>(c.no_part.load()),
                 static_cast<unsigned long long>(c.unresolved.load()), static_cast<unsigned long long>(c.no_template.load()),
                 static_cast<unsigned long long>(c.from_memory.load()), static_cast<unsigned long long>(c.dropped.load()),
                 static_cast<unsigned long long>(c.past_skipped.load()), static_cast<unsigned long long>(c.other_skipped.load()),
                 static_cast<unsigned long long>(c.repeats.load()));
}

}  // namespace rac2::mrp
