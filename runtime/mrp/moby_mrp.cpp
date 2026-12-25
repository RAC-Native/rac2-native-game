// See moby_mrp.h. skin_packet is rac1-native's (src/formats/moby_mrp.cpp), its arithmetic plain floats: it runs on the
// game's thread, whose rounding is the EE's (toward zero), as the VU0 program's port does there.
#include <runtime/mrp/moby_mrp.h>
#include <runtime/mem_stats.h>
#include <runtime/mrp/tie_mrp.h>

#include <runtime/ee/ps2_fpu.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#if defined(__SSE2__) || defined(__x86_64__)
#include <emmintrin.h>
#define RAC2_SKIN_SSE 1
#endif

#include <algorithm>
#include <atomic>
#include <cfenv>
#include <deque>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <unordered_map>

namespace rac2::mrp {

// (RAC2_MRP_SKIN_FAST, 1 by default; 0 as before) the game thread's skinning cheaper, the same results: a part's packet decoded into
// the vectors it had (skin_decode began with a new SkinPacket, every part's vectors allocated again: 2 % of level 2's thread), the
// lighting on four lanes (light_colour's lanes as its loops had them, op for op)
bool skin_fast() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_MRP_SKIN_FAST");
        return e == nullptr || e[0] != '0';
    }();
    return on;
}

namespace {
template <class T>
T rd(const uint8_t* b, size_t at) {
    T v;
    std::memcpy(&v, b + at, sizeof v);
    return v;
}
}  // namespace

bool skin_decode(const uint8_t* vd, uint32_t qwc, SkinPacket& p) {
    if (skin_fast()) {  // (as a new one, its vectors' capacity kept)
        p.n_slots = 0;
        p.matrix_transfers.clear();
        p.vertices.clear();
        p.duplicates.clear();
        p.tail = 0;
    } else {
        p = SkinPacket{};
    }
    const size_t size = static_cast<size_t>(qwc) * 16;
    if (size < 16) return false;
    const uint32_t n_mt = rd<uint16_t>(vd, 0), n2 = rd<uint16_t>(vd, 2), n3 = rd<uint16_t>(vd, 4), n1 = rd<uint16_t>(vd, 6);
    const uint32_t ndup = rd<uint16_t>(vd, 8), ntr = rd<uint16_t>(vd, 10), vto = rd<uint16_t>(vd, 12);
    const uint32_t n = n2 + n3 + n1;
    if (n + ndup != ntr || ntr > 512 || vto + 16 * static_cast<size_t>(n) > size) return false;
    p.n_slots = ntr;
    p.tail = std::min<uint32_t>(rd<uint16_t>(vd, 14), ntr);
    for (uint32_t m = 0; m < n_mt; ++m) p.matrix_transfers.push_back({vd[0x10 + 2 * m], vd[0x11 + 2 * m]});
    const size_t dup_at = 0x10 + ((2 * n_mt + 6) & ~7u);
    if (dup_at + 2 * static_cast<size_t>(ndup) > size) return false;
    for (uint32_t d = 0; d < ndup; ++d) p.duplicates.push_back(static_cast<uint16_t>(rd<uint16_t>(vd, dup_at + 2 * d) >> 7));
    p.vertices.resize(n);
    for (uint32_t v = 0; v < n; ++v) {
        SkinVertex& sv = p.vertices[v];
        const size_t r = vto + 16 * static_cast<size_t>(v);
        const uint8_t* b = vd + r;
        const uint16_t h = rd<uint16_t>(vd, r);
        sv.joint = static_cast<uint8_t>(h >> 9);
        if (v < n2) {
            sv.kind = SkinKind::TwoWay;
            sv.src[0] = b[2], sv.src[1] = b[3];
            sv.weight[0] = b[4], sv.weight[1] = b[5];
            sv.store = b[6], sv.blend_store = b[7];
        } else if (v < n2 + n3) {
            sv.kind = SkinKind::ThreeWay;
            sv.src[0] = b[2], sv.src[1] = b[3], sv.src[2] = static_cast<uint8_t>((h >> 8) & 0xfe);
            sv.weight[0] = b[4], sv.weight[1] = b[5], sv.weight[2] = b[6];
            sv.blend_store = b[7];
        } else {
            sv.kind = SkinKind::Single;
            sv.src[0] = b[2], sv.store = b[3];
        }
        sv.normal[0] = b[8], sv.normal[1] = b[9];
        for (int a = 0; a < 3; ++a) sv.pos[a] = rd<int16_t>(vd, r + 10 + 2 * static_cast<size_t>(a));
        // the cache index: the low 9 bits of the record 7 places later (the skinning's pipeline)
        if (v + 7 < n) sv.cache_index = static_cast<uint16_t>(rd<uint16_t>(vd, vto + 16 * (static_cast<size_t>(v) + 7)) & 0x1ff);
    }
    if (n > 0) {
        // the tail (rac1-native's 0x1ef184): the quadwords after the records; the first ones hold an index in their first
        // halfword like a record, the last one six in its halfwords 2..7
        const int ep = static_cast<int>((size - vto) / 16) - static_cast<int>(n);
        const int first = std::max(7 - static_cast<int>(n), 0);
        size_t q = vto + 16 * static_cast<size_t>(n) + 16 * static_cast<size_t>(first);
        for (int k = first; k < ep && q + 2 <= size; ++k, q += 16) {
            const int dest = static_cast<int>(n) + k - 7;
            if (dest >= 0 && dest < static_cast<int>(n)) p.vertices[static_cast<size_t>(dest)].cache_index = static_cast<uint16_t>(rd<uint16_t>(vd, q) & 0x1ff);
        }
        if (ep > 0) {
            const size_t last = vto + 16 * (static_cast<size_t>(n) + static_cast<size_t>(ep) - 1);
            const int start = std::max(7 - static_cast<int>(n) - ep, 0);
            for (int k = start; k < 6 && last + 4 + 2 * static_cast<size_t>(k) + 2 <= size; ++k) {
                const int dest = static_cast<int>(n) + ep + k - 7;
                if (dest >= 0 && dest < static_cast<int>(n))
                    p.vertices[static_cast<size_t>(dest)].cache_index = static_cast<uint16_t>(rd<uint16_t>(vd, last + 4 + 2 * static_cast<size_t>(k)) & 0x1ff);
            }
        }
    }
    return true;
}

EeRounding::EeRounding() {
    if (!ps2fpu::g_ee_chop) return;  // (RAC2_FPU_NEAREST: the game's thread rounds to nearest too)
    on_ = true;
    round_ = std::fegetround();
#if defined(__SSE__) || defined(__x86_64__)
    fp_ = _mm_getcsr();
    std::fesetround(FE_TOWARDZERO);
    _mm_setcsr(_mm_getcsr() | 0x8040u);
#elif defined(__aarch64__) || defined(__arm64__)
    __asm__ volatile("mrs %0, fpcr" : "=r"(fp_));
    std::fesetround(FE_TOWARDZERO);
    unsigned long long f = 0;
    __asm__ volatile("mrs %0, fpcr" : "=r"(f));
    f |= 1ull << 24;
    __asm__ volatile("msr fpcr, %0" : : "r"(f));
#else
    std::fesetround(FE_TOWARDZERO);
#endif
}

EeRounding::~EeRounding() {
    if (!on_) return;
#if defined(__SSE__) || defined(__x86_64__)
    _mm_setcsr(static_cast<unsigned>(fp_));
#elif defined(__aarch64__) || defined(__arm64__)
    __asm__ volatile("msr fpcr, %0" : : "r"(fp_));
#endif
    std::fesetround(round_);
}

void skin_position(const float m[16], const int16_t p[3], int16_t pos[3]) {
    // rows 0..2 by x, y, z plus row 3, truncated to integers
    float o[3];
    for (int l = 0; l < 3; ++l) {
        float a = m[0 + l] * static_cast<float>(p[0]);
        a = a + m[4 + l] * static_cast<float>(p[1]);
        a = a + m[8 + l] * static_cast<float>(p[2]);
        o[l] = a + m[12 + l];
    }
    for (int l = 0; l < 3; ++l) pos[l] = static_cast<int16_t>(static_cast<int32_t>(o[l]));
}

void skin_normal(const float m[16], const float ta[2], const float te[2], float n[3]) {
    // the normal from the table by the matrix's rows 0..2 (its w lane unused)
    const float nx = ta[0] * te[0], ny = ta[1] * te[0], nw = te[1];
    for (int l = 0; l < 3; ++l) {
        float a = m[0 + l] * nx;
        a = a + m[4 + l] * ny;
        n[l] = a + m[8 + l] * nw;
    }
}

void light_colour_scalar(const float n[3], const float light[8][4], uint8_t rgba[4]);
void skin_packet_scalar(const SkinPacket& p, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 3>>& pos,
                        std::vector<std::array<uint8_t, 4>>& rgba);

#ifdef RAC2_SKIN_SSE
namespace {
// light_colour's four lanes at once: each lane the scalar loop's ops in its order (no FMA: plain mul / add); std::max(d, dk) is
// _mm_max_ps(dk, d) (d unless dk > d: NaN and equal operands as std::max); a == 0 (either zero) gives +0
void light_core4(const float n[3], const float light[8][4], float qn, uint8_t rgba[4]);
void light_colour4(const float n[3], const float light[8][4], uint8_t rgba[4]) {
    float len2 = n[0] * n[0] + n[1] * n[1];
    len2 = len2 + n[2] * n[2];
    const float qn = len2 > 0.0f ? 1.0f / std::sqrt(len2) : 3.4028235e38f;
    light_core4(n, light, qn, rgba);
}
// (qn: 1 / |n|, the largest float for a zero length)
void light_core4(const float n[3], const float light[8][4], float qn, uint8_t rgba[4]) {
    const __m128 l0 = _mm_loadu_ps(light[0]), l1 = _mm_loadu_ps(light[1]), l2 = _mm_loadu_ps(light[2]);
    __m128 a = _mm_mul_ps(l0, _mm_set1_ps(n[0]));
    a = _mm_add_ps(a, _mm_mul_ps(l1, _mm_set1_ps(n[1])));
    __m128 d = _mm_add_ps(a, _mm_mul_ps(l2, _mm_set1_ps(n[2])));
    const __m128 k = _mm_or_ps(_mm_loadu_ps(light[6]), _mm_castsi128_ps(_mm_set1_epi32(static_cast<int>(0x80000000u))));  // -|row 6|
    d = _mm_max_ps(_mm_mul_ps(d, k), d);
    alignas(16) float dl[4];
    _mm_store_ps(dl, d);
    a = _mm_mul_ps(_mm_loadu_ps(light[3]), _mm_set1_ps(dl[0]));
    a = _mm_add_ps(a, _mm_mul_ps(_mm_loadu_ps(light[4]), _mm_set1_ps(dl[1])));
    a = _mm_add_ps(a, _mm_mul_ps(_mm_loadu_ps(light[5]), _mm_set1_ps(dl[2])));
    const __m128 lit = _mm_andnot_ps(_mm_cmpeq_ps(a, _mm_setzero_ps()), _mm_mul_ps(a, _mm_set1_ps(qn)));
    const __m128 c = _mm_add_ps(lit, _mm_mul_ps(_mm_loadu_ps(light[7]), _mm_set1_ps(1.0f)));
    // each lane's low halfword (s16) x 0x80, saturated to s16, >> 7: the halfword clamped to -256 .. 255, its low byte
    __m128i h = _mm_srai_epi32(_mm_slli_epi32(_mm_castps_si128(c), 16), 16);
    h = _mm_min_epi16(_mm_max_epi16(h, _mm_set1_epi32(-256)), _mm_set1_epi32(255));  // (the values fit 16 bits: the low halves)
    alignas(16) int32_t o[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(o), h);
    for (int l = 0; l < 4; ++l) rgba[l] = static_cast<uint8_t>(o[l] & 0xff);
}
}  // namespace
#endif

