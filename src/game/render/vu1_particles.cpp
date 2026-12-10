// The particle program's batch draw, by hand (docs/plan.md, rule 2; runtime/mrp/fx_particles.h): VU1, program fe3067f86e1fab03
// (micro image 9c64d89c6204c25c, .vutext + 0x10d8, uploaded by particles_draw: level 1's 0x325b58), start 0x15 (micro 0x015..0x0dd).
// Proved by RAC2_VU1_HAND_VERIFY=1 against the generated port of the original.
//
// particles_draw sends its particles in batches of records (unpacked at the double buffer vi15: 0x000 / 0x200 in turn); each
// record's first quadword is its place, its w the record's kind; the first record's third quadword's w the batch's size in
// quadwords. Start 0 (still the generated port) loads the constants: vf28..31 the projection's rows, vf25.x the depth scale
// Q is worked out from, vf26 the screen's centre (and Z's offset), vf27 the billboards' aspect, vf21..24 the corners' STQ,
// vf15..18 the four kinds' GIF tags, vf19 / vf20 their A+D writes (ALPHA, TEX0). Start 0x15 writes one GIF packet per record at
// vi15 + 0x80 on and kicks the batch's packets at once, the last tag's EOP set.
//
// The VU's arithmetic exactly (vu_lanes.h): operands clamped, IEEE single rounding, no fused multiply-add, results clamped; the
// registers left as the program leaves them (the lanes it does not write kept). With the MRP's 2D reader the particles are handed
// on (mrp::g_particle_sink) instead of their packet: the data memory's output buffer is not written then.
#include "game/ports.h"
#include "game/vu_lanes.h"

#include <runtime/mrp/fx_particles.h>
#include <runtime/vu/vu1.h>

#include <cstring>
#include <vector>

