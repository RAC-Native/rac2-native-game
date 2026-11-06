// gs_simple.frag where the alpha test cannot discard: the depth test runs before the shader (gs_early.frag's).
#version 450
#extension GL_GOOGLE_include_directive : require
layout(early_fragment_tests) in;
#define NO_DISCARD
#define SIMPLE
#include "gs_main.glsl"
