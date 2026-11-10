// MXAO's occlusion (docs/mrp-ao.md; rac1-native's kMxaoBody): the face's normal smoothed by the pyramid's coarser levels, then 4 to 12
// taps on a Vogel disc, each occluding by the cosine of its direction to the smooth normal past a bias, fading out to the reach
#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec2 FragAo;  // the occlusion; the distance (MXAO 1/2's blur: its g)
#include "mrp_ao_common.glsl"
#include "mrp_mxao_head.glsl"
// level 0's distance from a depth, and bilinear at uv (as a texture's tap): at full resolution the four depths one gather, at half
// resolution four texels apart
float l0_dist(float d) { return sky(d) ? kSky : q16(ray_t(d)); }
float l0_dist_at(vec2 uv) {
    vec2 f = uv * uLin.zw - 0.5, i0 = floor(f), fr = f - i0;
    vec4 g;
    if (g_dpp.x == 1.0 && g_dpp.y == 1.0) {
        g = dgather((i0 + 1.0) * g_dtx);
    } else {
        vec2 hi = uLin.zw - 1.0, a = clamp(i0, vec2(0.0), hi), b = clamp(i0 + 1.0, vec2(0.0), hi);
        a = (floor((a + 0.5) * g_dpp - 0.25) + 0.5) * g_dtx;
        b = (floor((b + 0.5) * g_dpp - 0.25) + 0.5) * g_dtx;
        g = vec4(dtex(vec2(a.x, b.y)), dtex(b), dtex(vec2(b.x, a.y)), dtex(a));
    }
    return mix(mix(l0_dist(g.w), l0_dist(g.z), fr.x), mix(l0_dist(g.x), l0_dist(g.y), fr.x), fr.y);
}
void main() {
    depth_init();
    L0 s0 = l0_read(floor(vUv * uLin.zw));
    vec3 fdx = dFdx(s0.P), fdy = dFdy(s0.P);  // (before any return: derivatives in non-uniform control flow are undefined)
    vec4 c0 = q16(face(s0, fdx, fdy));
    float dist = c0.a;
    if (dist > 50000.0 || dot(c0.rgb, c0.rgb) < 0.25) { FragAo = vec2(1.0, dist); return; }
    vec3 Nf = normalize(c0.rgb);
    vec3 dir0 = ray(vUv);
    vec3 P = dir0 * dist;
    dir0 = normalize(dir0);
    float R = uParam.x * mix(1.0, 2.0, clamp(dist / 120.0, 0.0, 1.0));  // (the reach in world units, wider far away)
    vec2 tx = uParam2.zw;  // (one texel of level 0)
    // the reach on the screen, in pixels of level 0 (its distance along the view's axis is the point's z; capped: 12 % of the view)
    float rpx = R / dist * uProj.z / g_dpp.x;
    rpx = min(rpx, 0.12 / tx.y);
    if (rpx < 1.5) { FragAo = vec2(1.0, dist); return; }
    // the smooth normal: the face's averaged with the pyramid's coarser levels around the point, each weighted by how well it continues
    // this surface (its normal within about 60 degrees of the face's, its point near the face's plane and within the reach)
    float s1 = clamp(rpx * 0.25, 4.0, 64.0);
    float lod1 = clamp(floor(log2(s1)) - 1.0, 1.0, max(uParam.w - 1.0, 1.0));
    vec3 Ns = Nf;
    float R2 = R * R;
    for (int i = 0; i < 8; ++i) {
        float lod = i < 4 ? lod1 : lod1 + 1.0;
        float o1 = i < 4 ? s1 * 0.7071 : s1 * 2.0;
        vec2 o = i < 4 ? vec2((i & 1) != 0 ? o1 : -o1, (i & 2) != 0 ? o1 : -o1)
                       : vec2(i == 4 ? o1 : i == 5 ? -o1 : 0.0, i == 6 ? o1 : i == 7 ? -o1 : 0.0);
        vec2 uv = vUv + o * tx;
        vec4 s = textureLod(uSrc, uv, lod - 1.0);  // (uSrc's level 0 is level 1)
        float ls2 = dot(s.rgb, s.rgb);
        if (ls2 < 0.09 || s.a > 50000.0) continue;
        vec3 v = ray(uv) * s.a - P;
        float lv2 = dot(v, v);
        float off_plane = abs(dot(v, Nf)) * inversesqrt(max(lv2, 1e-8));
        float w = smoothstep(0.45, 0.85, dot(s.rgb, Nf) * inversesqrt(ls2)) * (1.0 - smoothstep(0.35, 0.6, off_plane)) * step(lv2, R2);
        Ns += s.rgb * w;
    }
    Ns = normalize(Ns);
    // 4 to 12 taps, by the reach's share of the view's height
    int K = clamp(int(rpx * tx.y * 135.0), 4, 12);
    float rot = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float inv_r2 = 1.0 / (R * R);
    // (a surface seen edge-on: a higher bias, against the depth's steps)
    float bias = mix(uParam.z, 0.65, smoothstep(0.3, 0.05, abs(dot(Ns, dir0))));
    float occ = 0.0, wsum = 0.0, ib = 1.0 / (1.0 - bias);
    for (int i = 0; i < 12; ++i) {
        if (i >= K) break;
        float r = sqrt((float(i) + 0.5) / float(K)) * rpx;
        float a = float(i) * 2.3999632 + rot;
        vec2 uv = vUv + vec2(cos(a), sin(a)) * r * tx;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) continue;
        float lod = clamp(log2(r) - 2.0, 0.0, uParam.w);
        float sd = lod <= 0.5 ? l0_dist_at(uv) : textureLod(uSrc, uv, ceil(lod + 0.5) - 2.0).a;
        wsum += 1.0;
        if (sd > 50000.0) continue;
        vec3 v = ray(uv) * sd - P;
        float l2 = dot(v, v);
        float il = inversesqrt(max(l2, 1e-6));
        occ += clamp((dot(v, Ns) * il - bias) * ib, 0.0, 1.0) * clamp(1.0 - l2 * inv_r2, 0.0, 1.0);
    }
    float vis = clamp(1.0 - uParam.y * occ / max(wsum, 1.0), 0.0, 1.0);
    vis = mix(vis, vis / (vis * 0.6 + 0.4), uParam2.x);  // (the optional bounce)
    FragAo = vec2(vis, dist);
}
