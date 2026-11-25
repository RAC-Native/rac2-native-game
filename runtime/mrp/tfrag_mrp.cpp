// See tfrag_mrp.h. The program's routines, by their micro addresses (rac1-native's src/formats/world_mrp.cpp has the same
// program's reference, with Ratchet & Clank 1's rounding toward zero; here the VU's arithmetic is rac2-native's):
//   T  0x04f / 0x052  records: the integer position through the view matrix, the colour converted (in place)
//   M  0x093 / 0x08a  a vertex morphed toward its two parents by the band's factor (in place)
//   MS 0x160 / 0x156  the same, a vertex whose two parents are past the band's threshold taking its parent's vertex info
//   F  0x27d / 0x278  a list's entries past the threshold taking the vertex info of the second index list
//   E  0x45d          the strips from the morphed records; 0x652: from the records transformed there, with the guard band
//   S  0x332 / 0x5fd  the strip change: the next strip's tag, a texture's A+D, a kick at the end of a packet
#include <runtime/mrp/tfrag_mrp.h>

#include <runtime/gs/gs_emu.h>
#include <runtime/vu/vu_native.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace rac2::mrp {

TfragSink g_tfrag_sink = nullptr;
TfragRecordHook g_tfrag_record_hook = nullptr;
bool g_tfrag_gpu = false;

int tfrag_mode() {
    static const int mode = std::getenv("RAC2_MRP_TFRAG") != nullptr ? std::atoi(std::getenv("RAC2_MRP_TFRAG"))
                            : (std::getenv("RAC2_RENDERER") != nullptr && std::strcmp(std::getenv("RAC2_RENDERER"), "mrp") == 0) ? 1 : 0;
    return mode;
}

bool tfrag_start_known(uint32_t start) {
    switch (start) {
    case 0x006: case 0x008: case 0x00a: case 0x00c: case 0x00e: case 0x010: case 0x014: return true;
    default: return false;
    }
}

namespace {

using vun::cop;
using vun::f_of;
using vun::u_of;

// ---- The VU's arithmetic on words (vu_native.h): operands clamped, IEEE single, the result clamped ----
uint32_t fin(float f) {
    uint32_t v = u_of(f);
    switch ((v >> 23) & 0xff) {
    case 0: return v & 0x80000000u;
    case 255: return (v & 0x80000000u) | 0x7f7fffffu;
    default: return v;
    }
}
uint32_t add(uint32_t a, uint32_t b) { return fin(cop(a) + cop(b)); }
uint32_t sub(uint32_t a, uint32_t b) { return fin(cop(a) - cop(b)); }
uint32_t mul(uint32_t a, uint32_t b) { return fin(cop(a) * cop(b)); }
uint32_t madd(uint32_t acc, uint32_t a, uint32_t b) { return fin(cop(acc) + cop(a) * cop(b)); }
uint32_t itof0(uint32_t u) { return u_of(static_cast<float>(static_cast<int32_t>(u))); }
constexpr uint32_t kOne = 0x3f800000u;

struct V4 {
    uint32_t v[4] = {};
};

// (tfrag_touched) the quadwords the routines read or write, by their VU address; null: not kept
thread_local uint8_t* t_touched = nullptr;

// VU data memory: a copy the routines change as the program does
struct Mem {
    uint32_t q[0x400][4] = {};
    uint32_t* at(uint32_t a) {
        if (t_touched != nullptr) t_touched[a & 0x3ff] = 1;
        return q[a & 0x3ff];
    }
    V4 ld(uint32_t a) {
        V4 r;
        std::memcpy(r.v, at(a), 16);
        return r;
    }
    void st(uint32_t a, const V4& v) { std::memcpy(at(a), v.v, 16); }
    uint16_t u16(uint32_t a, int l) { return static_cast<uint16_t>(at(a)[l] & 0xffff); }
    int16_t i16(uint32_t a, int l) { return static_cast<int16_t>(at(a)[l] & 0xffff); }
};

V4 itof4(const V4& a) {
    V4 r;
    for (int l = 0; l < 4; ++l) r.v[l] = itof0(a.v[l]);
    return r;
}
// MULAw T, vf0w; MADDAx R0, p.x; MADDAy R1, p.y; MADDz R2, p.z (rows at r0: R0, R1, R2, T)
V4 xform(Mem& m, uint32_t r0, const V4& p) {
    const V4 R0 = m.ld(r0), R1 = m.ld(r0 + 1), R2 = m.ld(r0 + 2), T = m.ld(r0 + 3);
    V4 o;
    for (int l = 0; l < 4; ++l) {
        uint32_t a = mul(T.v[l], kOne);
        a = madd(a, R0.v[l], p.v[0]);
        a = madd(a, R1.v[l], p.v[1]);
        o.v[l] = madd(a, R2.v[l], p.v[2]);
    }
    return o;
}
// the result's sign as the status flag's S sees it (a negative zero counts)
bool neg(uint32_t u) { return (u & 0x80000000u) != 0; }

uint32_t hdr(Mem& m, uint32_t base, int q, int l) { return m.u16(base + static_cast<uint32_t>(q), l); }

// T: `count` records from `rec`
void tf_transform(Mem& m, uint32_t base, uint32_t rec, uint32_t count) {
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t a = base + rec + 2 * k;
        const V4 p = xform(m, base + 5, itof4(m.ld(a)));
        const V4 c = itof4(m.ld(a + 1));
        m.st(a, p);
        m.st(a + 1, c);
    }
}

