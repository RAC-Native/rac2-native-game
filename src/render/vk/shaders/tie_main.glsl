// (tie.vert, tie_check.vert) The MRP's ties (runtime/mrp/tie_mrp.h): a tie instance's vertex worked out here, as its VU1 program works it out and the
// GS reads it -- the same outputs as gs.vert's for the vertex the packet would hold.
//
// The VU's arithmetic exactly: IEEE single rounding, no fused multiply-add (precise), operands with no denormals or
// infinities (the CPU stores them so), results clamped (denormals to signed zero, infinities to the signed largest
// float), 1 / w correctly rounded. Fast math off: SignedZeroInfNanPreserve (MoltenVK's MVK_CONFIG_FAST_MATH_ENABLED=2).
// x: the instance (its record's first quadword); y: the vertex | the colour's vertex << 16; z (CHECK): the vertex's place in the
// check buffer
#ifdef CHECK
layout(location = 0) in uvec3 in_ref;
#else
layout(location = 0) in uvec2 in_ref;
#endif

// the templates' vertices: three quadwords each (the position, its w 1 when it morphs; the delta; s t q), the operands' bits
layout(std430, set = 2, binding = 0) readonly buffer Templates { uvec4 tv[]; };
// the instances: the rows (0..2 as operands, 3 clamped), then (the morph factor, the fog, the template's first quadword,
// the colours' first word), then the colours (RGBA8) four to a quadword
layout(std430, set = 2, binding = 1) readonly buffer Instances { uvec4 inst[]; };
#ifdef CHECK
layout(std430, set = 2, binding = 2) writeonly buffer Check { uvec4 chk[]; };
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

// 1 / w, correctly rounded (w an operand, not 0): the estimate and its neighbours, the one whose residual is the least
float recip(float w) {
    precise float r = 1.0 / w;
    precise float best = r;
    precise float e0 = abs(fma(-w, r, 1.0));
    uint rb = floatBitsToUint(r);
    for (int k = -1; k <= 1; k += 2) {
        precise float c = uintBitsToFloat(uint(int(rb) + k));
        precise float e = abs(fma(-w, c, 1.0));
        if (e < e0) {
            e0 = e;
            best = c;
        }
    }
    return best;
}

// FTOI4 (x 16, truncated, saturated)
uint ftoi4(uint u) {
    precise float f = uintBitsToFloat(u) * 16.0;
    uint r = floatBitsToUint(f);
    if ((r & 0x7f800000u) >= 0x4f000000u) return (r & 0x80000000u) != 0u ? 0x80000000u : 0x7fffffffu;
    return uint(int(f));
}

// a / b, correctly rounded (b an operand, not 0): the estimate (a times 1 / b, within an ulp) and its neighbours, the one whose
// residual is the least
float quot(float a, float b) {
    precise float r = a * recip(b);
    precise float best = r;
    precise float e0 = abs(fma(-b, r, a));
    uint rb = floatBitsToUint(r);
    for (int k = -1; k <= 1; k += 2) {
        precise float c = uintBitsToFloat(uint(int(rb) + k));
        precise float e = abs(fma(-b, c, a));
        if (e < e0) {
            e0 = e;
            best = c;
        }
    }
    return best;
}
// an operand (no denormals, no infinities)
uvec4 cop4(uvec4 v) { return clampv(v); }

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
    if ((h.z & 0x80000000u) != 0u) {
        // a moby chunk's occurrence (src/game/vu1_moby.cpp, mrp::moby_vertex): ITOF0, the rows (x y z or z y x), Q = num / w,
        // x y z times Q plus the offset, s t q (ITOF12) times Q -- twice when flagged; vid: the occurrence | ADC << 15
        uint oc = vid & 0x7fffu;
        uvec4 pi = inst[ib + 7u + 2u * oc], si = inst[ib + 8u + 2u * oc];
        vec4 pos = f4(cop4(u4(vec4(ivec4(pi)))));
        vec4 stq = f4(cop4(clampv(u4(fmulv(vec4(ivec4(si)), vec4(uintBitsToFloat(0x39800000u)))))));
        vec4 clip;
        if ((pi.w & 1u) != 0u) {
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
        xyz = clampv(u4(faddv(f4(clampv(u4(fmulv(clip, vec4(q))))), f4(inst[ib + 5u]))));
        st = clampv(u4(fmulv(stq, vec4(q))));
        if ((pi.w & 2u) != 0u) st = clampv(u4(fmulv(f4(st), vec4(q))));
        fog = (((vid & 0x8000u) != 0u ? inst[ib + 6u].x : h.y) >> 4) & 0xffu;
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
        xyz = clampv(u4(fmulv(clip, vec4(q))));
        st = clampv(u4(fmulv(f4(tv[tb + 2u]), vec4(q))));
        fog = (h.y >> 4) & 0xffu;
    }
    uint fx = ftoi4(xyz.x), fy = ftoi4(xyz.y), fz = ftoi4(xyz.z);
    // as the GS reads XYZF2: X / Y 16 bits less XYOFFSET, Z bits 4.., the fog's byte
    vec2 p = vec2((float(fx & 0xffffu) - float(pc.xyoff & 0xffffu)) / 16.0, (float(fy & 0xffffu) - float(pc.xyoff >> 16)) / 16.0);
    uint z = (fz >> 4) & 0xffffffu;
    uint col = inst[(h.w + cid) >> 2][(h.w + cid) & 3u];

#ifdef MRP
    // (the MRP's frame, docs/mrp-frame.md: the depth from 1 / w, reversed -- nearer is larger, as the GS's Z -- in a float
    // buffer of its own; target.w its scale)
    // (from the vertex's own w: a moby's Q is its record's num / w, and the num a batch's push carries need not be the
    // vertex's -- Ratchet under the glass floor, crates through walls)
    gl_Position = vec4((p + 0.5) * pc.target.xy - 1.0, clamp(pc.target.w / max(abs(ww), 1e-30), 0.0, 1.0), 1.0);
#else
    gl_Position = vec4((p + 0.5) * pc.target.xy - 1.0, min(float(z), pc.target.z) * (1.0 / 4294967296.0), 1.0);
#endif
    v_color = unpackUnorm4x8(col) * 255.0;
    v_stq = uintBitsToFloat(st.xyz);
    v_fog = float(fog);
#ifdef CHECK
    if (in_ref.z != 0u) {
        chk[(in_ref.z - 1u) * 2u] = uvec4(floatBitsToUint(p.x), floatBitsToUint(p.y), z, fog);
        chk[(in_ref.z - 1u) * 2u + 1u] = uvec4(st.xyz, col);
    }
#endif
}
