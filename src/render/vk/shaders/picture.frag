// The game picture's fragment shader: the frame, opaque, with its anti-aliasing.
//  - shown smaller than it is (a resolution above the window's: supersampling), the screen pixel's footprint averaged
//    (up to 4 x 4 bilinear taps), not one bilinear tap (which skips pixels and so aliases);
//  - FXAA (the player's setting): the edges found on the picture's own pixel grid (where the game's stairs are) and
//    smoothed along their direction (Timothy Lottes' FXAA, the compact form).
#version 450

layout(set = 0, binding = 0) uniform sampler2D picture;

layout(push_constant) uniform Push {
    vec4 xform;  // (the vertex shader's)
    vec4 aa;     // x: FXAA on (1) or off (0); y: the picture's pixels a screen pixel spans; zw: 1 / the picture's size
} pc;

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_color;

const vec3 kLuma = vec3(0.299, 0.587, 0.114);

vec3 fxaa(vec2 p, vec2 texel) {
    const float kSpanMax = 8.0, kReduceMul = 1.0 / 8.0, kReduceMin = 1.0 / 128.0;
    vec3 nw = texture(picture, p + vec2(-1.0, -1.0) * texel).rgb;
    vec3 ne = texture(picture, p + vec2(1.0, -1.0) * texel).rgb;
    vec3 sw = texture(picture, p + vec2(-1.0, 1.0) * texel).rgb;
    vec3 se = texture(picture, p + vec2(1.0, 1.0) * texel).rgb;
    vec3 m = texture(picture, p).rgb;
    float l_nw = dot(nw, kLuma), l_ne = dot(ne, kLuma), l_sw = dot(sw, kLuma), l_se = dot(se, kLuma), l_m = dot(m, kLuma);
    float l_min = min(l_m, min(min(l_nw, l_ne), min(l_sw, l_se)));
    float l_max = max(l_m, max(max(l_nw, l_ne), max(l_sw, l_se)));
    vec2 dir = vec2(-((l_nw + l_ne) - (l_sw + l_se)), (l_nw + l_sw) - (l_ne + l_se));
    float reduce = max((l_nw + l_ne + l_sw + l_se) * (0.25 * kReduceMul), kReduceMin);
    float rcp_min = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcp_min, vec2(-kSpanMax), vec2(kSpanMax)) * texel;
    vec3 a = 0.5 * (texture(picture, p + dir * (1.0 / 3.0 - 0.5)).rgb + texture(picture, p + dir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 b = a * 0.5 + 0.25 * (texture(picture, p + dir * -0.5).rgb + texture(picture, p + dir * 0.5).rgb);
    float l_b = dot(b, kLuma);
    return (l_b < l_min || l_b > l_max) ? a : b;
}

void main() {
    vec2 texel = pc.aa.zw;
    float span = pc.aa.y;
    vec3 c;
    if (span > 1.01) {
        // the footprint: n x n taps (bilinear, so each one averages its 2 x 2) spread over `span` pixels a side
        int n = int(min(ceil(span), 4.0));
        c = vec3(0.0);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                vec2 o = (vec2(i, j) + 0.5) / float(n) - 0.5;
                c += texture(picture, uv + o * span * texel).rgb;
            }
        c /= float(n * n);
    } else if (pc.aa.x > 0.5) {
        c = fxaa(uv, texel);
    } else {
        c = texture(picture, uv).rgb;
    }
    out_color = vec4(c, 1.0);
}