void light_colour(const float n[3], const float light[8][4], uint8_t rgba[4]) {
#ifdef RAC2_SKIN_SSE
    // (RAC2_MRP_SKIN_CHECK=2, testing: every call the scalar one's too, the differences counted, a line every 2^k calls)
    static const bool check = std::getenv("RAC2_MRP_SKIN_CHECK") != nullptr && std::getenv("RAC2_MRP_SKIN_CHECK")[0] == '2';
    if (skin_fast() && !check) {
        light_colour4(n, light, rgba);
        return;
    }
    if (skin_fast()) {
        static uint64_t calls = 0, diff = 0;
        uint8_t fast[4];
        light_colour4(n, light, fast);
        light_colour_scalar(n, light, rgba);
        ++calls;
        if (std::memcmp(fast, rgba, 4) != 0 && diff++ < 10)
            std::fprintf(stderr, "[mrp-skin] light_colour differs: %02x%02x%02x%02x / %02x%02x%02x%02x\n", fast[0], fast[1], fast[2], fast[3],
                         rgba[0], rgba[1], rgba[2], rgba[3]);
        if ((calls & (calls - 1)) == 0 && calls >= 1024)
            std::fprintf(stderr, "[mrp-skin] light_colour: %llu calls, %llu different\n", static_cast<unsigned long long>(calls),
                         static_cast<unsigned long long>(diff));
        return;
    }
#endif
    light_colour_scalar(n, light, rgba);
}

void light_colour_scalar(const float n[3], const float light[8][4], uint8_t rgba[4]) {
    // rac1-native's: per light d = L . n', max(d, d * -|row 6|); rows 3..5 weighted by them, over |n'|, plus row 7; the
    // float's low halfword (x 128), times the vertex colour -- none in Going Commando's data: 0x80 -- saturated, >> 7
    float len2 = n[0] * n[0] + n[1] * n[1];
    len2 = len2 + n[2] * n[2];
    const float qn = len2 > 0.0f ? 1.0f / std::sqrt(len2) : 3.4028235e38f;
    float d[4], c[4];
    for (int l = 0; l < 4; ++l) {
        float a = light[0][l] * n[0];
        a = a + light[1][l] * n[1];
        d[l] = a + light[2][l] * n[2];
        const float k = -std::fabs(light[6][l]);
        d[l] = std::max(d[l], d[l] * k);
    }
    for (int l = 0; l < 4; ++l) {
        float a = light[3][l] * d[0];
        a = a + light[4][l] * d[1];
        a = a + light[5][l] * d[2];
        c[l] = (a == 0.0f ? 0.0f : a * qn) + light[7][l] * 1.0f;
    }
    for (int l = 0; l < 4; ++l) {
        uint32_t bits;
        std::memcpy(&bits, &c[l], 4);
        const int32_t h = static_cast<int16_t>(bits & 0xffff);
        int32_t pr = h * 0x80;
        pr = std::clamp(pr, -32768, 32767);
        rgba[l] = static_cast<uint8_t>((pr >> 7) & 0xff);
    }
}

bool light_alpha(const float light[8][4], uint8_t& alpha) {
    if (light[3][3] != 0.0f || light[4][3] != 0.0f || light[5][3] != 0.0f) return false;
    // (rows 3..5's w zero: the sum zero whatever the normal, the alpha row 7's w as light_colour makes it)
    const float c = light[7][3] * 1.0f;
    uint32_t bits;
    std::memcpy(&bits, &c, 4);
    const int32_t pr = std::clamp(static_cast<int32_t>(static_cast<int16_t>(bits & 0xffff)) * 0x80, -32768, 32767);
    alpha = static_cast<uint8_t>((pr >> 7) & 0xff);
    return true;
}

void skin_light(const float m[16], const int16_t p[3], const float ta[2], const float te[2], const float light[8][4], int16_t pos[3],
                uint8_t rgba[4]) {
    skin_position(m, p, pos);
    float n[3];
    skin_normal(m, ta, te, n);
    light_colour(n, light, rgba);
}

#ifdef RAC2_SKIN_SSE
namespace {
// skin_packet with each matrix row on four lanes (skin_fast): the blends, the position and the normal each lane's op as the
// scalar loops have it, in their order; lane 3 of the position and the normal computed and left. The truncations are cvttps, as
// the compiler makes static_cast<int32_t>(float).
void skin_packet4(const SkinPacket& p, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 3>>& pos,
                  std::vector<std::array<uint8_t, 4>>& rgba) {
    auto row = [&](uint8_t at, int r) { return _mm_loadu_ps(st.vu0[static_cast<uint8_t>(at + r)].data()); };
    auto store = [&](uint8_t at, const float* rows) {
        for (int r = 0; r < 4; ++r) std::memcpy(st.vu0[static_cast<uint8_t>(at + r)].data(), rows + 4 * r, 16);
        for (int r = 0; r < 4; ++r) st.written[static_cast<uint8_t>(at + r)] = true;
    };
    static const float zero[16] = {};
    auto joint = [&](uint32_t j) -> const float* { return j < in.joint_count ? in.joints[j] : zero; };
    for (const auto& mt : p.matrix_transfers) store(mt[1], joint(mt[0]));
    pos.assign(p.n_slots, {0, 0, 0});
    rgba.assign(p.n_slots, {0, 0, 0, 0});
    // (the colours after the loop, unless RAC2_MRP_SKIN_CHECK=2 checks light_colour call by call)
    static const bool lit_late = !(std::getenv("RAC2_MRP_SKIN_CHECK") != nullptr && std::getenv("RAC2_MRP_SKIN_CHECK")[0] == '2');
    thread_local std::vector<float> nbuf, qbuf;
    if (lit_late) {
        nbuf.assign(4 * (p.vertices.size() + 4), 0.0f);  // (whole groups of four: the last one's extra lanes zero)
        qbuf.resize(p.vertices.size() + 4);
    }
    for (size_t v = 0; v < p.vertices.size(); ++v) {
        const SkinVertex& sv = p.vertices[v];
        __m128 m[4];
        if (sv.kind == SkinKind::Single) {
            store(sv.store, joint(sv.joint));
            for (int r = 0; r < 4; ++r) m[r] = row(sv.src[0], r);
        } else {
            if (sv.kind == SkinKind::TwoWay) store(sv.store, joint(sv.joint));
            const bool three = sv.kind == SkinKind::ThreeWay;
            const __m128 w0 = _mm_set1_ps(static_cast<float>(sv.weight[0]) * (1.0f / 4096.0f) * 16.0f);
            const __m128 w1 = _mm_set1_ps(static_cast<float>(sv.weight[1]) * (1.0f / 4096.0f) * 16.0f);
            const __m128 w2 = _mm_set1_ps(static_cast<float>(sv.weight[2]) * (1.0f / 4096.0f) * 16.0f);
            for (int r = 0; r < 4; ++r) {
                __m128 a = _mm_mul_ps(row(sv.src[0], r), w0);
                a = _mm_add_ps(a, _mm_mul_ps(row(sv.src[1], r), w1));
                if (three) a = _mm_add_ps(a, _mm_mul_ps(row(sv.src[2], r), w2));
                m[r] = a;
            }
            alignas(16) float mm[16];
            for (int r = 0; r < 4; ++r) _mm_store_ps(mm + 4 * r, m[r]);
            store(sv.blend_store, mm);
        }
        static const float zero2[2] = {0.0f, 0.0f};
        const float* ta = in.normal_table != nullptr ? in.normal_table[sv.normal[0]] : zero2;
        const float* te = in.normal_table != nullptr ? in.normal_table[sv.normal[1]] : zero2;
        // skin_position: rows 0..2 by x, y, z, plus row 3
        __m128 o = _mm_mul_ps(m[0], _mm_set1_ps(static_cast<float>(sv.pos[0])));
        o = _mm_add_ps(o, _mm_mul_ps(m[1], _mm_set1_ps(static_cast<float>(sv.pos[1]))));
        o = _mm_add_ps(o, _mm_mul_ps(m[2], _mm_set1_ps(static_cast<float>(sv.pos[2]))));
        o = _mm_add_ps(o, m[3]);
        alignas(16) int32_t oi[4];
        _mm_store_si128(reinterpret_cast<__m128i*>(oi), _mm_cvttps_epi32(o));
        const std::array<int16_t, 3> q{static_cast<int16_t>(oi[0]), static_cast<int16_t>(oi[1]), static_cast<int16_t>(oi[2])};
        // skin_normal: rows 0..2 by the table's nx, ny, nw
        const float nx = ta[0] * te[0], ny = ta[1] * te[0], nw = te[1];
        __m128 nn = _mm_mul_ps(m[0], _mm_set1_ps(nx));
        nn = _mm_add_ps(nn, _mm_mul_ps(m[1], _mm_set1_ps(ny)));
        nn = _mm_add_ps(nn, _mm_mul_ps(m[2], _mm_set1_ps(nw)));
        if (lit_late) {
            _mm_storeu_ps(&nbuf[4 * v], nn);
        } else {
            alignas(16) float n[4];
            _mm_store_ps(n, nn);
            light_colour(n, in.light, rgba[v].data());
            st.cache_rgba[sv.cache_index] = rgba[v];
        }
        pos[v] = q;
        st.cache_pos[sv.cache_index] = q;
    }
    if (lit_late) {  // (the lighting after the positions: the lengths four vertices at a time, then each colour in the loop's order)
        const size_t nv = p.vertices.size();
        for (size_t v = 0; v < nv; v += 4) {
            __m128 x = _mm_loadu_ps(&nbuf[4 * v]), y = _mm_loadu_ps(&nbuf[4 * v + 4]), z = _mm_loadu_ps(&nbuf[4 * v + 8]),
                   w = _mm_loadu_ps(&nbuf[4 * v + 12]);
            _MM_TRANSPOSE4_PS(x, y, z, w);
            __m128 len2 = _mm_add_ps(_mm_mul_ps(x, x), _mm_mul_ps(y, y));
            len2 = _mm_add_ps(len2, _mm_mul_ps(z, z));
            const __m128 pos2 = _mm_cmpgt_ps(len2, _mm_setzero_ps());
            const __m128 inv = _mm_div_ps(_mm_set1_ps(1.0f), _mm_sqrt_ps(_mm_and_ps(len2, pos2)));
            const __m128 q = _mm_or_ps(_mm_and_ps(pos2, inv), _mm_andnot_ps(pos2, _mm_set1_ps(3.4028235e38f)));
            _mm_storeu_ps(&qbuf[v], q);
        }
        for (size_t v = 0; v < nv; ++v) {
            light_core4(&nbuf[4 * v], in.light, qbuf[v], rgba[v].data());
            st.cache_rgba[p.vertices[v].cache_index] = rgba[v];
        }
    }
    for (size_t d = 0; d < p.duplicates.size(); ++d) {
        const size_t sl = p.vertices.size() + d;
        if (sl >= pos.size()) break;
        pos[sl] = st.cache_pos[p.duplicates[d] & 0x1ff];
        rgba[sl] = st.cache_rgba[p.duplicates[d] & 0x1ff];
    }
    for (uint32_t sl = p.n_slots - p.tail; sl < p.n_slots; ++sl) std::memcpy(rgba[sl].data(), in.flat, 4);
}
}  // namespace
#endif

