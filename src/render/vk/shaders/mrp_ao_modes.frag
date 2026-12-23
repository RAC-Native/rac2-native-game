// The engine's other occlusion modes (rac/look/glsl.h kAoBody: SSAO, SSAO+, HBAO, GTAO, uParam.w 1 .. 4; docs/mrp-ao.md) on the
// MRP's 3D target, at its size: the points in the view's space (the eye at 0, ray(uv) * t), projected back by the projection's
// centre and scale. R8: the occlusion, blurred and multiplied by mrp_ao_blur.frag as MXAO's.
#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 vUv;
layout(location = 0) out float FragAo;
#include "mrp_ao_common.glsl"
#include "mrp_look_hooks.glsl"
#define RAC_LOOK_OWN_WORLD 1
vec3 world(vec2 uv, float d) { return ray(uv) * ray_t(d); }
// a point's clip position as kAoBody reads it: xy / w * 0.5 + 0.5 its uv in the region, w its distance along the view's axis
vec4 clip_of(vec3 P) {
    if (P.z <= 1e-6) return vec4(0.0, 0.0, 0.0, -1.0);
    vec2 px = P.xy / P.z * uProj.zw + uProj.xy;
    vec2 uv = (px / vec2(textureSize(uDepth, 0)) - uDMap.xy) / uDMap.zw;
    return vec4((uv * 2.0 - 1.0) * P.z, 0.0, P.z);
}
#define RAC_LOOK_CLIP(P) clip_of(P)
#define RAC_LOOK_CLIP_DEPTH(c) (c).w
// (in front: nearer by a thousandth of the distance, as rac1's 0.00002 of its depth's range)
#define RAC_LOOK_IN_FRONT(sd, zs) (ray_t(sd) < (zs) * 0.999)
#define RAC_LOOK_EYE vec3(0.0)
#include "rac_look/kAoBody.glsl"
