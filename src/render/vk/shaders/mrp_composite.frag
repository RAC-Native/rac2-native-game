// The MRP's frame (docs/mrp-frame.md): its picture's texel where it drew
#version 450

layout(set = 0, binding = 0) uniform sampler2D src;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o;

void main() { o = textureLod(src, v_uv, 0.0); }
