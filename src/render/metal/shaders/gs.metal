// The GS on the GPU's shaders (metal_gs_device.mm; the Vulkan device's are src/render/vk/shaders/gs.vert and gs_main.glsl,
// the same arithmetic). Compiled with fast math, three times: as it is (gs_vert, gs_frag), with FETCH (gs_frag: the
// texture is the target itself, each pixel reading its own texel) and with DSTREAD (gs_frag: any texture, and the target's
// pixel under each fragment, for DATE and C = Ad). The target's pixel is read by framebuffer fetch.
#include <metal_stdlib>
using namespace metal;

// GsPush (gs_device.h), then the CLUT (the fragment shader's)
struct Push {
    float4 target;  // xy: 2 / the target's size in GS pixels; z: Z's largest value (the depth format's)
    int4 tsize;     // TEX0's width, height (texels); CLAMP's WMS, WMT
    int4 region;    // CLAMP's MINU, MAXU, MINV, MAXV
    int4 toff;      // the texture's origin in the image (a frame: its page's x, y); zw: the image's scale, x and y (float bits)
    uint flags;     // see below
    uint fogcol;    // FOGCOL (RGB)
    uint blend;     // see below
    uint texa;      // TA0 | AEM << 8 | TA1 << 16 (a CT24 or 16-bit frame sampled)
    uint t8;        // a T8 texture inside a frame: its pages a row | the frame's << 8 | its first block from the frame's << 16
    uint tfilter;   // bilinear: bit 0 on, 1 MMAG linear, 2 MMIN linear, 3 LCM, 4-5 L, 8-19 K
    uint mip;       // mipmapped (an atlas: see gs_core.cpp's mip_atlas): bits 0-1 the levels after the first, 2-3 the first
                    // (TEX0's), 4 two levels blended (MMIN 3 / 5), 5-6 MXL, 7 on
    uint xyoff;     // (the ties' vertex shader's)
};
struct FragPush {
    Push p;
    uint pal[256];  // a T8 texture's CLUT (texel() returns pal[index])
};

// ---- the vertices: pixel positions with XYOFFSET removed, the 32-bit Z, the colour, ST / Q (or UV in texels) and the fog,
// all interpolated linearly in screen space as the GS does ----

struct VertexIn {
    float2 pos [[attribute(0)]];    // GS pixels
    uint z [[attribute(1)]];
    float4 color [[attribute(2)]];  // RGBA8 unorm (0x80 = 1.0 in the GS's terms: x 255 / 128)
    float3 stq [[attribute(3)]];    // S, T, Q (or U, V in texels, Q = 1)
    float fog [[attribute(4)]];     // 0..255
};

struct VertexOut {
    float4 pos [[position]];
    float4 color [[user(locn0)]];
    float3 stq [[user(locn1)]];
    float fog [[user(locn2)]];
};

vertex VertexOut gs_vert(VertexIn in [[stage_in]], constant Push& pc [[buffer(0)]]) {
    VertexOut o;
    // +0.5: the GS samples a pixel at its integer position, Metal at its centre
    float2 p = (in.pos + 0.5) * pc.target.xy - 1.0;
    float z = fast::min(float(in.z), pc.target.z) * (1.0 / 4294967296.0);
    o.pos = float4(p, z, 1.0);
    o.pos.y = -o.pos.y;  // (the GS's rows down, Metal's clip space up)
    o.color = in.color * 255.0;
    o.stq = in.stq;
    o.fog = in.fog;
    return o;
}

// ---- the pixels (as runtime/gs/gs_raster.cpp does it): the texture's texel (nearest, the GS's wrap modes), the texture
// function (TFX / TCC), fog, the alpha test (ATST / AREF; AFAIL's other half in a second pass), and the source half of the
// blend equation (ALPHA's A / B / D with Cs, its C in SRC1's alpha for the destination half) ----

struct FragIn {
    float4 color [[user(locn0), center_no_perspective]];  // 0..255
    float3 stq [[user(locn1), center_no_perspective]];
    float fog [[user(locn2), center_no_perspective]];
};

struct FragOut {
    float4 color [[color(0), index(0)]];
    float4 src1 [[color(0), index(1)]];
};

#if defined(FETCH) || defined(DSTREAD)
#define HAS_DST
#endif

