// See gs_raster.h.
#include <runtime/gs/gs_raster.h>

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace rac2::gs {

namespace {

constexpr uint32_t kVram = 4u * 1024 * 1024;
enum : uint32_t { CT32 = 0, CT24 = 1, CT16 = 2, CT16S = 0xa };

uint32_t bits(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }
int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

struct Rgba {
    int r = 0, g = 0, b = 0, a = 0;
};

// the depth buffers, per ZBUF base (block): 32-bit values, 2048 pixels wide (the GS's widest buffer), 2048 rows
struct DepthBuffers {
    std::unordered_map<uint32_t, std::vector<uint32_t>> bufs;
    uint32_t* at(uint32_t zbp, int x, int y) {
        auto& b = bufs[zbp];
        if (b.empty()) b.assign(2048u * 2048u, 0);
        return &b[(static_cast<size_t>(y) & 2047) * 2048 + (static_cast<size_t>(x) & 2047)];
    }
};
DepthBuffers& depth() {
    static DepthBuffers d;
    return d;
}

// A frame's pixel as RGBA (16-bit: 5 bits a channel scaled up, the alpha bit as 0x80)
Rgba fb_get(const Gs& gs, uint32_t psm, uint32_t bp, uint32_t bw, int x, int y) {
    const uint32_t v = gs.read_pixel(psm, bp, bw, static_cast<uint32_t>(x), static_cast<uint32_t>(y));
    if (psm == CT16 || psm == CT16S)
        return {static_cast<int>((v & 0x1f) << 3), static_cast<int>(((v >> 5) & 0x1f) << 3), static_cast<int>(((v >> 10) & 0x1f) << 3),
                (v & 0x8000) ? 0x80 : 0};
    return {static_cast<int>(v & 0xff), static_cast<int>((v >> 8) & 0xff), static_cast<int>((v >> 16) & 0xff),
            psm == CT24 ? 0x80 : static_cast<int>(v >> 24)};
}

// Writes `c` (FBMSK: the bits kept; `rgb_only`: the alpha kept too)
void fb_put(Gs& gs, uint32_t psm, uint32_t bp, uint32_t bw, int x, int y, const Rgba& c, uint32_t fbmsk, bool rgb_only) {
    if (rgb_only) fbmsk |= 0xff000000u;
    const uint32_t v32 = static_cast<uint32_t>(c.r) | (static_cast<uint32_t>(c.g) << 8) | (static_cast<uint32_t>(c.b) << 16) |
                         (static_cast<uint32_t>(c.a & 0xff) << 24);
    if (psm == CT16 || psm == CT16S) {
        uint32_t v = (static_cast<uint32_t>(c.r) >> 3) | ((static_cast<uint32_t>(c.g) >> 3) << 5) | ((static_cast<uint32_t>(c.b) >> 3) << 10) |
                     ((c.a & 0x80) ? 0x8000u : 0u);
        const uint32_t m = ((fbmsk >> 3) & 0x1f) | (((fbmsk >> 11) & 0x1f) << 5) | (((fbmsk >> 19) & 0x1f) << 10) | ((fbmsk >> 16) & 0x8000u);
        if (m != 0) v = (gs.read_pixel(psm, bp, bw, static_cast<uint32_t>(x), static_cast<uint32_t>(y)) & m) | (v & ~m);
        gs.write_pixel_raw(psm, bp, bw, static_cast<uint32_t>(x), static_cast<uint32_t>(y), v);
        return;
    }
    if (psm == CT24) fbmsk |= 0xff000000u;
    uint32_t v = v32;
    if (fbmsk != 0) v = (gs.read_pixel(CT32, bp, bw, static_cast<uint32_t>(x), static_cast<uint32_t>(y)) & fbmsk) | (v & ~fbmsk);
    gs.write_pixel_raw(CT32, bp, bw, static_cast<uint32_t>(x), static_cast<uint32_t>(y), v);
}

int wrap(int c, int size, uint32_t mode, uint32_t mn, uint32_t mx) {
    switch (mode) {
    case 0: return c & (size - 1);
    case 1: return std::clamp(c, 0, size - 1);
    case 2: return std::clamp(c, static_cast<int>(mn), static_cast<int>(mx));
    default: return static_cast<int>((static_cast<uint32_t>(c) & mn) | mx) & (size - 1);
    }
}

// The drawing state of one primitive, decoded once
struct Ctx {
    Gs* gs = nullptr;
    const Primitive* p = nullptr;
    uint32_t fbp = 0, fbw = 0, fpsm = 0, fbmsk = 0;
    uint32_t zbp = 0, zpsm = 0;
    bool zmsk = false;
    int sx0 = 0, sx1 = 0, sy0 = 0, sy1 = 0;
    bool ate = false, date = false, datm = false, zte = false;
    uint32_t atst = 0, aref = 0, afail = 0, ztst = 1;
    bool abe = false, pabe = false, colclamp = true, fba = false, tme = false, fst = false, fge = false;
    uint32_t a_a = 0, a_b = 0, a_c = 0, a_d = 0, fix = 0;
    uint32_t tfx = 0;
    bool tcc = false;
    uint32_t wms = 0, wmt = 0, minu = 0, maxu = 0, minv = 0, maxv = 0;
    Rgba fog;
    uint32_t zmax = 0xffffffffu;
    uint32_t filt = 0;   // bilinear: bit 0 on, 1 MMAG linear, 2 MMIN linear, 3 LCM, 4-5 L, 8-19 K (as vk_gs's)
    float q = 1.0f;      // the pixel's Q (the LOD)
    bool mip = false, mip_lin = false;  // mipmapped (TEX1 MXL > 0, MMIN 2..5); MMIN 3 / 5: the two levels blended
    int mxl = 0;
    int dx0 = 1 << 30, dy0 = 1 << 30, dx1 = -1, dy1 = -1;  // the pixels drawn (for note_drawn)
};

void decode(Ctx& c, Gs& gs, const Primitive& p) {
    const DrawState& s = p.st;
    c.gs = &gs;
    c.p = &p;
    c.fbp = bits(s.frame, 0, 9) * 32;
    c.fbw = bits(s.frame, 16, 6);
    c.fpsm = bits(s.frame, 24, 6);
    c.fbmsk = bits(s.frame, 32, 32);
    c.zbp = bits(s.zbuf, 0, 9) * 32;
    c.zpsm = bits(s.zbuf, 24, 4);
    c.zmsk = bits(s.zbuf, 32, 1) != 0;
    c.zmax = c.zpsm == 0 ? 0xffffffffu : c.zpsm == 1 ? 0xffffffu : 0xffffu;
    c.sx0 = static_cast<int>(bits(s.scissor, 0, 11));
    c.sx1 = static_cast<int>(bits(s.scissor, 16, 11));
    c.sy0 = static_cast<int>(bits(s.scissor, 32, 11));
    c.sy1 = static_cast<int>(bits(s.scissor, 48, 11));
    c.ate = bits(s.test, 0, 1) != 0;
    c.atst = bits(s.test, 1, 3);
    c.aref = bits(s.test, 4, 8);
    c.afail = bits(s.test, 12, 2);
    c.date = bits(s.test, 14, 1) != 0;
    c.datm = bits(s.test, 15, 1) != 0;
    c.zte = bits(s.test, 16, 1) != 0;
    c.ztst = bits(s.test, 17, 2);
    if (!c.zte) c.ztst = 1;
    c.tme = bits(s.prim, 4, 1) != 0 && p.tex != nullptr;
    c.fge = bits(s.prim, 5, 1) != 0;
    c.abe = bits(s.prim, 6, 1) != 0;
    c.fst = bits(s.prim, 8, 1) != 0;
    c.a_a = bits(s.alpha, 0, 2);
    c.a_b = bits(s.alpha, 2, 2);
    c.a_c = bits(s.alpha, 4, 2);
    c.a_d = bits(s.alpha, 6, 2);
    c.fix = bits(s.alpha, 32, 8);
    c.pabe = bits(s.pabe, 0, 1) != 0;
    c.colclamp = bits(s.colclamp, 0, 1) != 0;
    c.fba = bits(s.fba, 0, 1) != 0;
    c.tcc = bits(s.tex0, 34, 1) != 0;
    c.tfx = bits(s.tex0, 35, 2);
    c.wms = bits(s.clamp, 0, 2);
    c.wmt = bits(s.clamp, 2, 2);
    c.minu = bits(s.clamp, 4, 10);
    c.maxu = bits(s.clamp, 14, 10);
    c.minv = bits(s.clamp, 24, 10);
    c.maxv = bits(s.clamp, 34, 10);
    {
        static const bool nearest = std::getenv("RAC2_NEAREST") != nullptr, no_mip = std::getenv("RAC2_NO_MIP") != nullptr;
        const uint32_t mmag = bits(s.tex1, 5, 1), mmin = bits(s.tex1, 6, 3);
        const uint32_t min_lin = mmin == 1 || mmin == 4 || mmin == 5 ? 1u : 0u;
        if (!nearest && (mmag | min_lin) != 0)
            c.filt = 1u | (mmag << 1) | (min_lin << 2) | (bits(s.tex1, 0, 1) << 3) | (bits(s.tex1, 19, 2) << 4) | (bits(s.tex1, 32, 12) << 8);
        c.mxl = static_cast<int>(std::min(bits(s.tex1, 2, 3), 3u));
        c.mip = c.mxl != 0 && mmin >= 2 && mmin <= 5 && !c.fst && !no_mip;
        c.mip_lin = mmin == 3 || mmin == 5;
        if (c.mip && c.filt == 0)  // (the LOD's terms, without the bilinear filter)
            c.filt = (bits(s.tex1, 0, 1) << 3) | (bits(s.tex1, 19, 2) << 4) | (bits(s.tex1, 32, 12) << 8);
    }
    c.fog = {static_cast<int>(bits(s.fogcol, 0, 8)), static_cast<int>(bits(s.fogcol, 8, 8)), static_cast<int>(bits(s.fogcol, 16, 8)), 0};
}

// the texel at (cx, cy) of the primitive's level `rel` (0: mip_lo; 1..mip_n: mip_tex), before the wrap modes
Rgba texel_at(const Ctx& c, int cx, int cy, int rel = 0) {
    const TexImage& t = rel == 0 || !c.p->mip_tex[rel - 1] ? *c.p->tex : *c.p->mip_tex[rel - 1];
    // (REGION_CLAMP's bounds are level 0's: shifted down for the level)
    const int sh = rel == 0 ? 0 : c.p->mip_lo + rel;
    const int x = wrap(cx, t.w, c.wms, c.wms == 2 ? c.minu >> sh : c.minu, c.wms == 2 ? c.maxu >> sh : c.maxu);
    const int y = wrap(cy, t.h, c.wmt, c.wmt == 2 ? c.minv >> sh : c.minv, c.wmt == 2 ? c.maxv >> sh : c.maxv);
    const uint32_t px = t.px[static_cast<size_t>(std::clamp(y, 0, t.h - 1)) * t.w + std::clamp(x, 0, t.w - 1)];
    return {static_cast<int>(px & 0xff), static_cast<int>((px >> 8) & 0xff), static_cast<int>((px >> 16) & 0xff), static_cast<int>(px >> 24)};
}

// one level's texel at (u, v) (the level's texels): nearest or bilinear
Rgba sample_level(const Ctx& c, float u, float v, bool lin, int rel) {
    if (!lin) return texel_at(c, static_cast<int>(std::floor(u)), static_cast<int>(std::floor(v)), rel);
    const float pu = u - 0.5f, pv = v - 0.5f;
    const int ix = static_cast<int>(std::floor(pu)), iy = static_cast<int>(std::floor(pv));
    const float fx = std::floor((pu - std::floor(pu)) * 16.0f) / 16.0f, fy = std::floor((pv - std::floor(pv)) * 16.0f) / 16.0f;
    const Rgba a = texel_at(c, ix, iy, rel), b = texel_at(c, ix + 1, iy, rel), d0 = texel_at(c, ix, iy + 1, rel), d1 = texel_at(c, ix + 1, iy + 1, rel);
    auto mix = [&](int p00, int p10, int p01, int p11) {
        const float top = p00 + (p10 - p00) * fx, bot = p01 + (p11 - p01) * fx;
        return static_cast<int>(std::floor(top + (bot - top) * fy));
    };
    return {mix(a.r, b.r, d0.r, d1.r), mix(a.g, b.g, d0.g, d1.g), mix(a.b, b.b, d0.b, d1.b), mix(a.a, b.a, d0.a, d1.a)};
}

// nearest, or bilinear by TEX1's MMAG / MMIN and the LOD; mipmapped (mip): the level by the LOD (rounded, or the two
// around it blended: MMIN 3 / 5), (u, v) in level mip_lo's texels
Rgba sample(const Ctx& c, float u, float v) {
    bool lin = false;
    float lod = 0.0f;
    if ((c.filt & 1u) != 0 || c.mip) {
        const float k = static_cast<float>(static_cast<int32_t>(c.filt << 12) >> 20) / 16.0f;
        lod = (c.filt & 8u) != 0 ? k : std::log2(1.0f / std::max(std::fabs(c.q), 1e-20f)) * static_cast<float>(1u << ((c.filt >> 4) & 3u)) + k;
        if (std::isnan(lod)) lod = 0.0f;
        lin = (c.filt & 1u) != 0 && (lod <= 0.0f ? (c.filt & 2u) != 0 : (c.filt & 4u) != 0);
    }
    if (!c.mip || lod <= 0.0f) return sample_level(c, u, v, lin, 0);
    const int lo = c.p->mip_lo, n = c.p->mip_n;
    lod = std::min(lod, static_cast<float>(c.mxl));
    auto at = [&](int level) {
        const int rel = std::clamp(level - lo, 0, n);
        const float sc = 1.0f / static_cast<float>(1 << rel);
        return sample_level(c, u * sc, v * sc, lin, rel);
    };
    if (!c.mip_lin) return at(static_cast<int>(std::floor(lod + 0.5f)));
    const int l0 = static_cast<int>(std::floor(lod));
    const float f = std::floor((lod - static_cast<float>(l0)) * 16.0f) / 16.0f;
    const Rgba a = at(l0);
    if (f == 0.0f || l0 >= c.mxl) return a;
    const Rgba b = at(l0 + 1);
    auto mx = [&](int x, int y) { return static_cast<int>(std::floor(static_cast<float>(x) + static_cast<float>(y - x) * f)); };
    return {mx(a.r, b.r), mx(a.g, b.g), mx(a.b, b.b), mx(a.a, b.a)};
}

// One pixel: its interpolated colour (0..255, alpha 0x80 = 1), depth, texture coordinates (texels) and fog
void pixel(Ctx& c, int x, int y, Rgba col, uint32_t z, float u, float v, int fog) {
    if (x < c.sx0 || x > c.sx1 || y < c.sy0 || y > c.sy1 || x < 0 || y < 0 || x >= 2048 || y >= 2048) return;
    if (c.tme) {
        const Rgba t = sample(c, u, v);
        switch (c.tfx) {
        case 0:  // modulate
            col.r = clamp255((col.r * t.r) >> 7);
            col.g = clamp255((col.g * t.g) >> 7);
            col.b = clamp255((col.b * t.b) >> 7);
            if (c.tcc) col.a = clamp255((col.a * t.a) >> 7);
            break;
        case 1:  // decal
            col.r = t.r;
            col.g = t.g;
            col.b = t.b;
            if (c.tcc) col.a = t.a;
            break;
        default: {  // highlight / highlight2
            const int af = col.a;
            col.r = clamp255(((col.r * t.r) >> 7) + af);
            col.g = clamp255(((col.g * t.g) >> 7) + af);
            col.b = clamp255(((col.b * t.b) >> 7) + af);
            if (c.tcc) col.a = c.tfx == 2 ? clamp255(t.a + af) : t.a;
            break;
        }
        }
    }
    if (c.fge) {
        col.r = (fog * col.r + (255 - fog) * c.fog.r) >> 8;
        col.g = (fog * col.g + (255 - fog) * c.fog.g) >> 8;
        col.b = (fog * col.b + (255 - fog) * c.fog.b) >> 8;
    }
    // the tests
    bool write_fb = true, write_z = !c.zmsk, write_a = true;
    if (c.ate) {
        bool pass = true;
        const uint32_t a = static_cast<uint32_t>(col.a);
        switch (c.atst) {
        case 0: pass = false; break;
        case 1: pass = true; break;
        case 2: pass = a < c.aref; break;
        case 3: pass = a <= c.aref; break;
        case 4: pass = a == c.aref; break;
        case 5: pass = a >= c.aref; break;
        case 6: pass = a > c.aref; break;
        default: pass = a != c.aref; break;
        }
        if (!pass) {
            switch (c.afail) {
            case 0: return;
            case 1: write_z = false; break;
            case 2: write_fb = false; break;
            default: write_z = false; write_a = false; break;
            }
        }
    }
    Rgba dst;
    const bool need_dst = c.date || (c.abe && (c.a_a == 1 || c.a_b == 1 || c.a_c == 1 || c.a_d == 1)) || c.fbmsk != 0;
    if (need_dst) dst = fb_get(*c.gs, c.fpsm, c.fbp, c.fbw, x, y);
    if (c.date && ((dst.a & 0x80) != 0) != c.datm) return;
    if (z > c.zmax) z = c.zmax;
    if (c.ztst != 1) {
        uint32_t* zb = depth().at(c.zbp, x, y);
        if (c.ztst == 0) return;
        if (c.ztst == 2 ? z < *zb : z <= *zb) return;
    }
    if (write_z && c.zte) *depth().at(c.zbp, x, y) = z;
    if (!write_fb) return;
    if (c.abe && !(c.pabe && col.a < 0x80)) {
        auto pick = [&](uint32_t sel, int cs, int cd) { return sel == 0 ? cs : sel == 1 ? cd : 0; };
        const int ca = c.a_c == 0 ? col.a : c.a_c == 1 ? dst.a : static_cast<int>(c.fix);
        auto blend = [&](int cs, int cd) {
            const int v = (((pick(c.a_a, cs, cd) - pick(c.a_b, cs, cd)) * ca) >> 7) + pick(c.a_d, cs, cd);
            return c.colclamp ? clamp255(v) : (v & 0xff);
        };
        col.r = blend(col.r, dst.r);
        col.g = blend(col.g, dst.g);
        col.b = blend(col.b, dst.b);
    }
    if (c.fba) col.a |= 0x80;
    fb_put(*c.gs, c.fpsm, c.fbp, c.fbw, x, y, col, c.fbmsk, !write_a);
    c.dx0 = std::min(c.dx0, x);
    c.dy0 = std::min(c.dy0, y);
    c.dx1 = std::max(c.dx1, x);
    c.dy1 = std::max(c.dy1, y);
}

// texture coordinates of a vertex in texels (UV, or ST / Q scaled by the texture's size: done per pixel)
struct Attr {
    float r, g, b, a;
    double z;
    float s, t, q, u, v, f;
};
Attr attr_of(const Vertex& v) {
    return {static_cast<float>(v.r), static_cast<float>(v.g), static_cast<float>(v.b), static_cast<float>(v.a), static_cast<double>(v.z),
            v.s, v.t, v.q, v.u, v.v, static_cast<float>(v.fog)};
}

void shade(Ctx& c, int x, int y, const Attr& a) {
    float u = a.u, v = a.v;
    c.q = 1.0f;
    if (c.tme && !c.fst) {
        const float q = a.q != 0.0f ? a.q : 1e-20f;
        c.q = q;
        u = a.s / q * static_cast<float>(c.p->tex->w);
        v = a.t / q * static_cast<float>(c.p->tex->h);
    }
    const double z = std::clamp(a.z, 0.0, 4294967295.0);
    // (rounded, as the GPU's shader: three vertices of alpha 0x80 interpolate to 127.99..., which truncated would fail an
    // alpha test against 0x80 here and there -- the depth then left unwritten, a speckle of the surface behind)
    auto rnd = [](float f) { return clamp255(static_cast<int>(std::floor(f + 0.5f))); };
    pixel(c, x, y, {rnd(a.r), rnd(a.g), rnd(a.b), rnd(a.a)}, static_cast<uint32_t>(z), u, v, rnd(a.f));
}

void triangle(Ctx& c, const Vertex& v0, const Vertex& v1, const Vertex& v2) {
    const float area = (v1.x - v0.x) * (v2.y - v0.y) - (v2.x - v0.x) * (v1.y - v0.y);
    if (area == 0.0f || !std::isfinite(area)) return;
    const int x0 = std::max(c.sx0, static_cast<int>(std::ceil(std::min({v0.x, v1.x, v2.x}))));
    const int x1 = std::min(c.sx1, static_cast<int>(std::ceil(std::max({v0.x, v1.x, v2.x}))) - 1);
    const int y0 = std::max(c.sy0, static_cast<int>(std::ceil(std::min({v0.y, v1.y, v2.y}))));
    const int y1 = std::min(c.sy1, static_cast<int>(std::ceil(std::max({v0.y, v1.y, v2.y}))) - 1);
    if (x0 > x1 || y0 > y1) return;
    const Attr a0 = attr_of(v0), a1 = attr_of(v1), a2 = attr_of(v2);
    const Vertex* vs[3] = {&v0, &v1, &v2};
    // top-left rule: a pixel on an edge is drawn when the edge is a top or a left one
    auto edge = [&](int i, int j, float px, float py) {
        const Vertex& a = *vs[i];
        const Vertex& b = *vs[j];
        float w = (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
        if (area < 0) w = -w;
        if (w == 0.0f) {
            const float dy = area < 0 ? a.y - b.y : b.y - a.y, dx = area < 0 ? a.x - b.x : b.x - a.x;
            const bool top_left = dy < 0 || (dy == 0 && dx > 0);
            return top_left ? 0.0f : -1.0f;
        }
        return w;
    };
    const float inv = 1.0f / std::fabs(area);
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const float px = static_cast<float>(x), py = static_cast<float>(y);
            const float w0 = edge(1, 2, px, py), w1 = edge(2, 0, px, py), w2 = edge(0, 1, px, py);
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            const float l0 = std::max(w0, 0.0f) * inv, l1 = std::max(w1, 0.0f) * inv, l2 = 1.0f - l0 - l1;
            Attr a;
            a.r = a0.r * l0 + a1.r * l1 + a2.r * l2;
            a.g = a0.g * l0 + a1.g * l1 + a2.g * l2;
            a.b = a0.b * l0 + a1.b * l1 + a2.b * l2;
            a.a = a0.a * l0 + a1.a * l1 + a2.a * l2;
            a.z = a0.z * l0 + a1.z * l1 + a2.z * l2;
            a.s = a0.s * l0 + a1.s * l1 + a2.s * l2;
            a.t = a0.t * l0 + a1.t * l1 + a2.t * l2;
            a.q = a0.q * l0 + a1.q * l1 + a2.q * l2;
            a.u = a0.u * l0 + a1.u * l1 + a2.u * l2;
            a.v = a0.v * l0 + a1.v * l1 + a2.v * l2;
            a.f = a0.f * l0 + a1.f * l1 + a2.f * l2;
            shade(c, x, y, a);
        }
    }
}

void sprite(Ctx& c, const Vertex& v0, const Vertex& v1) {
    const float xa = std::min(v0.x, v1.x), xb = std::max(v0.x, v1.x), ya = std::min(v0.y, v1.y), yb = std::max(v0.y, v1.y);
    const int x0 = std::max(c.sx0, static_cast<int>(std::ceil(xa))), x1 = std::min(c.sx1, static_cast<int>(std::ceil(xb)) - 1);
    const int y0 = std::max(c.sy0, static_cast<int>(std::ceil(ya))), y1 = std::min(c.sy1, static_cast<int>(std::ceil(yb)) - 1);
    if (x0 > x1 || y0 > y1) return;
    const Vertex& l = v0.x <= v1.x ? v0 : v1;
    const Vertex& r = v0.x <= v1.x ? v1 : v0;
    const Vertex& t = v0.y <= v1.y ? v0 : v1;
    const Vertex& b = v0.y <= v1.y ? v1 : v0;
    Attr a = attr_of(v1);
    const float dx = xb - xa, dy = yb - ya;
    for (int y = y0; y <= y1; ++y) {
        const float fy = dy > 0 ? (static_cast<float>(y) - ya) / dy : 0.0f;
        a.v = t.v + (b.v - t.v) * fy;
        a.t = t.t + (b.t - t.t) * fy;
        for (int x = x0; x <= x1; ++x) {
            const float fx = dx > 0 ? (static_cast<float>(x) - xa) / dx : 0.0f;
            a.u = l.u + (r.u - l.u) * fx;
            a.s = l.s + (r.s - l.s) * fx;
            shade(c, x, y, a);
        }
    }
}

void line(Ctx& c, const Vertex& v0, const Vertex& v1) {
    const Attr a0 = attr_of(v0), a1 = attr_of(v1);
    const float dx = v1.x - v0.x, dy = v1.y - v0.y;
    const int n = std::max(1, static_cast<int>(std::ceil(std::max(std::fabs(dx), std::fabs(dy)))));
    for (int i = 0; i < n; ++i) {
        const float f = static_cast<float>(i) / static_cast<float>(n);
        Attr a;
        a.r = a0.r + (a1.r - a0.r) * f;
        a.g = a0.g + (a1.g - a0.g) * f;
        a.b = a0.b + (a1.b - a0.b) * f;
        a.a = a0.a + (a1.a - a0.a) * f;
        a.z = a0.z + (a1.z - a0.z) * static_cast<double>(f);
        a.s = a0.s + (a1.s - a0.s) * f;
        a.t = a0.t + (a1.t - a0.t) * f;
        a.q = a0.q + (a1.q - a0.q) * f;
        a.u = a0.u + (a1.u - a0.u) * f;
        a.v = a0.v + (a1.v - a0.v) * f;
        a.f = a0.f + (a1.f - a0.f) * f;
        shade(c, static_cast<int>(std::floor(v0.x + dx * f)), static_cast<int>(std::floor(v0.y + dy * f)), a);
    }
}

}  // namespace

