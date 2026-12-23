// MXAO's pyramid, level 1 (docs/mrp-ao.md): the engine's bodies (kMxaoCommon, kMxaoPyrBody) on the MRP's view
#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragPyr;
#include "mrp_ao_common.glsl"
#include "mrp_look_hooks.glsl"
#include "rac_look/kMxaoCommon.glsl"
#include "rac_look/kMxaoPyrBody.glsl"