// (the T8 texture inside a 32-bit frame: runtime/gs/gs_emu.cpp's addr8 / addr32 tables, and addr32's inverse, as bit formulas)
static uint bit(uint v, uint i) { return (v >> i) & 1u; }
// a 32-bit page's block at (bx, by) (8 x 4 blocks)
static uint block32(uint bx, uint by) { return bit(bx, 0u) | bit(by, 0u) << 1 | bit(bx, 1u) << 2 | bit(by, 1u) << 3 | bit(bx, 2u) << 4; }
// an 8-bit block's byte at (x, y) (16 x 16 pixels, 4 columns)
static uint pix8(uint x, uint y) {
    uint c = y >> 2, yy = y & 3u;
    uint xs = x ^ (((yy >> 1) ^ (c & 1u)) << 2);
    return 64u * c + bit(xs, 0u) * 4u + bit(xs, 1u) * 16u + bit(xs, 2u) * 32u + bit(xs, 3u) * 2u + (yy >> 1) + (yy & 1u) * 8u;
}
// block32's inverse: bx | by << 4
static uint iblock32(uint bl) { return (bit(bl, 0u) | bit(bl, 2u) << 1 | bit(bl, 4u) << 2) | (bit(bl, 1u) | bit(bl, 3u) << 1) << 4; }
// a 32-bit block's word (8 x 8 pixels) -> x | y << 4
static uint ipix32(uint w) { return (bit(w, 0u) | bit(w, 2u) << 1 | bit(w, 3u) << 2) | (bit(w, 1u) | bit(w, 4u) << 1 | bit(w, 5u) << 2) << 4; }

// flags: bit 0 TME, 1 FST, 2-3 TFX, 4 TCC, 5 FGE, 6 ATE, 7-9 ATST, 10-17 AREF, 18 the failing pixels' pass, 19 FBA,
// 20 the texture is a frame (RGB24: alpha from TEXA), 21 the texture is a T8 one inside a 32-bit frame (t8, pal),
// 22 DATE (the target's pixel read), 23 DATM, 25 (with 21) the frame is CT16, 24 the texture is a 16-bit frame (texa: TA0 |
// AEM << 8 | TA1 << 16)
// blend: bit 0 ABE; 1-2 the Cs coefficient's C (0 As, 1 FIX, 2 Ad of a 24-bit frame: 1.0, 3 Ad read: FETCH / DSTREAD); 3 A
// is Cs, 4 B is Cs, 5 D is Cs; 6 negate (the hardware subtracts the source term), 7 PABE; 8-15 FIX

static int wrap(int c, int size, int mode, int mn, int mx) {
    if (mode == 0) return c & (size - 1);
    if (mode == 1) return clamp(c, 0, size - 1);
    if (mode == 2) return clamp(c, mn, mx);
    return ((c & mn) | mx) & (size - 1);
}

#ifndef FETCH
static int2 tex_size(texture2d<float> tex) { return int2(int(tex.get_width()), int(tex.get_height())); }
static float4 fetch(texture2d<float> tex, int2 at) { return tex.read(uint2(at), 0); }

