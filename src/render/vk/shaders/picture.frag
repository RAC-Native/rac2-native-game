// The game picture's fragment shader: the frame, opaque, with its anti-aliasing.
//  - shown smaller than it is (a resolution above the window's: supersampling), the screen pixel's footprint averaged
//    (up to 4 x 4 bilinear taps), not one bilinear tap (which skips pixels and so aliases);
//  - FXAA (the player's setting): the edges found on the picture's own pixel grid (where the game's stairs are) and
//    smoothed along their direction (Timothy Lottes' FXAA, the compact form: the engine's, rac/look/glsl.h).
#version 450
#extension GL_GOOGLE_include_directive : require

layout(set = 0, binding = 0) uniform sampler2D picture;

layout(push_constant) uniform Push {
    vec4 xform;  // (the vertex shader's)
    vec4 aa;     // x: FXAA on (1) or off (0); y: the picture's pixels a screen pixel spans; zw: 1 / the image's size
    vec4 rows;   // x: (the vertex shader's); y: the picture's last row's centre (v): no sample below it -- the image's rows past the picture
} pc;
// (a sample's place inside the picture: as an image of the picture's height would clamp it)
vec2 in_pic(vec2 p) { return vec2(p.x, min(p.y, pc.rows.y)); }

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_color;

#define RAC_LOOK_FXAA_TEX(p) texture(picture, in_pic(p)).rgb
#include "rac_look/kFxaaBody.glsl"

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
                c += texture(picture, in_pic(uv + o * span * texel)).rgb;
            }
        c /= float(n * n);
    } else if (pc.aa.x > 0.5) {
        c = rac_look_fxaa(uv, texel);
    } else {
        c = texture(picture, in_pic(uv)).rgb;
    }
    out_color = vec4(c, 1.0);
}
