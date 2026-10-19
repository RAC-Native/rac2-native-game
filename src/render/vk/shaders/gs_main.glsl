// The GS's pixel pipeline (as runtime/gs/gs_raster.cpp does it): the texture's texel (nearest, the GS's wrap modes),
// the texture function (TFX / TCC), fog, the alpha test (ATST / AREF; AFAIL's other half in a second pass), and the
// source half of the blend equation (ALPHA's A / B / D with Cs, its C in SRC1's alpha for the destination half).

layout(location = 0) noperspective in vec4 v_color;  // 0..255
layout(location = 1) noperspective in vec3 v_stq;
layout(location = 2) noperspective in float v_fog;

layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_src1;

layout(set = 0, binding = 0) uniform sampler2D tex;
#ifdef FETCH
// (gs_fetch.frag: the texture is the target itself, each pixel reading its own texel -- the target's pixel, by local read)
layout(input_attachment_index = 0, set = 0, binding = 1) uniform subpassInput fb;
#endif

layout(push_constant) uniform Push {
    vec4 target;     // (the vertex shader's)
    ivec4 tsize;     // TEX0's width, height (texels); CLAMP's WMS, WMT
    ivec4 region;    // CLAMP's MINU, MAXU, MINV, MAXV
    ivec4 toff;      // the texture's origin in the image (a frame: its page's x, y); the image's scale; x: CT24 alpha
    uint flags;      // see below
    uint fogcol;     // FOGCOL (RGB)
    uint blend;      // see below
    uint texa;       // TA0 | AEM << 8 (a CT24 frame sampled)
    uint t8;         // a T8 texture inside a 32-bit frame: its pages a row | the frame's << 8 | its first page in the frame << 16
    uint tfilter;    // bilinear: bit 0 on, 1 MMAG linear, 2 MMIN linear, 3 LCM, 4-5 L, 8-19 K
    uint t8_pad1, t8_pad2;
    uint pal[256];   // its CLUT (texel() returns pal[index])
} pc;
// (the T8 texture inside a 32-bit frame: runtime/gs/gs_emu.cpp's addr8 / addr32 tables, and addr32's inverse)
const uint BLOCK32[32] = uint[](0u, 1u, 4u, 5u, 16u, 17u, 20u, 21u, 2u, 3u, 6u, 7u, 18u, 19u, 22u, 23u, 8u, 9u, 12u, 13u, 24u, 25u, 28u, 29u, 10u, 11u, 14u, 15u, 26u, 27u, 30u, 31u);
const uint PIX8[256] = uint[](0u, 4u, 16u, 20u, 32u, 36u, 48u, 52u, 2u, 6u, 18u, 22u, 34u, 38u, 50u, 54u, 8u, 12u, 24u, 28u, 40u, 44u, 56u, 60u, 10u, 14u, 26u, 30u, 42u, 46u, 58u, 62u, 33u, 37u, 49u, 53u, 1u, 5u, 17u, 21u, 35u, 39u, 51u, 55u, 3u, 7u, 19u, 23u, 41u, 45u, 57u, 61u, 9u, 13u, 25u, 29u, 43u, 47u, 59u, 63u, 11u, 15u, 27u, 31u, 96u, 100u, 112u, 116u, 64u, 68u, 80u, 84u, 98u, 102u, 114u, 118u, 66u, 70u, 82u, 86u, 104u, 108u, 120u, 124u, 72u, 76u, 88u, 92u, 106u, 110u, 122u, 126u, 74u, 78u, 90u, 94u, 65u, 69u, 81u, 85u, 97u, 101u, 113u, 117u, 67u, 71u, 83u, 87u, 99u, 103u, 115u, 119u, 73u, 77u, 89u, 93u, 105u, 109u, 121u, 125u, 75u, 79u, 91u, 95u, 107u, 111u, 123u, 127u, 128u, 132u, 144u, 148u, 160u, 164u, 176u, 180u, 130u, 134u, 146u, 150u, 162u, 166u, 178u, 182u, 136u, 140u, 152u, 156u, 168u, 172u, 184u, 188u, 138u, 142u, 154u, 158u, 170u, 174u, 186u, 190u, 161u, 165u, 177u, 181u, 129u, 133u, 145u, 149u, 163u, 167u, 179u, 183u, 131u, 135u, 147u, 151u, 169u, 173u, 185u, 189u, 137u, 141u, 153u, 157u, 171u, 175u, 187u, 191u, 139u, 143u, 155u, 159u, 224u, 228u, 240u, 244u, 192u, 196u, 208u, 212u, 226u, 230u, 242u, 246u, 194u, 198u, 210u, 214u, 232u, 236u, 248u, 252u, 200u, 204u, 216u, 220u, 234u, 238u, 250u, 254u, 202u, 206u, 218u, 222u, 193u, 197u, 209u, 213u, 225u, 229u, 241u, 245u, 195u, 199u, 211u, 215u, 227u, 231u, 243u, 247u, 201u, 205u, 217u, 221u, 233u, 237u, 249u, 253u, 203u, 207u, 219u, 223u, 235u, 239u, 251u, 255u);
const uint IBLOCK32[32] = uint[](0u, 1u, 16u, 17u, 2u, 3u, 18u, 19u, 32u, 33u, 48u, 49u, 34u, 35u, 50u, 51u, 4u, 5u, 20u, 21u, 6u, 7u, 22u, 23u, 36u, 37u, 52u, 53u, 38u, 39u, 54u, 55u);
const uint IPIX32[64] = uint[](0u, 1u, 16u, 17u, 2u, 3u, 18u, 19u, 4u, 5u, 20u, 21u, 6u, 7u, 22u, 23u, 32u, 33u, 48u, 49u, 34u, 35u, 50u, 51u, 36u, 37u, 52u, 53u, 38u, 39u, 54u, 55u, 64u, 65u, 80u, 81u, 66u, 67u, 82u, 83u, 68u, 69u, 84u, 85u, 70u, 71u, 86u, 87u, 96u, 97u, 112u, 113u, 98u, 99u, 114u, 115u, 100u, 101u, 116u, 117u, 102u, 103u, 118u, 119u);


