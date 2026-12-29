// The GS's pixel pipeline (as runtime/gs/gs_raster.cpp does it): the texture's texel (nearest, the GS's wrap modes),
// the texture function (TFX / TCC), fog, the alpha test (ATST / AREF; AFAIL's other half in a second pass), and the
// source half of the blend equation (ALPHA's A / B / D with Cs, its C in SRC1's alpha for the destination half).

layout(location = 0) noperspective in vec4 v_color;  // 0..255
layout(location = 1) noperspective in vec3 v_stq;
layout(location = 2) noperspective in float v_fog;
layout(location = 3) flat in uint v_cell;  // (tfilter bit 30: the primitive's glyph cell, wrap_modes)

layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_src1;

layout(set = 0, binding = 0) uniform sampler2D tex;
#ifdef FETCH
// (gs_fetch.frag: the texture is the target itself, each pixel reading its own texel -- the target's pixel, by local read)
layout(input_attachment_index = 0, set = 0, binding = 1) uniform subpassInput fb;
#endif
#ifdef DSTREAD
// (gs_dst.frag: any texture, and the target's pixel under each fragment -- by local read -- for DATE and C = Ad)
layout(input_attachment_index = 0, set = 1, binding = 0) uniform subpassInput dstfb;
#endif
#if defined(FETCH) || defined(DSTREAD)
#define HAS_DST
// the target's pixel under this fragment (0..255)
vec4 dst_pixel() {
#ifdef FETCH
    return floor(subpassLoad(fb) * 255.0 + 0.5);
#else
    return floor(subpassLoad(dstfb) * 255.0 + 0.5);
#endif
}
#endif

layout(push_constant) uniform Push {
    vec4 target;     // (the vertex shader's)
    ivec4 tsize;     // TEX0's width, height (texels); CLAMP's WMS, WMT
    ivec4 region;    // CLAMP's MINU, MAXU, MINV, MAXV
    ivec4 toff;      // the texture's origin in the image (a frame: its page's x, y); zw: the image's scale, x and y (float bits)
    uint flags;      // see below
    uint fogcol;     // FOGCOL (RGB)
    uint blend;      // see below
    uint texa;       // TA0 | AEM << 8 | TA1 << 16 (a CT24 or 16-bit frame sampled)
    uint t8;         // a T8 texture inside a frame: its pages a row | the frame's << 8 | its first block from the frame's << 16
    uint tfilter;    // bilinear: bit 0 on, 1 MMAG linear, 2 MMIN linear, 3 LCM, 4-5 L, 8-19 K, 20 a scaled frame's zero-weight taps not read; (the MRP's 2D) 30 the glyph cells in the
                     // vertices, 31 the crisp magnification: see wrap_modes, crisp
    uint mip;        // mipmapped (an atlas: see gs_core.cpp's mip_atlas): bits 0-1 the levels after the first, 2-3 the first (TEX0's),
                     // 4 two levels blended (MMIN 3 / 5), 5-6 MXL, 7 on
    uint mip_pad;
#ifndef NO_PAL
    uint pal[256];   // its CLUT (texel() returns pal[index]); NO_PAL: the device's push constants too small for it (the
                     // block must fit the layout's range: the T8-in-a-frame path off, gs_core.cpp's pal_ok_)
#endif
} pc;
// (the T8 texture inside a 32-bit frame: runtime/gs/gs_emu.cpp's addr8 / addr32 tables, and addr32's inverse, as bit
// formulas: constant arrays indexed per pixel become a per-pixel local copy each (glslang, the drivers), which saturated the GPU)
uint bit(uint v, uint i) { return (v >> i) & 1u; }
// a 32-bit page's block at (bx, by) (8 x 4 blocks)
uint block32(uint bx, uint by) { return bit(bx, 0u) | bit(by, 0u) << 1 | bit(bx, 1u) << 2 | bit(by, 1u) << 3 | bit(bx, 2u) << 4; }
// an 8-bit block's byte at (x, y) (16 x 16 pixels, 4 columns)
uint pix8(uint x, uint y) {
    uint c = y >> 2, yy = y & 3u;
    uint xs = x ^ (((yy >> 1) ^ (c & 1u)) << 2);
    return 64u * c + bit(xs, 0u) * 4u + bit(xs, 1u) * 16u + bit(xs, 2u) * 32u + bit(xs, 3u) * 2u + (yy >> 1) + (yy & 1u) * 8u;
}
// block32's inverse: bx | by << 4
uint iblock32(uint bl) { return (bit(bl, 0u) | bit(bl, 2u) << 1 | bit(bl, 4u) << 2) | (bit(bl, 1u) | bit(bl, 3u) << 1) << 4; }
// a 32-bit block's word (8 x 8 pixels) -> x | y << 4
uint ipix32(uint w) { return (bit(w, 0u) | bit(w, 2u) << 1 | bit(w, 3u) << 2) | (bit(w, 1u) | bit(w, 4u) << 1 | bit(w, 5u) << 2) << 4; }


