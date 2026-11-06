// gs.frag for the MRP's 3D drawn with a texture of its own image (flag 27 on; not a frame read as a texture -- 20, 24 --, nor a
// T8 inside one -- 21 --; at scale 1): those kinds and the GS's integer steps compiled out, for fewer registers (more of the GPU's
// waves at once). gs_core.cpp chooses it (kGsPipeSimple).
#version 450
#extension GL_GOOGLE_include_directive : require
#define SIMPLE
#include "gs_main.glsl"
