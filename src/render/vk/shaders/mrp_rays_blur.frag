// The sun's rays: the mask drawn out toward the sun (mrp_rays_common.glsl)
#version 450
#extension GL_GOOGLE_include_directive : require
#include "mrp_rays_common.glsl"
#define uMask uImage
#define uTaps int(uMore.z)
#define RAC_LOOK_ASPECT uB.x
#include "rac_look/kRaysBlurBody.glsl"