// flags: bit 0 TME, 1 FST, 2-3 TFX, 4 TCC, 5 FGE, 6 ATE, 7-9 ATST, 10-17 AREF, 18 the failing pixels' pass, 19 FBA,
// 26 the MRP's mip (the level from the screen, as a modern GPU: texels a pixel; two levels blended), 27 the MRP's precision (no
// integer steps: smooth_mrp), 30 (testing, RAC2_MRP_GPU_BILINEAR=0) the bilinear filter always this shader's own,
// 20 the texture is a frame (RGB24: alpha from TEXA), 21 the texture is a T8 one inside a 32-bit frame (t8, pal),
// 22 DATE (gs_fetch.frag: the target's pixel read), 23 DATM, 25 (with 21) the frame is CT16, 24 the texture is a 16-bit frame (texa: TA0 | AEM << 8 | TA1 << 16)
// blend: bit 0 ABE; 1-2 the Cs coefficient's C (0 As, 1 FIX, 2 Ad of a 24-bit frame: 1.0, 3 Ad read: gs_fetch / gs_dst.frag); 3 A is Cs, 4 B is Cs, 5 D is Cs;
// 6 negate (the hardware subtracts the source term), 7 PABE; 8-15 FIX

// The wrap modes and REGION_CLAMP's bounds the texel reads use: CLAMP's (tsize.zw, region), or (the MRP's 2D, tfilter bit 30) the
// primitive's glyph cell from its vertices, REGION_CLAMP both ways -- MINU 10 bits, MINV 10, the width - 1 6, the height - 1 6: a
// font's glyph or a HUD element's piece of its atlas sampled only inside its own rectangle (rac1-native's issue #76), the cell in the
// vertices so that a string's glyphs are one draw.
int g_wms, g_wmt;
ivec4 g_region;
void wrap_modes() {
    if ((pc.tfilter & (1u << 30)) != 0u) {
        int x0 = int(v_cell & 0x3ffu), y0 = int((v_cell >> 10) & 0x3ffu);
        g_wms = 2, g_wmt = 2;
        g_region = ivec4(x0, x0 + int((v_cell >> 20) & 0x3fu), y0, y0 + int(v_cell >> 26));
    } else {
        g_wms = pc.tsize.z, g_wmt = pc.tsize.w;
        g_region = pc.region;
    }
}
// (the MRP's 2D, tfilter bit 31: a texture the game does not stretch -- the text, the HUD's pieces --, magnified to the window: the
// bilinear's fraction through a smoothstep, its texels' edges crisp, not a blur over several of the window's pixels nor the
// nearest filter's steps)
vec2 crisp(vec2 f) { return (pc.tfilter & (1u << 31)) != 0u ? f * f * (3.0 - 2.0 * f) : f; }

int wrap(int c, int size, int mode, int mn, int mx) {
    if (mode == 0) return c & (size - 1);
    if (mode == 1) return clamp(c, 0, size - 1);
    if (mode == 2) return clamp(c, mn, mx);
    return ((c & mn) | mx) & (size - 1);
}