// M / MS: `count` vertex infos from `vi`, the parent index list `pi`, the band at `band` (0x29a / 0x29b: k xy, threshold w;
// offsets at band + 2)
void tf_morph(Mem& m, uint32_t base, uint32_t vi, uint32_t pi, uint32_t count, uint32_t band, bool subst) {
    const V4 k = m.ld(band), c = m.ld(band + 2), mx = m.ld(0x291);
    const uint32_t thr = k.v[3];
    for (uint32_t j = 0; j < count; ++j) {
        const uint32_t via = base + vi + j;
        const uint32_t rec = base + m.u16(via, 3);
        const uint32_t pvi = base + (m.at(base + pi + j / 4)[j % 4] & 0xffff);
        const uint32_t r1 = base + m.u16(pvi, 3), r2 = base + m.u16(via, 2);
        const V4 p = xform(m, base + 5, itof4(m.ld(rec)));
        const V4 col = itof4(m.ld(rec + 1));
        const V4 P1 = m.ld(r1), C1 = m.ld(r1 + 1), P2 = m.ld(r2), C2 = m.ld(r2 + 1);
        // f.xy = min(max(c + k * w, ...)): MULAw.xy c, vf0w; MADDw.xy k, p.w; MINI.xy f, vf2; MAXx.xy f, vf0x
        uint32_t f[2];
        for (int l = 0; l < 2; ++l) {
            f[l] = madd(mul(c.v[l], kOne), k.v[l], p.v[3]);
            f[l] = vun::fmin_u(f[l], mx.v[l]);
            f[l] = vun::fmax_u(f[l], 0u);
        }
        V4 po, co;
        for (int l = 0; l < 4; ++l) {
            const uint32_t S = add(P1.v[l], P2.v[l]), SC = add(C1.v[l], C2.v[l]);
            po.v[l] = madd(mul(S, f[0]), p.v[l], f[1]);
            co.v[l] = madd(mul(SC, f[0]), col.v[l], f[1]);
        }
        if (subst && neg(sub(P1.v[3], thr)) && neg(sub(P2.v[3], thr))) {
            std::memcpy(m.at(via), m.at(pvi), 16);
            continue;
        }
        m.st(rec, po);
        m.st(rec + 1, co);
    }
}

// F: `count` entries of `list`, the second index list `idx2`
void tf_fix(Mem& m, uint32_t base, uint32_t list, uint32_t idx2, uint32_t count, uint32_t thr) {
    for (uint32_t j = 0; j < count; ++j) {
        const uint32_t la = base + list + j;
        const uint32_t vi = base + (m.at(base + idx2 + j / 4)[j % 4] & 0xffff);
        const uint32_t ra = base + m.u16(la, 2), rb = base + m.u16(vi, 3);
        if (neg(sub(m.at(ra)[3], thr)) && neg(sub(m.at(rb)[3], thr))) std::memcpy(m.at(la), m.at(vi), 16);
    }
}

