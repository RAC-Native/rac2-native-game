// The MRP's sun shadows (docs/mrp-sun.md): a vertex shader of its 3D drawn into the sun's maps. The including shader takes the vertex's own
// (gs_vert.glsl or tie_main.glsl) with its main as mrp_vertex, run as it is; its clip position then goes to the cascade's. The MRP's clip
// space holds the world: a point's depth is its scale over its distance, so (x, y, z, w) is z times the point, homogeneous and linear
layout(std140, set = 3, binding = 0) uniform Cast { mat4 uCast; };
void main() {
    mrp_vertex();
    gl_Position = uCast * gl_Position;
#if defined(CAST_CLIPS) && !defined(RAC_MOBILE_GS)
    for (int l = 0; l < 6; ++l) gl_ClipDistance[l] = 1.0;  // (the view's own planes: not the map's)
#endif
}