// (the MRP's 3D, flag 27: none of the GS's integer steps -- its bilinear's 4 fraction bits, its colours rounded at each
// step --, which at a high resolution show as a faint pattern of blocks: the GPU's precision)
#ifdef SIMPLE
bool smooth_mrp() { return true; }
#else
bool smooth_mrp() { return (pc.flags & (1u << 27)) != 0u; }
#endif
vec4 qfloor(vec4 v) { return smooth_mrp() ? v : floor(v); }
vec3 qfloor(vec3 v) { return smooth_mrp() ? v : floor(v); }
float qfloor(float v) { return smooth_mrp() ? v : floor(v); }
vec2 qfrac(vec2 f) { return smooth_mrp() ? f : floor(f * 16.0) / 16.0; }
float qfrac(float f) { return smooth_mrp() ? f : floor(f * 16.0) / 16.0; }

#ifndef FETCH
// the texel at (cx, cy) (before the wrap modes); `sub`: the position inside it (an upscaled frame's pixels)
vec4 texel_at(ivec2 cxy, vec2 sub) {
    int x = wrap(cxy.x, pc.tsize.x, g_wms, g_region.x, g_region.y);
    int y = wrap(cxy.y, pc.tsize.y, g_wmt, g_region.z, g_region.w);
#ifdef SIMPLE
    vec2 s = vec2(1.0);
#else
    vec2 s = vec2(intBitsToFloat(pc.toff.z), intBitsToFloat(pc.toff.w));
#ifndef NO_PAL
    if ((pc.flags & (1u << 21)) != 0u) {  // the T8 texel's byte, found in the frame's pixels; its colour from the CLUT
        uint ux = uint(x), uy = uint(y);
        uint ppr = pc.t8 & 0xffu, fbw = max((pc.t8 >> 8) & 0xffu, 1u);
        uint px = ux % 128u, py = uy % 64u;
        // the texel's byte from the frame's first block (the texture may start inside a page: block numbers carry on)
        uint r = (pc.t8 >> 16) * 256u + (ux / 128u + (uy / 64u) * ppr) * 8192u + block32(px / 16u, py / 16u) * 256u + pix8(px % 16u, py % 16u);
        uint page = r / 8192u, b = r % 8192u;
        uint idx;
        if ((pc.flags & (1u << 25)) == 0u) {  // a 32-bit frame: a channel of a pixel
            uint word = b / 4u, ch = b % 4u;
            uint bl = iblock32(word / 64u), pp = ipix32(word % 64u);
            ivec2 fp = ivec2((page % fbw) * 64u + (bl & 15u) * 8u + (pp & 15u), (page / fbw) * 32u + (bl >> 4) * 8u + (pp >> 4));
            vec4 c = texelFetch(tex, clamp(ivec2(vec2(fp) * s), ivec2(0), textureSize(tex, 0) - 1), 0);
            float v = ch == 0u ? c.r : ch == 1u ? c.g : ch == 2u ? c.b : c.a;
            idx = uint(floor(v * 255.0 + 0.5));
        } else {  // a CT16 frame: a half of a pixel (5:5:5:1 as the memory holds it)
            uint hw = b / 2u, half_ = b % 2u;
            uint bl = hw / 128u, w = hw % 128u;
            uint bx = bit(bl, 1u) | bit(bl, 3u) << 1, by = bit(bl, 0u) | bit(bl, 2u) << 1 | bit(bl, 4u) << 2;
            uint qx = bit(w, 1u) | bit(w, 3u) << 1 | bit(w, 4u) << 2 | bit(w, 0u) << 3, qy = bit(w, 2u) | bit(w, 5u) << 1 | bit(w, 6u) << 2;
            ivec2 fp = ivec2((page % fbw) * 64u + bx * 16u + qx, (page / fbw) * 64u + by * 8u + qy);
            uvec4 c = uvec4(floor(texelFetch(tex, clamp(ivec2(vec2(fp) * s), ivec2(0), textureSize(tex, 0) - 1), 0) * 255.0 + 0.5));
            uint v16 = (c.r >> 3) | (c.g >> 3) << 5 | (c.b >> 3) << 10 | (c.a >> 7) << 15;
            idx = (v16 >> (8u * half_)) & 0xffu;
        }
        uint e = pc.pal[idx];
        return vec4(float(e & 0xffu), float((e >> 8) & 0xffu), float((e >> 16) & 0xffu), float(e >> 24));
    }
#endif
#endif
    ivec2 at = ivec2((vec2(x + pc.toff.x, y + pc.toff.y) + sub) * s);
    at = clamp(at, ivec2(0), textureSize(tex, 0) - 1);
    vec4 t = floor(texelFetch(tex, at, 0) * 255.0 + 0.5);
#ifndef SIMPLE
    if ((pc.flags & (1u << 20)) != 0u) {  // a CT24 frame read as a texture: TEXA's alpha
        bool aem = (pc.texa & 0x100u) != 0u;
        t.a = (aem && t.r == 0.0 && t.g == 0.0 && t.b == 0.0) ? 0.0 : float(pc.texa & 0xffu);
    }
    if ((pc.flags & (1u << 24)) != 0u) {  // a 16-bit frame read as a texture: 5 bits a channel; alpha TA1 / TA0 by bit 15 (AEM)
        t.rgb = floor(t.rgb / 8.0) * 8.0;
        bool aem = (pc.texa & 0x100u) != 0u;
        if (t.a >= 128.0) t.a = float((pc.texa >> 16) & 0xffu);
        else t.a = (aem && t.r == 0.0 && t.g == 0.0 && t.b == 0.0) ? 0.0 : float(pc.texa & 0xffu);
    }
#endif
    return t;
}
#endif

