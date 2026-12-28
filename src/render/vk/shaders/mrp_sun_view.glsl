// The MRP's sun shadows and rays (docs/mrp-sun.md): what their passes share, the frame's view and the sun (vk_look.cpp's SunView)
layout(set = 0, binding = 0) uniform sampler2D uDepth;  // the 3D target's depth (kMrpDepth / w, nearest)
layout(std140, set = 0, binding = 3) uniform SunView {
    mat4 uShCasc[3];
    vec4 uRegion;            // the 3D's pixels (width, height), and of the target's: 1 / (width, height)
    vec4 uProj;              // the projection's centre, its scale (pixels a unit of tangent)
    vec4 uEye, uRight, uDown, uAhead;  // (uEye.w the depth's scale, uRight.w the sky's depth at most)
    vec4 uSunTo, uSunKey;    // toward the sun, its weight; its light, how much of it reaches the faces turned away
    vec4 uPart, uTexel;      // the cascades'; w: the shadows' strength; the fog's nearer distance
    vec4 uFog;               // the fog's farther distance, what it leaves at both
};
