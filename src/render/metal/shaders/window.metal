// The window's shaders (metal_renderer.mm): the test triangle and the game picture.
#include <metal_stdlib>
using namespace metal;

// ---- the test pipeline: one triangle that covers the whole screen, one flat colour ----

struct TrianglePush {
    float4 color;
    float4 xform;  // xy: scale, zw: offset, in clip space; (1, 1, 0, 0) covers the screen
};

vertex float4 triangle_vert(uint vid [[vertex_id]], constant TrianglePush& pc [[buffer(0)]]) {
    // vertices 0, 1, 2 -> (-1, -1), (3, -1), (-1, 3): one triangle whose inside holds the whole [-1, 1] square
    float2 p = float2(float((vid << 1) & 2u), float(vid & 2u)) * 2.0 - 1.0;
    float4 pos = float4(p * pc.xform.xy + pc.xform.zw, 0.0, 1.0);
    pos.y = -pos.y;  // (the clip space's y as Vulkan's: down)
    return pos;
}

fragment float4 triangle_frag(constant TrianglePush& pc [[buffer(0)]]) { return pc.color; }

// ---- the game picture: a quad placed by the push constants, the frame opaque with its anti-aliasing ----
//  - shown smaller than it is (a resolution above the window's: supersampling), the screen pixel's footprint averaged
//    (up to 4 x 4 bilinear taps), not one bilinear tap (which skips pixels and so aliases);
//  - FXAA (the player's setting): the edges found on the picture's own pixel grid (where the game's stairs are) and
//    smoothed along their direction (Timothy Lottes' FXAA, the compact form).

struct PicturePush {
    float4 xform;  // xy: half size, zw: centre, in clip space
    float4 aa;     // x: FXAA on (1) or off (0); y: the picture's pixels a screen pixel spans; zw: 1 / the picture's size
};

struct PictureOut {
    float4 pos [[position]];
    float2 uv;
};

vertex PictureOut picture_vert(uint vid [[vertex_id]], constant PicturePush& pc [[buffer(0)]]) {
    // vertices 0..3 -> (0, 0), (1, 0), (0, 1), (1, 1) (a 4-vertex strip)
    float2 t = float2(float(vid & 1u), float((vid >> 1) & 1u));
    PictureOut o;
    o.uv = t;
    o.pos = float4((t * 2.0 - 1.0) * pc.xform.xy + pc.xform.zw, 0.0, 1.0);
    o.pos.y = -o.pos.y;
    return o;
}

constant float3 kLuma = float3(0.299, 0.587, 0.114);

static float3 fxaa(texture2d<float> pic, sampler s, float2 p, float2 texel) {
    const float kSpanMax = 8.0, kReduceMul = 1.0 / 8.0, kReduceMin = 1.0 / 128.0;
    float3 nw = pic.sample(s, p + float2(-1.0, -1.0) * texel).rgb;
    float3 ne = pic.sample(s, p + float2(1.0, -1.0) * texel).rgb;
    float3 sw = pic.sample(s, p + float2(-1.0, 1.0) * texel).rgb;
    float3 se = pic.sample(s, p + float2(1.0, 1.0) * texel).rgb;
    float3 m = pic.sample(s, p).rgb;
    float l_nw = dot(nw, kLuma), l_ne = dot(ne, kLuma), l_sw = dot(sw, kLuma), l_se = dot(se, kLuma), l_m = dot(m, kLuma);
    float l_min = min(l_m, min(min(l_nw, l_ne), min(l_sw, l_se)));
    float l_max = max(l_m, max(max(l_nw, l_ne), max(l_sw, l_se)));
    float2 dir = float2(-((l_nw + l_ne) - (l_sw + l_se)), (l_nw + l_sw) - (l_ne + l_se));
    float reduce = max((l_nw + l_ne + l_sw + l_se) * (0.25 * kReduceMul), kReduceMin);
    float rcp_min = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcp_min, float2(-kSpanMax), float2(kSpanMax)) * texel;
    float3 a = 0.5 * (pic.sample(s, p + dir * (1.0 / 3.0 - 0.5)).rgb + pic.sample(s, p + dir * (2.0 / 3.0 - 0.5)).rgb);
    float3 b = a * 0.5 + 0.25 * (pic.sample(s, p + dir * -0.5).rgb + pic.sample(s, p + dir * 0.5).rgb);
    float l_b = dot(b, kLuma);
    return (l_b < l_min || l_b > l_max) ? a : b;
}

fragment float4 picture_frag(PictureOut in [[stage_in]], constant PicturePush& pc [[buffer(0)]], texture2d<float> pic [[texture(0)]],
                             sampler s [[sampler(0)]]) {
    float2 texel = pc.aa.zw;
    float span = pc.aa.y;
    float3 c;
    if (span > 1.01) {
        // the footprint: n x n taps (bilinear, so each one averages its 2 x 2) spread over `span` pixels a side
        int n = int(min(ceil(span), 4.0));
        c = float3(0.0);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                float2 o = (float2(float(i), float(j)) + 0.5) / float(n) - 0.5;
                c += pic.sample(s, in.uv + o * span * texel).rgb;
            }
        c /= float(n * n);
    } else if (pc.aa.x > 0.5) {
        c = fxaa(pic, s, in.uv, texel);
    } else {
        c = pic.sample(s, in.uv).rgb;
    }
    return float4(c, 1.0);
}
