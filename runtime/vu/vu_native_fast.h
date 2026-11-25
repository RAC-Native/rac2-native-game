// The building blocks of the fast ported micro programs: the same VU
// float rules as vu_native.h's lane-by-lane helpers (operands clamped, results through the MAC
// flag update), done on the four lanes at once with SSE2 integer / float ops -- the results are
// bit-identical (IEEE single rounding, no fused multiply-add, no flush-to-zero mode); the flags
// come out of the lane masks of the result as 4-bit sets instead of per-lane branches.
#ifndef RAC2_RUNTIME_VU_VU_NATIVE_FAST_H
#define RAC2_RUNTIME_VU_VU_NATIVE_FAST_H

#include <runtime/vu/vu_native.h>

#if defined(__aarch64__) || defined(__arm64__)
#include <sse2neon.h>
#else
#include <emmintrin.h>
#endif

namespace rac2::vun {

using I4 = __m128i;

VUN_INLINE I4 ld4(const VUVector& v) { return _mm_load_si128(reinterpret_cast<const __m128i*>(&v)); }
VUN_INLINE void st4(VUVector& v, I4 x) { _mm_store_si128(reinterpret_cast<__m128i*>(&v), x); }
// a register's lane stored in the lanes of mask M (bit l: lane l), the others kept
template <int M>
VUN_INLINE void st4m(VUVector& v, I4 x) {
    if constexpr (M == 15) {
        st4(v, x);
    } else if constexpr (M != 0) {
        const I4 m = _mm_set_epi32((M & 8) != 0 ? -1 : 0, (M & 4) != 0 ? -1 : 0, (M & 2) != 0 ? -1 : 0, (M & 1) != 0 ? -1 : 0);
        st4(v, _mm_or_si128(_mm_and_si128(m, x), _mm_andnot_si128(m, ld4(v))));
    }
}
VUN_INLINE I4 bits4(uint32_t u) { return _mm_set1_epi32(static_cast<int>(u)); }
// an operand: denormals signed zero, Inf / NaN the signed largest float (vu_native.h's cop on four lanes)
VUN_INLINE I4 cop4(I4 x) {
    const I4 expm = _mm_set1_epi32(0x7f800000);
    const I4 e = _mm_and_si128(x, expm);
    const I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
    const I4 isi = _mm_cmpeq_epi32(e, expm);
    I4 r = _mm_andnot_si128(_mm_and_si128(isz, _mm_set1_epi32(0x7fffffff)), x);
    const I4 big = _mm_or_si128(_mm_and_si128(x, _mm_set1_epi32(static_cast<int>(0x80000000u))), _mm_set1_epi32(0x7f7fffff));
    r = _mm_or_si128(_mm_andnot_si128(isi, r), _mm_and_si128(isi, big));
    return r;
}
// a quadword of the data memory (16-byte aligned) loaded / stored in the lanes of mask M
VUN_INLINE I4 ldq4(const uint32_t* m) { return _mm_load_si128(reinterpret_cast<const __m128i*>(m)); }
template <int M>
VUN_INLINE void stq4m(uint32_t* m, I4 x) {
    __m128i* d = reinterpret_cast<__m128i*>(m);
    if constexpr (M == 15) {
        _mm_store_si128(d, x);
    } else if constexpr (M != 0) {
        const I4 k = _mm_set_epi32((M & 8) != 0 ? -1 : 0, (M & 4) != 0 ? -1 : 0, (M & 2) != 0 ? -1 : 0, (M & 1) != 0 ? -1 : 0);
        _mm_store_si128(d, _mm_or_si128(_mm_and_si128(k, x), _mm_andnot_si128(k, _mm_load_si128(d))));
    }
}
// one lane broadcast to the four
#define VUN_BC(x, l) _mm_shuffle_epi32((x), (l) * 0x55)
VUN_INLINE I4 vadd(I4 a, I4 b) { return _mm_castps_si128(_mm_add_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b))); }
VUN_INLINE I4 vsub(I4 a, I4 b) { return _mm_castps_si128(_mm_sub_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b))); }
VUN_INLINE I4 vmul(I4 a, I4 b) { return _mm_castps_si128(_mm_mul_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b))); }
VUN_INLINE I4 vq(float f) { return _mm_set1_epi32(static_cast<int>(u_of(copf(f)))); }