#ifndef FETCH
// the atlas's level `rel` (after the first: to the right of it, stacked) at (cx, cy) (before the wrap modes)
vec4 texel_mip(ivec2 cxy, int rel) {
    if (rel == 0) return texel_at(cxy, vec2(0.0));
    ivec2 sz = max(pc.tsize.xy >> rel, ivec2(1));
    int sh = int((pc.mip >> 2) & 3u) + rel;  // (REGION_CLAMP's bounds are level 0's)
    bool rx = g_wms == 2, ry = g_wmt == 2;
    int x = wrap(cxy.x, sz.x, g_wms, rx ? g_region.x >> sh : g_region.x, rx ? g_region.y >> sh : g_region.y);
    int y = wrap(cxy.y, sz.y, g_wmt, ry ? g_region.z >> sh : g_region.z, ry ? g_region.w >> sh : g_region.w);
    int y0 = 0;
    for (int j = 1; j < rel; ++j) y0 += max(pc.tsize.y >> j, 1);
    ivec2 at = clamp(ivec2(pc.tsize.x + x, y0 + y), ivec2(0), textureSize(tex, 0) - 1);
    return floor(texelFetch(tex, at, 0) * 255.0 + 0.5);
}

// (the MRP's precision, flag 27, and a texture of its own image: not a frame read as one, 20 / 24, nor a T8 inside one, 21) the
// bilinear filter may be the GPU's (the descriptor's sampler is linear: texelFetch ignores it)
bool gpu_bilinear() {
#ifdef SIMPLE
    return true;
#endif
    return smooth_mrp() && (pc.flags & ((1u << 20) | (1u << 21) | (1u << 24))) == 0u && intBitsToFloat(pc.toff.z) == 1.0 && intBitsToFloat(pc.toff.w) == 1.0;
}