// the texel at (cx, cy) (before the wrap modes); `sub`: the position inside it (an upscaled frame's pixels)
static float4 texel_at(constant FragPush& pc, texture2d<float> tex, int2 cxy, float2 sub) {
    int x = wrap(cxy.x, pc.p.tsize.x, pc.p.tsize.z, pc.p.region.x, pc.p.region.y);
    int y = wrap(cxy.y, pc.p.tsize.y, pc.p.tsize.w, pc.p.region.z, pc.p.region.w);
    int s = int(as_type<float>(pc.p.toff.z) + 0.5);  // (the image's scale, float bits: the replica's, a whole one here)
    if ((pc.p.flags & (1u << 21)) != 0u) {  // the T8 texel's byte, found in the frame's pixels; its colour from the CLUT
        uint ux = uint(x), uy = uint(y);
        uint ppr = pc.p.t8 & 0xffu, fbw = max((pc.p.t8 >> 8) & 0xffu, 1u);
        uint px = ux % 128u, py = uy % 64u;
        // the texel's byte from the frame's first block (the texture may start inside a page: block numbers carry on)
        uint r = (pc.p.t8 >> 16) * 256u + (ux / 128u + (uy / 64u) * ppr) * 8192u + block32(px / 16u, py / 16u) * 256u + pix8(px % 16u, py % 16u);
        uint page = r / 8192u, b = r % 8192u;
        uint idx;
        if ((pc.p.flags & (1u << 25)) == 0u) {  // a 32-bit frame: a channel of a pixel
            uint word = b / 4u, ch = b % 4u;
            uint bl = iblock32(word / 64u), pp = ipix32(word % 64u);
            int2 fp = int2(int((page % fbw) * 64u + (bl & 15u) * 8u + (pp & 15u)), int((page / fbw) * 32u + (bl >> 4) * 8u + (pp >> 4)));
            float4 c = fetch(tex, clamp(fp * s, int2(0), tex_size(tex) - 1));
            float v = ch == 0u ? c.r : ch == 1u ? c.g : ch == 2u ? c.b : c.a;
            idx = uint(floor(v * 255.0 + 0.5));
        } else {  // a CT16 frame: a half of a pixel (5:5:5:1 as the memory holds it)
            uint hw = b / 2u, half_ = b % 2u;
            uint bl = hw / 128u, w = hw % 128u;
            uint bx = bit(bl, 1u) | bit(bl, 3u) << 1, by = bit(bl, 0u) | bit(bl, 2u) << 1 | bit(bl, 4u) << 2;
            uint qx = bit(w, 1u) | bit(w, 3u) << 1 | bit(w, 4u) << 2 | bit(w, 0u) << 3, qy = bit(w, 2u) | bit(w, 5u) << 1 | bit(w, 6u) << 2;
            int2 fp = int2(int((page % fbw) * 64u + bx * 16u + qx), int((page / fbw) * 64u + by * 8u + qy));
            uint4 c = uint4(floor(fetch(tex, clamp(fp * s, int2(0), tex_size(tex) - 1)) * 255.0 + 0.5));
            uint v16 = (c.r >> 3) | (c.g >> 3) << 5 | (c.b >> 3) << 10 | (c.a >> 7) << 15;
            idx = (v16 >> (8u * half_)) & 0xffu;
        }
        uint e = pc.pal[idx];
        return float4(float(e & 0xffu), float((e >> 8) & 0xffu), float((e >> 16) & 0xffu), float(e >> 24));
    }
    int2 at = int2((x + pc.p.toff.x) * s + int(sub.x * float(s)), (y + pc.p.toff.y) * s + int(sub.y * float(s)));
    at = clamp(at, int2(0), tex_size(tex) - 1);
    float4 t = floor(fetch(tex, at) * 255.0 + 0.5);
    if ((pc.p.flags & (1u << 20)) != 0u) {  // a CT24 frame read as a texture: TEXA's alpha
        bool aem = (pc.p.texa & 0x100u) != 0u;
        t.a = (aem && t.r == 0.0 && t.g == 0.0 && t.b == 0.0) ? 0.0 : float(pc.p.texa & 0xffu);
    }
    if ((pc.p.flags & (1u << 24)) != 0u) {  // a 16-bit frame read as a texture: 5 bits a channel; alpha TA1 / TA0 by bit 15 (AEM)
        t.rgb = floor(t.rgb / 8.0) * 8.0;
        bool aem = (pc.p.texa & 0x100u) != 0u;
        if (t.a >= 128.0) t.a = float((pc.p.texa >> 16) & 0xffu);
        else t.a = (aem && t.r == 0.0 && t.g == 0.0 && t.b == 0.0) ? 0.0 : float(pc.p.texa & 0xffu);
    }
    return t;
}

// the atlas's level `rel` (after the first: to the right of it, stacked) at (cx, cy) (before the wrap modes)
static float4 texel_mip(constant FragPush& pc, texture2d<float> tex, int2 cxy, int rel) {
    if (rel == 0) return texel_at(pc, tex, cxy, float2(0.0));
    int2 sz = max(pc.p.tsize.xy >> rel, int2(1));
    int sh = int((pc.p.mip >> 2) & 3u) + rel;  // (REGION_CLAMP's bounds are level 0's)
    bool rx = pc.p.tsize.z == 2, ry = pc.p.tsize.w == 2;
    int x = wrap(cxy.x, sz.x, pc.p.tsize.z, rx ? pc.p.region.x >> sh : pc.p.region.x, rx ? pc.p.region.y >> sh : pc.p.region.y);
    int y = wrap(cxy.y, sz.y, pc.p.tsize.w, ry ? pc.p.region.z >> sh : pc.p.region.z, ry ? pc.p.region.w >> sh : pc.p.region.w);
    int y0 = 0;
    for (int j = 1; j < rel; ++j) y0 += max(pc.p.tsize.y >> j, 1);
    int2 at = clamp(int2(pc.p.tsize.x + x, y0 + y), int2(0), tex_size(tex) - 1);
    return floor(fetch(tex, at) * 255.0 + 0.5);
}

