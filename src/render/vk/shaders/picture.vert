// The game picture's vertex shader: a quad (a 4-vertex strip, from the vertex index) placed by the push constants.
#version 450

layout(push_constant) uniform Push {
    vec4 xform;  // xy: half size, zw: centre, in clip space
    vec4 aa;     // (the fragment shader's)
    vec4 rows;   // x: the picture's share of the image's height (its top rows); y: (the fragment shader's)
} pc;

layout(location = 0) out vec2 uv;

void main() {
    // vertices 0..3 -> (0, 0), (1, 0), (0, 1), (1, 1)
    vec2 t = vec2(gl_VertexIndex & 1, (gl_VertexIndex >> 1) & 1);
    uv = t * vec2(1.0, pc.rows.x);
    gl_Position = vec4((t * 2.0 - 1.0) * pc.xform.xy + pc.xform.zw, 0.0, 1.0);
}
