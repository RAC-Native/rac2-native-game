// MXAO's level 0 (rac1-native's kMxaoCommon, the depth through mrp_ao_common.glsl): the depth's view in texels, its texel, and its
// texels per pixel of level 0
vec2 g_dsz, g_dtx, g_dpp;
void depth_init() {
    g_dsz = floor(vec2(textureSize(uDepth, 0)) * uDMap.zw + 0.5);
    g_dtx = 1.0 / g_dsz;
    g_dpp = g_dsz / uLin.zw;
}
// level 0's pixel p: the depth's texel under its centre - its depth, its four neighbours' (two gathers), its uv and its point P
struct L0 { vec2 uv; float d, dr, dl, du, dd; vec3 P; };
L0 l0_read(vec2 p) {
    L0 s;
    vec2 c = floor((p + 0.5) * g_dpp - 0.25);
    vec4 g1 = dgather((c + 1.0) * g_dtx), g0 = dgather(c * g_dtx);
    s.d = g1.w;
    s.dr = g1.z;
    s.du = g1.x;
    s.dl = g0.x;
    s.dd = g0.z;
    s.uv = (c + 0.5) * g_dtx;
    s.P = ray(s.uv) * ray_t(s.d);
    return s;
}
vec4 q16(vec4 v) { return vec4(unpackHalf2x16(packHalf2x16(v.xy)), unpackHalf2x16(packHalf2x16(v.zw))); }
float q16(float x) { return unpackHalf2x16(packHalf2x16(vec2(x, 0.0))).x; }
bool sky(float d) { return ray_t(d) >= kSky; }
// level 0's normal and distance: the face's normal from the depth, per axis the neighbour with the smaller step (no false ridges
// at silhouettes; fdx / fdy the step to the pixel beside when both neighbours are sky), toward the camera
vec4 face(L0 s, vec3 fdx, vec3 fdy) {
    if (sky(s.d)) return vec4(0.0, 0.0, 0.0, kSky);
    vec2 tx = g_dtx, uv = s.uv;
    float t = ray_t(s.d);
    float tr = ray_t(s.dr), tl = ray_t(s.dl), tu = ray_t(s.du), td = ray_t(s.dd);
    bool r = abs(tr - t) < abs(t - tl) && !sky(s.dr), u = abs(tu - t) < abs(t - td) && !sky(s.du);
    float sx = r ? 1.0 : -1.0, sy = u ? 1.0 : -1.0;
    float nx = r ? s.dr : s.dl, ny = u ? s.du : s.dd;
    vec3 dPx = !sky(nx) ? (ray(uv + vec2(sx * tx.x, 0.0)) * ray_t(nx) - s.P) * sx : fdx;
    vec3 dPy = !sky(ny) ? (ray(uv + vec2(0.0, sy * tx.y)) * ray_t(ny) - s.P) * sy : fdy;
    vec3 N = cross(dPx, dPy);
    if (dot(N, N) < 1e-12) return vec4(0.0, 0.0, 0.0, kSky);
    N = normalize(N);
    if (dot(N, ray(uv)) > 0.0) N = -N;  // (toward the camera)
    return vec4(N, t);
}
