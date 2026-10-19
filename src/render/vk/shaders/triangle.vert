// The test pipeline's vertex shader: one triangle that covers the whole screen, made from the vertex index.
#version 450

layout(push_constant) uniform Push {
    vec4 color;   // read by the fragment shader
    vec4 xform;   // xy: scale, zw: offset, in clip space; (1, 1, 0, 0) covers the screen
} pc;

void main() {
    // Vertices 0, 1, 2 -> (-1, -1), (3, -1), (-1, 3): one triangle whose inside holds the whole [-1, 1] square,
    // so no vertex buffer is needed.
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0;
    gl_Position = vec4(p * pc.xform.xy + pc.xform.zw, 0.0, 1.0);
}