void raster(Gs& gs, const Primitive& p) {
    if (p.type > 6 || p.v.empty()) return;
    Ctx c;
    decode(c, gs, p);
    if (bits(p.st.prim, 4, 1) != 0 && p.tex == nullptr) return;
    switch (p.type) {
    case 0: shade(c, static_cast<int>(std::floor(p.v[0].x)), static_cast<int>(std::floor(p.v[0].y)), attr_of(p.v[0])); break;
    case 1: case 2: if (p.v.size() >= 2) line(c, p.v[0], p.v[1]); break;
    case 3: case 4: case 5: if (p.v.size() >= 3) triangle(c, p.v[0], p.v[1], p.v[2]); break;
    case 6: if (p.v.size() >= 2) sprite(c, p.v[0], p.v[1]); break;
    default: break;
    }
    if (c.dx1 < 0) return;
    // the frame's pages the pixels drawn are in (a 32-bit page is 64 x 32 pixels, a 16-bit one 64 x 64)
    const bool b16 = c.fpsm == CT16 || c.fpsm == CT16S;
    const uint32_t ph = b16 ? 64 : 32, ppr = std::max(1u, c.fbw);
    const uint32_t first = static_cast<uint32_t>(c.dy0) / ph * ppr + static_cast<uint32_t>(c.dx0) / 64;
    const uint32_t last = static_cast<uint32_t>(c.dy1) / ph * ppr + static_cast<uint32_t>(c.dx1) / 64;
    const uint32_t lo = c.fbp * 256 + first * 8192, hi = std::min(kVram, c.fbp * 256 + (last + 1) * 8192);
    if (lo < kVram) gs.note_drawn(lo, hi);
}