// one level at (u, v) (its texels): nearest or bilinear
static float4 sample_level(constant FragPush& pc, texture2d<float> tex, float2 uv, bool lin, int rel) {
    if (!lin) return rel == 0 ? texel_at(pc, tex, int2(floor(uv)), fract(uv)) : texel_mip(pc, tex, int2(floor(uv)), rel);
    int s = int(as_type<float>(pc.p.toff.z) + 0.5);  // (the image's scale, float bits: the replica's, a whole one here)
    if (rel == 0 && s > 1 && (pc.p.flags & (1u << 21)) == 0u) {
        // an upscaled frame read as a texture: bilinear between its own pixels (s to a texel), not the texels' first ones
        // (a frame copied with the filter on keeps its resolution)
        float fs = float(s);
        float2 hp = uv * fs - 0.5;
        int2 hi = int2(floor(hp));
        float2 hfr = floor(fract(hp) * 16.0) / 16.0;
        float4 q[4];
        for (int k = 0; k < 4; ++k) {
            int2 h = hi + int2(k & 1, k >> 1);
            int2 t = int2(floor(float2(h) / fs));
            q[k] = texel_at(pc, tex, t, (float2(h - t * s) + 0.5) / fs);
        }
        return floor(mix(mix(q[0], q[1], float4(hfr.x)), mix(q[2], q[3], float4(hfr.x)), float4(hfr.y)));
    }
    float2 p = uv - 0.5;
    int2 i = int2(floor(p));
    float2 fr = floor(fract(p) * 16.0) / 16.0;  // (the GS's 4 fraction bits)
    float4 a = texel_mip(pc, tex, i, rel), b = texel_mip(pc, tex, i + int2(1, 0), rel);
    float4 c = texel_mip(pc, tex, i + int2(0, 1), rel), d = texel_mip(pc, tex, i + int2(1, 1), rel);
    return floor(mix(mix(a, b, float4(fr.x)), mix(c, d, float4(fr.x)), float4(fr.y)));
}

// level `level` (MXL's numbering) at (u, v) (the first level's texels)
static float4 sample_mip(constant FragPush& pc, texture2d<float> tex, float2 uv, bool lin, int level) {
    int rel = clamp(level - int((pc.p.mip >> 2) & 3u), 0, int(pc.p.mip & 3u));
    return sample_level(pc, tex, uv / float(1 << rel), lin, rel);
}

// the texture's colour at (u, v) texels: nearest, or bilinear (TEX1's MMAG / MMIN by the LOD; tfilter);
// mipmapped: the level by the LOD (rounded, or the two around it blended)
static float4 texel(constant FragPush& pc, texture2d<float> tex, float2 uv, float q) {
    uint f = pc.p.tfilter;
    bool mip = (pc.p.mip & 128u) != 0u;
    bool lin = false;
    float lod = 0.0;
    if ((f & 1u) != 0u || mip) {
        float k = float(int(f << 12) >> 20) / 16.0;  // K: signed, 4 fraction bits
        lod = (f & 8u) != 0u ? k : log2(1.0 / max(abs(q), 1e-20)) * float(1u << ((f >> 4) & 3u)) + k;
        if (isnan(lod)) lod = 0.0;
        lin = (f & 1u) != 0u && (lod <= 0.0 ? (f & 2u) != 0u : (f & 4u) != 0u);
    }
    if (!mip || lod <= 0.0) return sample_level(pc, tex, uv, lin, 0);
    lod = min(lod, float((pc.p.mip >> 5) & 3u));
    if ((pc.p.mip & 16u) == 0u) return sample_mip(pc, tex, uv, lin, int(floor(lod + 0.5)));
    int l0 = int(floor(lod));
    float fr = floor(fract(lod) * 16.0) / 16.0;
    float4 a = sample_mip(pc, tex, uv, lin, l0);
    if (fr == 0.0 || l0 >= int((pc.p.mip >> 5) & 3u)) return a;
    return floor(mix(a, sample_mip(pc, tex, uv, lin, l0 + 1), float4(fr)));
}
#endif

