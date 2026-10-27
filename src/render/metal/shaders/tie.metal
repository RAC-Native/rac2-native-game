// The MRP's ties (runtime/mrp/tie_mrp.h; the Vulkan device's is src/render/vk/shaders/tie_main.glsl): a tie instance's
// vertex worked out here, as its VU1 program works it out and the GS reads it -- the same outputs as gs.metal's gs_vert for
// the vertex the packet would hold. With CHECK (RAC2_MRP_TIE_VERIFY=1) each vertex's outputs are also written to the check
// buffer.
//
// The VU's arithmetic exactly: IEEE single rounding, no fused multiply-add, operands with no denormals or infinities (the
// CPU stores them so), results clamped (denormals to signed zero, infinities to the signed largest float), 1 / w correctly
// rounded. Compiled without fast math; the products and sums that must round on their own go through fmul / fadd, which
// the compiler can neither fuse nor reorder (optnone).
#include <metal_stdlib>
using namespace metal;

template <typename T> [[clang::optnone]] T fmul(T l, T r) { return fma(l, r, T(0)); }
template <typename T> [[clang::optnone]] T fadd(T l, T r) { return fma(T(1), l, r); }

// GsPush (gs_device.h)
struct Push {
    float4 target;  // xy: 2 / the target's size in GS pixels; z: Z's largest value
    int4 tsize, region, toff;
    uint flags, fogcol, blend, texa;
    uint t8, tfilter, mip;
    uint xyoff;  // XYOFFSET: x | y << 16 (1/16 pixels)
};

// x: the instance (its record's first quadword); y: the vertex | the colour's vertex << 16; z (CHECK): the vertex's place in
// the check buffer
struct TieIn {
#ifdef CHECK
    uint3 ref [[attribute(0)]];
#else
    uint2 ref [[attribute(0)]];
#endif
};

struct VertexOut {
    float4 pos [[position]];
    float4 color [[user(locn0)]];
    float3 stq [[user(locn1)]];
    float fog [[user(locn2)]];
};

// a result clamped
static uint4 clampv(uint4 v) {
    uint4 e = v & 0x7f800000u;
    uint4 s = v & 0x80000000u;
    return select(select(v, s, e == uint4(0u)), s | 0x7f7fffffu, e == uint4(0x7f800000u));
}
static uint clamp1(uint v) {
    uint e = v & 0x7f800000u;
    uint s = v & 0x80000000u;
    return e == 0u ? s : e == 0x7f800000u ? (s | 0x7f7fffffu) : v;
}
static float4 f4(uint4 u) { return as_type<float4>(u); }
static uint4 u4(float4 f) { return as_type<uint4>(f); }

// 1 / w, correctly rounded (w an operand, not 0): the estimate and its neighbours, the one whose residual is the least
static float recip(float w) {
    float r = 1.0 / w;
    float best = r;
    float e0 = abs(fma(-w, r, 1.0));
    uint rb = as_type<uint>(r);
    for (int k = -1; k <= 1; k += 2) {
        float c = as_type<float>(uint(int(rb) + k));
        float e = abs(fma(-w, c, 1.0));
        if (e < e0) {
            e0 = e;
            best = c;
        }
    }
    return best;
}

// FTOI4 (x 16, truncated, saturated)
static uint ftoi4(uint u) {
    float f = fmul(as_type<float>(u), 16.0f);
    uint r = as_type<uint>(f);
    if ((r & 0x7f800000u) >= 0x4f000000u) return (r & 0x80000000u) != 0u ? 0x80000000u : 0x7fffffffu;
    return uint(int(f));
}

// a / b, correctly rounded (b an operand, not 0): the estimate (a times 1 / b, within an ulp) and its neighbours, the one
// whose residual is the least
static float quot(float a, float b) {
    float r = fmul(a, recip(b));
    float best = r;
    float e0 = abs(fma(-b, r, a));
    uint rb = as_type<uint>(r);
    for (int k = -1; k <= 1; k += 2) {
        float c = as_type<float>(uint(int(rb) + k));
        float e = abs(fma(-b, c, a));
        if (e < e0) {
            e0 = e;
            best = c;
        }
    }
    return best;
}

