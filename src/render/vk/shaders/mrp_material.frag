// The MRP's ordinary full-texture path with the scene's point lights and layer.
#version 450
#extension GL_GOOGLE_include_directive : require
#define SIMPLE
#define NO_PAL
#define RAC_LIGHT_SET set = 3,
#define RAC_POINTS_SET set = 3,
#include "light.glsl"
#include "points.glsl"
#include "material.glsl"
layout(std430, set = 3, binding = 6) readonly buffer Surfaces {
    Glow surfaces[256];
    vec4 projection;
    vec4 rays[3];
};
#define MRP_MATERIAL
#include "gs_main.glsl"
