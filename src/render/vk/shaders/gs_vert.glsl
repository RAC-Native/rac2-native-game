// (gs.vert, mrp_gs.vert) The GS's vertices (src/render/vk/vk_gs.cpp): pixel positions with XYOFFSET removed, the 32-bit Z, the colour, ST / Q
// (or UV in texels) and the fog, all interpolated linearly in screen space as the GS does.

layout(location = 0) in vec2 in_pos;     // GS pixels
layout(location = 1) in uint in_z;
layout(location = 2) in vec4 in_color;   // RGBA8 unorm (0x80 = 1.0 in the GS's terms: x 255 / 128)
layout(location = 3) in vec3 in_stq;     // S, T, Q (or U, V in texels, Q = 1)
layout(location = 4) in float in_fog;    // 0..255

layout(push_constant) uniform Push {
    vec4 target;  // xy: 2 / the target's size in GS pixels; z: Z's largest value (the depth format's)
    ivec4 tsize, region, toff;
    uint flags;  // (gs_main.glsl's; bit 29, MRP: the vertex in clip space)
} pc;

layout(location = 0) noperspective out vec4 v_color;
layout(location = 1) noperspective out vec3 v_stq;
layout(location = 2) noperspective out float v_fog;
layout(location = 3) flat out uint v_cell;  // (the MRP's 2D, gs_main.glsl's cells: the fog's bits)

void main() {
    // +0.5: the GS samples a pixel at its integer position, Vulkan at its centre
    vec2 p = (in_pos + 0.5) * pc.target.xy - 1.0;
    float z = min(float(in_z), pc.target.z) * (1.0 / 4294967296.0);
#if defined(MRP_Z)
    // (the MRP's frame: the EE's 3D, its depth from its GS Z -- Z = a + b q, so q = (Z - a) / b --: target.z a, target.w k / b)
    gl_Position = vec4(p, clamp((float(in_z) - pc.target.z) * pc.target.w, 0.0, 1.0), 1.0);
#elif defined(MRP)
    if ((pc.flags & (1u << 29)) != 0u) {
        // (the MRP's sky, runtime/mrp/sky_native.h: in clip space -- the GS pixel times w, w in Z's bits --, its depth target.z (the
        // GS's Z 0 through the frame's fit: the far plane), at least 1e-7; the GPU clips it)
        float w = uintBitsToFloat(in_z);
        gl_Position = vec4((in_pos + 0.5 * w) * pc.target.xy - w, max(pc.target.z, 1e-7) * w, w);
    } else {
        // (the MRP's frame, docs/mrp-frame.md: the depth from Q -- the VU programs' 1 / w -- reversed, target.w its scale)
        gl_Position = vec4(p, clamp(abs(in_stq.z) * pc.target.w, 0.0, 1.0), 1.0);
    }
#else
    gl_Position = vec4(p, z, 1.0);
#endif
    v_color = in_color * 255.0;
    v_stq = in_stq;
    v_fog = in_fog;
    v_cell = floatBitsToUint(in_fog);
}