vertex VertexOut tie_vert(TieIn in [[stage_in]], constant Push& pc [[buffer(0)]],
                          const device uint4* tv [[buffer(1)]],    // the templates' vertices: three quadwords each (the
                                                                   // position, its w 1 when it morphs; the delta; s t q)
                          const device uint4* inst [[buffer(2)]]   // the instances: the rows (0..2 as operands, 3 clamped),
                                                                   // then (the morph factor, the fog, the template's first
                                                                   // quadword, the colours' first word), then the colours
                                                                   // (RGBA8) four to a quadword
#ifdef CHECK
                          , device uint4* chk [[buffer(3)]]
#endif
) {
    uint ib = in.ref.x;
    uint4 h = inst[ib + 4u];
    uint vid = in.ref.y & 0xffffu, cid = in.ref.y >> 16;
    float4 r0 = f4(inst[ib]), r1 = f4(inst[ib + 1u]), r2 = f4(inst[ib + 2u]);
    float4 acc = f4(inst[ib + 3u]);
    uint4 xyz, st;
    uint fog;
    if ((h.z & 0x80000000u) != 0u) {
        // a moby chunk's occurrence (src/game/vu1_moby.cpp, mrp::moby_vertex): ITOF0, the rows (x y z or z y x), Q = num / w,
        // x y z times Q plus the offset, s t q (ITOF12) times Q -- twice when flagged; vid: the occurrence | ADC << 15
        uint oc = vid & 0x7fffu;
        uint4 pi = inst[ib + 7u + 2u * oc], si = inst[ib + 8u + 2u * oc];
        float4 pos = f4(clampv(u4(float4(int4(pi)))));
        float4 stq = f4(clampv(clampv(u4(fmul(float4(int4(si)), float4(as_type<float>(0x39800000u)))))));
        float4 clip;
        if ((pi.w & 1u) != 0u) {
            acc = f4(clampv(u4(fadd(acc, fmul(r0, float4(pos.x))))));
            acc = f4(clampv(u4(fadd(acc, fmul(r1, float4(pos.y))))));
            clip = f4(clampv(u4(fadd(acc, fmul(r2, float4(pos.z))))));
        } else {
            acc = f4(clampv(u4(fadd(acc, fmul(r2, float4(pos.z))))));
            acc = f4(clampv(u4(fadd(acc, fmul(r1, float4(pos.y))))));
            clip = f4(clampv(u4(fadd(acc, fmul(r0, float4(pos.x))))));
        }
        uint wu = as_type<uint>(clip.w);
        float q;
        if ((wu & 0x7f800000u) == 0u) q = as_type<float>(((wu ^ h.x) & 0x80000000u) != 0u ? 0xff7fffffu : 0x7f7fffffu);
        else q = as_type<float>(clamp1(as_type<uint>(quot(as_type<float>(clamp1(h.x)), clip.w))));
        xyz = clampv(u4(fadd(f4(clampv(u4(fmul(clip, float4(q))))), f4(inst[ib + 5u]))));
        st = clampv(u4(fmul(stq, float4(q))));
        if ((pi.w & 2u) != 0u) st = clampv(u4(fmul(f4(st), float4(q))));
        fog = (((vid & 0x8000u) != 0u ? inst[ib + 6u].x : h.y) >> 4) & 0xffu;
    } else {
        uint tb = h.z + vid * 3u;
        uint4 pq = tv[tb];
        float4 pos = f4(pq);
        if (pq.w != 0u) {  // morphing: position * factor + delta
            float4 f = float4(as_type<float>(h.x));
            pos = f4(clampv(u4(fadd(f4(clampv(u4(fmul(pos, f)))), f4(tv[tb + 1u])))));
        }
        // the rows: row 3, then + row n * position's n
        acc = f4(clampv(u4(fadd(acc, fmul(r0, float4(pos.x))))));
        acc = f4(clampv(u4(fadd(acc, fmul(r1, float4(pos.y))))));
        float4 clip = f4(clampv(u4(fadd(acc, fmul(r2, float4(pos.z))))));
        // DIV Q, 1, w
        uint wu = as_type<uint>(clip.w);
        float q;
        if ((wu & 0x7fffffffu) == 0u) q = as_type<float>((wu & 0x80000000u) != 0u ? 0xff7fffffu : 0x7f7fffffu);
        else q = as_type<float>(clamp1(as_type<uint>(recip(clip.w))));
        xyz = clampv(u4(fmul(clip, float4(q))));
        st = clampv(u4(fmul(f4(tv[tb + 2u]), float4(q))));
        fog = (h.y >> 4) & 0xffu;
    }
    uint fx = ftoi4(xyz.x), fy = ftoi4(xyz.y), fz = ftoi4(xyz.z);
    // as the GS reads XYZF2: X / Y 16 bits less XYOFFSET, Z bits 4.., the fog's byte
    float2 p = float2((float(fx & 0xffffu) - float(pc.xyoff & 0xffffu)) / 16.0, (float(fy & 0xffffu) - float(pc.xyoff >> 16)) / 16.0);
    uint z = (fz >> 4) & 0xffffffu;
    uint col = inst[(h.w + cid) >> 2][(h.w + cid) & 3u];

    VertexOut o;
    o.pos = float4((p + 0.5) * pc.target.xy - 1.0, fast::min(float(z), pc.target.z) * (1.0 / 4294967296.0), 1.0);
    o.pos.y = -o.pos.y;  // (the GS's rows down, Metal's clip space up)
    o.color = unpack_unorm4x8_to_float(col) * 255.0;
    o.stq = as_type<float3>(st.xyz);
    o.fog = float(fog);
#ifdef CHECK
    if (in.ref.z != 0u) {
        chk[(in.ref.z - 1u) * 2u] = uint4(as_type<uint>(p.x), as_type<uint>(p.y), z, fog);
        chk[(in.ref.z - 1u) * 2u + 1u] = uint4(st.xyz, col);
    }
#endif
    return o;
}
