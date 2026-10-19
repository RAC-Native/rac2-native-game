// The test pipeline's fragment shader: one flat colour from the push constants.
#version 450

layout(push_constant) uniform Push {
    vec4 color;
    vec4 xform;
} pc;

layout(location = 0) out vec4 out_color;

void main() { out_color = pc.color; }
