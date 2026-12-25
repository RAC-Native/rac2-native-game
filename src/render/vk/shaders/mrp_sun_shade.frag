// The sun's shadows on the MRP's 3D (docs/mrp-sun.md): the engine's bodies (rac/look/shadow_glsl.h), its target multiplied
#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
#include "mrp_sun_view.glsl"
layout(set = 0, binding = 1) uniform sampler2DArray uShDepth;  // (the same maps, their depths)
layout(set = 0, binding = 2) uniform sampler2DArrayShadow uShMap;
#define uShPart uPart
#define uShTexel uTexel
#define uShSun uSunTo.xyz
#define uShSunK uSunTo.w
#define uShKey uSunKey.rgb
#define uShKeyAway uSunKey.a
#define uShStrength uPart.w
#define uShEye uEye.xyz
vec3 sun_world(vec2 uv, float d) {
    vec2 t = (uv * uRegion.xy - uProj.xy) / uProj.zw;
    return uEye.xyz + (uEye.w / max(d, 1e-9)) * (uRight.xyz * t.x + uDown.xyz * t.y + uAhead.xyz);
}
float sun_fog(vec3 p) {
    if (uFog.x <= uTexel.w) return 1.0;
    return mix(uFog.y, uFog.z, clamp((dot(p - uEye.xyz, uAhead.xyz) - uTexel.w) / (uFog.x - uTexel.w), 0.0, 1.0));
}
#define RAC_LOOK_SKY(d) ((d) <= uRight.w)
#define RAC_LOOK_KEY(d) (uEye.w / max(d, 1e-9))
#define RAC_LOOK_DTEX(uv) textureLod(uDepth, (uv) * uRegion.xy * uRegion.zw, 0.0).r
#define RAC_LOOK_DSIZE uRegion.xy
#define RAC_LOOK_WORLD(uv, d) sun_world(uv, d)
#define RAC_LOOK_CLEAR(P) sun_fog(P)
#include "rac_look/kSunSeenBody.glsl"
// What hides the sun from far above gives a lighter shade: whole up to kFarFrom units, kFarLeft of it from kFarTo. The games' colours hold
// a sun that nothing far away hides: Endako's towers, 40 to 120 units off, would put its whole first square in the dark
const float kFarFrom = 15.0, kFarTo = 60.0, kFarLeft = 0.25;
float sun_seen(vec3 at, vec3 n, out int casc) {
    float seen = sh_sun_seen(at, n, casc);
    if (seen >= 1.0 || casc < 0) return seen;
    vec4 q = uShCasc[casc] * vec4(sh_off(casc, at, n), 1.0);
    float texel = 1.0 / float(textureSize(uShDepth, 0).x), sum = 0.0, count = 0.0;
    for (int i = 0; i < 4; ++i) {  // (the texels sh_tap reads)
        vec4 d = textureGather(uShDepth, vec3(q.xy * uShPart[casc] + (vec2(i & 1, i >> 1) * 2.0 - 1.0) * texel, float(casc)));
        vec4 hides = vec4(lessThan(d, vec4(q.z)));
        sum += dot(q.z - d, hides), count += dot(hides, vec4(1.0));
    }
    float units = 1.0 / length(vec3(uShCasc[casc][0].z, uShCasc[casc][1].z, uShCasc[casc][2].z));  // (the map's depth, 0 .. 1)
    float away = count > 0.0 ? sum / count * units : kFarTo;
    return 1.0 - (1.0 - seen) * mix(1.0, kFarLeft, smoothstep(kFarFrom, kFarTo, away));
}
#define sh_sun_seen sun_seen
#include "rac_look/kSunShadeBody.glsl"