// one level at (u, v) (its texels): nearest or bilinear
vec4 sample_level(vec2 uv, bool lin, int rel) {
    if (!lin) return rel == 0 ? texel_at(ivec2(floor(uv)), fract(uv)) : texel_mip(ivec2(floor(uv)), rel);
#ifndef SIMPLE
    vec2 fs = vec2(intBitsToFloat(pc.toff.z), intBitsToFloat(pc.toff.w));
    if (rel == 0 && fs != vec2(1.0) && (pc.flags & (1u << 21)) == 0u) {
        // a scaled frame read as a texture: bilinear between its own pixels (s to a texel), not the texels' first ones
        // (a frame copied with the filter on keeps its resolution)
        vec2 hp = uv * fs - 0.5;
        ivec2 hi = ivec2(floor(hp));
        vec2 hfr = qfrac(fract(hp));
        if ((pc.tfilter & (1u << 20)) != 0u && (hfr.x == 0.0 || hfr.y == 0.0)) {
            // (tfilter bit 20: a tap whose weight is zero not read -- mix(a, b, 0.0) is a exactly; a pixel's centre on the frame's
            // pixels' gives one or two of the four)
            ivec2 d = hfr.x == 0.0 ? ivec2(0, 1) : ivec2(1, 0);
            ivec2 t0 = ivec2(floor(vec2(hi) / fs));
            vec4 a = texel_at(t0, (vec2(hi) + 0.5) / fs - vec2(t0));
            if (hfr == vec2(0.0)) return qfloor(a);
            ivec2 h1 = hi + d;
            ivec2 t1 = ivec2(floor(vec2(h1) / fs));
            vec4 b = texel_at(t1, (vec2(h1) + 0.5) / fs - vec2(t1));
            return qfloor(mix(a, b, hfr.x == 0.0 ? hfr.y : hfr.x));
        }
        vec4 q[4];
        for (int k = 0; k < 4; ++k) {
            ivec2 h = hi + ivec2(k & 1, k >> 1);
            ivec2 t = ivec2(floor(vec2(h) / fs));
            q[k] = texel_at(t, (vec2(h) + 0.5) / fs - vec2(t));
        }
        return qfloor(mix(mix(q[0], q[1], hfr.x), mix(q[2], q[3], hfr.x), hfr.y));
    }
#endif
    vec2 p = uv - 0.5;
    ivec2 i = ivec2(floor(p));
    if (gpu_bilinear() && (pc.flags & (1u << 30)) == 0u) {
        // (the MRP's precision, a texture of its own image (no frame, no T8 inside one): where the four texels are inside the
        // level and no wrap mode moves them, the GPU's filter reads them in one fetch -- the same mix, its weights the GPU's;
        // elsewhere (a wrap, an edge, a region) the four read here)
        ivec2 sz = rel == 0 ? pc.tsize.xy : max(pc.tsize.xy >> rel, ivec2(1));
        int y0 = 0;
        for (int j = 1; j < rel; ++j) y0 += max(pc.tsize.y >> j, 1);
        ivec2 base = rel == 0 ? pc.toff.xy : ivec2(pc.tsize.x, y0);
        ivec2 isz = textureSize(tex, 0);
        // (REPEAT: the four's first texel wrapped -- the sizes are powers of two -- the other three then where it is, when it is not
        // the level's last row or column)
        ivec2 iw = ivec2(g_wms == 0 ? i.x & (sz.x - 1) : i.x, g_wmt == 0 ? i.y & (sz.y - 1) : i.y);
        if (g_wms <= 1 && g_wmt <= 1 && all(greaterThanEqual(iw, ivec2(0))) && all(lessThan(iw + 1, sz)) && all(lessThan(base + iw + 1, isz)))
            return textureLod(tex, (vec2(base + iw) + crisp(p - vec2(i)) + 0.5) / vec2(isz), 0.0) * 255.0;
    }
    vec2 fr = qfrac(crisp(fract(p)));  // (the GS's 4 fraction bits)
    vec4 a = texel_mip(i, rel), b = texel_mip(i + ivec2(1, 0), rel);
    vec4 c = texel_mip(i + ivec2(0, 1), rel), d = texel_mip(i + ivec2(1, 1), rel);
    return qfloor(mix(mix(a, b, fr.x), mix(c, d, fr.x), fr.y));
}