void skin_packet(const SkinPacket& p, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 3>>& pos,
                 std::vector<std::array<uint8_t, 4>>& rgba) {
#ifdef RAC2_SKIN_SSE
    static const bool check = std::getenv("RAC2_MRP_SKIN_CHECK") != nullptr && std::getenv("RAC2_MRP_SKIN_CHECK")[0] == '1';
    if (skin_fast() && check) {  // (RAC2_MRP_SKIN_CHECK=1, testing: the scalar loops below from the same state, everything they leave compared)
        static uint64_t calls = 0, diff = 0;
        thread_local SkinState st0;
        st0 = st;
        skin_packet4(p, in, st, pos, rgba);
        std::vector<std::array<int16_t, 3>> pos0;
        std::vector<std::array<uint8_t, 4>> rgba0;
        skin_packet_scalar(p, in, st0, pos0, rgba0);
        ++calls;
        const bool same = pos0 == pos && rgba0 == rgba && st0.vu0 == st.vu0 && st0.written == st.written && st0.cache_pos == st.cache_pos &&
                          st0.cache_rgba == st.cache_rgba;
        if (!same && diff++ < 10) std::fprintf(stderr, "[mrp-skin] skin_packet differs (%zu vertices)\n", p.vertices.size());
        if ((calls & (calls - 1)) == 0 && calls >= 1024)
            std::fprintf(stderr, "[mrp-skin] skin_packet: %llu calls, %llu different\n", static_cast<unsigned long long>(calls),
                         static_cast<unsigned long long>(diff));
        return;
    }
    if (skin_fast()) {
        skin_packet4(p, in, st, pos, rgba);
        return;
    }
#endif
    skin_packet_scalar(p, in, st, pos, rgba);
}

void skin_packet_scalar(const SkinPacket& p, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 3>>& pos,
                        std::vector<std::array<uint8_t, 4>>& rgba) {
    auto store = [&](uint8_t at, const float* rows) {
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) st.vu0[static_cast<uint8_t>(at + r)][static_cast<size_t>(l)] = rows[4 * r + l];
        for (int r = 0; r < 4; ++r) st.written[static_cast<uint8_t>(at + r)] = true;
    };
    auto joint = [&](uint32_t j) -> const float* {
        static const float zero[16] = {};
        return j < in.joint_count ? in.joints[j] : zero;
    };
    for (const auto& mt : p.matrix_transfers) store(mt[1], joint(mt[0]));
    pos.assign(p.n_slots, {0, 0, 0});
    rgba.assign(p.n_slots, {0, 0, 0, 0});
    for (size_t v = 0; v < p.vertices.size(); ++v) {
        const SkinVertex& sv = p.vertices[v];
        float m[16];
        auto row = [&](uint8_t at, int r, int l) { return st.vu0[static_cast<uint8_t>(at + r)][static_cast<size_t>(l)]; };
        if (sv.kind == SkinKind::Single) {
            store(sv.store, joint(sv.joint));
            for (int r = 0; r < 4; ++r)
                for (int l = 0; l < 4; ++l) m[4 * r + l] = row(sv.src[0], r, l);
        } else {
            if (sv.kind == SkinKind::TwoWay) store(sv.store, joint(sv.joint));
            const int nw = sv.kind == SkinKind::TwoWay ? 2 : 3;
            float w[3];
            for (int k = 0; k < nw; ++k) w[k] = static_cast<float>(sv.weight[k]) * (1.0f / 4096.0f) * 16.0f;
            for (int r = 0; r < 4; ++r)
                for (int l = 0; l < 4; ++l) {
                    float a = row(sv.src[0], r, l) * w[0];
                    a = a + row(sv.src[1], r, l) * w[1];
                    if (nw == 3) a = a + row(sv.src[2], r, l) * w[2];
                    m[4 * r + l] = a;
                }
            store(sv.blend_store, m);
        }
        static const float zero2[2] = {0.0f, 0.0f};
        const float* ta = in.normal_table != nullptr ? in.normal_table[sv.normal[0]] : zero2;
        const float* te = in.normal_table != nullptr ? in.normal_table[sv.normal[1]] : zero2;
        std::array<int16_t, 3> q{};
        skin_light(m, sv.pos, ta, te, in.light, q.data(), rgba[v].data());
        pos[v] = q;
        st.cache_pos[sv.cache_index] = q;
        st.cache_rgba[sv.cache_index] = rgba[v];
    }
    for (size_t d = 0; d < p.duplicates.size(); ++d) {
        const size_t s = p.vertices.size() + d;
        if (s >= pos.size()) break;
        pos[s] = st.cache_pos[p.duplicates[d] & 0x1ff];
        rgba[s] = st.cache_rgba[p.duplicates[d] & 0x1ff];
    }
    // the tail: the EE fills the last colours with the record's flat one (Going Commando's; rac1's data had none)
    for (uint32_t s = p.n_slots - p.tail; s < p.n_slots; ++s) std::memcpy(rgba[s].data(), in.flat, 4);
}

// ---- The check (RAC2_MRP_MOBY=2) ----

MobyPartHook g_moby_part_hook = nullptr;

int moby_mode() {
    // (the MRP's frame, RAC2_RENDERER=mrp: 1 by default -- the reference's skinning, proved the same as the game's, cheaper
    // than the EE and VU0's emulation: the game's code 18 -> 14.5 ms a vsync on level 1)
    static const int mode = std::getenv("RAC2_MRP_MOBY") != nullptr ? std::atoi(std::getenv("RAC2_MRP_MOBY"))
                            : (std::getenv("RAC2_RENDERER") != nullptr && std::strcmp(std::getenv("RAC2_RENDERER"), "mrp") == 0) ? 1 : 0;
    return mode;
}

namespace {

struct Pending {
    bool on = false;
    uint32_t rec = 0;
    uint32_t joints = 0;
    std::vector<float> joint_rows;  // 16 a joint
    float normals[256][2] = {};
    std::array<std::array<float, 4>, 256> vu0{};
};
Pending g_pending;
SkinState g_state;  // (its vertex cache kept from record to record, as the game's)

struct Counts {
    uint64_t records = 0, parts = 0, parts_skipped = 0, slots = 0, pos_same = 0, pos_diff = 0, dup_pos_diff = 0, col_same = 0, col_diff = 0;
};
Counts g_n;
int g_printed = 0;

const uint8_t* ram(uint32_t a) { return ee_detail::g_ram + (a & 0x03ffffffu); }

}  // namespace

void moby_pose(uint32_t rec) {
    if (moby_mode() != 2 || ee_detail::g_spr == nullptr) return;
    Pending& p = g_pending;
    p.on = true;
    p.rec = rec;
    p.joints = std::max<uint32_t>(1, rd<uint16_t>(ram(rec), 0x10));
    p.joints = std::min<uint32_t>(p.joints, 0x3800 / 0x40);
    p.joint_rows.resize(static_cast<size_t>(p.joints) * 16);
    std::memcpy(p.joint_rows.data(), ee_detail::g_spr, static_cast<size_t>(p.joints) * 0x40);
    std::memcpy(p.normals, ee_detail::g_spr + 0x3800, sizeof p.normals);
    std::memcpy(p.vu0.data(), vu0::global().st.mem.data(), sizeof p.vu0);
}

void moby_skinned() {
    Pending& p = g_pending;
    if (!p.on) return;
    p.on = false;
    const uint8_t* r = ram(p.rec);
    const uint32_t count = rd<uint16_t>(r, 0);
    SkinInput in;
    in.joints = reinterpret_cast<const float(*)[16]>(p.joint_rows.data());
    in.joint_count = p.joints;
    std::memcpy(in.light, r + 0x40, sizeof in.light);
    in.normal_table = p.normals;
    std::memcpy(in.flat, r + 0xac, 4);
    g_state.vu0 = p.vu0;
    ++g_n.records;
    for (uint32_t k = 0; k < count && k < 64; ++k) {
        const uint32_t w0 = rd<uint32_t>(r, 0xc0 + 8 * k), w1 = rd<uint32_t>(r, 0xc4 + 8 * k);
        const uint32_t vd = (w0 & ~0xffu) >> 4, qwc = w0 & 0xff;
        // the chain: a REF tag with UNPACK V3-16 (the positions) two quadwords before the colours, NEXT with UNPACK V4-8
        const uint8_t* tag_pos = ram(w1 - 0x20);
        const uint8_t* tag_col = ram(w1 - 0x10);
        const uint32_t vp = rd<uint32_t>(tag_pos, 12), vc = rd<uint32_t>(tag_col, 12);
        SkinPacket pk;
        if ((vp >> 24 & 0x6f) != 0x69 || (vc >> 24 & 0x6f) != 0x6e || !skin_decode(ram(vd), qwc, pk)) {
            ++g_n.parts_skipped;
            continue;
        }
        const uint32_t n = std::min<uint32_t>(pk.n_slots, (vp >> 16) & 0xff);
        std::vector<std::array<int16_t, 3>> pos;
        std::vector<std::array<uint8_t, 4>> rgba;
        skin_packet(pk, in, g_state, pos, rgba);
        ++g_n.parts;
        const uint8_t* cp = ram(rd<uint32_t>(tag_pos, 4));
        const uint8_t* cc = ram(w1);
        for (uint32_t s = 0; s < n; ++s) {
            int16_t got[3];
            std::memcpy(got, cp + 6 * static_cast<size_t>(s), 6);
            const bool same = got[0] == pos[s][0] && got[1] == pos[s][1] && got[2] == pos[s][2];
            ++g_n.slots;
            if (same) ++g_n.pos_same;
            else if (s >= pk.vertices.size()) ++g_n.dup_pos_diff;
            else {
                ++g_n.pos_diff;
                if (g_printed++ < 10)
                    std::fprintf(stderr, "[mrp-moby] record %08x part %u slot %u (of %u, %zu unique): mine %d %d %d, the game's %d %d %d\n", p.rec, k, s, n,
                                 pk.vertices.size(), pos[s][0], pos[s][1], pos[s][2], got[0], got[1], got[2]);
            }
            uint8_t col[4];
            std::memcpy(col, cc + 4 * static_cast<size_t>(s), 4);
            if (std::memcmp(col, rgba[s].data(), 4) == 0) {
                ++g_n.col_same;
            } else {
                ++g_n.col_diff;
                static int shown = 0;
                if (shown < 12 && s == 0)
                    std::fprintf(stderr, "[mrp-moby]   part %u: tail %u, slots %u, unique %zu, rec+0xac %08x\n", k, rd<uint16_t>(ram(vd), 14), pk.n_slots,
                                 pk.vertices.size(), rd<uint32_t>(r, 0xac));
                if (shown++ < 12)
                    std::fprintf(stderr, "[mrp-moby] record %08x part %u slot %u (%s): colour mine %02x %02x %02x %02x, the game's %02x %02x %02x %02x\n", p.rec, k, s,
                                 s < pk.vertices.size() ? "unique" : "duplicate", rgba[s][0], rgba[s][1], rgba[s][2], rgba[s][3], col[0], col[1], col[2], col[3]);
            }
        }
    }
}

// ---- The reference in place of the game's skinning (modes 1, 3) ----

namespace {

uint8_t* ram_w(uint32_t a) { return ee_detail::g_ram + (a & 0x03ffffffu); }

// a record's skinning by the reference: per part its chain's positions and colours (where the game's skinning writes them),
// VU0's matrices after it, the next record; false when the reference does not do it
struct RecordResult {
    std::vector<uint32_t> pos_at, col_at;  // per part: where the positions (s16 x3) and the colours (RGBA) go
    std::vector<std::vector<std::array<int16_t, 3>>> pos;
    std::vector<std::vector<std::array<uint8_t, 4>>> rgba;
    std::array<std::array<float, 4>, 256> vu0{};
    std::array<bool, 256> written{};
    uint32_t next = 0;
    bool shadow = false;  // a shadow mesh (+0x14): its parts worked out (the vertex cache kept up), the record left to the game's skinning
};
SkinState g_live;  // (modes 1 and 3: its vertex cache kept from record to record, as the game's)

// (skin_fast) the parts' packets decoded, by their data's address: used again while the data are the same bytes (a moby's model
// data: the same every frame), compared whole first -- decoding them again each frame was 2.5 % of level 2's thread. Cleared
// only between records (the packets a record holds stay where they are while it is worked out).
struct DecodedPart {
    std::vector<uint8_t> raw;
    SkinPacket pk;
    bool ok = false;
};
std::unordered_map<uint32_t, DecodedPart> g_decoded;  // (the game's thread)
const SkinPacket* decode_part(uint32_t vd, uint32_t qwc, SkinPacket& own) {
    if (!skin_fast()) return skin_decode(ram(vd), qwc, own) ? &own : nullptr;
    const uint8_t* b = ram(vd);
    const size_t size = static_cast<size_t>(qwc) * 16;
    DecodedPart& e = g_decoded[vd & 0x03ffffffu];
    if (e.raw.size() == size && (size == 0 || std::memcmp(e.raw.data(), b, size) == 0) && !e.raw.empty())
        return e.ok ? &e.pk : nullptr;
    e.raw.assign(b, b + size);
    e.ok = skin_decode(b, qwc, e.pk);
    return e.ok ? &e.pk : nullptr;
}

}  // namespace

