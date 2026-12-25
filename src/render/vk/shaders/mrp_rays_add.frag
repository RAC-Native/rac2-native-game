// The sun's rays: onto the 3D, blended as a screen (mrp_rays_common.glsl)
#version 450
#extension GL_GOOGLE_include_directive : require
#include "mrp_rays_common.glsl"
#define uRays uImage
#define uK uAddIn.x
#define uCap uAddIn.y
#include "rac_look/kRaysAddBody.glsl"