namespace rac2::game {

namespace {

using namespace vl;

inline I4 R(const VUState& s, int r) { return ldv(s.vf[r]); }
inline void W(VUState& s, int r, I4 v) { stv(s.vf[r], v); }
inline I4 mem(const VUState& s, uint32_t a) { return _mm_load_si128(reinterpret_cast<const __m128i*>(&s.mem[(a & 0x3ff) * 16])); }
inline int16_t mtir(uint32_t u) { return static_cast<int16_t>(u & 0xffff); }
inline uint32_t mfir(int16_t v) { return static_cast<uint32_t>(static_cast<int32_t>(v)); }
inline int16_t ilw(const VUState& s, uint32_t a, int lane) {
    uint32_t w;
    std::memcpy(&w, &s.mem[(a & 0x3ff) * 16 + 4 * lane], 4);
    return mtir(w);
}

// FTOI4 on the four lanes
inline I4 ftoi4(I4 v) {
    alignas(16) uint32_t u[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(u), v);
    for (uint32_t& x : u) x = vun::ftoi(x, 16.0f);
    return _mm_load_si128(reinterpret_cast<const __m128i*>(u));
}

// a place projected: MULAw.xyzw ACC, vf31, vf0w; MADDAx ACC, vf28, x; MADDAy ACC, vf29, y; MADDz d, vf30, z
inline I4 project(const VUState& s, I4 x, I4 y, I4 z) {
    const I4 one = splat(0x3f800000u);
    I4 acc = mul(R(s, 31), one);
    acc = madd(acc, R(s, 28), x);
    acc = madd(acc, R(s, 29), y);
    return madd(acc, R(s, 30), z);
}

// DIV Q, vf25x, w (the EFU's Q as MULq reads it); Q left in the state as the last division leaves it
inline I4 div_q(VUState& s, uint32_t w) {
    vun::vdiv(s, lane<0>(R(s, 25)), w);
    return vun::vq(s.q);
}

// the GIF tags the batch's packets start with, as start 0 loads them (NLOOP 1, PRE, PACKED): their registers
constexpr uint64_t kRegs[4] = {0x00000424242421eeull, 0x00412412412412eeull, 0x000000000004141eull, 0x00004242142421eeull};
constexpr uint32_t kNreg[4] = {11, 14, 5, 12};
bool tags_known(const VUState& s) {
    for (int k = 0; k < 4; ++k) {
        const VUVector& t = s.vf[15 + k];
        const uint64_t lo = t.u[0] | static_cast<uint64_t>(t.u[1]) << 32, hi = t.u[2] | static_cast<uint64_t>(t.u[3]) << 32;
        if ((lo & 0x7fff) != 1 || ((lo >> 46) & 1) == 0 || ((lo >> 58) & 3) != 0 || (lo >> 60) != kNreg[k] || hi != kRegs[k]) return false;
    }
    return true;
}

// one record's packet, as the quadwords the program stores (`n` of them), then written at vi1 or handed on as a particle
struct Out {
    alignas(16) uint32_t q[15][4];
    void put(int i, I4 v) { _mm_store_si128(reinterpret_cast<__m128i*>(q[i]), v); }
};

mrp::FxParticle particle_of(int kind, const Out& o) {
    mrp::FxParticle p;
    p.kind = kind;
    p.prim = ((o.q[0][0] | static_cast<uint64_t>(o.q[0][1]) << 32) >> 47) & 0x7ff;
    p.alpha = o.q[1][0] | static_cast<uint64_t>(o.q[1][1]) << 32;
    p.alpha_reg = o.q[1][2] & 0xff;
    auto copy = [](uint32_t* d, const uint32_t* s) { std::memcpy(d, s, 16); };
    switch (kind) {
    case 0:  // ALPHA, TEX0, RGBAQ, (ST, XYZF2) x 4
        p.tex0 = o.q[2][0] | static_cast<uint64_t>(o.q[2][1]) << 32, p.tex0_reg = o.q[2][2] & 0xff;
        copy(p.rgba[0], o.q[3]);
        for (int i = 0; i < 4; ++i) copy(p.st[i], o.q[4 + 2 * i]), copy(p.xyz[i], o.q[5 + 2 * i]);
        break;
    case 1:  // ALPHA, TEX0, (ST, RGBAQ, XYZF2) x 4: one colour
        p.tex0 = o.q[2][0] | static_cast<uint64_t>(o.q[2][1]) << 32, p.tex0_reg = o.q[2][2] & 0xff;
        copy(p.rgba[0], o.q[4]);
        for (int i = 0; i < 4; ++i) copy(p.st[i], o.q[3 + 3 * i]), copy(p.xyz[i], o.q[5 + 3 * i]);
        break;
    case -1:  // ALPHA, (RGBAQ, XYZF2) x 2
        copy(p.rgba[0], o.q[2]), copy(p.xyz[0], o.q[3]);
        copy(p.rgba[1], o.q[4]), copy(p.xyz[1], o.q[5]);
        break;
    default:  // (-2) ALPHA, TEX0, RGBAQ, (ST, XYZF2) x 2, RGBAQ, (ST, XYZF2) x 2
        p.tex0 = o.q[2][0] | static_cast<uint64_t>(o.q[2][1]) << 32, p.tex0_reg = o.q[2][2] & 0xff;
        copy(p.rgba[0], o.q[3]), copy(p.st[0], o.q[4]), copy(p.xyz[0], o.q[5]), copy(p.st[1], o.q[6]), copy(p.xyz[1], o.q[7]);
        copy(p.rgba[1], o.q[8]), copy(p.st[2], o.q[9]), copy(p.xyz[2], o.q[10]), copy(p.st[3], o.q[11]), copy(p.xyz[3], o.q[12]);
        break;
    }
    return p;
}

// The batch at the next buffer: its records drawn; `out` the particles (null: their packets written into the data memory)
void batch(VUState& s, std::vector<mrp::FxParticle>* out) {
    const I4 vf0 = R(s, 0);
    const I4 w_one = add(vf0, bc<0>(vf0));  // (ADDx.w d, vf0, vf0x: w 1)
    s.vi[15] = static_cast<int16_t>((s.vi[15] + 0x200) & s.vi[14]);
    s.vi[12] = ilw(s, s.vi[15] + 2, 3);
    s.vi[9] = ilw(s, s.vi[15], 3);
    W(s, 1, mem(s, s.vi[15]));
    s.vi[10] = s.vi[15];
    s.vi[11] = static_cast<int16_t>(s.vi[15] + 0x80);
    s.vi[13] = static_cast<int16_t>(s.vi[15] + 0x80);
    s.vi[12] = static_cast<int16_t>(s.vi[12] + s.vi[10]);
    Out o;
    do {
        const uint32_t r = static_cast<uint16_t>(s.vi[10]);
        W(s, 14, mem(s, r + 2));
        int kind, n;
        if (s.vi[9] == 0) {  // a billboard (0x01f)
            kind = 0, n = 12;
            W(s, 13, mem(s, r + 1));
            W(s, 20, lanes<3>(R(s, 20), mem(s, r + 3)));
            s.vi[10] = static_cast<int16_t>(s.vi[10] + 4);
            s.vi[1] = s.vi[11];
            s.vi[11] = static_cast<int16_t>(s.vi[11] + 12);
            const I4 v1 = R(s, 1), v14 = R(s, 14), v27 = R(s, 27), v26 = R(s, 26);
            W(s, 2, project(s, bc<0>(v1), bc<1>(v1), bc<2>(v1)));
            W(s, 11, lanes<3>(R(s, 11), mul(v27, v14)));
            s.vi[2] = mtir(lane<2>(v14));
            W(s, 12, lanes<2>(R(s, 12), mul(v27, bc<0>(v14))));
            W(s, 12, lanes<1>(R(s, 12), sub(vf0, bc<1>(v14))));
            const I4 q = div_q(s, lane<3>(R(s, 2)));
            W(s, 19, lanes<1>(R(s, 19), splat(mfir(s.vi[2]))));
            I4 c5 = add(v26, R(s, 11)), c8 = sub(v26, R(s, 11)), c6 = add(v26, R(s, 12)), c7 = sub(v26, R(s, 12));
            const I4 p = lanes<7>(R(s, 2), mul(R(s, 2), q));
            W(s, 2, p);
            c5 = ftoi4(lanes<7>(c5, add(c5, p))), c6 = ftoi4(lanes<7>(c6, add(c6, p))), c7 = ftoi4(lanes<7>(c7, add(c7, p))), c8 = ftoi4(lanes<7>(c8, add(c8, p)));
            W(s, 5, c5), W(s, 6, c6), W(s, 7, c7), W(s, 8, c8);
            W(s, 1, mem(s, s.vi[10]));
            s.vi[2] = -0x7fff;
            s.vi[9] = mtir(lane<3>(R(s, 1)));
            o.put(0, R(s, 15)), o.put(1, R(s, 19)), o.put(2, R(s, 20)), o.put(3, R(s, 13));
            o.put(4, R(s, 21)), o.put(5, c5), o.put(6, R(s, 22)), o.put(7, c6), o.put(8, R(s, 23)), o.put(9, c7), o.put(10, R(s, 24)), o.put(11, c8);
        } else if (s.vi[9] > 0) {  // a quad in the world (0x041)
            kind = 1, n = 15;
            W(s, 13, mem(s, r + 1));
            W(s, 20, lanes<3>(R(s, 20), mem(s, r + 3)));
            s.vi[10] = static_cast<int16_t>(s.vi[10] + 5);
            const I4 v1 = R(s, 1), v14 = R(s, 14);
            W(s, 2, lanes<3>(R(s, 2), add(v1, v14)));
            W(s, 5, lanes<3>(R(s, 5), sub(v1, v14)));
            W(s, 3, lanes<1>(R(s, 3), sub(v1, bc<1>(v14))));
            W(s, 4, lanes<1>(R(s, 4), add(v1, bc<1>(v14))));
            W(s, 3, lanes<2>(R(s, 3), add(v1, bc<0>(v14))));
            W(s, 4, lanes<2>(R(s, 4), sub(v1, bc<0>(v14))));
            s.vi[2] = mtir(lane<2>(v14));
            s.vi[1] = s.vi[11];
            s.vi[11] = static_cast<int16_t>(s.vi[11] + 15);
            W(s, 19, lanes<1>(R(s, 19), splat(mfir(s.vi[2]))));
            const I4 z = bc<2>(v1);
            W(s, 2, project(s, bc<0>(R(s, 2)), bc<1>(R(s, 2)), z));
            W(s, 3, project(s, bc<0>(R(s, 3)), bc<1>(R(s, 3)), z));
            const I4 q2 = div_q(s, lane<3>(R(s, 2)));
            W(s, 4, project(s, bc<0>(R(s, 4)), bc<1>(R(s, 4)), z));
            W(s, 6, lanes<7>(R(s, 6), mul(R(s, 21), q2)));
            W(s, 2, lanes<7>(R(s, 2), mul(R(s, 2), q2)));
            const I4 q3 = div_q(s, lane<3>(R(s, 3)));
            W(s, 5, project(s, bc<0>(R(s, 5)), bc<1>(R(s, 5)), z));
            W(s, 7, lanes<7>(R(s, 7), mul(R(s, 22), q3)));
            W(s, 3, lanes<7>(R(s, 3), mul(R(s, 3), q3)));
            const I4 q4 = div_q(s, lane<3>(R(s, 4)));
            W(s, 8, lanes<7>(R(s, 8), mul(R(s, 23), q4)));
            W(s, 4, lanes<7>(R(s, 4), mul(R(s, 4), q4)));
            const I4 q5 = div_q(s, lane<3>(R(s, 5)));
            for (int v = 2; v <= 5; ++v) W(s, v, lanes<8>(R(s, v), w_one));
            W(s, 9, lanes<7>(R(s, 9), mul(R(s, 24), q5)));
            W(s, 5, lanes<7>(R(s, 5), mul(R(s, 5), q5)));
            W(s, 1, mem(s, s.vi[10]));
            const I4 v26 = R(s, 26);
            for (int v = 2; v <= 5; ++v) W(s, v, ftoi4(lanes<7>(R(s, v), add(R(s, v), v26))));
            s.vi[2] = -0x7fff;
            s.vi[9] = mtir(lane<3>(R(s, 1)));
            o.put(0, R(s, 16)), o.put(1, R(s, 19)), o.put(2, R(s, 20));
            for (int c = 0; c < 4; ++c) o.put(3 + 3 * c, R(s, 6 + c)), o.put(4 + 3 * c, R(s, 13)), o.put(5 + 3 * c, R(s, 2 + c));
        } else if (s.vi[9] != s.vi[8]) {  // a line (0x081)
            kind = -1, n = 6;
            W(s, 13, mem(s, r + 1));
            s.vi[1] = s.vi[11];
            s.vi[11] = static_cast<int16_t>(s.vi[11] + 6);
            s.vi[2] = 0x44;
            const I4 v1 = R(s, 1), v14 = R(s, 14);
            W(s, 3, project(s, bc<0>(v1), bc<1>(v1), bc<2>(v1)));
            W(s, 4, project(s, bc<0>(v14), bc<1>(v14), bc<2>(v14)));
            const I4 q3 = div_q(s, lane<3>(R(s, 3)));
            W(s, 3, lanes<8>(R(s, 3), w_one));
            W(s, 14, mem(s, r + 3));
            W(s, 19, lanes<1>(R(s, 19), splat(mfir(s.vi[2]))));
            s.vi[10] = static_cast<int16_t>(s.vi[10] + 4);
            W(s, 3, lanes<7>(R(s, 3), mul(R(s, 3), q3)));
            const I4 q4 = div_q(s, lane<3>(R(s, 4)));
            W(s, 4, lanes<8>(R(s, 4), w_one));
            W(s, 4, lanes<7>(R(s, 4), mul(R(s, 4), q4)));
            W(s, 1, mem(s, s.vi[10]));
            const I4 v26 = R(s, 26);
            for (int v = 3; v <= 4; ++v) W(s, v, ftoi4(lanes<7>(R(s, v), add(R(s, v), v26))));
            s.vi[9] = mtir(lane<3>(R(s, 1)));
            s.vi[2] = -0x7fff;
            o.put(0, R(s, 17)), o.put(1, R(s, 19)), o.put(2, R(s, 13)), o.put(3, R(s, 3)), o.put(4, R(s, 14)), o.put(5, R(s, 4));
        } else {  // a streak (0x0a6)
            kind = -2, n = 13;
            W(s, 13, mem(s, r + 1));
            s.vi[1] = s.vi[11];
            const I4 v1 = R(s, 1);
            I4 v14 = R(s, 14);
            W(s, 2, lanes<7>(R(s, 2), add(v1, v14)));
            W(s, 3, lanes<7>(R(s, 3), sub(v1, v14)));
            W(s, 20, lanes<3>(R(s, 20), mem(s, r + 5)));
            s.vi[2] = ilw(s, r + 5, 2);
            v14 = lanes<7>(v14, mul(v14, bc<3>(R(s, 13))));
            W(s, 14, v14);
            W(s, 2, project(s, bc<0>(R(s, 2)), bc<1>(R(s, 2)), bc<2>(R(s, 2))));
            W(s, 4, lanes<7>(R(s, 4), add(R(s, 13), v14)));
            W(s, 5, lanes<7>(R(s, 5), sub(R(s, 13), v14)));
            s.vi[11] = static_cast<int16_t>(s.vi[11] + 13);
            W(s, 19, lanes<1>(R(s, 19), splat(mfir(s.vi[2]))));
            W(s, 3, project(s, bc<0>(R(s, 3)), bc<1>(R(s, 3)), bc<2>(R(s, 3))));
            const I4 q2 = div_q(s, lane<3>(R(s, 2)));
            W(s, 13, mem(s, r + 3));
            W(s, 4, project(s, bc<0>(R(s, 4)), bc<1>(R(s, 4)), bc<2>(R(s, 4))));
            W(s, 14, mem(s, r + 4));
            s.vi[10] = static_cast<int16_t>(s.vi[10] + 6);
            W(s, 2, lanes<7>(R(s, 2), mul(R(s, 2), q2)));
            const I4 q3 = div_q(s, lane<3>(R(s, 3)));
            W(s, 5, project(s, bc<0>(R(s, 5)), bc<1>(R(s, 5)), bc<2>(R(s, 5))));
            W(s, 3, lanes<7>(R(s, 3), mul(R(s, 3), q3)));
            const I4 q4 = div_q(s, lane<3>(R(s, 4)));
            W(s, 4, lanes<7>(R(s, 4), mul(R(s, 4), q4)));
            const I4 q5 = div_q(s, lane<3>(R(s, 5)));
            for (int v = 2; v <= 5; ++v) W(s, v, lanes<8>(R(s, v), w_one));
            W(s, 5, lanes<7>(R(s, 5), mul(R(s, 5), q5)));
            W(s, 1, mem(s, s.vi[10]));
            const I4 v26 = R(s, 26);
            for (int v = 2; v <= 5; ++v) W(s, v, ftoi4(lanes<7>(R(s, v), add(R(s, v), v26))));
            s.vi[2] = -0x7fff;
            s.vi[9] = mtir(lane<3>(R(s, 1)));
            o.put(0, R(s, 18)), o.put(1, R(s, 19)), o.put(2, R(s, 20)), o.put(3, R(s, 13)), o.put(4, R(s, 21)), o.put(5, R(s, 2)), o.put(6, R(s, 22));
            o.put(7, R(s, 3)), o.put(8, R(s, 14)), o.put(9, R(s, 23)), o.put(10, R(s, 4)), o.put(11, R(s, 24)), o.put(12, R(s, 5));
        }
        if (out != nullptr) {
            out->push_back(particle_of(kind, o));
        } else {
            const uint32_t at = static_cast<uint16_t>(s.vi[1]);
            for (int i = 0; i < n; ++i) std::memcpy(&s.mem[((at + i) & 0x3ff) * 16], o.q[i], 16);
        }
    } while (s.vi[10] != s.vi[12]);
    // the last tag's EOP (ISW.x vi2, 0(vi1): NLOOP 1 | EOP)
    if (out == nullptr) {
        const uint32_t w = static_cast<uint16_t>(s.vi[2]);
        std::memcpy(&s.mem[(static_cast<uint16_t>(s.vi[1]) & 0x3ff) * 16], &w, 4);
    }
}

}  // namespace

// orig: (vu1) program fe3067f86e1fab03 (micro image 9c64d89c6204c25c), start 0x015 (0x015..0x0dd)
bool vu1_particles(VUState& s, const std::function<void(uint32_t)>& kick) {
    const int mode = mrp::fx_particles_mode();
    if (mode == 0 || !tags_known(s)) return false;
    thread_local std::vector<mrp::FxParticle> parts;
    if (mrp::g_particle_sink != nullptr) {
        parts.clear();
        if (mode == 2) {  // (the check: worked out on a copy, the program run for the kick it is compared with)
            thread_local VUState copy;
            copy = s;
            batch(copy, &parts);
            mrp::g_particle_sink(parts.data(), static_cast<uint32_t>(parts.size()), true);
            return false;
        }
        batch(s, &parts);
        mrp::g_particle_sink(parts.data(), static_cast<uint32_t>(parts.size()), false);
        return true;
    }
    batch(s, nullptr);
    kick(static_cast<uint16_t>(s.vi[13]));
    return true;
}

}  // namespace rac2::game