std::size_t skin_packet_bytes(const SkinPacket& p) { return sizeof p + mem_of(p.matrix_transfers) + mem_of(p.vertices) + mem_of(p.duplicates); }
void moby_mrp_mem() {
    std::size_t bytes = mem_of_nodes(g_decoded);
    for (const auto& [vd, e] : g_decoded) bytes += mem_of(e.raw) + skin_packet_bytes(e.pk) - sizeof(SkinPacket);
    mem_stats_tell("mobys: parts decoded for the skinning, by address", g_decoded.size(), bytes);
}

namespace {

bool skin_record(uint32_t rec, RecordResult& out) {
    const uint8_t* r = ram(rec);
    const uint32_t count = rd<uint16_t>(r, 0);
    if (count == 0 || count > 64 || ee_detail::g_spr == nullptr) return false;
    out.shadow = rd<uint16_t>(r, 0x14) != 0;
    const uint32_t joints = std::min<uint32_t>(std::max<uint32_t>(1, rd<uint16_t>(r, 0x10)), 0x3800 / 0x40);
    SkinInput in;
    in.joints = reinterpret_cast<const float(*)[16]>(ee_detail::g_spr);
    in.joint_count = joints;
    std::memcpy(in.light, r + 0x40, sizeof in.light);
    in.normal_table = reinterpret_cast<const float(*)[2]>(ee_detail::g_spr + 0x3800);
    std::memcpy(in.flat, r + 0xac, 4);
    out.pos_at.clear(), out.col_at.clear(), out.pos.clear(), out.rgba.clear();
    // the parts first, all decoded (none written before the record is known to be one the reference does)
    thread_local std::vector<SkinPacket> own;
    thread_local std::vector<const SkinPacket*> packets;
    own.resize(count);
    packets.assign(count, nullptr);
    if (g_decoded.size() > 16384) g_decoded.clear();  // (a level's parts are a few thousand)
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t w0 = rd<uint32_t>(r, 0xc0 + 8 * k), w1 = rd<uint32_t>(r, 0xc4 + 8 * k);
        const uint8_t* tag_pos = ram(w1 - 0x20);
        const uint8_t* tag_col = ram(w1 - 0x10);
        const uint32_t vp = rd<uint32_t>(tag_pos, 12), vc = rd<uint32_t>(tag_col, 12);
        if ((vp >> 24 & 0x6f) != 0x69 || (vc >> 24 & 0x6f) != 0x6e) return false;
        packets[k] = decode_part((w0 & ~0xffu) >> 4, w0 & 0xff, own[k]);
        if (packets[k] == nullptr) return false;
        if (((vp >> 16) & 0xff) != packets[k]->n_slots || ((vc >> 16) & 0xff) != packets[k]->n_slots) return false;
        if (g_moby_part_hook != nullptr && ((w0 & ~0xffu) >> 4) + 16u * (w0 & 0xff) <= 0x2000000u) g_moby_part_hook(ram((w0 & ~0xffu) >> 4), w0 & 0xff);
        out.pos_at.push_back(rd<uint32_t>(tag_pos, 4));
        out.col_at.push_back(w1);
    }
    SkinState& st = g_live;
    std::memcpy(st.vu0.data(), vu0::global().st.mem.data(), sizeof st.vu0);
    st.written.fill(false);
    out.pos.resize(count), out.rgba.resize(count);
    for (uint32_t k = 0; k < count; ++k) skin_packet(*packets[k], in, st, out.pos[k], out.rgba[k]);
    out.vu0 = st.vu0;
    out.written = st.written;
    out.next = rec + 0x40 + 16 * ((count >> 1) + 9);
    return true;
}

struct VerifyCounts {
    uint64_t records = 0, refused = 0, same = 0, chain_diff = 0, vu0_diff = 0, next_diff = 0, scratch_qw = 0;
};
VerifyCounts g_v;
bool g_v_on = false;
RecordResult g_v_res;

}  // namespace

// What the game's skinning writes after a block, to its quadword's end (it moves whole quadwords; the VIF reads the words after
// the data as its codes): zeros, but the first byte after the positions 1. (That byte is what the game's packing left in
// its scratchpad buffer: 1 in 99.8 % of the parts, 0 in a few whose positions end on a word; either way the VIF reads a
// NOP there, whose immediate it ignores.)
void pad_after(uint32_t at, size_t bytes, bool positions) {
    const size_t pad = (16 - bytes % 16) % 16;
    uint8_t* p = ram_w(at + static_cast<uint32_t>(bytes));
    std::memset(p, 0, pad);
    if (positions && pad >= 2) p[0] = 1;
}

void moby_skin_pads(uint32_t rec) {
    const uint8_t* r = ram(rec);
    const uint32_t count = rd<uint16_t>(r, 0);
    for (uint32_t k = 0; k < count && k < 255; ++k) {
        const uint32_t w1 = rd<uint32_t>(r, 0xc4 + 8 * k);
        const uint8_t* tag_pos = ram(w1 - 0x20);
        const uint32_t vp = rd<uint32_t>(tag_pos, 12), vc = rd<uint32_t>(ram(w1 - 0x10), 12);
        if ((vp >> 24 & 0x6f) != 0x69 || (vc >> 24 & 0x6f) != 0x6e) continue;
        const uint32_t np = ((vp >> 16) & 0xff) != 0 ? (vp >> 16) & 0xff : 256, nc = ((vc >> 16) & 0xff) != 0 ? (vc >> 16) & 0xff : 256;
        pad_after(rd<uint32_t>(tag_pos, 4), size_t{np} * 6, true);
        pad_after(w1, size_t{nc} * 4, false);
    }
}

bool moby_skin_record(uint32_t rec, uint32_t* next) {
    thread_local RecordResult res;
    if (!skin_record(rec, res)) return false;
    uint32_t shadow_next = 0;
    // (RAC2_MRP_SHADOW=0, testing: the records with a shadow mesh left to the game's skinning, as before)
    static const bool shadows = std::getenv("RAC2_MRP_SHADOW") == nullptr || std::atoi(std::getenv("RAC2_MRP_SHADOW")) != 0;
    if (res.shadow && (!shadows || !moby_shadow_prepare(rec, res.next, &shadow_next))) return false;
    for (size_t k = 0; k < res.pos.size(); ++k) {
        std::memcpy(ram_w(res.pos_at[k]), res.pos[k].data(), res.pos[k].size() * 6);
        pad_after(res.pos_at[k], res.pos[k].size() * 6, true);
        std::memcpy(ram_w(res.col_at[k]), res.rgba[k].data(), res.rgba[k].size() * 4);
        pad_after(res.col_at[k], res.rgba[k].size() * 4, false);
    }
    std::memcpy(vu0::global().st.mem.data(), res.vu0.data(), sizeof res.vu0);
    if (res.shadow) moby_shadow_commit();
    *next = res.shadow ? shadow_next : res.next;
    return true;
}

// ---- The records as jobs (modes 4, 5) ----

namespace {

// A job in the arena: JobHead, its parts, the matrix rows its slots read, its slots (then, mode 5, the reference's vertices)
struct JobPart {
    uint32_t first = 0, n = 0, tail = 0;  // its slots: [first, first + n), the last `tail` in the flat colour
    uint32_t pos_at = 0, col_at = 0;      // (the chain: where the positions and the colours go)
    uint32_t marked = 0;                  // its positions markers (else worked out on the game's thread)
};
struct JobSlot {
    uint16_t row[4];  // the matrix's rows (the job's)
    int16_t pos[3];   // the bind position
    uint16_t flat;    // (1: in the flat colour)
    float ta[2], te[2];
};
static_assert(sizeof(JobSlot) == 32);
struct JobRef {
    int16_t pos[3];
    uint8_t rgba[4];
    uint16_t pad;
};
struct JobHead {
    uint64_t serial = 0;
    uint32_t nparts = 0, nrows = 0, nslots = 0, bytes = 0, check = 0;
    uint8_t flat[4] = {};
    float light[8][4] = {};
};
constexpr size_t kArena = size_t{64} << 20;
constexpr uint32_t kIdx = 1u << 16;
struct Idx {
    std::atomic<uint64_t> serial{0};  // (0: none)
    std::atomic<uint32_t> off{0};
};
std::unique_ptr<uint8_t[]> g_arena;
Idx g_idx[kIdx];
size_t g_aw = 0;                                   // (the game's thread) where the next job goes
std::deque<std::pair<uint64_t, size_t>> g_jobs;    // (the game's thread) the jobs held, oldest first: (serial, offset)
uint64_t g_serial = 0;
std::atomic<bool> g_jobs_any{false};

struct JobCounts {
    uint64_t records = 0, jobs = 0, cpu = 0, parts_marked = 0, parts_cpu = 0, retired_live = 0, vu0_diff = 0, part_diff = 0, next_diff = 0;
};
JobCounts g_jc;
std::atomic<uint64_t> g_jv_checked{0}, g_jv_diff{0}, g_jv_gone{0};

const JobPart* parts_of(const JobHead* h) { return reinterpret_cast<const JobPart*>(h + 1); }
const std::array<float, 4>* rows_of(const JobHead* h) { return reinterpret_cast<const std::array<float, 4>*>(parts_of(h) + h->nparts); }
const JobSlot* slots_of(const JobHead* h) { return reinterpret_cast<const JobSlot*>(rows_of(h) + h->nrows); }
const JobRef* refs_of(const JobHead* h) { return reinterpret_cast<const JobRef*>(slots_of(h) + h->nslots); }

void job_vertex(const JobHead* h, const JobSlot& sl, int16_t pos[3], uint8_t rgba[4]) {
    const std::array<float, 4>* rows = rows_of(h);
    float m[16];
    for (int r = 0; r < 4; ++r) std::memcpy(m + 4 * r, rows[sl.row[r]].data(), 16);
    skin_light(m, sl.pos, sl.ta, sl.te, h->light, pos, rgba);
    if (sl.flat != 0) std::memcpy(rgba, h->flat, 4);
}

void marker(uint64_t serial, uint32_t part, uint32_t slot, int16_t out[3]) {
    out[0] = static_cast<int16_t>(0x8005);
    out[1] = static_cast<int16_t>(serial & 0xffff);
    out[2] = static_cast<int16_t>(part << 7 | slot | ((serial >> 16) & 7) << 13);
}

// a job let go (its place in the arena wanted): a part whose positions are all still its markers (never sent, or sent and
// to be sent again) gets its positions back. Only the positions' buffer, each slot's marker checked: the colours are inside
// the chain, which the game may have built again over them since (tags there: written over, the DMA would loop)
void retire(uint64_t serial, size_t off) {
    const JobHead* h = reinterpret_cast<const JobHead*>(g_arena.get() + off);
    Idx& ix = g_idx[serial & (kIdx - 1)];
    if (ix.serial.load(std::memory_order_relaxed) == serial) ix.serial.store(0, std::memory_order_release);
    const JobPart* parts = parts_of(h);
    for (uint32_t k = 0; k < h->nparts; ++k) {
        const JobPart& p = parts[k];
        if (p.marked == 0 || p.n == 0) continue;
        bool all = true;
        for (uint32_t s = 0; s < p.n && all; ++s) {
            int16_t mk[3];
            marker(serial, k, s, mk);
            all = std::memcmp(ram(p.pos_at + 6 * s), mk, 6) == 0;
        }
        if (!all) continue;
        EeRounding fp;
        for (uint32_t s = 0; s < p.n; ++s) {
            int16_t pos[3];
            uint8_t rgba[4];
            job_vertex(h, slots_of(h)[p.first + s], pos, rgba);
            std::memcpy(ram_w(p.pos_at + 6 * s), pos, 6);
        }
        ++g_jc.retired_live;
    }
}

// room for a job of `bytes` in the arena (the jobs there before let go)
uint8_t* job_alloc(size_t bytes) {
    if (!g_arena) g_arena = std::make_unique<uint8_t[]>(kArena);
    if (g_aw + bytes > kArena) {
        // (the end's jobs, from the lap before, let go: the next lap starts at 0)
        while (!g_jobs.empty() && g_jobs.front().second >= g_aw) {
            retire(g_jobs.front().first, g_jobs.front().second);
            g_jobs.pop_front();
        }
        g_aw = 0;
    }
    while (!g_jobs.empty() && g_jobs.front().second >= g_aw && g_jobs.front().second < g_aw + bytes) {
        retire(g_jobs.front().first, g_jobs.front().second);
        g_jobs.pop_front();
    }
    uint8_t* p = g_arena.get() + g_aw;
    return p;
}

// the moby program's start a part's chain calls (the NEXT tag before its colours points at a REF to the class's data, then a
// CNT whose VIF codes hold the MSCAL); -1 none found
int part_start(uint32_t w1) {
    const uint32_t next = rd<uint32_t>(ram(w1 - 0x10), 4) & 0x1ffffff0u;
    for (uint32_t q = 0; q < 3; ++q)
        for (int w = 2; w < 4; ++w) {
            const uint32_t code = rd<uint32_t>(ram(next + 16 * q), 4 * static_cast<size_t>(w));
            if (((code >> 24) & 0x7f) == 0x14) return static_cast<int>(code & 0xffff);
        }
    return -1;
}

}  // namespace

