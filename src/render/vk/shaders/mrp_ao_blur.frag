// The ambient occlusion's separable blur (docs/mrp-ao.md): 9 taps along uBlur.xy, weighted by the distance's change (no halo over a
// silhouette); the first pass reads the occlusion at its own size (MXAO 1/2: the upsample), the second writes the target's pixels
// multiplied (the pipeline's blend: the colour times the occlusion)
#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
#include "mrp_ao_common.glsl"
void main() {
    float t0 = ray_t(dtex(vUv));
    if (t0 >= kSky) { FragColor = vec4(1.0); return; }
    const float gw[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    float sum = texture(uSrc, vUv).r * gw[0], w = gw[0];
    for (int i = 1; i <= 4; ++i) {
        vec2 off = uBlur.xy * float(i);
        vec2 uv1 = vUv + off, uv2 = vUv - off;
        float k1 = gw[i] * exp(-abs(ray_t(dtex(uv1)) - t0) / t0 * uParam2.y);
        float k2 = gw[i] * exp(-abs(ray_t(dtex(uv2)) - t0) / t0 * uParam2.y);
        sum += texture(uSrc, uv1).r * k1 + texture(uSrc, uv2).r * k2;
        w += k1 + k2;
    }
    FragColor = vec4(vec3(w > 1e-5 ? sum / w : 1.0), 1.0);
}
