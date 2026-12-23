// MXAO (docs/mrp-ao.md): the engine's bodies (rac/look/glsl.h kMxaoCommon, kMxaoBody) on the MRP's view (mrp_look_hooks.glsl)
#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec2 FragAo;
#include "mrp_ao_common.glsl"
#include "mrp_look_hooks.glsl"
#include "rac_look/kMxaoCommon.glsl"
#include "rac_look/kMxaoBody.glsl"