fragment FragOut gs_frag(FragIn in [[stage_in]], constant FragPush& pc [[buffer(0)]]
#ifndef FETCH
                         , texture2d<float> tex [[texture(0)]]
#endif
#ifdef HAS_DST
                         , float4 fb [[color(0)]]
#endif
) {
#ifdef HAS_DST
    // the target's pixel under this fragment (0..255)
    const float4 dst = floor(fb * 255.0 + 0.5);
    if ((pc.p.flags & (1u << 22)) != 0u) {  // DATE: the destination's alpha bit 7 must be DATM
        bool hi = dst.a >= 128.0;
        if (hi != ((pc.p.flags & (1u << 23)) != 0u)) discard_fragment();
    }
#endif
    float4 c = clamp(floor(in.color + 0.5), 0.0, 255.0);  // (the GS's colours are integers)
    if ((pc.p.flags & 1u) != 0u) {
        float2 uv;
        float q = 1.0;
        if ((pc.p.flags & 2u) != 0u) {
            uv = in.stq.xy;
        } else {
            q = in.stq.z != 0.0 ? in.stq.z : 1e-20;
            uv = in.stq.xy / q * float2(pc.p.tsize.xy);
        }
#ifdef FETCH
        float4 t = dst;  // (the texture is the target: its pixel)
#else
        float4 t = texel(pc, tex, uv, q);
#endif
        uint tfx = (pc.p.flags >> 2) & 3u;
        bool tcc = (pc.p.flags & 16u) != 0u;
        if (tfx == 0u) {
            c.rgb = min(floor(c.rgb * t.rgb / 128.0), 255.0);
            if (tcc) c.a = min(floor(c.a * t.a / 128.0), 255.0);
        } else if (tfx == 1u) {
            c.rgb = t.rgb;
            if (tcc) c.a = t.a;
        } else {
            float af = c.a;
            c.rgb = min(floor(c.rgb * t.rgb / 128.0) + af, 255.0);
            if (tcc) c.a = tfx == 2u ? min(t.a + af, 255.0) : t.a;
        }
    }
    if ((pc.p.flags & 32u) != 0u) {
        float f = clamp(floor(in.fog + 0.5), 0.0, 255.0);
        float3 fc = float3(float(pc.p.fogcol & 0xffu), float((pc.p.fogcol >> 8) & 0xffu), float((pc.p.fogcol >> 16) & 0xffu));
        c.rgb = floor((f * c.rgb + (255.0 - f) * fc) / 256.0);
    }
    if ((pc.p.flags & 64u) != 0u) {
        uint a = uint(c.a), aref = (pc.p.flags >> 10) & 0xffu;
        uint atst = (pc.p.flags >> 7) & 7u;
        bool pass;
        if (atst == 0u) pass = false;
        else if (atst == 1u) pass = true;
        else if (atst == 2u) pass = a < aref;
        else if (atst == 3u) pass = a <= aref;
        else if (atst == 4u) pass = a == aref;
        else if (atst == 5u) pass = a >= aref;
        else if (atst == 6u) pass = a > aref;
        else pass = a != aref;
        bool fail_pass = (pc.p.flags & (1u << 18)) != 0u;
        if (pass == fail_pass) discard_fragment();
    }
    float as = c.a;
    float3 cs = c.rgb;
    float src1 = 0.0;
    if ((pc.p.blend & 1u) != 0u) {
        uint csel = (pc.p.blend >> 1) & 3u;
        float fix = float((pc.p.blend >> 8) & 0xffu);
        float f = csel == 0u ? as / 128.0 : csel == 1u ? fix / 128.0 : 1.0;
#ifdef HAS_DST
        if (csel == 3u) f = dst.a / 128.0;  // C = Ad, read (the destination half's factor too, in SRC1)
#endif
        float k = (((pc.p.blend & 8u) != 0u) ? f : 0.0) - (((pc.p.blend & 16u) != 0u) ? f : 0.0) + (((pc.p.blend & 32u) != 0u) ? 1.0 : 0.0);
        if ((pc.p.blend & 64u) != 0u) k = -k;
        src1 = min((csel == 3u ? f * 128.0 : as) / 128.0, 1.0);
        if ((pc.p.blend & 128u) != 0u && as < 128.0) {  // PABE: no blending for this pixel (the destination's factor As = 0)
            k = 1.0;
            src1 = 0.0;
        }
        cs = c.rgb * max(k, 0.0);
    }
    float a = (pc.p.flags & (1u << 19)) != 0u ? float(uint(as) | 0x80u) : as;
    FragOut o;
    o.color = float4(cs / 255.0, a / 255.0);
    o.src1 = float4(0.0, 0.0, 0.0, src1);
    return o;
}
