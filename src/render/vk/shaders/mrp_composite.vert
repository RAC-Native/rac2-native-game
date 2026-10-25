// The MRP's frame (docs/mrp-frame.md): its picture over the replica's -- one triangle over the whole picture, at depth 0 (the
// pixels whose MRP depth is larger, i.e. the MRP drew, pass)
#version 450

layout(push_constant) uniform Push {
    vec4 uv;  // xy: the source's first texel / its size; zw: the picture's size / the source's
} pc;

layout(location = 0) out vec2 v_uv;

void main() {
    vec2 c = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    v_uv = pc.uv.xy + c * pc.uv.zw;
    gl_Position = vec4(c * 2.0 - 1.0, 0.0, 1.0);
}
