// The joint chains' pose (docs/native-update.md): moby_pose_masked, RC2's hand-written VU0 code at L1 0x30c2c0 (rac1-native's
// moby_pose_matrices_masked 0x254108, its ovl/ovl_24_25.cpp the map), rewritten as C++ on four lanes: the joints a moby's chains
// need (the hero's hands, a weapon's muzzle, an enemy's head; joint_mask) posed on the scratchpad and made matrices.
//
// It leaves the scratchpad, EE memory and the scratchpad's DMA (its chain of three transfers by its tags, a layer's transfer, the
// same registers written) as the original does; VU0's registers and flags are its scratch, not kept: its callers, the chain ports
// (update_pose.cpp, hand-written code that reloads every register it reads) and through them the game's compiled code, read none
// of them. The VU's arithmetic is kept lane by lane (each operand clamped: a denormal is a signed zero, Inf / NaN the signed largest
// float; each result the same; a multiply-add's product rounded before the add), so the numbers are the original's, bit for bit.
#include "game/image_table.h"
#include "game/ovl/update.h"

#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

#include <cstdint>

namespace rac2::game {

namespace {

using rc::rd;
using rc::wr;
using vun::I4;

constexpr uint32_t SPR = 0x70000000u;
constexpr uint32_t kTOSPR = 0x1000d400u;  // DMA channel 9 (toSPR): CHCR, MADR +0x10, QWC +0x20, TADR +0x30, SADR +0x80

I4 ldq(uint32_t a) {
    a &= ~15u;
    if (a - SPR < 0x4000u) return _mm_loadu_si128(reinterpret_cast<const __m128i*>(ee_detail::g_spr + (a - SPR)));
    const u128 q = rc::rd128(a);
    return _mm_set_epi64x(static_cast<long long>(q.hi), static_cast<long long>(q.lo));
}
void stq(uint32_t a, I4 v) {
    a &= ~15u;
    if (a - SPR < 0x4000u) {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(ee_detail::g_spr + (a - SPR)), v);
        return;
    }
    alignas(16) uint64_t w[2];
    _mm_store_si128(reinterpret_cast<__m128i*>(w), v);
    rc::wr128(a, u128{w[0], w[1]});
}
// an operand clamped (vun::cop4)
I4 op(I4 x) { return vun::cop4(x); }
void stv4(VUVector& v, I4 x) { vun::st4(v, x); }
// a result clamped (vun::fin without the flags)
I4 res(I4 v) {
    const I4 expm = _mm_set1_epi32(0x7f800000);
    const I4 e = _mm_and_si128(v, expm);
    const I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
    const I4 isi = _mm_cmpeq_epi32(e, expm);
    const I4 sgn = _mm_and_si128(v, _mm_set1_epi32(static_cast<int>(0x80000000u)));
    I4 r = _mm_andnot_si128(_mm_and_si128(isz, _mm_set1_epi32(0x7fffffff)), v);
    return _mm_or_si128(_mm_andnot_si128(isi, r), _mm_and_si128(isi, _mm_or_si128(sgn, _mm_set1_epi32(0x7f7fffff))));
}
I4 fadd(I4 a, I4 b) { return vun::vadd(a, b); }
I4 fsub(I4 a, I4 b) { return vun::vsub(a, b); }
I4 fmul(I4 a, I4 b) { return vun::vmul(a, b); }
// the VU ops (their operands clamped here; the results clamped)
I4 mul(I4 a, I4 b) { return res(fmul(op(a), op(b))); }
I4 add(I4 a, I4 b) { return res(fadd(op(a), op(b))); }
I4 sub(I4 a, I4 b) { return res(fsub(op(a), op(b))); }
I4 madd(I4 acc, I4 a, I4 b) { return res(fadd(op(acc), fmul(op(a), op(b)))); }
I4 msub(I4 acc, I4 a, I4 b) { return res(fsub(op(acc), fmul(op(a), op(b)))); }
I4 bc(I4 v, int l) {
    switch (l) {
    case 0: return _mm_shuffle_epi32(v, 0x00);
    case 1: return _mm_shuffle_epi32(v, 0x55);
    case 2: return _mm_shuffle_epi32(v, 0xaa);
    default: return _mm_shuffle_epi32(v, 0xff);
    }
}
// the lanes of mask M (bit l: lane l) from `nw`, the others `old`'s
template <int M>
I4 lanes(I4 old, I4 nw) {
    const I4 m = _mm_set_epi32((M & 8) != 0 ? -1 : 0, (M & 4) != 0 ? -1 : 0, (M & 2) != 0 ? -1 : 0, (M & 1) != 0 ? -1 : 0);
    return _mm_or_si128(_mm_and_si128(m, nw), _mm_andnot_si128(m, old));
}
uint32_t lane(I4 v, int l) {
    alignas(16) uint32_t w[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(w), v);
    return w[l];
}
// VITOFn: the integers as floats times 2^-n
I4 itof(I4 i, int n) {
    const __m128 f = _mm_cvtepi32_ps(i);
    return _mm_castps_si128(n == 0 ? _mm_mul_ps(f, _mm_set1_ps(1.0f)) : _mm_mul_ps(f, _mm_set1_ps(1.0f / 32768.0f)));
}
// a key's four halfwords: (h << 16) >> 13 unsigned (the rotations' keys, pextlh / psrlw 13) or sign-extended (psraw 16)
I4 halves_x8(uint64_t k) {
    const I4 h = _mm_unpacklo_epi16(_mm_setzero_si128(), _mm_cvtsi64_si128(static_cast<long long>(k)));
    return _mm_srli_epi32(h, 13);
}
I4 halves_signed(uint64_t k) {
    const I4 h = _mm_unpacklo_epi16(_mm_setzero_si128(), _mm_cvtsi64_si128(static_cast<long long>(k)));
    return _mm_srai_epi32(h, 16);
}
// VRSQRT Q, vf0.w, x: 1 / sqrt(x) as VU0's EFU gives it (vun::vrsqrt), as four lanes of Q (the operand of VMULQ)
struct Efu {
    float q = 0.0f;
    uint32_t statusflag = 0;
};
I4 rsqrt_q(uint32_t x) {
    Efu e;
    vun::vrsqrt(e, 0x3f800000u, x);
    return vun::vq(e.q);
}
// the y-lane dot product (vaddax.y, vmaddaz.y, vmaddw.y with vf4 = (1, 1, 1, 0)): p.y + p.x, + p.z, + p.w
uint32_t dot_y(I4 p) {
    const I4 one = _mm_set1_epi32(0x3f800000);
    I4 acc = add(bc(p, 1), bc(p, 0));
    acc = madd(acc, one, bc(p, 2));
    return lane(madd(acc, one, bc(p, 3)), 0);
}
// the x-lane sum of squares (vadday.x, vmaddaz.x, vmaddw.x of p = q * q)
uint32_t sum_x(I4 p) {
    const I4 one = _mm_set1_epi32(0x3f800000);
    I4 acc = add(bc(p, 0), bc(p, 1));
    acc = madd(acc, one, bc(p, 2));
    return lane(madd(acc, one, bc(p, 3)), 0);
}
// two weighted quaternions summed, or subtracted when their dot product is negative (the shorter arc), then normalised (layers and
// overrides: a = mine * (1 - w), b = theirs * w, both already weighted)
I4 nlerp_sum(I4 a, I4 b) {
    I4 s = add(a, b);
    uint32_t len = sum_x(mul(s, s));
    if ((dot_y(mul(a, b)) & 0x80000000u) != 0) {
        s = sub(a, b);
        len = sum_x(mul(s, s));
    }
    return mul(s, rsqrt_q(len));
}
// a joint record's address on the scratchpad (0x40 bytes a joint)
uint32_t rec_of(uint32_t joint) { return SPR + joint * 0x40u; }

}  // namespace

