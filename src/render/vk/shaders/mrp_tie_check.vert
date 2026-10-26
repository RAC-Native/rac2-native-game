// The MRP's frame (docs/mrp-frame.md): a tie's vertex as tie.vert works it out, its depth from 1 / w (tie_main.glsl, MRP)
#version 450
#extension GL_EXT_spirv_intrinsics : require
#extension GL_GOOGLE_include_directive : require

spirv_execution_mode(capabilities = [4466], 4461, 32);  // SignedZeroInfNanPreserve, 32 bits

#define MRP
#define CHECK
#include "tie_main.glsl"
