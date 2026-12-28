// The sun's rays: the shafts apart from the broad light (mrp_rays_common.glsl)
#version 450
#extension GL_GOOGLE_include_directive : require
#include "mrp_rays_common.glsl"
#define uRays uImage
#define uA uSunAt
#include "rac_look/kRaysSplitBody.glsl"