// orig: L1:0x0030c2c0
// a0 the moby, a1 the mask (joint_mask: a byte per joint, nonzero flagged; +0x7f the count, the last flagged 0xff)
void moby_pose_masked(rc::Ctx& c) {
    const ImageTable& t = image_row("moby_pose_masked");
    const uint32_t tags = t.g.joint_tags;
    const uint32_t m = c.r32(4), mask = c.r32(5);
    const uint32_t cls = rd<uint32_t>(m + 0x24);
    const uint32_t n = rd<uint8_t>(cls + 8);
    if (n == 0) return;
    const uint32_t blend = rd<uint32_t>(m + 0x44);
    const uint32_t fa = rd<uint32_t>(m + 0x58) + 0x10, fb = rd<uint32_t>(m + 0x5c) + 0x10;
    // the toSPR chain: the bind pose (n quadwords), frame A's keys and, when blending, frame B's, back to back from 0x2000
    const int32_t na = rd<int16_t>(fa - 0xa);
    const uint32_t nb = rd<uint16_t>(fb - 0xa);
    wr<uint16_t>(tags, static_cast<uint16_t>(n));
    wr<uint16_t>(tags + 2, 0x3000);
    wr<uint32_t>(tags + 4, rd<uint32_t>(cls + 0x18));
    wr<uint16_t>(tags + 0x12, 0x3000);
    wr<uint16_t>(tags + 0x10, static_cast<uint16_t>(na));
    wr<uint32_t>(tags + 0x14, fa);
    wr<uint32_t>(tags + 0x24, fb);
    wr<uint32_t>(tags + 0x20, nb);
    if (blend == 0) wr<uint16_t>(tags + 0x12, 0);
    const uint32_t ka = SPR + 0x2000 + n * 16, kb = ka + static_cast<uint32_t>(na) * 16, kend = kb + nb * 16;
    wr<uint32_t>(ka - 4, 0xffffffffu);
    wr<uint32_t>(kb - 4, 0xffffffffu);
    wr<uint32_t>(kend - 4, 0xffffffffu);
    wr<uint32_t>(kTOSPR + 0x30, tags);
    wr<uint32_t>(kTOSPR + 0x80, SPR | 0x2000u);
    const int32_t na_rot = rd<int16_t>(fa - 6), na_pos = rd<int16_t>(fa - 2);
    wr<uint32_t>(kTOSPR, 0x104);
    int32_t nb_rot = rd<int16_t>(fb - 6), nb_pos = rd<int16_t>(fb - 2);
    // VU0's constants: vf4 = (1, 1, 1, 0), vf6.x = 1 - t, vf7.x = t
    const I4 one3 = _mm_set_epi32(0, 0x3f800000, 0x3f800000, 0x3f800000);
    const I4 tq = _mm_set1_epi32(static_cast<int>(blend));
    const I4 tw = sub(_mm_set1_epi32(0x3f800000), tq);
    // every joint's scale and its scale's flag: (1, 1, 1, 0) at +0 and +0x10
    for (uint32_t r = SPR; r != SPR + n * 0x40; r += 0x40) {
        stq(r, one3);
        stq(r + 0x10, one3);
    }
    const int32_t d = static_cast<int32_t>(((rd<uint8_t>(m + 0x41) - rd<uint8_t>(m + 0x40)) & 0xfffeu) +
                                           (rd<uint8_t>(m + 0x42) - rd<uint8_t>(m + 0x43)));
    const bool linear = d == 0;
    while (rd<int32_t>(ka - 4) == -1) {}  // (the bind pose arrived)
    // the bind pose's translations: each at +0x20, and at +0x30 with its w times 0 (four joints a step, as the original)
    const I4 wmask = _mm_set_epi32(-1, 0, 0, 0);
    for (int32_t bc4 = static_cast<int32_t>(n), k = 0; bc4 > 0; bc4 -= 4, k += 4) {
        for (uint32_t i = 0; i < 4; ++i) {
            const I4 b = ldq(SPR + 0x2000 + (static_cast<uint32_t>(k) + i) * 16);
            const uint32_t r = rec_of(static_cast<uint32_t>(k) + i);
            stq(r + 0x20, b);
            const I4 bw = mul(b, _mm_setzero_si128());
            stq(r + 0x30, _mm_or_si128(_mm_and_si128(wmask, bw), _mm_andnot_si128(wmask, b)));
        }
    }
    while (rd<int32_t>(kb - 4) == -1) {}  // (frame A arrived)
    wr<uint64_t>(SPR + 0x2000, 0);  // (sq zero: the lists' heads at 0x2000 / 0x2004)
    wr<uint64_t>(SPR + 0x2008, 0);
    const I4 zero = _mm_setzero_si128();
    if (blend != 0) {
        // frame A: its rotation records (the top bit set) into the list from 0x2000 (+0xc links), its translations into the list
        // from 0x2004 (+0x3c links); +0x1c the record's top two bits - 1
        uint32_t a = ka + n * 8, tail = SPR + 0x1ff4;
        for (int32_t k = na_rot; k != 0; --k, a += 8) {
            const uint64_t key = rd<uint64_t>(a);
            if (static_cast<int64_t>(key) >= 0) continue;
            const uint32_t r = rec_of(rd<uint8_t>(a + 6));
            wr<uint32_t>(tail + 0xc, r);
            tail = r;
            wr<uint32_t>(r + 0x1c, static_cast<uint32_t>(key >> 62) - 1u);
            stq(r, lanes<7>(zero, itof(halves_x8(key), 15)));
        }
        uint32_t ptail = SPR + 0x1fc8;
        for (int32_t k = na_pos; k != 0; --k, a += 8) {
            const uint64_t key = rd<uint64_t>(a);
            const uint32_t r = rec_of(rd<uint8_t>(a + 6));
            const uint32_t keep = rd<uint32_t>(r + 0x2c);
            wr<uint32_t>(ptail + 0x3c, r);
            ptail = r;
            stq(r + 0x20, lanes<7>(zero, itof(halves_signed(key), 0)));
            wr<uint32_t>(r + 0x2c, keep);
        }
        wr<uint32_t>(ptail + 0x3c, 0);
        while (rd<int32_t>(kend - 4) == -1) {}  // (frame B arrived)
        // frame B: its records at +0x10 / +0x30, the joints not yet listed appended
        a = kb + n * 8;
        for (; nb_rot != 0; --nb_rot, a += 8) {
            const uint64_t key = rd<uint64_t>(a);
            const uint32_t r = rec_of(rd<uint8_t>(a + 6));
            const uint32_t next = rd<uint32_t>(r + 0xc);
            if (static_cast<int64_t>(key) >= 0) continue;
            const I4 k8 = halves_x8(key);
            stq(r + 0x10, lanes<7>(k8, itof(k8, 15)));
            wr<uint32_t>(r + 0x1c, static_cast<uint32_t>(key >> 62) - 1u);
            if (next != 0) continue;
            wr<uint32_t>(tail + 0xc, r);
            tail = r;
            wr<uint32_t>(tail + 0xc, 0);
        }
        for (; nb_pos != 0; --nb_pos, a += 8) {
            const uint64_t key = rd<uint64_t>(a);
            const uint32_t r = rec_of(rd<uint8_t>(a + 6));
            const uint32_t next = rd<uint32_t>(r + 0x3c);
            const I4 ks = halves_signed(key);
            stq(r + 0x30, lanes<7>(ks, itof(ks, 0)));
            wr<uint32_t>(r + 0x3c, next);
            if (next != 0) continue;
            wr<uint32_t>(ptail + 0x3c, r);
            ptail = r;
            wr<uint32_t>(ptail + 0x3c, 0);
        }
        // the listed scales (x y z, +0 / +0x10) and translations (+0x20 / +0x30) blended: ACC = a (1 - t), + b t
        for (uint32_t r = rd<uint32_t>(SPR + 0x2000); r != 0;) {
            const I4 x = ldq(r), y = ldq(r + 0x10);
            const uint32_t next = rd<uint32_t>(r + 0xc);
            stq(r + 0x10, lanes<7>(y, madd(mul(x, bc(tw, 0)), y, bc(tq, 0))));
            r = next;
        }
        for (uint32_t r = rd<uint32_t>(SPR + 0x2004); r != 0;) {
            const I4 x = ldq(r + 0x20), y = ldq(r + 0x30);
            const uint32_t next = rd<uint32_t>(r + 0x3c);
            stq(r + 0x20, lanes<7>(x, madd(mul(x, bc(tw, 0)), y, bc(tq, 0))));
            r = next;
        }
        // the key quaternions, two joints a step: (1 - t) A + t B, along the shorter arc and normalised unless linear
        uint32_t qa = ka, qb = kb, r = SPR - 0x80;
        const I4 minus1 = _mm_set1_epi32(static_cast<int>(0xbf800000u));
        for (int32_t k = rd<uint8_t>(mask + 0x7f); k > 0; k -= 2, qa += 0x10, qb += 0x10) {
            r += 0x80;
            for (uint32_t h = 0; h < 2; ++h) {
                const I4 A = itof(halves_signed(rd<uint64_t>(qa + h * 8)), 15), B = itof(halves_signed(rd<uint64_t>(qb + h * 8)), 15);
                const I4 acc = mul(A, bc(tw, 0));
                I4 o;
                if (linear) {
                    o = madd(acc, B, bc(tq, 0));
                } else {
                    const I4 same = madd(acc, B, bc(tq, 0));
                    const I4 opp = madd(acc, mul(B, minus1), bc(tq, 0));
                    const I4 q = (dot_y(mul(A, B)) & 0x80000000u) == 0 ? same : opp;
                    o = mul(q, rsqrt_q(sum_x(mul(q, q))));
                }
                stq(r + h * 0x40, o);
            }
        }
    } else {
        uint32_t a = ka + n * 8;
        for (int32_t k = na_rot; k != 0; --k, a += 8) {
            const uint64_t key = rd<uint64_t>(a);
            if (static_cast<int64_t>(key) >= 0) continue;
            const uint32_t r = rec_of(rd<uint8_t>(a + 6));
            stq(r + 0x10, lanes<7>(zero, itof(halves_x8(key), 15)));
            wr<uint32_t>(r + 0x1c, static_cast<uint32_t>(key >> 62) - 1u);
        }
        const I4 w1 = _mm_set_epi32(0x3f800000, 0, 0, 0);
        for (int32_t k = na_pos; k != 0; --k, a += 8) {
            const uint64_t key = rd<uint64_t>(a);
            const uint32_t r = rec_of(rd<uint8_t>(a + 6));
            const uint32_t keep = rd<uint32_t>(r + 0x2c);
            stq(r + 0x30, w1);
            stq(r + 0x20, lanes<7>(w1, itof(halves_signed(key), 0)));
            wr<uint32_t>(r + 0x2c, keep);
        }
        uint32_t qa = ka, r = SPR - 0x80;
        for (int32_t k = rd<uint8_t>(mask + 0x7f); k > 0; k -= 2, qa += 0x10) {
            r += 0x80;
            stq(r, itof(halves_signed(rd<uint64_t>(qa)), 15));
            stq(r + 0x40, itof(halves_signed(rd<uint64_t>(qa + 8)), 15));
        }
    }
    // the layers (+0x50 list, +0x1c links): each one's records (3 quadwords a joint: quaternion, scale, translation; +0x2c the
    // joint's record) brought to 0x2000 by toSPR, blended into their joints by its weight +8
    for (uint32_t layer = rd<uint32_t>(m + 0x50); layer != 0;) {
        const uint32_t qwc = rd<uint16_t>(layer + 2) * 3u;
        wr<uint32_t>(kTOSPR + 0x10, rd<uint32_t>(layer + 0x10));
        wr<uint32_t>(kTOSPR + 0x20, qwc);
        wr<uint32_t>(kTOSPR + 0x80, 0x2000);
        wr<uint32_t>(kTOSPR, 0x100);
        const uint32_t w = rd<uint32_t>(layer + 8);
        layer = rd<uint32_t>(layer + 0x1c);
        const I4 lw = _mm_set1_epi32(static_cast<int>(w));
        const I4 lww = sub(_mm_set1_epi32(0x3f800000), lw);
        while ((rd<uint32_t>(kTOSPR) & 0x100u) != 0) {}
        const uint32_t end = SPR + 0x2000 + qwc * 16;
        uint32_t src = SPR + 0x2000;
        do {
            const uint32_t at = rd<uint32_t>(src + 0x2c);
            src += 0x30;
            const I4 l0 = mul(ldq(src - 0x30), bc(lw, 0));
            const I4 l1 = ldq(src - 0x20), l2 = ldq(src - 0x10);
            const I4 d0 = mul(ldq(at), bc(lww, 0));
            const I4 d1 = ldq(at + 0x10), d2 = ldq(at + 0x20);
            const I4 s1 = lanes<7>(d1, add(mul(d1, bc(lww, 0)), mul(l1, bc(lw, 0))));
            const I4 s2 = lanes<7>(d2, add(mul(d2, bc(lww, 0)), mul(l2, bc(lw, 0))));
            const I4 q = nlerp_sum(d0, l0);
            stq(at + 0x10, s1);
            stq(at + 0x20, s2);
            if (rd<uint32_t>(at + 0x1c) == 0) wr<uint32_t>(at + 0x1c, rd<uint32_t>(src - 0x14));
            stq(at, q);
        } while (src != end);
    }
    // the overrides (+0x54 list, +8 links): +4 the joint's record; +3 0: its rotation composed with the override's (+0x10), its
    // scale times (+0x20), its translation plus (+0x30); else blended by the weight +0xc. Each marks its joint scaled (+0x1c = 1)
    for (uint32_t o = rd<uint32_t>(m + 0x54); o != 0;) {
        const uint32_t at = rd<uint32_t>(o + 4);
        const uint32_t mode = rd<uint8_t>(o + 3);
        I4 q = ldq(at), sc = ldq(at + 0x10), tr = ldq(at + 0x20);
        const I4 oq = ldq(o + 0x10), os = ldq(o + 0x20), ot = ldq(o + 0x30);
        const uint32_t next = rd<uint32_t>(o + 8);
        if (mode == 0) {
            // q' = oq * q: w = oq.w q.w - (oq.x q.x + oq.y q.y + oq.z q.z), xyz = oq q.w + q oq.w + cross
            const I4 w = mul(oq, q);               // vmul.w vf12 / vmul.xyz vf13 (the same lanes)
            const I4 a = mul(oq, bc(q, 3));        // vmulw.xyz vf14, vf7, vf6
            const I4 b = mul(q, bc(oq, 3));        // vmulw.xyz vf15, vf6, vf7
            const I4 ys = _mm_shuffle_epi32(q, 0xc9), zs = _mm_shuffle_epi32(oq, 0xd2);
            const I4 acc = mul(ys, zs);            // vopmula.xyz ACC, vf6, vf7
            const I4 cr = msub(acc, _mm_shuffle_epi32(oq, 0xc9), _mm_shuffle_epi32(q, 0xd2));  // vopmsub.xyz vf16, vf7, vf6
            const I4 dsum = madd(add(bc(w, 0), bc(w, 1)), _mm_set1_epi32(0x3f800000), bc(w, 2));  // vadday.x / vmaddz.x vf13
            I4 nq = add(add(a, b), cr);
            nq = lanes<8>(nq, sub(bc(w, 3), bc(dsum, 0)));                                       // vsubx.w vf6, vf12, vf13
            q = lanes<7>(q, nq);
            q = lanes<8>(q, nq);
            sc = lanes<7>(sc, mul(sc, os));
            tr = lanes<7>(tr, add(tr, ot));
        } else {
            const uint32_t wt = rd<uint32_t>(o + 0xc);
            const I4 wv = _mm_set1_epi32(static_cast<int>(wt));
            const I4 ww = sub(_mm_set1_epi32(0x3f800000), wv);  // vsubx.w vf18, vf0, vf18: 1 - w
            const I4 q0 = mul(q, ww), q1 = mul(oq, wv);
            sc = lanes<7>(sc, add(mul(sc, ww), mul(os, wv)));
            tr = lanes<7>(tr, add(mul(tr, ww), mul(ot, wv)));
            q = nlerp_sum(q0, q1);
        }
        stq(at, q);
        stq(at + 0x10, sc);
        stq(at + 0x20, tr);
        wr<uint32_t>(at + 0x1c, 1);
        o = next;
    }
    // the flagged joints' matrices: the quaternion's rotation (scaled when +0x1c is set) and the translation, under the parent's
    // matrix (+0x2c, 0: the identity)
    const uint32_t end = SPR + static_cast<uint32_t>(static_cast<int32_t>(rd<int8_t>(mask + 0x7f)) * 64);
    const I4 e0 = _mm_set_epi32(0, 0, 0, 0x3f800000), e1 = _mm_set_epi32(0, 0, 0x3f800000, 0), e2 = _mm_set_epi32(0, 0x3f800000, 0, 0);
    const I4 e3 = _mm_set_epi32(0x3f800000, 0, 0, 0);
    // (an unflagged joint goes on to the next without the end's test, as the original: the last joint, 0xff, ends it)
    uint32_t j = SPR, mp = mask;
    for (;;) {
        const int8_t f = rd<int8_t>(mp);
        ++mp;
        const uint32_t rec = j;
        const I4 q = ldq(rec);
        j += 0x40;
        if (f == 0) continue;
        const I4 q2 = add(q, q);
        const I4 a12 = mul(q2, bc(q, 3));  // vf12.xyz = 2q * w
        const I4 a13 = mul(q2, bc(q, 0));  // vf13.xyz = 2q * x
        const I4 a14 = mul(q2, bc(q, 1));  // vf14.yz = 2q * y
        const I4 a15 = mul(q2, bc(q, 2));  // vf15.z = 2q * z
        auto L = [](I4 v, int l) { return lane(v, l); };
        // the rows, as the original's lane ops build them on (1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0)
        const auto s1 = [](uint32_t a, uint32_t b) { return lane(sub(_mm_set1_epi32(static_cast<int>(a)), _mm_set1_epi32(static_cast<int>(b))), 0); };
        const auto a1 = [](uint32_t a, uint32_t b) { return lane(add(_mm_set1_epi32(static_cast<int>(a)), _mm_set1_epi32(static_cast<int>(b))), 0); };
        uint32_t r0[4] = {0x3f800000u, 0, 0, 0}, r1[4] = {0, 0x3f800000u, 0, 0}, r2[4] = {0, 0, 0x3f800000u, 0};
        r1[0] = a1(0, L(a12, 2));            // vaddz.x vf17, vf0, vf12
        r2[0] = s1(0, L(a12, 1));            // vsuby.x vf18, vf0, vf12
        r2[1] = a1(0, L(a12, 0));            // vaddx.y vf18, vf0, vf12
        r0[0] = s1(r0[0], L(a14, 1));        // vsuby.x vf16, vf16, vf14
        r1[1] = s1(r1[1], L(a13, 0));        // vsubx.y vf17, vf17, vf13
        r2[2] = s1(r2[2], L(a13, 0));        // vsubx.z vf18, vf18, vf13
        r0[1] = s1(L(a13, 1), L(a12, 2));    // vsubz.y vf16, vf13, vf12
        r0[2] = a1(L(a13, 2), L(a12, 1));    // vaddy.z vf16, vf13, vf12
        r1[2] = s1(L(a14, 2), L(a12, 0));    // vsubx.z vf17, vf14, vf12
        r1[0] = a1(r1[0], L(a13, 1));        // vaddy.x vf17, vf17, vf13
        r2[0] = a1(r2[0], L(a13, 2));        // vaddz.x vf18, vf18, vf13
        r2[1] = a1(r2[1], L(a14, 2));        // vaddz.y vf18, vf18, vf14
        r0[0] = s1(r0[0], L(a15, 2));        // vsubz.x vf16, vf16, vf15
        r1[1] = s1(r1[1], L(a15, 2));        // vsubz.y vf17, vf17, vf15
        r2[2] = s1(r2[2], L(a14, 1));        // vsuby.z vf18, vf18, vf14
        I4 R0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(r0)), R1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(r1));
        I4 R2 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(r2));
        const uint32_t scaled = rd<uint32_t>(rec + 0x1c), par = rd<uint32_t>(rec + 0x2c);
        const I4 sc = ldq(rec + 0x10), tr = ldq(rec + 0x20);
        if (scaled != 0) {
            R0 = lanes<7>(R0, mul(R0, bc(sc, 0)));
            R1 = lanes<7>(R1, mul(R1, bc(sc, 1)));
            R2 = lanes<7>(R2, mul(R2, bc(sc, 2)));
        }
        I4 P0 = e0, P1 = e1, P2 = e2, P3 = e3;
        if (par != 0) {
            P0 = ldq(par);
            P1 = ldq(par + 0x10);
            P2 = ldq(par + 0x20);
            P3 = ldq(par + 0x30);
        }
        const I4 T = lanes<7>(e3, add(e3, tr));  // vadd.xyz vf19, vf19, vf9 (vf19 = vf0)
        auto row = [&](I4 r) { return madd(madd(mul(P0, bc(r, 0)), P1, bc(r, 1)), P2, bc(r, 2)); };
        stq(rec, row(R0));
        stq(rec + 0x10, row(R1));
        stq(rec + 0x20, row(R2));
        stq(rec + 0x30, madd(madd(madd(mul(P0, bc(T, 0)), P1, bc(T, 1)), P2, bc(T, 2)), P3, bc(e3, 3)));
        if (j == end) break;
    }
}