bool moby_jobs_on() { return g_jobs_any.load(std::memory_order_relaxed); }

bool moby_job_record(uint32_t rec, uint32_t* next) {
    const uint8_t* r = ram(rec);
    const uint32_t count = rd<uint16_t>(r, 0);
    ++g_jc.records;
    auto cpu = [&] {
        ++g_jc.cpu;
        return moby_skin_record(rec, next);
    };
    if (count == 0 || count > 64 || ee_detail::g_spr == nullptr || rd<uint16_t>(r, 0x14) != 0) return cpu();
    const uint32_t joints = std::min<uint32_t>(std::max<uint32_t>(1, rd<uint16_t>(r, 0x10)), 0x3800 / 0x40);
    const auto* jrows = reinterpret_cast<const float(*)[16]>(ee_detail::g_spr);
    const auto* normals = reinterpret_cast<const float(*)[2]>(ee_detail::g_spr + 0x3800);
    thread_local std::vector<SkinPacket> packets;
    thread_local std::vector<JobPart> parts;
    packets.resize(count);
    parts.assign(count, JobPart{});
    bool any = false;
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t w0 = rd<uint32_t>(r, 0xc0 + 8 * k), w1 = rd<uint32_t>(r, 0xc4 + 8 * k);
        const uint8_t* tag_pos = ram(w1 - 0x20);
        const uint8_t* tag_col = ram(w1 - 0x10);
        const uint32_t vp = rd<uint32_t>(tag_pos, 12), vc = rd<uint32_t>(tag_col, 12);
        if ((vp >> 24 & 0x6f) != 0x69 || (vc >> 24 & 0x6f) != 0x6e || !skin_decode(ram((w0 & ~0xffu) >> 4), w0 & 0xff, packets[k])) return cpu();
        if (((vp >> 16) & 0xff) != packets[k].n_slots || ((vc >> 16) & 0xff) != packets[k].n_slots || packets[k].n_slots > 127) return cpu();
        parts[k].pos_at = rd<uint32_t>(tag_pos, 4);
        parts[k].col_at = w1;
        parts[k].marked = part_start(w1) == 0x0e ? 1 : 0;
        any |= parts[k].marked != 0;
    }
    if (!any) return cpu();
    // (mode 5) the reference's result, VU0 as it is now
    const bool check = moby_mode() == 5;
    thread_local RecordResult ref;
    if (check && !skin_record(rec, ref)) return cpu();
    // VU0's quadwords as rows of the job: each a joint's row, a blend's, or (read before any store) VU0's on entry
    thread_local std::vector<std::array<float, 4>> rows;
    thread_local std::vector<uint32_t> joint_row;  // (per joint, and one for the zeros past the count: its first row, or none)
    thread_local std::vector<JobSlot> slots;
    rows.clear();
    slots.clear();
    joint_row.assign(joints + 1, UINT32_MAX);
    uint16_t map[256];
    bool mapped[256] = {}, written[256] = {};
    const uint8_t* vu0m = vu0::global().st.mem.data();
    auto at = [&](uint8_t a) -> uint16_t {
        if (!mapped[a]) {
            map[a] = static_cast<uint16_t>(rows.size());
            rows.emplace_back();
            std::memcpy(rows.back().data(), vu0m + 16 * static_cast<size_t>(a), 16);
            mapped[a] = true;
        }
        return map[a];
    };
    auto store_joint = [&](uint8_t a, uint32_t j) {
        const uint32_t ji = j < joints ? j : joints;
        if (joint_row[ji] == UINT32_MAX) {
            joint_row[ji] = static_cast<uint32_t>(rows.size());
            for (int q = 0; q < 4; ++q) {
                rows.emplace_back();
                if (j < joints) std::memcpy(rows.back().data(), jrows[j] + 4 * q, 16);
                else rows.back().fill(0.0f);
            }
        }
        for (int q = 0; q < 4; ++q) {
            const uint8_t x = static_cast<uint8_t>(a + q);
            map[x] = static_cast<uint16_t>(joint_row[ji] + static_cast<uint32_t>(q));
            mapped[x] = written[x] = true;
        }
    };
    thread_local uint32_t gen = 0;
    thread_local uint32_t cache_gen[512] = {}, cache_slot[512] = {};
    ++gen;
    for (uint32_t k = 0; k < count; ++k) {
        const SkinPacket& p = packets[k];
        JobPart& jp = parts[k];
        jp.first = static_cast<uint32_t>(slots.size());
        jp.n = p.n_slots;
        jp.tail = p.tail;
        for (const auto& mt : p.matrix_transfers) store_joint(mt[1], mt[0]);
        for (const SkinVertex& sv : p.vertices) {
            JobSlot sl{};
            if (sv.kind == SkinKind::Single) {
                store_joint(sv.store, sv.joint);
                for (int q = 0; q < 4; ++q) sl.row[q] = at(static_cast<uint8_t>(sv.src[0] + q));
            } else {
                if (sv.kind == SkinKind::TwoWay) store_joint(sv.store, sv.joint);
                const int nw = sv.kind == SkinKind::TwoWay ? 2 : 3;
                float w[3];
                for (int i = 0; i < nw; ++i) w[i] = static_cast<float>(sv.weight[i]) * (1.0f / 4096.0f) * 16.0f;
                float m[16];
                for (int q = 0; q < 4; ++q) {
                    const std::array<float, 4> a0 = rows[at(static_cast<uint8_t>(sv.src[0] + q))], a1 = rows[at(static_cast<uint8_t>(sv.src[1] + q))];
                    const std::array<float, 4> a2 = nw == 3 ? rows[at(static_cast<uint8_t>(sv.src[2] + q))] : std::array<float, 4>{};
                    for (int l = 0; l < 4; ++l) {
                        float a = a0[static_cast<size_t>(l)] * w[0];
                        a = a + a1[static_cast<size_t>(l)] * w[1];
                        if (nw == 3) a = a + a2[static_cast<size_t>(l)] * w[2];
                        m[4 * q + l] = a;
                    }
                }
                const uint32_t r0 = static_cast<uint32_t>(rows.size());
                for (int q = 0; q < 4; ++q) {
                    rows.emplace_back();
                    std::memcpy(rows.back().data(), m + 4 * q, 16);
                    const uint8_t x = static_cast<uint8_t>(sv.blend_store + q);
                    map[x] = static_cast<uint16_t>(r0 + static_cast<uint32_t>(q));
                    mapped[x] = written[x] = true;
                    sl.row[q] = static_cast<uint16_t>(r0 + static_cast<uint32_t>(q));
                }
            }
            std::memcpy(sl.pos, sv.pos, 6);
            std::memcpy(sl.ta, normals[sv.normal[0]], 8);
            std::memcpy(sl.te, normals[sv.normal[1]], 8);
            cache_gen[sv.cache_index & 0x1ff] = gen;
            cache_slot[sv.cache_index & 0x1ff] = static_cast<uint32_t>(slots.size());
            slots.push_back(sl);
        }
        for (size_t d = 0; d < p.duplicates.size() && jp.first + p.vertices.size() + d < jp.first + jp.n; ++d) {
            const uint32_t ci = p.duplicates[d] & 0x1ff;
            if (cache_gen[ci] != gen) return cpu();  // (a vertex of a record before: the reference does it)
            slots.push_back(slots[cache_slot[ci]]);
        }
        if (slots.size() != jp.first + jp.n) return cpu();
        for (uint32_t s = 0; s < jp.n; ++s) slots[jp.first + s].flat = s >= jp.n - jp.tail ? 1 : 0;
    }
    if (rows.size() > 0xffff) return cpu();
    // the job
    const size_t bytes = (sizeof(JobHead) + count * sizeof(JobPart) + rows.size() * 16 + slots.size() * sizeof(JobSlot) + (check ? slots.size() * sizeof(JobRef) : 0) + 15) & ~size_t{15};
    uint8_t* mem = job_alloc(bytes);
    JobHead* h = reinterpret_cast<JobHead*>(mem);
    *h = JobHead{};
    h->serial = ++g_serial;
    h->nparts = count;
    h->nrows = static_cast<uint32_t>(rows.size());
    h->nslots = static_cast<uint32_t>(slots.size());
    h->bytes = static_cast<uint32_t>(bytes);
    h->check = check ? 1 : 0;
    std::memcpy(h->flat, r + 0xac, 4);
    std::memcpy(h->light, r + 0x40, sizeof h->light);
    std::memcpy(const_cast<JobPart*>(parts_of(h)), parts.data(), count * sizeof(JobPart));
    std::memcpy(const_cast<std::array<float, 4>*>(rows_of(h)), rows.data(), rows.size() * 16);
    std::memcpy(const_cast<JobSlot*>(slots_of(h)), slots.data(), slots.size() * sizeof(JobSlot));
    if (check) {
        auto* refs = const_cast<JobRef*>(refs_of(h));
        for (uint32_t k = 0; k < count; ++k)
            for (uint32_t s = 0; s < parts[k].n; ++s) {
                JobRef& jr = refs[parts[k].first + s];
                std::memcpy(jr.pos, ref.pos[k][s].data(), 6);
                std::memcpy(jr.rgba, ref.rgba[k][s].data(), 4);
                jr.pad = 0;
            }
    }
    Idx& ix = g_idx[h->serial & (kIdx - 1)];
    ix.off.store(static_cast<uint32_t>(g_aw), std::memory_order_relaxed);
    ix.serial.store(h->serial, std::memory_order_release);
    g_jobs.emplace_back(h->serial, g_aw);
    g_aw += bytes;
    g_jobs_any.store(true, std::memory_order_relaxed);
    ++g_jc.jobs;
    // the chain: markers, or the vertices
    bool parts_same = true;
    for (uint32_t k = 0; k < count; ++k) {
        const JobPart& jp = parts[k];
        if (jp.marked != 0) {
            // markers in place of the positions; the colours left to the UNPACK (moby_job_unpack). The words after both blocks
            // written as the game's skinning writes them: the VIF reads them as its codes
            ++g_jc.parts_marked;
            for (uint32_t s = 0; s < jp.n; ++s) {
                int16_t mk[3];
                marker(h->serial, k, s, mk);
                std::memcpy(ram_w(jp.pos_at + 6 * s), mk, 6);
            }
            pad_after(jp.pos_at, jp.n * 6, true);
            pad_after(jp.col_at, jp.n * 4, false);
            continue;
        }
        ++g_jc.parts_cpu;
        for (uint32_t s = 0; s < jp.n; ++s) {
            int16_t pos[3];
            uint8_t rgba[4];
            job_vertex(h, slots[jp.first + s], pos, rgba);
            if (check) parts_same = parts_same && std::memcmp(pos, ref.pos[k][s].data(), 6) == 0 && std::memcmp(rgba, ref.rgba[k][s].data(), 4) == 0;
            std::memcpy(ram_w(jp.pos_at + 6 * s), pos, 6);
            std::memcpy(ram_w(jp.col_at + 4 * s), rgba, 4);
        }
        pad_after(jp.pos_at, jp.n * 6, true);
        pad_after(jp.col_at, jp.n * 4, false);
    }
    // VU0's matrices as the skinning leaves them
    uint8_t* vu0w = vu0::global().st.mem.data();
    for (int a = 0; a < 256; ++a)
        if (written[a]) std::memcpy(vu0w + 16 * a, rows[map[a]].data(), 16);
    *next = rec + 0x40 + 16 * ((count >> 1) + 9);
    if (check) {
        bool vu0 = true;
        for (int a = 0; a < 256; ++a) {
            if (written[a] != ref.written[static_cast<size_t>(a)]) vu0 = false;
            else if (written[a] && std::memcmp(vu0w + 16 * a, ref.vu0[static_cast<size_t>(a)].data(), 16) != 0) vu0 = false;
        }
        if (!vu0) ++g_jc.vu0_diff;
        if (!parts_same) ++g_jc.part_diff;
        if (*next != ref.next) ++g_jc.next_diff;
    }
    return true;
}

