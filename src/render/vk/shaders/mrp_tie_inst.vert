// mrp_tie.vert for an instanced draw (RAC2_MRP_TIE_INST, gs_core.cpp): the instance's record from a binding of one word an instance,
// the vertex's ref from the template group's (tie_main.glsl, MRP, INST)
#version 450
#extension GL_EXT_spirv_intrinsics : require
#extension GL_GOOGLE_include_directive : require

spirv_execution_mode(capabilities = [4466], 4461, 32);  // SignedZeroInfNanPreserve, 32 bits

#define MRP
#define INST
#include "tie_main.glsl"