// orig: L1:0x0030cd20
// a0 the moby: its whole local pose on the scratchpad (rac1's moby_pose_eval 0x254b58), a record of 0x40 a joint (+0 the
// quaternion, +0x10 the scale, +0x20 the translation; +0x1c and +0x2c kept): the bind pose (to 0x2000), key frame A (+0x58, to
// 0x3000) and, blended by +0x44, key frame B (+0x5c, to 0x3600), each brought by toSPR in normal mode; then the layers (+0x50)
// and the overrides (+0x54) as moby_pose_masked's, without the matrices
void moby_pose_local(rc::Ctx& c) {
    const uint32_t m = c.r32(4);
    const uint64_t ra = c.gpr[31].lo;
    const uint32_t cls = rd<uint32_t>(m + 0x24);
    const uint32_t fa = rd<uint32_t>(m + 0x58) + 0x10, fb = rd<uint32_t>(m + 0x5c) + 0x10;
    const uint32_t n = rd<uint8_t>(cls + 8);
    wr<uint32_t>(kTOSPR + 0x80, 0x2000);
    wr<uint32_t>(kTOSPR + 0x10, rd<uint32_t>(cls + 0x18));
    wr<uint32_t>(kTOSPR + 0x20, n);
    const uint32_t bend = SPR + n * 16;
    wr<uint64_t>(bend + 0x1ff8, 0);
    wr<uint32_t>(kTOSPR, 0x100);
    const int32_t na = rd<int16_t>(fa - 0xa);
    const uint32_t blend = rd<uint32_t>(m + 0x44);
    const uint32_t aend = SPR + (static_cast<uint32_t>(na) << 4);
    const int32_t na_rot = rd<int16_t>(fa - 6), na_pos = rd<int16_t>(fa - 2);
    const I4 zero = _mm_setzero_si128();
    stq(aend + 0x2ff0, zero);
    const I4 one3 = _mm_set_epi32(0, 0x3f800000, 0x3f800000, 0x3f800000);
    const I4 w1 = _mm_set_epi32(0x3f800000, 0, 0, 0);
    // every joint's scale and its scale's flag: (1, 1, 1, 0) at +0 and +0x10, two joints a step
    {
        uint32_t a = SPR - 0x80;
        int32_t k = static_cast<int32_t>(n);
        do {
            stq(a + 0x80, one3);
            stq(a + 0x90, one3);
            a += 0x80;
            stq(a + 0x40, one3);
            stq(a + 0x50, one3);
            k -= 2;
        } while (k > 0);
    }
    while (rd<uint64_t>(bend + 0x1ff8) == 0) {}  // (the bind pose arrived)
    wr<uint32_t>(kTOSPR + 0x80, SPR | 0x3000u);
    wr<uint32_t>(kTOSPR + 0x10, fa);
    wr<uint32_t>(kTOSPR + 0x20, static_cast<uint32_t>(na));
    wr<uint32_t>(kTOSPR, 0x100);
    // the bind pose's translations: each at +0x20, and at +0x30 with w 0 (four joints a step)
    {
        const I4 one = _mm_set1_epi32(0x3f800000);
        uint32_t src = SPR + 0x2000, r = SPR - 0x100;
        int32_t k = static_cast<int32_t>(n);
        do {
            r += 0x100;
            k -= 4;
            for (uint32_t i = 0; i < 4; ++i) {
                const I4 b = ldq(src + i * 16);
                stq(r + 0x20 + i * 0x40, b);
                stq(r + 0x30 + i * 0x40, lanes<7>(zero, mul(b, one)));
            }
            src += 0x40;
        } while (k > 0);
    }
    if (blend != 0) {
        // the key quaternions blended linearly when the animation's two frames are neighbours (+0x40 + 1 = +0x41, +0x42 = +0x43)
        const bool linear = ((static_cast<uint32_t>(rd<uint8_t>(m + 0x42)) - rd<uint8_t>(m + 0x43)) |
                             (static_cast<uint32_t>(rd<uint8_t>(m + 0x40)) + 1 - rd<uint8_t>(m + 0x41))) == 0;
        const int32_t nb = rd<int16_t>(fb - 0xa);
        int32_t nb_rot = rd<int16_t>(fb - 6), nb_pos = rd<int16_t>(fb - 2);
        const uint32_t bend2 = SPR + (static_cast<uint32_t>(nb) << 4);
        stq(bend2 + 0x35f0, zero);
        const I4 tq = _mm_set1_epi32(static_cast<int>(blend));
        const I4 tw = sub(_mm_set1_epi32(0x3f800000), tq);
        while (rd<uint64_t>(aend + 0x2ff0) == 0) {}  // (frame A arrived)
        wr<uint32_t>(kTOSPR + 0x10, fb);
        wr<uint32_t>(kTOSPR + 0x80, SPR | 0x3600u);
        wr<uint32_t>(kTOSPR + 0x20, static_cast<uint32_t>(nb));
        wr<uint32_t>(kTOSPR, 0x100);
        // frame A: its scales (records with the top two bits set) at +0, +0xc -4, listed from 0x3c00; its translations at +0x20,
        // +0x3c -4, listed from 0x3d00
        uint32_t rl = SPR + 0x3c00, pl = SPR + 0x3d00;
        uint32_t a = SPR + 0x3000 + n * 8;
        for (int32_t k = na_rot; k > 0;) {
            const uint64_t key = rd<uint64_t>(a);
            const uint32_t r = rec_of(rd<uint8_t>(a + 6));
            a += 8;
            --k;
            if ((key >> 62) == 0) continue;
            wr<uint32_t>(rl, r);
            rl += 4;
            stq(r, lanes<7>(_mm_set1_epi32(-4), itof(halves_x8(key), 15)));
        }
        if (na_pos != 0) {
            int32_t k = na_pos;
            do {
                const uint64_t key = rd<uint64_t>(a);
                const uint32_t r = rec_of(rd<uint8_t>(a + 6));
                a += 8;
                wr<uint32_t>(pl, r);
                pl += 4;
                const uint32_t keep = rd<uint32_t>(r + 0x2c);
                stq(r + 0x20, lanes<7>(w1, itof(halves_signed(key), 0)));
                --k;
                wr<uint32_t>(r + 0x2c, keep);
                wr<uint32_t>(r + 0x3c, 0xfffffffcu);
            } while (k > 0);
        }
        while (rd<uint64_t>(bend2 + 0x35f0) == 0) {}  // (frame B arrived)
        // frame B: its scales at +0x10 (w 0), its translations at +0x30 (w 1); the joints frame A did not list appended
        a = SPR + 0x3600 + n * 8;
        while (nb_rot > 0) {
            const uint64_t key = rd<uint64_t>(a);
            const uint32_t r = rec_of(rd<uint8_t>(a + 6));
            a += 8;
            wr<uint32_t>(rl, r);
            const int32_t listed = rd<int32_t>(r + 0xc);
            --nb_rot;
            if ((key >> 62) == 0) continue;
            stq(r + 0x10, lanes<7>(zero, itof(halves_x8(key), 15)));
            rl += 4 + static_cast<uint32_t>(listed);
        }
        if (nb_pos != 0) {
            do {
                const uint64_t key = rd<uint64_t>(a);
                const uint32_t r = rec_of(rd<uint8_t>(a + 6));
                a += 8;
                wr<uint32_t>(pl, r);
                const int32_t listed = rd<int32_t>(r + 0x3c);
                pl += 4;
                stq(r + 0x30, lanes<7>(w1, itof(halves_signed(key), 0)));
                --nb_pos;
                pl += static_cast<uint32_t>(listed);
            } while (nb_pos > 0);
        }
        // the listed scales and translations blended: ACC = a (1 - t), + b t
        wr<uint32_t>(rl, SPR | 0x2000u);
        for (uint32_t e = SPR + 0x3c00; e != rl; e += 4) {
            const uint32_t r = rd<uint32_t>(e);
            const I4 x = ldq(r), y = ldq(r + 0x10);
            const uint32_t keep = rd<uint32_t>(r + 0x1c);
            stq(r + 0x10, lanes<7>(y, madd(mul(x, bc(tw, 3)), y, bc(tq, 0))));
            wr<uint32_t>(r + 0x1c, keep);
        }
        wr<uint32_t>(pl, SPR | 0x2000u);
        for (uint32_t e = SPR + 0x3d00; e != pl; e += 4) {
            const uint32_t r = rd<uint32_t>(e);
            const I4 x = ldq(r + 0x20), y = ldq(r + 0x30);
            const uint32_t keep = rd<uint32_t>(r + 0x2c);
            stq(r + 0x20, lanes<7>(x, madd(mul(x, bc(tw, 3)), y, bc(tq, 0))));
            wr<uint32_t>(r + 0x2c, keep);
        }
        // the key quaternions, two joints a step: (1 - t) A + t B, along the shorter arc and normalised unless linear
        uint32_t qa = SPR + 0x3000, qb = SPR + 0x3600, r = SPR - 0x80;
        int32_t k = static_cast<int32_t>(n);
        do {
            r += 0x80;
            for (uint32_t h = 0; h < 2; ++h) {
                const I4 A = itof(halves_signed(rd<uint64_t>(qa + h * 8)), 15), B = itof(halves_signed(rd<uint64_t>(qb + h * 8)), 15);
                const I4 o = linear ? madd(mul(A, bc(tw, 3)), B, bc(tq, 0)) : nlerp_sum(mul(A, bc(tw, 3)), mul(B, bc(tq, 0)));
                stq(r + h * 0x40, o);
            }
            qa += 0x10;
            qb += 0x10;
            k -= 2;
        } while (k > 0);
    } else {
        while (rd<uint64_t>(aend + 0x2ff0) == 0) {}  // (frame A arrived)
        uint32_t a = SPR + 0x3000 + n * 8;
        for (int32_t k = na_rot; k > 0;) {
            const uint64_t key = rd<uint64_t>(a);
            const uint32_t r = rec_of(rd<uint8_t>(a + 6));
            a += 8;
            --k;
            if ((key >> 62) == 0) continue;
            stq(r + 0x10, lanes<7>(zero, itof(halves_x8(key), 15)));
        }
        if (na_pos != 0) {
            int32_t k = na_pos;
            do {
                const uint64_t key = rd<uint64_t>(a);
                const uint32_t r = rec_of(rd<uint8_t>(a + 6));
                a += 8;
                const uint32_t keep = rd<uint32_t>(r + 0x2c);
                stq(r + 0x20, lanes<7>(w1, itof(halves_signed(key), 0)));
                --k;
                wr<uint32_t>(r + 0x2c, keep);
            } while (k > 0);
        }
        uint32_t qa = SPR + 0x3000, r = SPR - 0x100;
        int32_t k = static_cast<int32_t>(n);
        do {
            r += 0x100;
            for (uint32_t i = 0; i < 4; ++i) stq(r + i * 0x40, itof(halves_signed(rd<uint64_t>(qa + i * 8)), 15));
            qa += 0x20;
            k -= 4;
        } while (k > 0);
    }
    // the layers (+0x50 list, +0x1c links): each one's records (3 quadwords a joint: quaternion, scale, translation; +0x2c the
    // joint's record) brought to 0x2000 by toSPR, blended into their joints by its weight +8 (the next joint's read ahead, as the
    // original: the quaternion before this one's is stored)
    for (uint32_t layer = rd<uint32_t>(m + 0x50); layer != 0;) {
        const uint32_t qwc = rd<uint16_t>(layer + 2) * 3u;
        wr<uint32_t>(kTOSPR + 0x80, 0x2000);
        wr<uint32_t>(kTOSPR + 0x10, rd<uint32_t>(layer + 0x10));
        wr<uint32_t>(kTOSPR + 0x20, qwc);
        wr<uint32_t>(kTOSPR, 0x100);
        const uint32_t end = SPR + 0x2000 + (qwc << 4);
        const uint32_t w = rd<uint32_t>(layer + 8);
        layer = rd<uint32_t>(layer + 0x1c);
        wr<uint32_t>(end + 0x2c, SPR | 0x2000u);
        const I4 lw = _mm_set1_epi32(static_cast<int>(w));
        const I4 lww = sub(_mm_set1_epi32(0x3f800000), lw);
        while ((rd<uint32_t>(kTOSPR) & 0x100u) != 0) {}
        uint32_t src = SPR + 0x2000;
        uint32_t at = rd<uint32_t>(src + 0x2c);
        I4 L0 = ldq(src), L1 = ldq(src + 0x10), L2 = ldq(src + 0x20);
        I4 D0 = ldq(at), D1 = ldq(at + 0x10), D2 = ldq(at + 0x20);
        do {
            const I4 d0 = mul(D0, bc(lww, 3)), l0 = mul(L0, bc(lw, 0));
            const I4 s1 = lanes<7>(D1, add(mul(D1, bc(lww, 3)), mul(L1, bc(lw, 0))));
            const I4 s2 = lanes<7>(D2, add(mul(D2, bc(lww, 3)), mul(L2, bc(lw, 0))));
            const I4 q = nlerp_sum(d0, l0);
            const uint32_t flag = rd<uint32_t>(src + 0x1c);
            const uint32_t nat = rd<uint32_t>(src + 0x5c);
            L0 = ldq(src + 0x30);
            L1 = ldq(src + 0x40);
            L2 = ldq(src + 0x50);
            stq(at + 0x10, s1);
            stq(at + 0x20, s2);
            D0 = ldq(nat);
            D1 = ldq(nat + 0x10);
            D2 = ldq(nat + 0x20);
            if (rd<uint32_t>(at + 0x1c) == 0) wr<uint32_t>(at + 0x1c, flag);
            src += 0x30;
            stq(at, q);
            at = nat;
        } while (src != end);
    }
    // the overrides (+0x54 list, +8 links): +4 the joint's record; +3 0: its rotation composed with the override's (+0x10), its
    // scale times (+0x20), its translation plus (+0x30); else blended by the weight +0xc
    for (uint32_t o = rd<uint32_t>(m + 0x54); o != 0;) {
        const uint32_t at = rd<uint32_t>(o + 4);
        const uint32_t mode = rd<uint8_t>(o + 3);
        I4 q = ldq(at), sc = ldq(at + 0x10), tr = ldq(at + 0x20);
        const I4 oq = ldq(o + 0x10), os = ldq(o + 0x20), ot = ldq(o + 0x30);
        const uint32_t next = rd<uint32_t>(o + 8);
        if (mode == 0) {
            const I4 w = mul(oq, q);
            const I4 a = mul(oq, bc(q, 3));
            const I4 b = mul(q, bc(oq, 3));
            const I4 acc = mul(_mm_shuffle_epi32(q, 0xc9), _mm_shuffle_epi32(oq, 0xd2));
            const I4 cr = msub(acc, _mm_shuffle_epi32(oq, 0xc9), _mm_shuffle_epi32(q, 0xd2));
            const I4 dsum = madd(add(bc(w, 0), bc(w, 1)), _mm_set1_epi32(0x3f800000), bc(w, 2));
            I4 nq = add(add(a, b), cr);
            nq = lanes<8>(nq, sub(bc(w, 3), bc(dsum, 0)));
            q = lanes<7>(q, nq);
            q = lanes<8>(q, nq);
            sc = lanes<7>(sc, mul(sc, os));
            tr = lanes<7>(tr, add(tr, ot));
        } else {
            const I4 wv = _mm_set1_epi32(static_cast<int>(rd<uint32_t>(o + 0xc)));
            const I4 ww = sub(_mm_set1_epi32(0x3f800000), wv);
            sc = lanes<7>(sc, add(mul(sc, ww), mul(os, wv)));
            tr = lanes<7>(tr, add(mul(tr, ww), mul(ot, wv)));
            q = nlerp_sum(mul(q, ww), mul(oq, wv));
        }
        stq(at, q);
        stq(at + 0x10, sc);
        stq(at + 0x20, tr);
        o = next;
    }
    // (VU0's vf1 .. vf3 as the original leaves them: (1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0); vec3_cross stores vf3 whole)
    VUState& vu = rc::vu0_sync();
    stv4(vu.vf[1], _mm_set_epi32(0, 0, 0, 0x3f800000));
    stv4(vu.vf[2], _mm_set_epi32(0, 0, 0x3f800000, 0));
    stv4(vu.vf[3], _mm_set_epi32(0, 0x3f800000, 0, 0));
    c.gpr[31] = u128{ra, 0};
}

}  // namespace rac2::game