// level `level` (MXL's numbering) at (u, v) (the first level's texels)
vec4 sample_mip(vec2 uv, bool lin, int level) {
    int rel = clamp(level - int((pc.mip >> 2) & 3u), 0, int(pc.mip & 3u));
    return sample_level(uv / float(1 << rel), lin, rel);
}
#endif

// the texture's colour at (u, v) texels: nearest, or bilinear (TEX1's MMAG / MMIN by the LOD; filter, below);
// mipmapped: the level by the LOD (rounded, or the two around it blended)
vec4 texel(vec2 uv, float q) {
#ifdef FETCH
    return floor(subpassLoad(fb) * 255.0 + 0.5);
#else
    uint f = pc.tfilter;
    bool mip = (pc.mip & 128u) != 0u;
    bool lin = false;
    float lod = 0.0;
    bool screen = (pc.flags & (1u << 26)) != 0u;
    if ((f & 1u) != 0u || mip) {
        float k = float(int(f << 12) >> 20) / 16.0;  // K: signed, 4 fraction bits
        if (screen) {  // (the MRP: the texels a pixel covers, at the frame's own resolution)
            vec2 dx = dFdx(uv), dy = dFdy(uv);
            lod = 0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1e-20));
        } else {
            lod = (f & 8u) != 0u ? k : log2(1.0 / max(abs(q), 1e-20)) * float(1u << ((f >> 4) & 3u)) + k;
        }
        if (isnan(lod)) lod = 0.0;
        lin = (f & 1u) != 0u && (lod <= 0.0 ? (f & 2u) != 0u : (f & 4u) != 0u);
    }
    if (!mip || lod <= 0.0) return sample_level(uv, lin, 0);
    lod = min(lod, float((pc.mip >> 5) & 3u));
    if ((pc.mip & 16u) == 0u && !screen) return sample_mip(uv, lin, int(floor(lod + 0.5)));
    int l0 = int(floor(lod));
    float fr = qfrac(fract(lod));
    vec4 a = sample_mip(uv, lin, l0);
    if (fr == 0.0 || l0 >= int((pc.mip >> 5) & 3u)) return a;
    return qfloor(mix(a, sample_mip(uv, lin, l0 + 1), fr));
#endif
}