namespace {
// (the VU1 stage's thread) the colours of the positions UNPACK just made, for the colours' UNPACK after it: each a colour, or
// (the lighting left to the GPU) the normal and its job's tag
struct PendingColours {
    uint32_t num = 0;  // (0: none)
    bool valid[256] = {};
    uint32_t q[256][4] = {};
};
thread_local PendingColours g_pc;  // (per thread: the MRP world's private VU1 runs on another)
std::atomic<uint64_t> g_unpack_markers{0}, g_unpack_coloured{0}, g_unpack_lit{0};

const JobHead* job_of(uint64_t serial) {
    const Idx& ix = g_idx[serial & (kIdx - 1)];
    if (ix.serial.load(std::memory_order_acquire) != serial) return nullptr;
    const JobHead* h = reinterpret_cast<const JobHead*>(g_arena.get() + ix.off.load(std::memory_order_relaxed));
    return h->serial == serial ? h : nullptr;
}
}  // namespace

bool moby_light_deferred() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_MRP_MOBY_LIGHT");
        return moby_mode() >= 4 && e != nullptr && std::atoi(e) != 0;
    }();
    return on && g_moby_sink != nullptr;
}

void moby_job_unpack(VUState& st, uint32_t code, uint32_t addr) {
    if (!moby_jobs_on()) return;
    const uint32_t cmd = (code >> 24) & 0x7f;
    const uint32_t num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff;
    if (cmd == 0x6e && (code & 0x4000) != 0 && g_pc.num == num) {
        // the colours (V4-8, unsigned) after the positions: the vertices' colours as the skinning wrote them, or their normals
        for (uint32_t n = 0; n < num; ++n) {
            if (!g_pc.valid[n]) continue;
            std::memcpy(&st.mem[((addr + n) & 0x3ff) * 16], g_pc.q[n], 16);
            g_unpack_coloured.fetch_add(1, std::memory_order_relaxed);
        }
    }
    g_pc.num = 0;
    if (cmd != 0x69) return;
    // the positions (V3-16): each marker's vertex (this part's slot, or another part's whose positions share this memory, written
    // after it)
    const bool defer = moby_light_deferred();
    std::optional<EeRounding> fp;
    bool any = false;
    for (uint32_t n = 0; n < num; ++n) {
        auto* p = reinterpret_cast<uint32_t*>(&st.mem[((addr + n) & 0x3ff) * 16]);
        g_pc.valid[n] = false;
        if (!moby_job_marker(p)) continue;
        if (!fp) fp.emplace();
        JobVertex v;
        if (!moby_job_vertex(p, v, defer)) continue;
        for (int l = 0; l < 3; ++l) p[l] = static_cast<uint32_t>(static_cast<int32_t>(v.pos[l]));
        p[3] = p[0];  // (V3's w: x)
        uint32_t* q = g_pc.q[n];
        if (v.lit) {
            std::memcpy(q, v.n, 12);
            q[3] = kLitTag | static_cast<uint32_t>(v.serial & 0x7fffffffu);
            g_unpack_lit.fetch_add(1, std::memory_order_relaxed);
        } else {
            for (int l = 0; l < 4; ++l) q[l] = v.rgba[l];
        }
        g_pc.valid[n] = any = true;
        g_unpack_markers.fetch_add(1, std::memory_order_relaxed);
    }
    if (any) g_pc.num = num;
}

