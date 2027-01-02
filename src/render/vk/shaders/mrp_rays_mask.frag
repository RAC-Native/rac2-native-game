// The sun's rays: the sky near the sun (mrp_rays_common.glsl)
#version 450
#extension GL_GOOGLE_include_directive : require
#include "mrp_rays_common.glsl"
#define uColor uImage
#define uAspect uSunAt.zw
#define uTint uTintIn.rgb
#define RAC_LOOK_SRC_UV (vUv * uMore.xy)
#define RAC_LOOK_RAYS_NEAR(d) ((d) > uTintIn.w)  // (the MRP's depth: 0 far)
#include "rac_look/kRaysMaskBody.glsl"
