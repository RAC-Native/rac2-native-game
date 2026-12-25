// The sun's shadows on the MRP's 3D (docs/mrp-sun.md): the engine's bodies (rac/look/shadow_glsl.h), its target multiplied
#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
#include "mrp_sun_view.glsl"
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
#include "rac_look/kSunShadeBody.glsl"