bool moby_job_vertex(const uint32_t q[3], JobVertex& v, bool defer) {
    const uint32_t y = q[1] & 0xffff, z = q[2] & 0xffff;
    const uint64_t s19 = y | static_cast<uint64_t>((z >> 13) & 7) << 16;
    Idx& ix = g_idx[y];
    const uint64_t serial = ix.serial.load(std::memory_order_acquire);
    if (serial == 0 || (serial & 0x7ffff) != s19) {
        g_jv_gone.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    const JobHead* h = reinterpret_cast<const JobHead*>(g_arena.get() + ix.off.load(std::memory_order_relaxed));
    const uint32_t part = (z >> 7) & 63, slot = z & 127;
    if (h->serial != serial || part >= h->nparts || slot >= parts_of(h)[part].n) {
        g_jv_gone.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    const uint32_t si = parts_of(h)[part].first + slot;
    const JobSlot& sl = slots_of(h)[si];
    v.serial = serial;
    // the lighting left to the GPU: the normal (a slot in the record's flat colour, or a record whose alpha the normal decides,
    // worked out here)
    uint8_t alpha = 0;
    v.lit = defer && sl.flat == 0 && light_alpha(h->light, alpha);
    const bool colour = !v.lit || h->check != 0;
    {
        const std::array<float, 4>* rows = rows_of(h);
        float m[16];
        for (int r = 0; r < 4; ++r) std::memcpy(m + 4 * r, rows[sl.row[r]].data(), 16);
        skin_position(m, sl.pos, v.pos);
        skin_normal(m, sl.ta, sl.te, v.n);
        if (colour) {
            light_colour(v.n, h->light, v.rgba);
            if (sl.flat != 0) std::memcpy(v.rgba, h->flat, 4);
        }
    }
    if (h->check != 0) {
        const JobRef& jr = refs_of(h)[si];
        const uint64_t n = g_jv_checked.fetch_add(1, std::memory_order_relaxed) + 1;
        if (std::memcmp(jr.pos, v.pos, 6) != 0 || std::memcmp(jr.rgba, v.rgba, 4) != 0 || (v.lit && alpha != v.rgba[3])) {
            if (g_jv_diff.fetch_add(1, std::memory_order_relaxed) < 10)
                std::fprintf(stderr, "[mrp-moby] job vertex differs: %d %d %d %02x%02x%02x%02x, the reference's %d %d %d %02x%02x%02x%02x\n", v.pos[0],
                             v.pos[1], v.pos[2], v.rgba[0], v.rgba[1], v.rgba[2], v.rgba[3], jr.pos[0], jr.pos[1], jr.pos[2], jr.rgba[0], jr.rgba[1],
                             jr.rgba[2], jr.rgba[3]);
        }
        if ((n & (n - 1)) == 0 && n >= (1u << 16))
            std::fprintf(stderr, "[mrp-moby] %llu job vertices checked, %llu different\n", static_cast<unsigned long long>(n),
                         static_cast<unsigned long long>(g_jv_diff.load()));
    }
    return true;
}

const float (*moby_lit_job(uint32_t tag))[4] {
    // (the serial's low 31 bits: the job whose index entry holds a serial with them)
    const Idx& ix = g_idx[tag & (kIdx - 1)];
    const uint64_t serial = ix.serial.load(std::memory_order_acquire);
    if (serial == 0 || (serial & 0x7fffffffu) != (tag & 0x7fffffffu)) return nullptr;
    const JobHead* h = job_of(serial);
    return h != nullptr ? h->light : nullptr;
}

void moby_lit_resolve(uint32_t q[4]) {
    const float(*light)[4] = moby_lit_job(q[3]);
    uint8_t rgba[4] = {0, 0, 0, 0x80};
    if (light != nullptr) {
        float n[3];
        std::memcpy(n, q, 12);
        EeRounding fp;
        light_colour(n, light, rgba);
    } else {
        g_jv_gone.fetch_add(1, std::memory_order_relaxed);
    }
    for (int l = 0; l < 4; ++l) q[l] = rgba[l];
}

const std::vector<uint32_t>& tie_col(const TieDraw& d) {
    if (d.lit == nullptr) return d.col;
    MobyLight& L = *d.lit;
    std::call_once(L.once, [&] {
        EeRounding fp;
        L.col.resize(d.col.size());
        for (size_t i = 0; i < d.col.size(); ++i) {
            const uint32_t* e = &L.nrm[(d.col[i] & 0xffffffu) * 4];
            if (e[0] == kMobyLitColour) {
                L.col[i] = e[1];
                continue;
            }
            float n[3];
            std::memcpy(n, e, 12);
            uint8_t rgba[4];
            light_colour(n, L.light, rgba);
            L.col[i] = rgba[0] | rgba[1] << 8 | rgba[2] << 16 | static_cast<uint32_t>(rgba[3]) << 24;
        }
    });
    return L.col;
}

// (testing) what the game's skinning writes around the parts' data: the two quadwords before the colours (the tags and
// VIF codes), the bytes after each block to its quadword's end
std::vector<std::vector<uint8_t>> g_v_before;
uint64_t g_v_tag_changed = 0, g_v_pad_changed = 0, g_v_tag_parts = 0;
void around(std::vector<std::vector<uint8_t>>& out) {
    out.clear();
    for (size_t k = 0; k < g_v_res.pos.size(); ++k) {
        const size_t np = g_v_res.pos[k].size() * 6, nc = g_v_res.rgba[k].size() * 4;
        std::vector<uint8_t> b(0x20 + 16 + 16);
        std::memcpy(b.data(), ram(g_v_res.col_at[k] - 0x20), 0x20);
        std::memcpy(b.data() + 0x20, ram(g_v_res.col_at[k] + static_cast<uint32_t>(nc)), 16);
        std::memcpy(b.data() + 0x30, ram(g_v_res.pos_at[k] + static_cast<uint32_t>(np)), 16);
        out.push_back(std::move(b));
    }
}

void moby_skin_verify_begin(uint32_t rec) {
    g_v_on = skin_record(rec, g_v_res);  // (a shadow mesh's record too: its parts; its second phase RAC2_MRP_SHADOW_CHECK's)
    ++g_v.records;
    if (!g_v_on) ++g_v.refused;
    else around(g_v_before);
}

void moby_skin_verify_end(uint32_t next) {
    if (!g_v_on) return;
    g_v_on = false;
    bool chain = true;
    for (size_t k = 0; k < g_v_res.pos.size(); ++k) {
        chain = chain && std::memcmp(ram(g_v_res.pos_at[k]), g_v_res.pos[k].data(), g_v_res.pos[k].size() * 6) == 0;
        chain = chain && std::memcmp(ram(g_v_res.col_at[k]), g_v_res.rgba[k].data(), g_v_res.rgba[k].size() * 4) == 0;
    }
    // VU0's matrices (the quadwords the reference stored: what the next records read); the program's other quadwords (its
    // working memory) counted, not checked
    bool vu0 = true;
    for (int q = 0; q < 256; ++q) {
        const bool eq = std::memcmp(vu0::global().st.mem.data() + 16 * q, g_v_res.vu0[static_cast<size_t>(q)].data(), 16) == 0;
        if (g_v_res.written[static_cast<size_t>(q)]) vu0 = vu0 && eq;
        else if (!eq) ++g_v.scratch_qw;
    }
    const bool nx = g_v_res.shadow || next == g_v_res.next;
    if (chain && vu0 && nx) ++g_v.same;
    if (!chain) ++g_v.chain_diff;
    if (!vu0) ++g_v.vu0_diff;
    if (!nx) ++g_v.next_diff;
    {
        std::vector<std::vector<uint8_t>> after;
        around(after);
        for (size_t k = 0; k < after.size(); ++k) {
            ++g_v_tag_parts;
            const size_t np = g_v_res.pos[k].size() * 6, nc = g_v_res.rgba[k].size() * 4;
            if (std::memcmp(after[k].data(), g_v_before[k].data(), 0x20) != 0) {
                if (g_v_tag_changed++ < 3) {
                    std::fprintf(stderr, "[mrp-moby] part tags before:");
                    for (int i = 0; i < 8; ++i) std::fprintf(stderr, " %08x", rd<uint32_t>(g_v_before[k].data(), 4 * i));
                    std::fprintf(stderr, "\n[mrp-moby]           after: ");
                    for (int i = 0; i < 8; ++i) std::fprintf(stderr, " %08x", rd<uint32_t>(after[k].data(), 4 * i));
                    std::fprintf(stderr, "\n");
                }
            }
            const size_t pc = (16 - nc % 16) % 16, pp = (16 - np % 16) % 16;
            uint8_t want_c[16] = {}, want_p[16] = {};
            if (pp >= 2) want_p[0] = 1;
            if (std::memcmp(after[k].data() + 0x20, want_c, pc) != 0 || std::memcmp(after[k].data() + 0x30, want_p, pp) != 0)
            {
                ++g_v_pad_changed;
                static int shown = 0;
                if (shown++ < 6) {
                    std::fprintf(stderr, "[mrp-moby] part of %zu slots: after the colours (%zu bytes) the game's", g_v_res.pos[k].size(), pc);
                    for (size_t i = 0; i < pc; ++i) std::fprintf(stderr, " %02x", after[k][0x20 + i]);
                    std::fprintf(stderr, "; after the positions (%zu bytes)", pp);
                    for (size_t i = 0; i < pp; ++i) std::fprintf(stderr, " %02x", after[k][0x30 + i]);
                    std::fprintf(stderr, "\n");
                }
            }
        }
    }
    // (the game's result kept: the next record's reference starts from VU0's real matrices)
}

void moby_check_report() {
    if (g_jc.records != 0)
        std::fprintf(stderr, "[mrp-moby] jobs: %llu records, %llu jobs, %llu by the reference; parts %llu marked, %llu worked out here; %llu let go "
                             "unread; checks: VU0 differing %llu, parts %llu, next %llu; job vertices %llu checked, %llu differing, %llu gone; UNPACK: %llu "
                             "positions from markers, %llu colours (%llu normals for the GPU)\n",
                     (unsigned long long)g_jc.records, (unsigned long long)g_jc.jobs, (unsigned long long)g_jc.cpu, (unsigned long long)g_jc.parts_marked,
                     (unsigned long long)g_jc.parts_cpu, (unsigned long long)g_jc.retired_live, (unsigned long long)g_jc.vu0_diff,
                     (unsigned long long)g_jc.part_diff, (unsigned long long)g_jc.next_diff, (unsigned long long)g_jv_checked.load(),
                     (unsigned long long)g_jv_diff.load(), (unsigned long long)g_jv_gone.load(), (unsigned long long)g_unpack_markers.load(),
                     (unsigned long long)g_unpack_coloured.load(), (unsigned long long)g_unpack_lit.load());
    if (g_v.records != 0)
        std::fprintf(stderr, "[mrp-moby] skip check: %llu records, %llu not the reference's (shadow meshes), %llu the same; chain data differing %llu, "
                             "VU0's matrices %llu, the next record %llu (VU0's other quadwords: %llu differing, the program's working memory)\n",
                     (unsigned long long)g_v.records, (unsigned long long)g_v.refused, (unsigned long long)g_v.same, (unsigned long long)g_v.chain_diff,
                     (unsigned long long)g_v.vu0_diff, (unsigned long long)g_v.next_diff, (unsigned long long)g_v.scratch_qw);
    if (g_v_tag_parts != 0)
        std::fprintf(stderr, "[mrp-moby] skip check: of %llu parts, the game's skinning changed the tags before the data in %llu; the padding after it "
                             "differs from the reference's in %llu\n",
                     (unsigned long long)g_v_tag_parts, (unsigned long long)g_v_tag_changed, (unsigned long long)g_v_pad_changed);
    if (g_n.records == 0) return;
    std::fprintf(stderr,
                 "[mrp-moby] %llu records, %llu parts (%llu skipped): %llu slots, positions %llu the same, %llu differing (+%llu duplicates "
                 "differing), colours %llu the same, %llu differing\n",
                 (unsigned long long)g_n.records, (unsigned long long)g_n.parts, (unsigned long long)g_n.parts_skipped, (unsigned long long)g_n.slots,
                 (unsigned long long)g_n.pos_same, (unsigned long long)g_n.pos_diff, (unsigned long long)g_n.dup_pos_diff, (unsigned long long)g_n.col_same,
                 (unsigned long long)g_n.col_diff);
}

}  // namespace rac2::mrp

// ---- The shadow mesh (a record's +0x14 / +0x16): the skinning's second phase ----
//
// The game's skinning (L1 0x2d3870 .., after the parts): the shadow's header, +0x16 quadwords right after the record (at its
// `next`), to the scratchpad's 0x1c00 -- its first three quadwords the rows VU0 takes as vf22..vf24 --, then from its +0x40 a list
// of entries (8 bytes: (data >> 4) << 8 | quadwords, the chain address the result goes to; a zero data word ends it). Each
// entry's data: +0 the vertex count n, +4 / +8 the positions' and the colours' offsets in the output (from the scratchpad's
// 0x3000), +0xc its size (bytes); from +0x10 the vertices, 16 bytes each: x y z (s16), the two normal angle bytes (+6, +7: the
// normal table at 0x3800, as the parts'), the joints (+8 .. +0xa; +0xb: 0 / 1 one joint, 2 two, more three), the weights
// (+0xc ..). Per vertex VU0's program (micro 0x121 two joints, 0x12d one, 0x111 three) blends the joints' matrices
// (the scratchpad's 0x40 each), transforms the position (truncated to integers) and the normal, lights it by the record's
// rows (+0x40 .. +0x60 as vf25..vf27, +0x70 .. +0x90 times 0.25 as vf28..vf30, vf31 = 65536.875 x 3, w 65536.0078) and
// takes the header's rows by the normal (vf3.xy + 1, FTOI12). Written: the position (3 x s16), the colour (the low bytes of
// the light's floats; alpha the record's +0x14 low byte), a word of vf3's x y halved (s16 each, from the output's start).
// Each entry's output then goes to the chain by fromSPR (its size, from 0x3000).
namespace rac2::mrp {

namespace {

struct ShadowEntry {
    uint32_t dest = 0, bytes = 0;
    std::vector<uint8_t> out;    // the output as the game's skinning leaves it on the scratchpad
    std::vector<uint8_t> known;  // (per byte) written by it: 1; else the scratchpad's stale bytes there
};

inline float f_at(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
inline uint32_t u_of_f(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

// one vertex by VU0's program
// VU0's registers the phase leaves (after its last vertex: each entry ends with a vertex of zeros)
struct ShadowRegs {
    float vf1[4], vf2[4], vf3[4], vf4[4], vf5z, vf7[4], vf8[4], vf9[4], vf10[4][4], vf14[4][4], vf18[4][4], acc[4];
    bool two = false;  // (vf9, vf14..17: a vertex of two joints met)
    int16_t vi11 = 0;
};

bool shadow_vertex(const uint8_t* v, const float lr[3][4], const float lc[3][4], const float l31[4], const float hdr[3][4], uint8_t alpha,
                   int16_t pos[3], uint8_t rgba[4], uint32_t& third, ShadowRegs* regs = nullptr) {
    const uint8_t* spr = ee_detail::g_spr;
    const uint8_t b3 = v[0xb];
    float m[4][4];  // vf18..vf21
    auto joint = [&](uint8_t j, int r, int l) { return f_at(spr + 64u * j + 16u * static_cast<uint32_t>(r) + 4u * static_cast<uint32_t>(l)); };
    if (b3 < 2) {
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) m[r][l] = joint(v[8], r, l);
        if (regs != nullptr) regs->vi11 = 0x12d;
    } else if (b3 == 2) {
        float w[4];
        for (int l = 0; l < 4; ++l) w[l] = static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>(v[0xc + l]) << 4)) * (1.0f / 4096.0f);
        const float w0 = w[0], w1 = w[1];
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) m[r][l] = joint(v[8], r, l) * w0 + joint(v[9], r, l) * w1;
        if (regs != nullptr) {
            regs->two = true, regs->vi11 = 0x121;
            std::memcpy(regs->vf9, w, sizeof w);
            for (int r = 0; r < 4; ++r)
                for (int l = 0; l < 4; ++l) regs->vf14[r][l] = joint(v[9], r, l);
        }
    } else {
        // three joints (micro 0x111: vf9 ITOF12, then per row MULA j0 w0, MADDA j1 w1, MADD j2 w2 into vf18 .. vf21)
        float w[4];
        for (int l = 0; l < 4; ++l) w[l] = static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>(v[0xc + l]) << 4)) * (1.0f / 4096.0f);
        const float w0 = w[0], w1 = w[1], w2 = w[2];
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) m[r][l] = (joint(v[8], r, l) * w0 + joint(v[9], r, l) * w1) + joint(v[10], r, l) * w2;
        if (regs != nullptr) {
            regs->two = true, regs->vi11 = 0x111;
            std::memcpy(regs->vf9, w, sizeof w);
            for (int r = 0; r < 4; ++r)
                for (int l = 0; l < 4; ++l) regs->vf14[r][l] = joint(v[9], r, l);
        }
    }
    if (regs != nullptr)
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) regs->vf10[r][l] = joint(v[8], r, l), regs->vf18[r][l] = m[r][l];
    // the normal: the table's two entries (x0 y0, x1 y1): (x0 x1, y0 x1, y1)
    const float* ta = reinterpret_cast<const float*>(spr + 0x3800 + 8u * v[6]);
    const float* te = reinterpret_cast<const float*>(spr + 0x3800 + 8u * v[7]);
    const float n0 = ta[0] * te[0], n1 = ta[1] * te[0], n2 = 0.0f + te[1];
    float n[4], p[4];
    const float x = static_cast<float>(static_cast<int16_t>(v[0] | v[1] << 8)), y = static_cast<float>(static_cast<int16_t>(v[2] | v[3] << 8));
    const float z = static_cast<float>(static_cast<int16_t>(v[4] | v[5] << 8));
    for (int l = 0; l < 4; ++l) {
        n[l] = (m[0][l] * n0 + m[1][l] * n1) + m[2][l] * n2;
        p[l] = ((m[0][l] * x + m[1][l] * y) + m[2][l] * z) + m[3][l] * 1.0f;
    }
    float c[4], h[4];
    for (int l = 0; l < 3; ++l) c[l] = std::max((lr[0][l] * n[0] + lr[1][l] * n[1]) + lr[2][l] * n[2], 0.0f);
    for (int l = 0; l < 4; ++l) h[l] = (hdr[0][l] * n[0] + hdr[1][l] * n[1]) + hdr[2][l] * n[2];
    for (int l = 0; l < 4; ++l) {  // (w: the record's alpha in the output)
        const float acc = (l31[l] * 1.0f + lc[0][l] * c[0]) + lc[1][l] * c[1];
        const float a = acc + lc[2][l] * c[2];
        if (l < 3) rgba[l] = static_cast<uint8_t>(u_of_f(a) & 0xff);
        if (regs != nullptr) regs->acc[l] = acc, regs->vf2[l] = a;
    }
    if (regs != nullptr) {
        regs->vf5z = n2;
        for (int l = 0; l < 4; ++l) {
            regs->vf4[l] = n[l];
            regs->vf8[l] = l == 0 ? ta[0] : l == 1 ? ta[1] : l == 2 ? te[0] : te[1];
            int32_t pi = static_cast<int32_t>(p[l]);
            std::memcpy(&regs->vf1[l], &pi, 4);
            const int32_t vi = static_cast<int16_t>(v[2 * l] | v[2 * l + 1] << 8);
            std::memcpy(&regs->vf7[l], &vi, 4);
            float h3 = h[l];
            if (l < 2) {
                const int32_t ti = static_cast<int32_t>((h[l] + 1.0f) * 4096.0f);
                std::memcpy(&h3, &ti, 4);
            }
            regs->vf3[l] = h3;
        }
    }
    rgba[3] = alpha;
    for (int l = 0; l < 3; ++l) pos[l] = static_cast<int16_t>(static_cast<int32_t>(p[l]));
    int32_t t[2];
    for (int l = 0; l < 2; ++l) t[l] = static_cast<int32_t>((h[l] + 1.0f) * 4096.0f);
    third = (static_cast<uint32_t>(t[0] >> 1) & 0xffff) | (static_cast<uint32_t>(t[1] >> 1) & 0xffff) << 16;
    return true;
}

