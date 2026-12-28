// mrp_tie_inst.vert's vertex into the sun's shadow maps (mrp_cast.glsl)
#version 450
#extension GL_EXT_spirv_intrinsics : require
#extension GL_GOOGLE_include_directive : require

spirv_execution_mode(capabilities = [4466], 4461, 32);  // SignedZeroInfNanPreserve, 32 bits

#define MRP
#define INST
#define CAST_CLIPS
#define main mrp_vertex
#include "tie_main.glsl"
#undef main
#include "mrp_cast.glsl"