void main() {
#ifdef HAS_DST
    if ((pc.flags & (1u << 22)) != 0u) {  // DATE: the destination's alpha bit 7 must be DATM
        bool hi = dst_pixel().a >= 128.0;
        if (hi != ((pc.flags & (1u << 23)) != 0u)) discard;
    }
#endif
    wrap_modes();
    vec4 c = clamp(smooth_mrp() ? v_color : floor(v_color + 0.5), 0.0, 255.0);  // (the GS's colours are integers)
#ifdef MRP_MATERIAL
    vec2 screen = (gl_FragCoord.xy - projection.xy) * projection.zw;
    vec3 relative = (rays[2].xyz + screen.x * rays[0].xyz + screen.y * rays[1].xyz) / max(gl_FragCoord.z, 1e-9);
    vec3 normal = cross(dFdx(relative), dFdy(relative));
    normal /= (dot(normal, relative) > 0.0 ? -1.0 : 1.0) * max(length(normal), 1e-12);
    scene_material(surfaces[(pc.mip >> 16) & 255u], relative);
    vec3 albedo = vec3(128.0 / 255.0);
#endif
    if ((pc.flags & 1u) != 0u) {
        vec2 uv;
        float q = 1.0;
        if ((pc.flags & 2u) != 0u) {
            uv = v_stq.xy;
        } else {
            q = v_stq.z != 0.0 ? v_stq.z : 1e-20;
            uv = v_stq.xy / q * vec2(pc.tsize.xy);
        }
#ifdef MRP_MATERIAL
        uv += sh_mat_uv(vec2(0), 1u) * vec2(pc.tsize.xy);
#endif
        vec4 t = texel(uv, q);
#ifdef MRP_MATERIAL
        albedo = t.rgb / 255.0;
#endif
        uint tfx = (pc.flags >> 2) & 3u;
        bool tcc = (pc.flags & 16u) != 0u;
        if (tfx == 0u) {
            c.rgb = min(qfloor(c.rgb * t.rgb / 128.0), 255.0);
            if (tcc) c.a = min(qfloor(c.a * t.a / 128.0), 255.0);
        } else if (tfx == 1u) {
            c.rgb = t.rgb;
            if (tcc) c.a = t.a;
        } else {
            float af = c.a;
            c.rgb = min(qfloor(c.rgb * t.rgb / 128.0) + af, 255.0);
            if (tcc) c.a = tfx == 2u ? min(t.a + af, 255.0) : t.a;
        }
    }
#ifdef MRP_MATERIAL
    vec3 added = light.texel.w > 0.0 ? points_light(relative, normal) : vec3(0);
    vec3 own = c.rgb / 255.0;
    vec4 shaded = scene_shade(vec4(own + added * albedo, c.a / 128.0), own, albedo, v_color.rgb / 128.0 + added, normal, 1.0);
    c = clamp(shaded * vec4(255, 255, 255, 128), 0.0, 255.0);
#endif
    if ((pc.flags & 32u) != 0u) {
        float f = clamp(smooth_mrp() ? v_fog : floor(v_fog + 0.5), 0.0, 255.0);
        vec3 fc = vec3(float(pc.fogcol & 0xffu), float((pc.fogcol >> 8) & 0xffu), float((pc.fogcol >> 16) & 0xffu));
        c.rgb = qfloor((f * c.rgb + (255.0 - f) * fc) / 256.0);
    }
#ifndef NO_DISCARD
    if ((pc.flags & 64u) != 0u) {
        uint a = uint(c.a), aref = (pc.flags >> 10) & 0xffu;
        uint atst = (pc.flags >> 7) & 7u;
        bool pass;
        if (atst == 0u) pass = false;
        else if (atst == 1u) pass = true;
        else if (atst == 2u) pass = a < aref;
        else if (atst == 3u) pass = a <= aref;
        else if (atst == 4u) pass = a == aref;
        else if (atst == 5u) pass = a >= aref;
        else if (atst == 6u) pass = a > aref;
        else pass = a != aref;
        bool fail_pass = (pc.flags & (1u << 18)) != 0u;
        if (pass == fail_pass) discard;
    }
#endif
    float as = c.a;
    vec3 cs = c.rgb;
    float src1 = 0.0;
    if ((pc.blend & 1u) != 0u) {
        uint csel = (pc.blend >> 1) & 3u;
        float fix = float((pc.blend >> 8) & 0xffu);
        float f = csel == 0u ? as / 128.0 : csel == 1u ? fix / 128.0 : 1.0;
#ifdef HAS_DST
        if (csel == 3u) f = dst_pixel().a / 128.0;  // C = Ad, read (the destination half's factor too, in SRC1)
#endif
        float k = (((pc.blend & 8u) != 0u) ? f : 0.0) - (((pc.blend & 16u) != 0u) ? f : 0.0) + (((pc.blend & 32u) != 0u) ? 1.0 : 0.0);
        if ((pc.blend & 64u) != 0u) k = -k;
        src1 = min((csel == 3u ? f * 128.0 : as) / 128.0, 1.0);
        if ((pc.blend & 128u) != 0u && as < 128.0) {  // PABE: no blending for this pixel (the destination's factor As = 0)
            k = 1.0;
            src1 = 0.0;
        }
        cs = c.rgb * max(k, 0.0);
    }
    float a = (pc.flags & (1u << 19)) != 0u ? float(uint(as) | 0x80u) : as;
    o_color = vec4(cs / 255.0, a / 255.0);
    o_src1 = vec4(0.0, 0.0, 0.0, src1);
}
