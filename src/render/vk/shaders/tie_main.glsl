// (tie.vert, tie_check.vert) The MRP's ties (runtime/mrp/tie_mrp.h): a tie instance's vertex worked out here, as its VU1 program works it out and the
// GS reads it -- the same outputs as gs.vert's for the vertex the packet would hold.
//
// The VU's arithmetic exactly: IEEE single rounding, no fused multiply-add (precise), operands with no denormals or
// infinities (the CPU stores them so), results clamped (denormals to signed zero, infinities to the signed largest
// float), 1 / w correctly rounded. Fast math off: SignedZeroInfNanPreserve. (Metal's: src/render/metal/shaders/tie.metal.)
// x: the instance (its record's first quadword); y: the vertex | the colour's vertex << 16; z (CHECK): the vertex's place in the
// check buffer
#ifdef CHECK
layout(location = 0) in uvec3 in_ref;
#elif defined(INST)
// (mrp_tie_inst.vert, an instanced draw: x from the instance's binding -- one word an instance --, y from the template group's)
layout(location = 0) in uint in_inst;
layout(location = 1) in uint in_vref;
#define in_ref uvec2(in_inst, in_vref)
#else
layout(location = 0) in uvec2 in_ref;
#endif

// the templates' vertices: three quadwords each (the position, its w 1 when it morphs; the delta; s t q), the operands' bits
layout(std430, set = 2, binding = 1) readonly buffer Templates { uvec4 tv[]; };
// the instances: the rows (0..2 as operands, 3 clamped), then (the morph factor, the fog, the template's first quadword,
// the colours' first word), then the colours (RGBA8) four to a quadword
layout(std430, set = 2, binding = 2) readonly buffer Instances { uvec4 inst[]; };
#ifdef CHECK
layout(std430, set = 2, binding = 3) writeonly buffer Check { uvec4 chk[]; };
#endif

layout(push_constant) uniform Push {
    vec4 target;  // xy: 2 / the target's size in GS pixels; z: Z's largest value
    ivec4 tsize, region, toff;
    uint flags, fogcol, blend, texa;
    uint t8, tfilter, mip;
    uint xyoff;  // XYOFFSET: x | y << 16 (1/16 pixels)
} pc;

layout(location = 0) noperspective out vec4 v_color;
layout(location = 1) noperspective out vec3 v_stq;
layout(location = 2) noperspective out float v_fog;
layout(location = 3) flat out uint v_cell;  // (gs_main.glsl's: none here)
#ifdef MRP
#ifdef RAC_MOBILE_GS
// Mali has no shaderClipDistance. Retain the standard Vulkan frustum.
float mobileClip[6];
#define RAC_CLIP mobileClip
#else
out float gl_ClipDistance[6];
#define RAC_CLIP gl_ClipDistance
#endif  // (a native moby's clipping chunk: 0x00a's planes)
#endif

// a result clamped
uvec4 clampv(uvec4 v) {
    uvec4 e = v & 0x7f800000u;
    uvec4 s = v & 0x80000000u;
    return mix(mix(v, s, equal(e, uvec4(0u))), s | 0x7f7fffffu, equal(e, uvec4(0x7f800000u)));
}
uint clamp1(uint v) {
    uint e = v & 0x7f800000u;
    uint s = v & 0x80000000u;
    return e == 0u ? s : e == 0x7f800000u ? (s | 0x7f7fffffu) : v;
}
precise vec4 fmulv(vec4 a, vec4 b) { precise vec4 r = a * b; return r; }
precise vec4 faddv(vec4 a, vec4 b) { precise vec4 r = a + b; return r; }
vec4 f4(uvec4 u) { return uintBitsToFloat(u); }
uvec4 u4(vec4 f) { return floatBitsToUint(f); }

// Quotients and products exactly rounded, from integers (the same in mrp_tfrag.comp and tie_main.glsl). Not from the FMA's residual: GLSL's fma need
// not be fused, and on RADV (Mesa 26.2, the Radeon 890M) the tfrags' Q came out a unit off the reference's; the mantissas' exact
// product is the same on every device. The operands normal or zero.