// a record's shadow mesh by the reference: its entries' outputs, the record after it; false: not one it does
bool shadow_record(uint32_t rec, uint32_t at, std::vector<ShadowEntry>& out, uint32_t& next, ShadowRegs* regs = nullptr) {
    const uint8_t* r = ram(rec);
    const uint32_t w14 = rd<uint32_t>(r, 0x14);
    const uint32_t hq = w14 >> 16;
    if (hq < 5 || hq > 0x80) return false;
    const uint8_t* h = ram(at);
    float hdr[3][4], lr[3][4], lc[3][4], l31[4];
    for (int i = 0; i < 3; ++i)
        for (int l = 0; l < 4; ++l) {
            hdr[i][l] = f_at(h + 16 * i + 4 * l);
            lr[i][l] = f_at(r + 0x40 + 16 * i + 4 * l);
            lc[i][l] = l < 3 ? f_at(r + 0x70 + 16 * i + 4 * l) * 0.25f : f_at(r + 0x70 + 16 * i + 4 * l);  // (MULx.xyz)
        }
    {
        const float k = f_at(reinterpret_cast<const uint8_t*>("\x70\x00\x80\x47"));  // 0x47800070
        l31[0] = l31[1] = l31[2] = 0.0f + k;
        l31[3] = f_at(reinterpret_cast<const uint8_t*>("\x80\x00\x80\x47"));  // 0x47800080
    }
    out.clear();
    for (uint32_t e = 0; 0x40 + 8 * e + 8 <= hq * 16; ++e) {
        const uint32_t w0 = rd<uint32_t>(h, 0x40 + 8 * e), dest = rd<uint32_t>(h, 0x44 + 8 * e);
        if (w0 == 0) break;
        const uint8_t* d = ram((w0 >> 8) << 4);
        const uint32_t n = rd<uint32_t>(d, 0), po = rd<uint32_t>(d, 4), co = rd<uint32_t>(d, 8), size = rd<uint32_t>(d, 12);
        if (size == 0 || size > 0x800 || (size & 15) != 0 || n > 0x100 || 16 * (n + 1) > 16 * (w0 & 0xff) || po < 16 || co < 16 || po + 6 * n > size || co + 4 * n > size || 4 * n > size)
            return false;
        ShadowEntry se;
        se.dest = dest, se.bytes = size;
        se.out.assign(size, 0), se.known.assign(size, 0);
        auto zero_qw = [&](uint32_t o) {
            for (uint32_t k = 0; k < 16 && o + k < size; ++k) se.out[o + k] = 0, se.known[o + k] = 1;
        };
        zero_qw(po - 16), zero_qw(co - 16), zero_qw(size - 16);
        for (uint32_t i = 0; i < n; ++i) {
            int16_t p[3];
            uint8_t c[4];
            uint32_t t;
            if (!shadow_vertex(d + 0x10 + 16 * i, lr, lc, l31, hdr, static_cast<uint8_t>(w14 & 0xff), p, c, t, regs)) return false;
            std::memcpy(&se.out[po + 6 * i], p, 6);
            std::memcpy(&se.out[co + 4 * i], c, 4);
            std::memcpy(&se.out[4 * i], &t, 4);
            for (uint32_t k = 0; k < 6; ++k) se.known[po + 6 * i + k] = 1;
            for (uint32_t k = 0; k < 4; ++k) se.known[co + 4 * i + k] = 1, se.known[4 * i + k] = 1;
        }
        if (regs != nullptr) {  // (the vertex of zeros after the entry's: VU0's registers as it leaves them)
            static const uint8_t zeros[16] = {};
            int16_t p[3];
            uint8_t c[4];
            uint32_t t;
            shadow_vertex(zeros, lr, lc, l31, hdr, 0, p, c, t, regs);
        }
        out.push_back(std::move(se));
        if (rd<uint32_t>(h, 0x48 + 8 * e) == 0) break;
    }
    next = at + 16 * hq;
    return !out.empty();
}

struct ShadowCheck {
    uint64_t records = 0, refused = 0, same = 0, bytes = 0, bytes_diff = 0, unknown = 0, unknown_zero = 0, next_diff = 0;
} g_sc;
std::vector<ShadowEntry> g_sc_entries;
ShadowRegs g_sc_regs;
uint32_t g_sc_next = 0;
uint64_t g_sc_regs_same = 0, g_sc_regs_diff = 0;
bool g_sc_on = false;

}  // namespace

namespace {
std::vector<ShadowEntry> g_prepared;
ShadowRegs g_prepared_regs;
int shadow_regs(const ShadowRegs& r, bool apply);
}  // namespace

bool moby_shadow_prepare(uint32_t rec, uint32_t at, uint32_t* next) {
    g_prepared_regs.two = false;
    return shadow_record(rec, at, g_prepared, *next, &g_prepared_regs);
}

void moby_shadow_commit() {
    for (const ShadowEntry& se : g_prepared) {
        uint8_t* c = ram_w(se.dest);
        for (uint32_t k = 0; k < se.bytes; ++k)
            if (se.known[k] != 0) c[k] = se.out[k];
    }
    g_prepared.clear();
    shadow_regs(g_prepared_regs, true);  // (VU0's registers as the game's skinning leaves them: the next frame's code reads some)
}

uint32_t moby_record_parts_end(uint32_t rec) { return rec + 0x40 + 16 * ((rd<uint16_t>(ram(rec), 0) >> 1) + 9); }

void moby_shadow_verify_begin(uint32_t rec, uint32_t at) {
    g_sc_on = rd<uint16_t>(ram(rec), 0x14) != 0 || rd<uint16_t>(ram(rec), 0x16) != 0;
    if (!g_sc_on) return;
    ++g_sc.records;
    g_sc_regs.two = false;
    if (!shadow_record(rec, at, g_sc_entries, g_sc_next, &g_sc_regs)) {
        ++g_sc.refused;
        g_sc_on = false;
    }
}

namespace {
// VU0's registers the reference models (`apply`: written; else compared with the game's skinning's, the number differing)
int shadow_regs(const ShadowRegs& r, bool apply) {
    VUState& s = vu0::global().st;
    int diff = 0;
    auto lanes = [&](int vf, const float* f, int mask) {
        for (int l = 0; l < 4; ++l) {
            if (((mask >> l) & 1) == 0) continue;
            const uint32_t u = u_of_f(f[l]);
            if (apply) s.vf[static_cast<size_t>(vf)].u[l] = u;
            else if (s.vf[static_cast<size_t>(vf)].u[l] != u) ++diff;
        }
    };
    lanes(1, r.vf1, 15), lanes(2, r.vf2, 15), lanes(3, r.vf3, 15), lanes(4, r.vf4, 15), lanes(7, r.vf7, 15), lanes(8, r.vf8, 15);
    lanes(5, &r.vf5z - 2, 4);
    for (int k = 0; k < 4; ++k) lanes(10 + k, r.vf10[k], 15), lanes(18 + k, r.vf18[k], 15);
    if (r.two) {
        lanes(9, r.vf9, 15);
        for (int k = 0; k < 4; ++k) lanes(14 + k, r.vf14[k], 15);
    }
    for (int l = 0; l < 4; ++l) {
        const uint32_t u = u_of_f(r.acc[l]);
        if (apply) s.acc.u[l] = u;
        else if (s.acc.u[l] != u) ++diff;
    }
    return diff;
}
}  // namespace

void moby_shadow_verify_end(uint32_t next) {
    if (!g_sc_on) return;
    g_sc_on = false;
    if (const int d = shadow_regs(g_sc_regs, false); d == 0) ++g_sc_regs_same;
    else if (g_sc_regs_diff++ < 8) {
        const VUState& vs = vu0::global().st;
        std::fprintf(stderr, "[mrp-shadow] VU0's registers: %d lanes differ (vf1 %08x/%08x vf2 %08x/%08x vf4 %08x/%08x acc %08x/%08x)\n", d,
                     vs.vf[1].u[0], u_of_f(g_sc_regs.vf1[0]), vs.vf[2].u[0], u_of_f(g_sc_regs.vf2[0]), vs.vf[4].u[0], u_of_f(g_sc_regs.vf4[0]),
                     vs.acc.u[0], u_of_f(g_sc_regs.acc[0]));
    }
    bool same = true;
    for (const ShadowEntry& se : g_sc_entries) {
        const uint8_t* c = ram(se.dest);
        for (uint32_t k = 0; k < se.bytes; ++k) {
            if (se.known[k] == 0) {
                ++g_sc.unknown;
                if (c[k] == 0) ++g_sc.unknown_zero;
                continue;
            }
            ++g_sc.bytes;
            if (c[k] != se.out[k]) {
                same = false;
                if (g_sc.bytes_diff++ < 12)
                    std::fprintf(stderr, "[mrp-shadow] chain %08x +%x: game %02x, reference %02x\n", se.dest, k, c[k], se.out[k]);
            }
        }
    }
    if (next != g_sc_next) {
        same = false;
        if (g_sc.next_diff++ < 5) std::fprintf(stderr, "[mrp-shadow] next: game %08x, reference %08x\n", next, g_sc_next);
    }
    if (same) ++g_sc.same;
    static bool once = [] {
        std::atexit([] {
            std::fprintf(stderr, "[mrp-shadow] check: %llu records with a shadow mesh, %llu refused, %llu the same; bytes %llu, differing %llu; not "
                         "written %llu (zero in the chain %llu); next differing %llu; VU0's registers as the game's %llu, other %llu\n",
                         (unsigned long long)g_sc.records, (unsigned long long)g_sc.refused, (unsigned long long)g_sc.same, (unsigned long long)g_sc.bytes,
                         (unsigned long long)g_sc.bytes_diff, (unsigned long long)g_sc.unknown, (unsigned long long)g_sc.unknown_zero,
                         (unsigned long long)g_sc.next_diff, (unsigned long long)g_sc_regs_same, (unsigned long long)g_sc_regs_diff);
        });
        return true;
    }();
    (void)once;
}

}  // namespace rac2::mrp