// flags: bit 0 TME, 1 FST, 2-3 TFX, 4 TCC, 5 FGE, 6 ATE, 7-9 ATST, 10-17 AREF, 18 the failing pixels' pass, 19 FBA,
// 20 the texture is a frame (RGB24: alpha from TEXA), 21 the texture is a T8 one inside a 32-bit frame (t8, pal),
// 22 DATE (gs_fetch.frag: the target's pixel read), 23 DATM
// blend: bit 0 ABE; 1-2 the Cs coefficient's C (0 As, 1 FIX, 2 Ad: 1.0); 3 A is Cs, 4 B is Cs, 5 D is Cs;
// 6 negate (the hardware subtracts the source term), 7 PABE; 8-15 FIX

int wrap(int c, int size, int mode, int mn, int mx) {
    if (mode == 0) return c & (size - 1);
    if (mode == 1) return clamp(c, 0, size - 1);
    if (mode == 2) return clamp(c, mn, mx);
    return ((c & mn) | mx) & (size - 1);
}

#ifndef FETCH
// the texel at (cx, cy) (before the wrap modes); `sub`: the position inside it (an upscaled frame's pixels)
vec4 texel_at(ivec2 cxy, vec2 sub) {
    int x = wrap(cxy.x, pc.tsize.x, pc.tsize.z, pc.region.x, pc.region.y);
    int y = wrap(cxy.y, pc.tsize.y, pc.tsize.w, pc.region.z, pc.region.w);
    int s = pc.toff.z;
    if ((pc.flags & (1u << 21)) != 0u) {  // the T8 texel's byte, found in the frame's pixels; its colour from the CLUT
        uint ux = uint(x), uy = uint(y);
        uint ppr = pc.t8 & 0xffu, fbw = max((pc.t8 >> 8) & 0xffu, 1u);
        uint page = (pc.t8 >> 16) + ux / 128u + (uy / 64u) * ppr;
        uint px = ux % 128u, py = uy % 64u;
        uint b = BLOCK32[(py / 16u) * 8u + px / 16u] * 256u + PIX8[(py % 16u) * 16u + px % 16u];
        uint word = b / 4u, ch = b % 4u;
        uint bl = IBLOCK32[word / 64u], pp = IPIX32[word % 64u];
        ivec2 fp = ivec2((page % fbw) * 64u + (bl & 15u) * 8u + (pp & 15u), (page / fbw) * 32u + (bl >> 4) * 8u + (pp >> 4));
        ivec2 fat = clamp(fp * s, ivec2(0), textureSize(tex, 0) - 1);
        vec4 c = texelFetch(tex, fat, 0);
        float v = ch == 0u ? c.r : ch == 1u ? c.g : ch == 2u ? c.b : c.a;
        uint e = pc.pal[uint(floor(v * 255.0 + 0.5))];
        return vec4(float(e & 0xffu), float((e >> 8) & 0xffu), float((e >> 16) & 0xffu), float(e >> 24));
    }
    ivec2 at = ivec2((x + pc.toff.x) * s + int(sub.x * float(s)), (y + pc.toff.y) * s + int(sub.y * float(s)));
    at = clamp(at, ivec2(0), textureSize(tex, 0) - 1);
    vec4 t = floor(texelFetch(tex, at, 0) * 255.0 + 0.5);
    if ((pc.flags & (1u << 20)) != 0u) {  // a CT24 frame read as a texture: TEXA's alpha
        bool aem = (pc.texa & 0x100u) != 0u;
        t.a = (aem && t.r == 0.0 && t.g == 0.0 && t.b == 0.0) ? 0.0 : float(pc.texa & 0xffu);
    }
    return t;
}
#endif