// the magnitudes' mantissa product against n's: q d <= n (q within a few units of n / d; `half_up`: q half a unit up)
bool prod_le(uint q, uint d, uint n, bool half_up) {
    uint hi, lo, mq = ((q & 0x7fffffu) | 0x800000u) << 1 | (half_up ? 1u : 0u);
    umulExtended(mq, (d & 0x7fffffu) | 0x800000u, hi, lo);
    int k = int((n >> 23) & 0xffu) - int((q >> 23) & 0xffu) - int((d >> 23) & 0xffu) + 151;  // (n's mantissa x 2^k: 23 .. 26)
    uint mn = (n & 0x7fffffu) | 0x800000u;
    uint nhi = mn >> (32 - k), nlo = mn << k;
    return hi < nhi || (hi == nhi && lo <= nlo);
}
// |a| / |b| toward zero, from the device's quotient; `near`: to nearest (a result out of the normal range: the device's)
uint quot_bits(float a, float b, bool near) {
    uint ua = floatBitsToUint(a) & 0x7fffffffu, ub = floatBitsToUint(b) & 0x7fffffffu;
    precise float r = uintBitsToFloat(ua) / uintBitsToFloat(ub);
    uint q = floatBitsToUint(r);
    if (ua == 0u || q < 0x01000000u || q >= 0x7f000000u) return q;
    for (int i = 0; i < 4 && !prod_le(q, ub, ua, false); ++i) --q;
    for (int i = 0; i < 4 && prod_le(q + 1u, ub, ua, false); ++i) ++q;
    if (near && prod_le(q, ub, ua, true)) ++q;
    return q;
}
// a / b to nearest (b not 0)
float quot(float a, float b) {
    return uintBitsToFloat(quot_bits(a, b, true) | ((floatBitsToUint(a) ^ floatBitsToUint(b)) & 0x80000000u));
}
float recip(float w) { return quot(1.0, w); }
// the product toward zero (an overflow the largest float, a denormal zero)
float prod_z(float a, float b) {
    uint ua = floatBitsToUint(a), ub = floatBitsToUint(b), sg = (ua ^ ub) & 0x80000000u;
    int ea = int((ua >> 23) & 0xffu), eb = int((ub >> 23) & 0xffu), e = ea + eb - 127;
    if (ea == 0 || eb == 0) return uintBitsToFloat(sg);
    uint hi, lo;
    umulExtended((ua & 0x7fffffu) | 0x800000u, (ub & 0x7fffffu) | 0x800000u, hi, lo);
    bool two = (hi & 0x8000u) != 0u;  // (the mantissas' product in [2, 4))
    uint m = two ? (hi << 8) | (lo >> 24) : (hi << 9) | (lo >> 23);
    if (two) ++e;
    if (e >= 255) return uintBitsToFloat(sg | 0x7f7fffffu);
    if (e <= 0) return uintBitsToFloat(sg);
    return uintBitsToFloat(sg | uint(e) << 23 | (m & 0x7fffffu));
}

// FTOI4 (x 16, truncated, saturated)
uint ftoi4(uint u) {
    precise float f = uintBitsToFloat(u) * 16.0;
    uint r = floatBitsToUint(f);
    if ((r & 0x7f800000u) >= 0x4f000000u) return (r & 0x80000000u) != 0u ? 0x80000000u : 0x7fffffffu;
    return uint(int(f));
}

// an operand (no denormals, no infinities)
uvec4 cop4(uvec4 v) { return clampv(v); }