// A result through the MAC flag update: the lanes of mask M clamped (the others come back as
// they are, to be discarded), the flags of those lanes set in f (the lanes outside M cleared:
// the whole 16-bit MAC flag is rebuilt, the status flag's sticky bits kept and added to).
template <int M>
VUN_INLINE I4 fin(FlagRegs& f, I4 v) {
    const I4 expm = _mm_set1_epi32(0x7f800000);
    const I4 e = _mm_and_si128(v, expm);
    const I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
    const I4 isi = _mm_cmpeq_epi32(e, expm);
    const I4 sgn = _mm_and_si128(v, _mm_set1_epi32(static_cast<int>(0x80000000u)));
    I4 r = _mm_andnot_si128(_mm_and_si128(isz, _mm_set1_epi32(0x7fffffff)), v);
    r = _mm_or_si128(_mm_andnot_si128(isi, r), _mm_and_si128(isi, _mm_or_si128(sgn, _mm_set1_epi32(0x7f7fffff))));
    const I4 nz = _mm_cmpeq_epi32(_mm_and_si128(v, _mm_set1_epi32(0x007fffff)), _mm_setzero_si128());
    const uint32_t zm = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(isz))) & M;
    const uint32_t sm = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(v))) & M;
    const uint32_t um = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(_mm_andnot_si128(nz, isz)))) & M;
    const uint32_t om = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(isi))) & M;
    // the four lane sets (zero, sign, underflow, overflow) as nibbles; the MAC flag has each reversed (lane l at bit 3 - l)
    const uint32_t x = zm | (sm << 4) | (um << 8) | (om << 12);
    f.macflag = ((x & 0x1111u) << 3) | ((x & 0x2222u) << 1) | ((x & 0x4444u) >> 1) | ((x & 0x8888u) >> 3);
    // the status flag's four bits: one per nibble that is not empty
    const uint32_t t = (x | (x >> 1) | (x >> 2) | (x >> 3)) & 0x1111u;
    const uint32_t st = ((t * 0x1248u) >> 12) & 15u;
    f.statusflag = (f.statusflag & 0xfc0) | st | (st << 6);
    return r;
}

