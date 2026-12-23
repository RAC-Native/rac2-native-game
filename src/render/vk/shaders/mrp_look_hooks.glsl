// The engine's occlusion bodies (rac-engine's module look, rac/look/glsl.h; docs/mrp-ao.md) on the MRP's 3D target: its view as
// the bodies' hooks (rac-engine docs/graphics.md, G1b-1). After mrp_ao_common.glsl (ray, ray_t, dtex, dgather, the push constants).
bool sky(float d) { return ray_t(d) >= kSky; }
#define RAC_LOOK_OWN_RAYS 1
#define RAC_LOOK_SKY(d) sky(d)
#define RAC_LOOK_NEAR(d) (!sky(d))
#define RAC_LOOK_KEY(d) ray_t(d)
#define RAC_LOOK_DTEX(uv) dtex(uv)
#define RAC_LOOK_DGATHER(uv) dgather(uv)
#define RAC_LOOK_DSIZE floor(vec2(textureSize(uDepth, 0)) * uDMap.zw + 0.5)
#define RAC_LOOK_PYR_LAST (uParam.w)
// (the reach on the screen: the point's distance along the view's axis is its z)
#define RAC_LOOK_REACH_PX(P, dir0, R, dist, tx) (R / dist * uProj.z / g_dpp.x)
#define RAC_LOOK_AO_OUT(ao, dist) FragAo = vec2(ao, dist)
#define uPyr uSrc