// ---- the MRP's native mobys (runtime/mrp/moby_native.h): the skinning as the CPU reference does it on the game's thread, whose
// rounding is the EE's -- toward zero, denormals flushed (operands and results) -- from IEEE operations rounded to nearest and their
// exact errors (a product's from integers, prod_z; the two-sum for a sum)
float daz(float x) {
    uint u = floatBitsToUint(x);
    return (u & 0x7f800000u) == 0u ? uintBitsToFloat(u & 0x80000000u) : x;
}
float big(float r) { return uintBitsToFloat((floatBitsToUint(r) & 0x80000000u) | 0x7f7fffffu); }
// r rounded to nearest, e the exact result less r: r toward zero
float toward0(float r, float e) {
    if (r != 0.0 && e != 0.0 && ((e < 0.0) != (r < 0.0))) r = uintBitsToFloat(floatBitsToUint(r) - 1u);
    return daz(r);
}
float mulz(float a, float b) { return prod_z(a, b); }
float addz(float a, float b) {
    precise float s = a + b;
    if (isinf(s)) return big(s);
    precise float bb = s - a;
    precise float e = (a - (s - bb)) + (b - bb);
    return toward0(s, e);
}
// a / b (b not 0), sqrt(x) (x > 0), toward zero: the largest magnitude whose product does not pass the operand
float divz(float a, float b) {
    float c = daz(uintBitsToFloat(min(quot_bits(a, b, false), 0x7f7fffffu)));
    return ((a < 0.0) != (b < 0.0)) ? -c : c;
}
float sqrtz(float x) {
    precise float r = sqrt(x);
    uint c = floatBitsToUint(r), ux = floatBitsToUint(x);
    for (int k = 0; k < 3 && !prod_le(c, c, ux, false); ++k) --c;
    for (int k = 0; k < 3 && prod_le(c + 1u, c + 1u, ux, false); ++k) ++c;
    return daz(uintBitsToFloat(c));
}
// the moby's pose at sb (moby_native.h, vk_gs.cpp tie_record): 8 light rows, (flat colour, joints, the normal table's place), the
// joints' rows
vec4 nat_row(uint q) { return vec4(daz(uintBitsToFloat(inst[q].x)), daz(uintBitsToFloat(inst[q].y)), daz(uintBitsToFloat(inst[q].z)), daz(uintBitsToFloat(inst[q].w))); }
vec4 joint_row(uint sb, uint nj, uint j, int r) { return j < nj ? nat_row(sb + 9u + 4u * j + uint(r)) : vec4(0.0); }
// one slot (its geometry g0 g1) skinned and lit: its position's integers and its colour (RGBA8)
void nat_slot(uint sb, uvec4 g0, uvec4 g1, out ivec3 q, out uint col) {
    uvec4 sh = inst[sb + 8u];
    uint nj = sh.y;
    uint n = (g0.w >> 16) & 15u;
    uvec3 jt = uvec3(g1.x & 0xffu, (g1.x >> 8) & 0xffu, (g1.x >> 16) & 0xffu);
    vec4 m[4];
    if (n == 1u) {
        for (int r = 0; r < 4; ++r) m[r] = joint_row(sb, nj, jt.x, r);
    } else {
        // (the VU0 blend: M[j0] w0 + M[j1] w1 (+ M[j2] w2), w = the byte / 4096 x 16)
        vec3 w = vec3(float(g1.y & 0xffu), float((g1.y >> 8) & 0xffu), float((g1.y >> 16) & 0xffu)) * (1.0 / 256.0);
        for (int r = 0; r < 4; ++r) {
            vec4 a0 = joint_row(sb, nj, jt.x, r), a1 = joint_row(sb, nj, jt.y, r), a2 = joint_row(sb, nj, jt.z, r);
            for (int l = 0; l < 4; ++l) {
                float a = addz(mulz(a0[l], w.x), mulz(a1[l], w.y));
                if (n == 3u) a = addz(a, mulz(a2[l], w.z));
                m[r][l] = a;
            }
        }
    }
    // the position: rows 0..2 by x, y, z, plus row 3; truncated to an integer (x86's: out of range 0x80000000), then 16 bits
    vec3 bp = vec3(float(int(g0.x)), float(int(g0.y)), float(int(g0.z)));
    for (int l = 0; l < 3; ++l) {
        float a = mulz(m[0][l], bp.x);
        a = addz(a, mulz(m[1][l], bp.y));
        a = addz(a, mulz(m[2][l], bp.z));
        a = addz(a, m[3][l]);
        int i = abs(a) < 2147483648.0 ? int(a) : int(0x80000000u);
        q[l] = (i << 16) >> 16;
    }
    if (((g0.w >> 20) & 1u) != 0u) {  // (the part's tail: the record's flat colour)
        col = sh.x;
        return;
    }
    // the lighting (moby_mrp.cpp skin_packet): the normal from the table through rows 0..2, per light d = L . n', max(d, d -|row 6|),
    // rows 3..5 by them over |n'|, plus row 7; the float's low halfword times 0x80, saturated, >> 7
    uint nb = sh.z;
    uint i0 = g0.w & 0xffu, i1 = (g0.w >> 8) & 0xffu;
    vec4 qa = uintBitsToFloat(inst[nb + (i0 >> 1u)]), qe = uintBitsToFloat(inst[nb + (i1 >> 1u)]);
    vec2 ta = (i0 & 1u) != 0u ? qa.zw : qa.xy, te = (i1 & 1u) != 0u ? qe.zw : qe.xy;
    ta = vec2(daz(ta.x), daz(ta.y));
    te = vec2(daz(te.x), daz(te.y));
    float nx = mulz(ta.x, te.x), ny = mulz(ta.y, te.x), nw = te.y;
    vec3 nn;
    for (int l = 0; l < 3; ++l) nn[l] = addz(addz(mulz(m[0][l], nx), mulz(m[1][l], ny)), mulz(m[2][l], nw));
    float len2 = addz(addz(mulz(nn.x, nn.x), mulz(nn.y, nn.y)), mulz(nn.z, nn.z));
    float qn = len2 > 0.0 ? divz(1.0, sqrtz(len2)) : 3.4028235e38;
    vec4 L[8];
    for (int r = 0; r < 8; ++r) L[r] = nat_row(sb + uint(r));
    vec4 d;
    for (int l = 0; l < 4; ++l) {
        float a = addz(addz(mulz(L[0][l], nn.x), mulz(L[1][l], nn.y)), mulz(L[2][l], nn.z));
        float b = mulz(a, -abs(L[6][l]));
        d[l] = a < b ? b : a;
    }
    col = 0u;
    for (int l = 0; l < 4; ++l) {
        float a = addz(addz(mulz(L[3][l], d.x), mulz(L[4][l], d.y)), mulz(L[5][l], d.z));
        float c = addz(a == 0.0 ? 0.0 : mulz(a, qn), L[7][l]);
        int h = int(floatBitsToUint(c) << 16) >> 16;
        int pr = clamp(h * 0x80, -32768, 32767);
        col |= uint((pr >> 7) & 0xff) << (8 * l);
    }
}

