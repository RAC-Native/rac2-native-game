// The MRP's ambient occlusion (docs/mrp-ao.md): what its passes share. MXAO, as rac1-native's (its src/game/render/mrp_lighting.cpp,
// written for that game from the published idea), on the MRP's 3D target: its depth is kMrpDepth / w (gs_core.cpp), the view's
// points from the screen and the projection's tangents (the camera's +0xb0 / +0xb4 as the frame is drawn, widened).
layout(set = 0, binding = 0) uniform sampler2D uDepth;  // the 3D target's depth (D32F: kMrpDepth / w, 0 the cleared far)
layout(set = 0, binding = 1) uniform sampler2D uSrc;    // the pyramid (the occlusion's pass), the occlusion (the blur's)
layout(set = 0, binding = 2) uniform usampler2D uMarks;  // the depth's stencil: bit 0 a moby's pixel (caps().ao_marks; else a texel, 0)
layout(push_constant) uniform Push {
    vec4 uDMap;    // the pass's region in uDepth: uv * zw + xy
    vec4 uProj;    // the projection's centre (x, y) and its scale (x, y: pixels of uDepth a unit of tangent), w along the view's axis
    vec4 uParam;   // radius (units), strength, bias (the cosine a tap must pass), the pyramid's last level
    vec4 uParam2;  // the bounce (0 to 1), the blur's depth weight, level 0's texel (1 / width, 1 / height)
    vec4 uLin;     // the depth's scale (kMrpDepth), (the blur) 1 at the occlusion's size, level 0's size (width, height)
    vec4 uBlur;    // (the blur) its step in uSrc's uv (x, y), the mobys' share (1: all, the marks unread), 1 the upsample
};
const float kSky = 60000.0;
// a point of the view is ray(uv) * t: the ray through uv (affine on the screen, its z 1), t its distance along the view's axis
vec3 ray(vec2 uv) {
    vec2 px = (uDMap.xy + uv * uDMap.zw) * vec2(textureSize(uDepth, 0));
    return vec3((px - uProj.xy) / uProj.zw, 1.0);
}
float ray_t(float d) { return d > 1e-9 ? min(uLin.x / d, kSky) : kSky; }
float dtex(vec2 uv) { return texture(uDepth, uv * uDMap.zw + uDMap.xy).r; }
vec4 dgather(vec2 uv) { return textureGather(uDepth, uv * uDMap.zw + uDMap.xy); }