bool read_display(const Gs& gs, const Pcrtc& crtc, std::vector<uint32_t>& rgba, int& w, int& h) {
    const bool en1 = bits(crtc.pmode, 0, 1) != 0, en2 = bits(crtc.pmode, 1, 1) != 0;
    if (!en1 && !en2) return false;
    const uint64_t fb = en1 ? crtc.dispfb1 : crtc.dispfb2, disp = en1 ? crtc.display1 : crtc.display2;
    const uint32_t fbp = bits(fb, 0, 9) * 32, fbw = bits(fb, 9, 6), psm = bits(fb, 15, 5);
    const int dbx = static_cast<int>(bits(fb, 32, 11)), dby = static_cast<int>(bits(fb, 43, 11));
    const int magh = static_cast<int>(bits(disp, 23, 4)) + 1, magv = static_cast<int>(bits(disp, 27, 2)) + 1;
    w = (static_cast<int>(bits(disp, 32, 12)) + 1) / magh;
    h = (static_cast<int>(bits(disp, 44, 11)) + 1) / magv;
    // interlaced in field mode (SMODE2 INT and FFMD): each field shows every other line of the frame, the buffer holds one field
    if (bits(crtc.smode2, 0, 1) != 0 && bits(crtc.smode2, 1, 1) != 0) h /= 2;
    if (w <= 0 || h <= 0 || w > 2048 || h > 2048) return false;
    rgba.resize(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const Rgba c = fb_get(gs, psm, fbp, fbw, dbx + x, dby + y);
            rgba[static_cast<size_t>(y) * w + x] =
                static_cast<uint32_t>(c.r) | (static_cast<uint32_t>(c.g) << 8) | (static_cast<uint32_t>(c.b) << 16) | 0xff000000u;
        }
    return true;
}

}  // namespace rac2::gs