// E and S: the strips' packets. `far`: 0x652 (the records transformed here, the colours raw, the guard band's ADC);
// otherwise 0x45d (the morphed records).
// (`walk`: the strips and vertices visited, what they read touched, nothing worked out: tfrag_after_reads)
bool tf_emit(Mem& m, uint32_t base, bool far, std::vector<TfragPacket>& out, bool walk = false) {
    const uint32_t tex = base + hdr(m, base, 4, 3), strips = base + hdr(m, base, 4, 2), index = base + hdr(m, base, 3, 1);
    const V4 c0 = m.ld(0x290), c4 = m.ld(0x298), c5 = m.ld(0x295), c6 = m.ld(0x296);
    const uint32_t stoff = m.at(0x291)[2];
    const uint32_t one_plus = add(add(0, kOne), stoff);  // (ADDw.z vf0, vf0w; ADDz.z +vf2z: the vertex info's z)
    if (walk && far)
        for (uint32_t r = 0; r < 4; ++r) m.at(base + 5 + r);
    TfragPacket cur;
    auto put = [&](const uint32_t* q, uint8_t part) {
        if (walk) return;
        cur.q.insert(cur.q.end(), q, q + 4);
        cur.part.push_back(part);
    };
    auto texture = [&](uint32_t t) {
        put(m.at(0x294), 0);
        for (uint32_t r = 0; r < 5; ++r) put(m.at(t + r), 1);
    };
    size_t tag_at = 0;
    auto strip_tag = [&](uint32_t n) {  // (ISW.x: the count's 16 bits, the word's others cleared)
        tag_at = cur.part.size();
        uint32_t t[4];
        std::memcpy(t, m.at(0x292), 16);
        t[0] = n & 0xffff;
        put(t, 0);
    };
    uint32_t si = strips;
    int32_t n = m.i16(si, 0) + 0x80;  // (the first strip always switches the texture)
    texture(tex + static_cast<uint32_t>(m.i16(si, 2)));
    strip_tag(static_cast<uint32_t>(n) & 0xffff);
    ++si;
    uint32_t ix = 0;
    uint32_t clip = 0;          // the clip flag (24 bits: the last four tests)
    bool strip_first = false;   // the next vertex follows a strip change
    for (int guard = 0; guard < 4096; ++guard) {
        for (int32_t v = 0; v < n; ++v, ++ix) {
            if (ix / 4 >= kTfragImageQw) return false;
            const uint32_t via = base + (m.at(index + ix / 4)[ix % 4] & 0xffff);
            const uint32_t rec = base + m.u16(via, 3);
            if (walk) {
                m.at(rec), m.at(rec + 1);
                continue;
            }
            V4 P, C;
            if (!far) {
                P = m.ld(rec);
                C = m.ld(rec + 1);
            } else {
                P = xform(m, base + 5, itof4(m.ld(rec)));
                C = m.ld(rec + 1);  // (raw)
            }
            // s t: the vertex info's, z 1 + offset; minus the offset (SUBz.xyz vf2z), times Q
            const uint32_t s0 = m.at(via)[0], t0 = m.at(via)[1];
            uint32_t stq[3] = {sub(s0, stoff), sub(t0, stoff), sub(one_plus, stoff)};
            bool adc = false;
            if (far) {
                V4 g;
                for (int l = 0; l < 4; ++l) g.v[l] = mul(P.v[l], c6.v[l]);
                struct { uint32_t clipflag; } cf{clip};
                vun::clip(cf, g.v[0], g.v[1], g.v[2], g.v[3]);
                // (the first vertex after a strip change: its CLIP ran before the strip change's FCSET cleared the flag)
                clip = strip_first ? 0u : cf.clipflag;
                strip_first = false;
                adc = (clip & 0x3ffff) != 0;
            }
            // Q = C0.x / w (DIV), xyz * Q, + the screen offset (w: + its w), the fog clamped, FTOI4
            float qf;
            {
                const float ft = cop(P.v[3]), fs = cop(c0.v[0]);
                if (ft == 0.0f) qf = f_of(((P.v[3] ^ c0.v[0]) & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
                else qf = vun::copf(fs / ft);
            }
            const uint32_t q = u_of(vun::copf(qf));
            V4 X;
            for (int l = 0; l < 3; ++l) {
                X.v[l] = add(mul(P.v[l], q), c5.v[l]);
                stq[l] = mul(stq[l], q);
            }
            X.v[3] = add(P.v[3], c5.v[3]);
            if (far) {
                X.v[3] = vun::fmin_u(X.v[3], c0.v[2]);
                X.v[3] = vun::fmax_u(X.v[3], c0.v[1]);
                if (adc) X.v[3] = add(X.v[3], c0.v[3]);
            } else {
                X.v[3] = vun::fmax_u(X.v[3], c0.v[1]);
                X.v[3] = vun::fmin_u(X.v[3], c0.v[2]);
            }
            const uint32_t st[4] = {stq[0], stq[1], stq[2], 0};
            put(st, 2);
            if (!far) {
                uint32_t rgba[4];
                for (int l = 0; l < 4; ++l) rgba[l] = vun::ftoi(mul(C.v[l], c4.v[l]), 1.0f);
                put(rgba, 3);
            } else {
                put(C.v, 3);
            }
            uint32_t xyzf[4];
            for (int l = 0; l < 4; ++l) xyzf[l] = vun::ftoi(X.v[l], 16.0f);
            put(xyzf, 4);
        }
        // S: the next strip entry (x: count, y < 0: the packet ends, z: a texture)
        clip = 0;
        strip_first = true;
        if (si >= base + kTfragImageQw) return false;
        const int32_t nx = m.i16(si, 0);
        if (nx > 0) {
            ++si;
            n = nx;
            strip_tag(static_cast<uint32_t>(n));
            continue;
        }
        const int32_t eop = m.i16(si, 1), tz = m.i16(si, 2);
        ++si;
        // (the packet's end -- the strips' end, or y < 0 -- puts EOP on the last strip tag: ILWR, IADD vi11, ISWR, then
        // XGKICK; a new texture inside the packet leaves the tag as it is)
        auto end_packet = [&] {
            if (walk) return;
            cur.q[tag_at * 4] = (cur.q[tag_at * 4] + 0x8000u) & 0xffff;
            out.push_back(std::move(cur));
            cur = TfragPacket{};
        };
        if (nx == 0) {
            end_packet();
            return true;
        }
        n = nx + 0x80;
        if (eop < 0) {
            end_packet();
            if (tz >= 0) texture(tex + static_cast<uint32_t>(tz));
        } else {
            texture(tex + static_cast<uint32_t>(tz));
        }
        strip_tag(static_cast<uint32_t>(n) & 0xffff);
    }
    return false;
}

}  // namespace

bool tfrag_expand(const TfragRecord& r, std::vector<TfragPacket>& out) {
    out.clear();
    if (!tfrag_start_known(r.start) || (r.base != 0 && r.base != kTfragImageQw)) return false;
    thread_local Mem m;
    std::memcpy(m.q[r.base], r.image, sizeof r.image);
    std::memcpy(m.q[0x290], r.consts, sizeof r.consts);
    const uint32_t b = r.base;
    auto H = [&](int q, int l) { return hdr(m, b, q, l); };
    const uint32_t common = H(0, 0), lod01 = H(0, 2), lod0 = H(1, 0), recs = H(1, 2);
    switch (r.start) {
    case 0x006: case 0x00c: case 0x014: return tf_emit(m, b, true, out);
    case 0x008:
        tf_transform(m, b, recs, common);
        tf_morph(m, b, H(2, 1), H(3, 2), lod01, 0x29a, true);
        tf_fix(m, b, H(2, 2), H(3, 3), H(0, 3), m.at(0x29a)[3]);
        return tf_emit(m, b, false, out);
    case 0x00a:
        tf_transform(m, b, recs, common);
        tf_morph(m, b, H(2, 1), H(3, 2), lod01, 0x29a, false);
        return tf_emit(m, b, false, out);
    case 0x00e:
        tf_transform(m, b, recs, common);
        tf_morph(m, b, H(2, 1), H(3, 2), lod01, 0x29a, false);
        tf_morph(m, b, H(2, 3), H(4, 0), lod0, 0x29b, true);
        tf_fix(m, b, H(3, 0), H(4, 1), H(1, 1), m.at(0x29b)[3]);
        return tf_emit(m, b, false, out);
    case 0x010:
        tf_transform(m, b, recs, common + lod01);
        tf_morph(m, b, H(2, 3), H(4, 0), lod0, 0x29b, false);
        return tf_emit(m, b, false, out);
    default: return false;
    }
}

bool tfrag_after_reads(const TfragRecord& r, uint32_t* image, uint8_t* touched) {
    if (!tfrag_start_known(r.start) || (r.base != 0 && r.base != kTfragImageQw)) return false;
    thread_local Mem m;
    std::memcpy(m.q[r.base], r.image, sizeof r.image);
    std::memcpy(m.q[0x290], r.consts, sizeof r.consts);
    std::memset(touched, 0, 0x400);
    t_touched = touched;
    const uint32_t b = r.base;
    auto H = [&](int q, int l) { return hdr(m, b, q, l); };
    const uint32_t common = H(0, 0), lod01 = H(0, 2), lod0 = H(1, 0), recs = H(1, 2);
    bool far = false;
    switch (r.start) {
    case 0x006: case 0x00c: case 0x014: far = true; break;
    case 0x008:
        tf_transform(m, b, recs, common);
        tf_morph(m, b, H(2, 1), H(3, 2), lod01, 0x29a, true);
        tf_fix(m, b, H(2, 2), H(3, 3), H(0, 3), m.at(0x29a)[3]);
        break;
    case 0x00a:
        tf_transform(m, b, recs, common);
        tf_morph(m, b, H(2, 1), H(3, 2), lod01, 0x29a, false);
        break;
    case 0x00e:
        tf_transform(m, b, recs, common);
        tf_morph(m, b, H(2, 1), H(3, 2), lod01, 0x29a, false);
        tf_morph(m, b, H(2, 3), H(4, 0), lod0, 0x29b, true);
        tf_fix(m, b, H(3, 0), H(4, 1), H(1, 1), m.at(0x29b)[3]);
        break;
    case 0x010:
        tf_transform(m, b, recs, common + lod01);
        tf_morph(m, b, H(2, 3), H(4, 0), lod0, 0x29b, false);
        break;
    default: t_touched = nullptr; return false;
    }
    std::memcpy(image, m.q[b], sizeof r.image);
    thread_local std::vector<TfragPacket> none;
    const bool ok = tf_emit(m, b, far, none, true);
    t_touched = nullptr;
    return ok;
}

bool tfrag_touched(const TfragRecord& r, uint8_t* touched) {
    std::memset(touched, 0, 0x400);
    thread_local std::vector<TfragPacket> pk;
    t_touched = touched;
    const bool ok = tfrag_expand(r, pk);
    t_touched = nullptr;
    // (the memcpy into the copy is not a read)
    return ok;
}

bool tfrag_after(const TfragRecord& r, uint32_t* image) {
    if (!tfrag_start_known(r.start) || (r.base != 0 && r.base != kTfragImageQw)) return false;
    thread_local Mem m;
    std::memcpy(m.q[r.base], r.image, sizeof r.image);
    std::memcpy(m.q[0x290], r.consts, sizeof r.consts);
    const uint32_t b = r.base;
    auto H = [&](int q, int l) { return hdr(m, b, q, l); };
    const uint32_t common = H(0, 0), lod01 = H(0, 2), lod0 = H(1, 0), recs = H(1, 2);
    switch (r.start) {
    case 0x006: case 0x00c: case 0x014: break;
    case 0x008:
        tf_transform(m, b, recs, common);
        tf_morph(m, b, H(2, 1), H(3, 2), lod01, 0x29a, true);
        tf_fix(m, b, H(2, 2), H(3, 3), H(0, 3), m.at(0x29a)[3]);
        break;
    case 0x00a:
        tf_transform(m, b, recs, common);
        tf_morph(m, b, H(2, 1), H(3, 2), lod01, 0x29a, false);
        break;
    case 0x00e:
        tf_transform(m, b, recs, common);
        tf_morph(m, b, H(2, 1), H(3, 2), lod01, 0x29a, false);
        tf_morph(m, b, H(2, 3), H(4, 0), lod0, 0x29b, true);
        tf_fix(m, b, H(3, 0), H(4, 1), H(1, 1), m.at(0x29b)[3]);
        break;
    case 0x010:
        tf_transform(m, b, recs, common + lod01);
        tf_morph(m, b, H(2, 3), H(4, 0), lod0, 0x29b, false);
        break;
    default: return false;
    }
    std::memcpy(image, m.q[b], sizeof r.image);
    return true;
}

// ---- The layout: tf_emit's walk without its arithmetic ----

namespace {
// TfragLayout's alpha_lo / alpha_hi: the records' alphas, when the colour scale (0x298) is 1 and the morph's bands mix (0x291's
// bounds 0.5 and 1; per band, 0x29a / 0x29b's k and 0x29c / 0x29d's c with f1 = 1 - 2 f0: c1 = 1 - 2 c0, k1 = -2 k0, so that
// 2 f0 + f1 = 1 however the bounds clamp them). Otherwise 0 .. 255.
void tfrag_alpha_bounds(const TfragRecord& r, TfragLayout& out) {
    out.alpha_lo = 0, out.alpha_hi = 255;
    auto cf = [&](uint32_t q, int l) { return vun::f_of(r.consts[(q - 0x290) * 4 + static_cast<uint32_t>(l)]); };
    if (cf(0x298, 3) != 1.0f || cf(0x291, 0) != 0.5f || cf(0x291, 1) != 1.0f) return;
    // (k as the game's floats have it: within a millionth -- 2 f0 + f1 then 1 within ~1e-7 at the depths drawn, what the one less covers)
    for (uint32_t b = 0; b < 2; ++b) {
        const double c0 = cf(0x29c + b, 0), c1 = cf(0x29c + b, 1), k0 = cf(0x29a + b, 0), k1 = cf(0x29a + b, 1);
        if (std::fabs(2.0 * c0 + c1 - 1.0) > 1e-6 || std::fabs(2.0 * k0 + k1) > 1e-6 * std::fabs(k1)) return;
    }
    const uint32_t* img = r.image;
    auto u16 = [&](uint32_t q, int l) { return static_cast<uint32_t>(img[q * 4 + static_cast<uint32_t>(l)] & 0xffff); };
    const uint32_t common = u16(0, 0), lod01 = u16(0, 2), lod0 = u16(1, 0), recs = u16(1, 2);
    int32_t lo = 255, hi = 0;
    for (uint32_t k = 0; k < common + lod01 + lod0; ++k) {
        const uint32_t a = recs + 2 * k + 1;  // (the record's colour, integers)
        if (a >= kTfragImageQw) return;
        const int32_t w = static_cast<int32_t>(img[a * 4 + 3]);
        if (w < 0 || w > 255) return;
        lo = std::min(lo, w);
        hi = std::max(hi, w);
    }
    if (lo > hi) return;
    // (a mix's sum rounded may be a little under 1, its alpha one under: only where a band's factor is between its bounds. Past them
    // both -- the records' w all clear of the bands' ramps --, the factors are 0, 0.5 or 1 exactly and the alphas the records'; the
    // far starts mix nothing)
    bool exact = r.start == 0x006 || r.start == 0x00c || r.start == 0x014;
    double wl = 0, wh = 0;
    if (!exact && tfrag_w_bounds(r, wl, wh)) {
        exact = true;
        for (uint32_t b = 0; b < 2 && exact; ++b) {
            const double c0 = cf(0x29c + b, 0), k0 = cf(0x29a + b, 0);
            const double fa = c0 + k0 * wl, fb = c0 + k0 * wh;
            exact = (fa < -1e-3 && fb < -1e-3) || (fa > 0.5 + 1e-3 && fb > 0.5 + 1e-3);
        }
    }
    out.alpha_lo = static_cast<uint8_t>(exact || lo == 0 ? lo : lo - 1);
    out.alpha_hi = static_cast<uint8_t>(hi);
}
}  // namespace

bool tfrag_layout(const TfragRecord& r, TfragLayout& out) {
    out.groups.clear();
    out.nverts = out.ntris = 0;
    out.alpha_lo = 0, out.alpha_hi = 255;
    if (!tfrag_start_known(r.start) || (r.base != 0 && r.base != kTfragImageQw)) return false;
    const uint32_t* img = r.image;
    auto u16 = [&](uint32_t q, int l) { return static_cast<uint32_t>(img[q * 4 + static_cast<uint32_t>(l)] & 0xffff); };
    auto i16 = [&](uint32_t q, int l) { return static_cast<int32_t>(static_cast<int16_t>(img[q * 4 + static_cast<uint32_t>(l)] & 0xffff)); };
    // the tags as the GS reads them: the strips' PACKED ST RGBAQ XYZF2 with PRIM; the texture's five A+D
    const uint32_t* st = &r.consts[(0x292 - 0x290) * 4];
    const uint32_t* tt = &r.consts[(0x294 - 0x290) * 4];
    auto field = [](const uint32_t* t, int lo, int n) { return static_cast<uint32_t>(((static_cast<uint64_t>(t[1]) << 32 | t[0]) >> lo) & ((1ull << n) - 1)); };
    if (field(st, 46, 1) == 0 || field(st, 58, 2) != 0 || field(st, 60, 4) != 3 || (st[2] & 0xfff) != 0x412) return false;
    if (field(tt, 58, 2) != 0 || field(tt, 60, 4) != 1 || (tt[2] & 0xf) != 0xe || field(tt, 0, 15) != 5) return false;
    out.strip_prim = field(st, 47, 11);
    out.tex_pre = field(tt, 46, 1) != 0;
    out.tex_prim = field(tt, 47, 11);
    const uint32_t tex = u16(4, 3), strips = u16(4, 2);
    uint32_t si = strips;
    int32_t n = i16(si, 0) + 0x80;
    auto group = [&](int32_t tz) {
        TfragGroup g;
        g.tex = tex + static_cast<uint32_t>(tz);
        g.first_tri = out.ntris;
        if (g.tex + 5 > kTfragImageQw) return false;
        out.groups.push_back(g);
        return true;
    };
    if (si >= kTfragImageQw || !group(i16(si, 2))) return false;
    ++si;
    for (int guard = 0; guard < 4096; ++guard) {
        // (the GS's NLOOP: the count's 15 bits; the program's loop: the count)
        if (n <= 0 || n >= 0x8000) return false;
        out.nverts += static_cast<uint32_t>(n);
        if ((out.nverts - 1) / 4 >= kTfragImageQw) return false;
        const uint32_t t = n >= 3 ? static_cast<uint32_t>(n) - 2 : 0;
        out.ntris += t;
        out.groups.back().ntri += t;
        if (si >= kTfragImageQw) return false;
        const int32_t nx = i16(si, 0);
        if (nx > 0) {
            ++si;
            n = nx;
            continue;
        }
        const int32_t eop = i16(si, 1), tz = i16(si, 2);
        ++si;
        if (nx == 0) {
            tfrag_alpha_bounds(r, out);
            return true;
        }
        n = nx + 0x80;
        if ((eop >= 0 || tz >= 0) && !group(tz)) return false;
    }
    return false;
}

bool tfrag_w_bounds(const TfragRecord& r, double& lo, double& hi) {
    using vun::f_of;
    const uint32_t* img = r.image;
    auto u16 = [&](uint32_t q, int l) { return static_cast<uint32_t>(img[q * 4 + static_cast<uint32_t>(l)] & 0xffff); };
    const uint32_t common = u16(0, 0), lod01 = u16(0, 2), lod0 = u16(1, 0), recs = u16(1, 2);
    // the view's w lane (rows R0 R1 R2 T at +5..+8)
    const double R0 = f_of(img[5 * 4 + 3]), R1 = f_of(img[6 * 4 + 3]), R2 = f_of(img[7 * 4 + 3]), T = f_of(img[8 * 4 + 3]);
    bool any = false;
    for (uint32_t k = 0; k < common + lod01 + lod0; ++k) {
        const uint32_t a = recs + 2 * k;
        if (a >= kTfragImageQw) break;
        const double w = T + R0 * static_cast<int32_t>(img[a * 4]) + R1 * static_cast<int32_t>(img[a * 4 + 1]) + R2 * static_cast<int32_t>(img[a * 4 + 2]);
        lo = any ? std::min(lo, w) : w;
        hi = any ? std::max(hi, w) : w;
        any = true;
    }
    if (!any || !std::isfinite(lo) || !std::isfinite(hi)) return false;
    const double m = (std::fabs(lo) + std::fabs(hi)) * 1e-4 + 1e-30;
    lo -= m;
    hi += m;
    return lo > 0.0 || hi < 0.0;
}

bool tfrag_triangles(const TfragDraw& d, uint32_t group, uint64_t xyoff, bool flat, std::vector<gs::Vertex>& out, std::vector<uint8_t>* adc) {
    out.clear();
    if (adc != nullptr) adc->clear();
    thread_local std::vector<TfragPacket> pk;
    if (!tfrag_expand(d.r, pk)) return false;
    const float ox = static_cast<float>(xyoff & 0xffff), oy = static_cast<float>((xyoff >> 32) & 0xffff);
    int g = -1;
    gs::Vertex c;
    std::vector<gs::Vertex> sv;
    std::vector<uint8_t> sa;
    auto strip_end = [&] {
        if (g == static_cast<int>(group))
            for (size_t i = 0; i + 2 < sv.size(); ++i) {
                const size_t at = out.size();
                out.insert(out.end(), sv.begin() + static_cast<std::ptrdiff_t>(i), sv.begin() + static_cast<std::ptrdiff_t>(i) + 3);
                if (flat)
                    for (size_t k = at; k < at + 3; ++k) {
                        out[k].r = sv[i + 2].r;
                        out[k].g = sv[i + 2].g;
                        out[k].b = sv[i + 2].b;
                        out[k].a = sv[i + 2].a;
                    }
                if (adc != nullptr) adc->push_back(sa[i + 2]);
            }
        sv.clear();
        sa.clear();
    };
    for (const TfragPacket& p : pk) {
        for (size_t i = 0; i < p.part.size(); ++i) {
            const uint32_t* q = &p.q[i * 4];
            switch (p.part[i]) {
            case 0:  // a tag: the texture's (A+D) starts a group, a strip's starts a strip
                strip_end();
                if ((q[2] & 0xfff) != 0x412) ++g;
                break;
            case 2: {
                float f[3];
                std::memcpy(f, q, 12);
                c.s = f[0];
                c.t = f[1];
                c.q = f[2];
                break;
            }
            case 3:
                c.r = static_cast<uint8_t>(q[0]);
                c.g = static_cast<uint8_t>(q[1]);
                c.b = static_cast<uint8_t>(q[2]);
                c.a = static_cast<uint8_t>(q[3]);
                break;
            case 4: {
                gs::Vertex v = c;
                v.x = (static_cast<float>(q[0] & 0xffff) - ox) / 16.0f;
                v.y = (static_cast<float>(q[1] & 0xffff) - oy) / 16.0f;
                v.z = (q[2] >> 4) & 0xffffff;
                v.fog = static_cast<uint8_t>((q[3] >> 4) & 0xff);
                sv.push_back(v);
                sa.push_back(static_cast<uint8_t>((q[3] >> 15) & 1));
                break;
            }
            default: break;
            }
        }
    }
    strip_end();
    return true;
}

// ---- The check (mode 2) ----

namespace {
std::mutex g_check_mu;
uint64_t g_checked = 0, g_same = 0, g_diff = 0, g_refused = 0, g_qw = 0;
int g_printed = 0;
}  // namespace

void tfrag_check(const TfragRecord& r, const std::vector<std::vector<uint32_t>>& program) {
    std::vector<TfragPacket> mine;
    const bool ok = tfrag_expand(r, mine);
    std::lock_guard<std::mutex> lock(g_check_mu);
    ++g_checked;
    if (!ok) {
        ++g_refused;
        return;
    }
    bool same = mine.size() == program.size();
    size_t where_pk = 0, where_q = 0;
    for (size_t k = 0; same && k < mine.size(); ++k) {
        if (mine[k].q.size() != program[k].size()) {
            same = false;
            where_pk = k;
            where_q = std::min(mine[k].q.size(), program[k].size()) / 4;
            break;
        }
        for (size_t i = 0; i < mine[k].q.size(); ++i) {
            if (mine[k].part[i / 4] == 2 && i % 4 == 3) continue;  // (ST's w: the program's leftover)
            if (mine[k].q[i] != program[k][i]) {
                same = false;
                where_pk = k;
                where_q = i / 4;
                break;
            }
        }
        g_qw += mine[k].q.size() / 4;
    }
    if (same) {
        ++g_same;
        return;
    }
    ++g_diff;
    if (g_printed++ < 8) {
        std::fprintf(stderr, "[mrp-tfrag] start 0x%03x base 0x%03x: packets %zu (program %zu)", r.start, r.base, mine.size(), program.size());
        if (where_pk < mine.size() && where_pk < program.size()) {
            const auto& a = mine[where_pk];
            const auto& b = program[where_pk];
            std::fprintf(stderr, ", packet %zu (%zu qw, program %zu): first difference at qw %zu (part %d)", where_pk, a.q.size() / 4, b.size() / 4, where_q,
                         where_q < a.part.size() ? a.part[where_q] : -1);
            if (where_q * 4 + 3 < a.q.size() && where_q * 4 + 3 < b.size())
                std::fprintf(stderr, ": mine %08x %08x %08x %08x, program %08x %08x %08x %08x", a.q[where_q * 4], a.q[where_q * 4 + 1], a.q[where_q * 4 + 2],
                             a.q[where_q * 4 + 3], b[where_q * 4], b[where_q * 4 + 1], b[where_q * 4 + 2], b[where_q * 4 + 3]);
        }
        std::fprintf(stderr, "\n");
    }
}

void tfrag_check_report() {
    std::lock_guard<std::mutex> lock(g_check_mu);
    if (g_checked == 0) return;
    std::fprintf(stderr, "[mrp-tfrag] %llu starts checked: %llu the same (%llu quadwords), %llu differing, %llu not expanded\n",
                 static_cast<unsigned long long>(g_checked), static_cast<unsigned long long>(g_same), static_cast<unsigned long long>(g_qw),
                 static_cast<unsigned long long>(g_diff), static_cast<unsigned long long>(g_refused));
}

}  // namespace rac2::mrp