// The flag work of a run of FMAC ops whose flags nothing looks at until the run's last op (vu2cpp_fast.py: no exit, flag read or
// other flag writer in between): the ops before the last only keep their lane sets as vector masks (fin_acc0 / fin_acc), and the last
// (fin_end) sets the MAC flag from its own lanes and the status flag's sticky bits from all of them -- the same flags as one fin per op
// (the MAC flag is the last op's; the status flag's low bits the last op's, its sticky bits the OR of every op's).
struct FinAcc {
    I4 z, s, u, o;  // (lanes: zero, sign, underflow, overflow; only bit 31 of each lane counts)
};
template <int M>
VUN_INLINE I4 fin_mask() {
    return _mm_set_epi32((M & 8) != 0 ? -1 : 0, (M & 4) != 0 ? -1 : 0, (M & 2) != 0 ? -1 : 0, (M & 1) != 0 ? -1 : 0);
}
// the result clamped (as fin) and its four lane sets
template <int M>
VUN_INLINE I4 fin_sets(I4 v, I4& z, I4& sg, I4& u, I4& o) {
    const I4 expm = _mm_set1_epi32(0x7f800000);
    const I4 e = _mm_and_si128(v, expm);
    const I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
    const I4 isi = _mm_cmpeq_epi32(e, expm);
    const I4 sgn = _mm_and_si128(v, _mm_set1_epi32(static_cast<int>(0x80000000u)));
    I4 r = _mm_andnot_si128(_mm_and_si128(isz, _mm_set1_epi32(0x7fffffff)), v);
    r = _mm_or_si128(_mm_andnot_si128(isi, r), _mm_and_si128(isi, _mm_or_si128(sgn, _mm_set1_epi32(0x7f7fffff))));
    const I4 nz = _mm_cmpeq_epi32(_mm_and_si128(v, _mm_set1_epi32(0x007fffff)), _mm_setzero_si128());
    if constexpr (M == 15) {
        z = isz; sg = v; u = _mm_andnot_si128(nz, isz); o = isi;
    } else {
        const I4 m = fin_mask<M>();
        z = _mm_and_si128(isz, m); sg = _mm_and_si128(v, m); u = _mm_and_si128(_mm_andnot_si128(nz, isz), m); o = _mm_and_si128(isi, m);
    }
    return r;
}
template <int M>
VUN_INLINE I4 fin_acc0(FinAcc& a, I4 v) {
    return fin_sets<M>(v, a.z, a.s, a.u, a.o);
}
template <int M>
VUN_INLINE I4 fin_acc(FinAcc& a, I4 v) {
    I4 z, sg, u, o;
    const I4 r = fin_sets<M>(v, z, sg, u, o);
    a.z = _mm_or_si128(a.z, z); a.s = _mm_or_si128(a.s, sg); a.u = _mm_or_si128(a.u, u); a.o = _mm_or_si128(a.o, o);
    return r;
}
VUN_INLINE uint32_t fin_nibbles(I4 z, I4 sg, I4 u, I4 o) {
    const uint32_t zm = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(z)));
    const uint32_t sm = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(sg)));
    const uint32_t um = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(u)));
    const uint32_t om = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(o)));
    return zm | (sm << 4) | (um << 8) | (om << 12);
}
VUN_INLINE uint32_t fin_status4(uint32_t x) {
    const uint32_t t = (x | (x >> 1) | (x >> 2) | (x >> 3)) & 0x1111u;
    return ((t * 0x1248u) >> 12) & 15u;
}
template <int M>
VUN_INLINE I4 fin_end(FlagRegs& f, const FinAcc& a, I4 v) {
    I4 z, sg, u, o;
    const I4 r = fin_sets<M>(v, z, sg, u, o);
    const uint32_t x = fin_nibbles(z, sg, u, o);
    f.macflag = ((x & 0x1111u) << 3) | ((x & 0x2222u) << 1) | ((x & 0x4444u) >> 1) | ((x & 0x8888u) >> 3);
    const uint32_t xs = fin_nibbles(_mm_or_si128(a.z, z), _mm_or_si128(a.s, sg), _mm_or_si128(a.u, u), _mm_or_si128(a.o, o));
    f.statusflag = (f.statusflag & 0xfc0) | fin_status4(x) | (fin_status4(xs) << 6);
    return r;
}

// fin on another holder of the MAC and status flags: VU0's own state, for the EE's inline COP2 macro ops (tools/recomp/recomp.py
// cop2_fast)
template <int M, class S>
VUN_INLINE I4 fin_flags(S& s, I4 v) {
    FlagRegs f;
    f.statusflag = s.statusflag;
    const I4 r = fin<M>(f, v);
    s.macflag = f.macflag;
    s.statusflag = f.statusflag;
    return r;
}

// OPMULA's (ACC.xyz = fs.yzx * ft.zxy): its three lanes through the MAC flags, w's flags kept as they were (vu2cpp.py's lane-by-lane
// form: no macclr for w), the status flag from the whole MAC flag
template <class S>
VUN_INLINE I4 fin_flags_keepw(S& s, I4 v) {
    const uint32_t mac0 = s.macflag;
    FlagRegs f;
    f.statusflag = s.statusflag;
    const I4 r = fin<7>(f, v);
    const uint32_t mac = (f.macflag & ~0x1111u) | (mac0 & 0x1111u);
    s.macflag = mac;
    uint32_t st = 0;
    if ((mac & 0x000f) != 0) st |= 1;
    if ((mac & 0x00f0) != 0) st |= 2;
    if ((mac & 0x0f00) != 0) st |= 4;
    if ((mac & 0xf000) != 0) st |= 8;
    s.statusflag = (s.statusflag & 0xfc0) | st | (st << 6);
    return r;
}

}  // namespace rac2::vun

#endif