// the texture's colour at (u, v) texels: nearest, or bilinear (TEX1's MMAG / MMIN by the LOD; filter, below)
vec4 texel(vec2 uv, float q) {
#ifdef FETCH
    return floor(subpassLoad(fb) * 255.0 + 0.5);
#else
    uint f = pc.tfilter;
    bool lin = false;
    if ((f & 1u) != 0u) {
        float k = float(int(f << 12) >> 20) / 16.0;  // K: signed, 4 fraction bits
        float lod = (f & 8u) != 0u ? k : log2(1.0 / max(abs(q), 1e-20)) * float(1u << ((f >> 4) & 3u)) + k;
        lin = lod <= 0.0 ? (f & 2u) != 0u : (f & 4u) != 0u;
    }
    if (!lin) return texel_at(ivec2(floor(uv)), fract(uv));
    vec2 p = uv - 0.5;
    ivec2 i = ivec2(floor(p));
    vec2 fr = floor(fract(p) * 16.0) / 16.0;  // (the GS's 4 fraction bits)
    vec4 a = texel_at(i, vec2(0.0)), b = texel_at(i + ivec2(1, 0), vec2(0.0));
    vec4 c = texel_at(i + ivec2(0, 1), vec2(0.0)), d = texel_at(i + ivec2(1, 1), vec2(0.0));
    return floor(mix(mix(a, b, fr.x), mix(c, d, fr.x), fr.y));
#endif
}

void main() {
#ifdef FETCH
    if ((pc.flags & (1u << 22)) != 0u) {  // DATE: the destination's alpha bit 7 must be DATM
        bool hi = floor(subpassLoad(fb).a * 255.0 + 0.5) >= 128.0;
        if (hi != ((pc.flags & (1u << 23)) != 0u)) discard;
    }
#endif
    vec4 c = clamp(floor(v_color + 0.5), 0.0, 255.0);  // (the GS's colours are integers)
    if ((pc.flags & 1u) != 0u) {
        vec2 uv;
        float q = 1.0;
        if ((pc.flags & 2u) != 0u) {
            uv = v_stq.xy;
        } else {
            q = v_stq.z != 0.0 ? v_stq.z : 1e-20;
            uv = v_stq.xy / q * vec2(pc.tsize.xy);
        }
        vec4 t = texel(uv, q);
        uint tfx = (pc.flags >> 2) & 3u;
        bool tcc = (pc.flags & 16u) != 0u;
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
    if ((pc.flags & 32u) != 0u) {
        float f = clamp(floor(v_fog + 0.5), 0.0, 255.0);
        vec3 fc = vec3(float(pc.fogcol & 0xffu), float((pc.fogcol >> 8) & 0xffu), float((pc.fogcol >> 16) & 0xffu));
        c.rgb = floor((f * c.rgb + (255.0 - f) * fc) / 256.0);
    }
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
    float as = c.a;
    vec3 cs = c.rgb;
    float src1 = 0.0;
    if ((pc.blend & 1u) != 0u) {
        uint csel = (pc.blend >> 1) & 3u;
        float fix = float((pc.blend >> 8) & 0xffu);
        float f = csel == 0u ? as / 128.0 : csel == 1u ? fix / 128.0 : 1.0;
        float k = (((pc.blend & 8u) != 0u) ? f : 0.0) - (((pc.blend & 16u) != 0u) ? f : 0.0) + (((pc.blend & 32u) != 0u) ? 1.0 : 0.0);
        if ((pc.blend & 64u) != 0u) k = -k;
        src1 = min(as / 128.0, 1.0);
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
