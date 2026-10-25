// The MRP's frame (docs/mrp-frame.md): a VU program's vertex as gs.vert has it, its depth from Q (1 / w) -- gs_vert.glsl, MRP
#version 450
#extension GL_GOOGLE_include_directive : require

#define MRP
#include "gs_vert.glsl"
