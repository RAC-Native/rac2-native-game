// (testing, RAC2_MRP_TIE_VERIFY=1) tie.vert, each vertex's outputs also written to the check buffer
#version 450
#extension GL_EXT_spirv_intrinsics : require
#extension GL_GOOGLE_include_directive : require

spirv_execution_mode(capabilities = [4466], 4461, 32);  // SignedZeroInfNanPreserve, 32 bits

#define CHECK
#include "tie_main.glsl"
