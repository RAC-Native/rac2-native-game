// mrp_gsz.vert's vertex into the sun's shadow maps (mrp_cast.glsl)
#version 450
#extension GL_GOOGLE_include_directive : require
#define MRP_Z
#define main mrp_vertex
#include "gs_vert.glsl"
#undef main
#include "mrp_cast.glsl"