void main() {
    uint ib = in_ref.x;
    uvec4 h = inst[ib + 4u];
    uint vid = in_ref.y & 0xffffu, cid = in_ref.y >> 16;
    vec4 r0 = f4(inst[ib]), r1 = f4(inst[ib + 1u]), r2 = f4(inst[ib + 2u]);
    vec4 acc = f4(inst[ib + 3u]);
    uvec4 xyz, st;
    uint fog;
    float qq;  // (MRP: the depth's 1 / w, or its moby's num / w)
    float ww = 1.0;  // (MRP: the vertex's w, its depth's)
    bool nat = false, nclip = false;  // (a native moby's vertex; a clipping chunk's, 0x00a's)
    uint ncol = 0u;
    vec4 nclipv = vec4(0.0), nclipk = vec4(0.0);
    vec4 wclip = vec4(0.0);  // (MRP: a tie's or shrub's clip vector, the world drawn natively)
    bool world = false;
    if ((h.z & 0x80000000u) != 0u) {
        // a moby chunk's occurrence (src/game/vu1_moby.cpp, mrp::moby_vertex): ITOF0, the rows (x y z or z y x, or row 3 last), Q = num / w,
        // x y z times Q plus the offset, s t q (ITOF12) times Q -- twice when flagged; vid: the occurrence | ADC << 15
        uint oc = vid & 0x7fffu;
        uvec4 pi = inst[ib + 7u + 2u * oc], si = inst[ib + 8u + 2u * oc];
        if ((h.z & 0x40000000u) != 0u) {  // (natively: the slot skinned here, runtime/mrp/moby_native.h)
            // (an occurrence its part did not send: VU1's memory's position and colour, the record's -- kFromMemory)
            uvec4 h2 = inst[ib + 6u];
            ivec3 sq;
            uint sc;
            uvec4 g0 = inst[h2.z + 1u + 2u * oc];
            if ((g0.w & 0x1000000u) == 0u) {
                nat_slot(h2.y, g0, inst[h2.z + 2u + 2u * oc], sq, sc);
                pi.xyz = uvec3(sq);
            }
            uvec4 c0 = inst[h2.z + 1u + 2u * cid];
            if ((c0.w & 0x1000000u) == 0u) {
                if (cid != oc || (g0.w & 0x1000000u) != 0u) nat_slot(h2.y, c0, inst[h2.z + 2u + 2u * cid], sq, sc);  // (flat: another's colour)
                ncol = sc;
            } else {
                ncol = inst[(h.w + cid) >> 2][(h.w + cid) & 3u];
            }
            nat = true;
        }
        // (a clipping chunk's: its clip scale at h2.z -- the geometry's first quadword natively, else a quadword of its own; bit 0 of w
        // homogeneous and clipped, bit 1 its fog per vertex)
        uvec4 hc = inst[ib + 6u];
        nclip = (hc.w & 1u) != 0u;
        if (nclip) nclipk = uintBitsToFloat(inst[hc.z]);
        vec4 pos = f4(cop4(u4(vec4(ivec4(pi)))));
        vec4 stq = f4(cop4(clampv(u4(fmulv(vec4(ivec4(si)), vec4(uintBitsToFloat(0x39800000u)))))));
        vec4 clip;
        if ((pi.w & 4u) != 0u) {  // (the clipping program's, past a chunk's first two vertices: x y z, row 3 last)
            vec4 a2 = f4(clampv(u4(fmulv(r0, vec4(pos.x)))));
            a2 = f4(clampv(u4(faddv(a2, fmulv(r1, vec4(pos.y))))));
            a2 = f4(clampv(u4(faddv(a2, fmulv(r2, vec4(pos.z))))));
            clip = f4(clampv(u4(faddv(a2, acc))));
        } else if ((pi.w & 1u) != 0u) {
            acc = f4(clampv(u4(faddv(acc, fmulv(r0, vec4(pos.x))))));
            acc = f4(clampv(u4(faddv(acc, fmulv(r1, vec4(pos.y))))));
            clip = f4(clampv(u4(faddv(acc, fmulv(r2, vec4(pos.z))))));
        } else {
            acc = f4(clampv(u4(faddv(acc, fmulv(r2, vec4(pos.z))))));
            acc = f4(clampv(u4(faddv(acc, fmulv(r1, vec4(pos.y))))));
            clip = f4(clampv(u4(faddv(acc, fmulv(r0, vec4(pos.x))))));
        }
        uint wu = floatBitsToUint(clip.w);
        float q;
        if ((wu & 0x7f800000u) == 0u) q = uintBitsToFloat(((wu ^ h.x) & 0x80000000u) != 0u ? 0xff7fffffu : 0x7f7fffffu);
        else q = uintBitsToFloat(clamp1(floatBitsToUint(quot(uintBitsToFloat(clamp1(h.x)), clip.w))));
        qq = q;
        ww = clip.w;
        nclipv = clip;
        xyz = clampv(u4(faddv(f4(clampv(u4(fmulv(clip, vec4(q))))), f4(inst[ib + 5u]))));
        st = clampv(u4(fmulv(stq, vec4(q))));
        if ((pi.w & 2u) != 0u) st = clampv(u4(fmulv(f4(st), vec4(q))));
        fog = (((vid & 0x8000u) != 0u ? inst[ib + 6u].x : h.y) >> 4) & 0xffu;
        if ((hc.w & 2u) != 0u) {
            // (a clipping chunk drawn from its record's vertices: 0x00a's fog per vertex -- its w plus the offset's, MAX the least
            // (B+647.x, after the clip scale), MINI 255 -- for 0x00e's the chunk's)
            float fw = uintBitsToFloat(clamp1(floatBitsToUint(faddv(vec4(ww), f4(inst[ib + 5u])).w)));
            fw = min(max(fw, uintBitsToFloat(inst[hc.z + 1u].x)), 255.0);
            fog = (ftoi4(floatBitsToUint(fw)) >> 4) & 0xffu;
        }
    } else {
        uint tb = h.z + vid * 3u;
        uvec4 pq = tv[tb];
        vec4 pos = f4(pq);
        if (pq.w != 0u) {  // morphing: position * factor + delta
            vec4 f = vec4(uintBitsToFloat(h.x));
            pos = f4(clampv(u4(faddv(f4(clampv(u4(fmulv(pos, f)))), f4(tv[tb + 1u])))));
        }
        // the rows: row 3, then + row n * position's n
        acc = f4(clampv(u4(faddv(acc, fmulv(r0, vec4(pos.x))))));
        acc = f4(clampv(u4(faddv(acc, fmulv(r1, vec4(pos.y))))));
        vec4 clip = f4(clampv(u4(faddv(acc, fmulv(r2, vec4(pos.z))))));
        // DIV Q, 1, w
        uint wu = floatBitsToUint(clip.w);
        float q;
        if ((wu & 0x7fffffffu) == 0u) q = uintBitsToFloat((wu & 0x80000000u) != 0u ? 0xff7fffffu : 0x7f7fffffu);
        else q = uintBitsToFloat(clamp1(floatBitsToUint(recip(clip.w))));
        qq = q;
        ww = clip.w;
        wclip = clip;
        world = true;
        st = clampv(u4(fmulv(f4(tv[tb + 2u]), vec4(q))));
        fog = (h.y >> 4) & 0xffu;
#ifdef MRP
        if ((pc.flags & ((1u << 28) | (1u << 29))) == ((1u << 28) | (1u << 29))) {
            // (RAC2_MRP_TIE_VS_FAST: the world drawn natively, its position the clip vector below -- the GS's position, its depth and
            // the moby's paths not worked out, the outputs the same)
            vec2 xo = vec2(float(pc.xyoff & 0xffffu), float(pc.xyoff >> 16)) / 16.0;
            gl_Position = vec4((wclip.xy + (0.5 - xo) * wclip.w) * pc.target.xy - wclip.w, pc.target.w, wclip.w);
            for (int l = 0; l < 6; ++l) RAC_CLIP[l] = 1.0;
            v_color = unpackUnorm4x8(inst[(h.w + cid) >> 2][(h.w + cid) & 3u]) * 255.0;
            v_stq = uintBitsToFloat(st.xyz);
            v_fog = float(fog);
            v_cell = 0u;
            return;
        }
#endif
        xyz = clampv(u4(fmulv(clip, vec4(q))));
    }
    uint fx = ftoi4(xyz.x), fy = ftoi4(xyz.y), fz = ftoi4(xyz.z);
    // as the GS reads XYZF2: X / Y 16 bits less XYOFFSET, Z bits 4.., the fog's byte
    vec2 p = vec2((float(fx & 0xffffu) - float(pc.xyoff & 0xffffu)) / 16.0, (float(fy & 0xffffu) - float(pc.xyoff >> 16)) / 16.0);
    uint z = (fz >> 4) & 0xffffffu;
    uint col = nat ? ncol : inst[(h.w + cid) >> 2][(h.w + cid) & 3u];

#ifdef MRP
    // (the MRP's frame, docs/mrp-frame.md: the depth from 1 / w, reversed -- nearer is larger, as the GS's Z -- in a float
    // buffer of its own; target.w its scale)
    // (from the vertex's own w: a moby's Q is its record's num / w, and the num a batch's push carries need not be the
    // vertex's -- Ratchet under the glass floor, crates through walls)
    gl_Position = vec4((p + 0.5) * pc.target.xy - 1.0, clamp(pc.target.w / max(abs(ww), 1e-30), 0.0, 1.0), 1.0);
    if (nclip) {
        // (a native clipping chunk's: homogeneous, w' = w / num = 1 / Q, so that the GPU clips what the clipping program clips; the
        // depth target.w / |w| as z' / w' with z' constant; in front the GS's snapped x y, behind (w' <= 0) the linear ones)
        float num = uintBitsToFloat(h.x);
        float wq = ww / num;
        vec4 off = f4(inst[ib + 5u]);
        vec2 xo = vec2(float(pc.xyoff & 0xffffu), float(pc.xyoff >> 16)) / 16.0;
        // (in front: FTOI4's 32 bits, not the GS's 16 -- a vertex far past the screen's side, which 0x00a clips, wraps there)
        vec2 pw = vec2(float(int(fx)), float(int(fy))) / 16.0 - xo;
        vec2 ph = wq > 0.0 ? (pw + 0.5) * wq : nclipv.xy + (off.xy - xo + 0.5) * wq;
        gl_Position = vec4(ph * pc.target.xy - wq, pc.target.w / max(abs(num), 1e-30), wq);
        // 0x00a's clipping: CLIP of the clip vector times the scale, |x k.x|, |y k.y|, |z k.z| against |w k.w| -- for a vertex in
        // front w's sign is num's, so the planes are linear: sign(num k.w) w k.w -+ x k.x
        precise vec4 cv = nclipv * nclipk;
        float aw = (num * nclipk.w < 0.0 ? -1.0 : 1.0) * cv.w;
        for (int l = 0; l < 3; ++l) {
            RAC_CLIP[2 * l] = aw - cv[l];
            RAC_CLIP[2 * l + 1] = aw + cv[l];
        }
    } else {
        for (int l = 0; l < 6; ++l) RAC_CLIP[l] = 1.0;
    }
    if ((pc.flags & (1u << 31)) != 0u) {
        // (a moby's: the depth from its GS Z through the fit, (Z - a) * k / b -- target.z a, target.w k / b --, as the VU1 mobys'
        // in gs_vert.glsl; a clipping chunk's times its w', so that it is the same after the division)
        float dz = clamp((float(z) - pc.target.z) * pc.target.w, 0.0, 1.0);
        gl_Position.z = dz * gl_Position.w;
        if (nclip) {
            // (a vertex behind the camera, or nearer than the depth's near plane: its GS Z is no depth, and clamped it bends the
            // triangle's -- a window's pane with a corner behind the camera fell to the far end, behind the sky. The same
            // depth as a homogeneous one, linear over the triangle: (Z - a) w' with Z = clip.z / w' + the offset's)
            float lz = (nclipv.z + (uintBitsToFloat(inst[ib + 5u].z) - pc.target.z) * gl_Position.w) * pc.target.w;
            if (!(gl_Position.w > 0.0) || lz > gl_Position.w) gl_Position.z = lz;
        }
    }
    if (world && (pc.flags & (1u << 28)) != 0u) {
        // (the world drawn natively, docs/mrp-world.md: the clip vector as it is, homogeneous -- the GPU clips it at the MRP's near
        // plane, w = target.w, and at the view's sides, the widened view's -- in place of the divided, FTOI4'd and 16-bit-wrapped
        // GS position: a vertex behind the camera or far past the screen's side is not one any more. The depth target.w / w.)
        vec2 xo = vec2(float(pc.xyoff & 0xffffu), float(pc.xyoff >> 16)) / 16.0;
        gl_Position = vec4((wclip.xy + (0.5 - xo) * wclip.w) * pc.target.xy - wclip.w, pc.target.w, wclip.w);
    }
#else
    gl_Position = vec4((p + 0.5) * pc.target.xy - 1.0, min(float(z), pc.target.z) * (1.0 / 4294967296.0), 1.0);
#endif
    v_color = unpackUnorm4x8(col) * 255.0;
    v_stq = uintBitsToFloat(st.xyz);
    v_fog = float(fog);
    v_cell = 0u;
#ifdef CHECK
    if (in_ref.z != 0u) {
        chk[(in_ref.z - 1u) * 2u] = uvec4(floatBitsToUint(p.x), floatBitsToUint(p.y), z, fog);
        chk[(in_ref.z - 1u) * 2u + 1u] = uvec4(st.xyz, col);
    }
#endif
}
