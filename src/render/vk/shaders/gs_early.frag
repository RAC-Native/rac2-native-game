// gs.frag where the alpha test cannot discard ((pc.flags & 64u) == 0): the depth test runs before the shader.
#version 450
#extension GL_GOOGLE_include_directive : require
layout(early_fragment_tests) in;
#define NO_DISCARD
#include "gs_main.glsl"
