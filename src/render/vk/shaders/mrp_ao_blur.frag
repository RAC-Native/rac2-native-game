// The ambient occlusion's separable blur (docs/mrp-ao.md): 9 taps along uBlur.xy, weighted by the distance's change (no halo over a
// silhouette); the first pass reads the occlusion at its own size (MXAO 1/2: the upsample), the second writes the target's pixels
// multiplied (the pipeline's blend: the colour times the occlusion). MXAO 1/2 (uLin.y 1): both passes at the occlusion's size, the
// distance beside the occlusion (its g, the occlusion's pass's), then the upsample onto the target (uBlur.w 1): the four nearest texels
// weighted bilinearly and by the change of distance from the target's pixel
#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
#include "mrp_ao_common.glsl"
const float gw[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
// (the pass onto the target: on a moby's pixel only uBlur.z of the occlusion -- a character's own arms and body are not creases)
float moby_share(float ao) {
    if (uBlur.z < 1.0 && (texture(uMarks, vUv * uDMap.zw + uDMap.xy).r & 1u) != 0u) return mix(1.0, ao, uBlur.z);
    return ao;
}
void main() {
    if (uLin.y > 0.5 && uBlur.w < 0.5) {
        vec2 c = texture(uSrc, vUv).rg;
        if (c.g >= kSky) { FragColor = vec4(1.0, kSky, 0.0, 1.0); return; }
        float sum = c.r * gw[0], w = gw[0];
        for (int i = 1; i <= 4; ++i) {
            vec2 off = uBlur.xy * float(i);
            vec2 a = texture(uSrc, vUv + off).rg, b = texture(uSrc, vUv - off).rg;
            float k1 = gw[i] * exp(-abs(a.g - c.g) / c.g * uParam2.y), k2 = gw[i] * exp(-abs(b.g - c.g) / c.g * uParam2.y);
            sum += a.r * k1 + b.r * k2;
            w += k1 + k2;
        }
        FragColor = vec4(w > 1e-5 ? sum / w : 1.0, c.g, 0.0, 1.0);
        return;
    }
    float t0 = ray_t(dtex(vUv));
    if (t0 >= kSky) { FragColor = vec4(1.0); return; }
    if (uBlur.w > 0.5) {
        vec2 sz = vec2(textureSize(uSrc, 0)), f = vUv * sz - 0.5, i0 = floor(f), fr = f - i0;
        vec2 uv = (i0 + 1.0) / sz;  // (the four texels' corner: the gathers' x (i0, i1), y (i1, i1), z (i1, i0), w (i0, i0))
        vec4 o = textureGather(uSrc, uv, 0), t = textureGather(uSrc, uv, 1);
        vec4 k = vec4((1.0 - fr.x) * fr.y, fr.x * fr.y, fr.x * (1.0 - fr.y), (1.0 - fr.x) * (1.0 - fr.y)) * exp(-abs(t - t0) / t0 * uParam2.y) + 1e-6;
        FragColor = vec4(vec3(moby_share(dot(o, k) / dot(k, vec4(1.0)))), 1.0);
        return;
    }
    float sum = texture(uSrc, vUv).r * gw[0], w = gw[0];
    for (int i = 1; i <= 4; ++i) {
        vec2 off = uBlur.xy * float(i);
        vec2 uv1 = vUv + off, uv2 = vUv - off;
        float k1 = gw[i] * exp(-abs(ray_t(dtex(uv1)) - t0) / t0 * uParam2.y);
        float k2 = gw[i] * exp(-abs(ray_t(dtex(uv2)) - t0) / t0 * uParam2.y);
        sum += texture(uSrc, uv1).r * k1 + texture(uSrc, uv2).r * k2;
        w += k1 + k2;
    }
    float ao = w > 1e-5 ? sum / w : 1.0;
    FragColor = vec4(vec3(uBlur.y > 0.0 ? moby_share(ao) : ao), 1.0);
}
