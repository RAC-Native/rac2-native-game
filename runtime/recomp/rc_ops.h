// The R5900 instructions as the recompiled code runs them (ADR 1): one inline function per instruction form,
// called by the generated code with constant register numbers and immediates, so the compiler folds each call
// to a few host instructions. Semantics: the EE Core Instruction Set Manual; the PS2 FPU rules (no Inf / NaN,
// denormals flushed, add / sub / mul chopped with the host's rounding mode, div / sqrt to nearest) as in
// ee_interpreter.cpp, the oracle the generated code is checked against.
#ifndef RAC2_RUNTIME_RECOMP_RC_OPS_H
#define RAC2_RUNTIME_RECOMP_RC_OPS_H

#include <runtime/recomp/rc_runtime.h>
#include <runtime/ee/ps2_fpu.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rac2::rc {

// --- registers ------------------------------------------------------------------------------------------------
RC_INLINE uint64_t sx32(uint32_t v) { return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(v))); }
RC_INLINE uint64_t D(const Ctx& c, int r) { return c.gpr[r].lo; }
RC_INLINE int64_t SD(const Ctx& c, int r) { return static_cast<int64_t>(c.gpr[r].lo); }
RC_INLINE uint32_t W(const Ctx& c, int r) { return static_cast<uint32_t>(c.gpr[r].lo); }
RC_INLINE int32_t SW(const Ctx& c, int r) { return static_cast<int32_t>(c.gpr[r].lo); }
RC_INLINE void setw(Ctx& c, int r, uint32_t v) { if (r != 0) c.gpr[r].lo = sx32(v); }
RC_INLINE void setd(Ctx& c, int r, uint64_t v) { if (r != 0) c.gpr[r].lo = v; }
RC_INLINE void setq(Ctx& c, int r, u128 v) { if (r != 0) c.gpr[r] = v; }
RC_INLINE uint32_t EA(const Ctx& c, int rs, int32_t off) { return W(c, rs) + static_cast<uint32_t>(off); }

// --- branch conditions ----------------------------------------------------------------------------------------
RC_INLINE bool B_EQ(const Ctx& c, int s, int t) { return D(c, s) == D(c, t); }
RC_INLINE bool B_NE(const Ctx& c, int s, int t) { return D(c, s) != D(c, t); }
RC_INLINE bool B_LEZ(const Ctx& c, int s) { return SD(c, s) <= 0; }
RC_INLINE bool B_GTZ(const Ctx& c, int s) { return SD(c, s) > 0; }
RC_INLINE bool B_LTZ(const Ctx& c, int s) { return SD(c, s) < 0; }
RC_INLINE bool B_GEZ(const Ctx& c, int s) { return SD(c, s) >= 0; }
RC_INLINE bool B_C1(const Ctx& c) { return c.fcr_c; }
RC_INLINE bool B_C0(const Ctx&) { return true; }  // CPCOND0: the DMA channels are done (they run synchronously)

// --- SPECIAL --------------------------------------------------------------------------------------------------
RC_INLINE void I_SLL(Ctx& c, int d, int t, int sa) { setw(c, d, W(c, t) << sa); }
RC_INLINE void I_SRL(Ctx& c, int d, int t, int sa) { setw(c, d, W(c, t) >> sa); }
RC_INLINE void I_SRA(Ctx& c, int d, int t, int sa) { setw(c, d, static_cast<uint32_t>(SW(c, t) >> sa)); }
RC_INLINE void I_SLLV(Ctx& c, int d, int t, int s) { setw(c, d, W(c, t) << (D(c, s) & 31)); }
RC_INLINE void I_SRLV(Ctx& c, int d, int t, int s) { setw(c, d, W(c, t) >> (D(c, s) & 31)); }
RC_INLINE void I_SRAV(Ctx& c, int d, int t, int s) { setw(c, d, static_cast<uint32_t>(SW(c, t) >> (D(c, s) & 31))); }
RC_INLINE void I_MOVZ(Ctx& c, int d, int s, int t) { if (D(c, t) == 0) setd(c, d, D(c, s)); }
RC_INLINE void I_MOVN(Ctx& c, int d, int s, int t) { if (D(c, t) != 0) setd(c, d, D(c, s)); }
RC_INLINE void I_MFHI(Ctx& c, int d) { setd(c, d, c.hi.lo); }
RC_INLINE void I_MTHI(Ctx& c, int s) { c.hi.lo = D(c, s); }
RC_INLINE void I_MFLO(Ctx& c, int d) { setd(c, d, c.lo.lo); }
RC_INLINE void I_MTLO(Ctx& c, int s) { c.lo.lo = D(c, s); }
RC_INLINE void I_DSLLV(Ctx& c, int d, int t, int s) { setd(c, d, D(c, t) << (D(c, s) & 63)); }
RC_INLINE void I_DSRLV(Ctx& c, int d, int t, int s) { setd(c, d, D(c, t) >> (D(c, s) & 63)); }
RC_INLINE void I_DSRAV(Ctx& c, int d, int t, int s) { setd(c, d, static_cast<uint64_t>(SD(c, t) >> (D(c, s) & 63))); }
// (R5900: MULT / MULTU also write rd with LO)
RC_INLINE void mul_to(Ctx& c, int pipe, int d, uint64_t p) {
    uint64_t& L = pipe ? c.lo.hi : c.lo.lo;
    uint64_t& H = pipe ? c.hi.hi : c.hi.lo;
    L = sx32(static_cast<uint32_t>(p));
    H = sx32(static_cast<uint32_t>(p >> 32));
    setd(c, d, L);
}
RC_INLINE void I_MULT(Ctx& c, int d, int s, int t) { mul_to(c, 0, d, static_cast<uint64_t>(static_cast<int64_t>(SW(c, s)) * SW(c, t))); }
RC_INLINE void I_MULTU(Ctx& c, int d, int s, int t) { mul_to(c, 0, d, static_cast<uint64_t>(W(c, s)) * W(c, t)); }
RC_INLINE void I_MULT1(Ctx& c, int d, int s, int t) { mul_to(c, 1, d, static_cast<uint64_t>(static_cast<int64_t>(SW(c, s)) * SW(c, t))); }
RC_INLINE void I_MULTU1(Ctx& c, int d, int s, int t) { mul_to(c, 1, d, static_cast<uint64_t>(W(c, s)) * W(c, t)); }
RC_INLINE void div_to(Ctx& c, int pipe, int32_t a, int32_t b) {
    uint64_t& L = pipe ? c.lo.hi : c.lo.lo;
    uint64_t& H = pipe ? c.hi.hi : c.hi.lo;
    if (b == 0) { L = sx32(a >= 0 ? 0xffffffffu : 1u); H = sx32(static_cast<uint32_t>(a)); }
    else if (a == INT32_MIN && b == -1) { L = sx32(static_cast<uint32_t>(INT32_MIN)); H = 0; }
    else { L = sx32(static_cast<uint32_t>(a / b)); H = sx32(static_cast<uint32_t>(a % b)); }
}
RC_INLINE void divu_to(Ctx& c, int pipe, uint32_t a, uint32_t b) {
    uint64_t& L = pipe ? c.lo.hi : c.lo.lo;
    uint64_t& H = pipe ? c.hi.hi : c.hi.lo;
    if (b == 0) { L = sx32(0xffffffffu); H = sx32(a); }
    else { L = sx32(a / b); H = sx32(a % b); }
}
RC_INLINE void I_DIV(Ctx& c, int s, int t) { div_to(c, 0, SW(c, s), SW(c, t)); }
RC_INLINE void I_DIVU(Ctx& c, int s, int t) { divu_to(c, 0, W(c, s), W(c, t)); }
RC_INLINE void I_DIV1(Ctx& c, int s, int t) { div_to(c, 1, SW(c, s), SW(c, t)); }
RC_INLINE void I_DIVU1(Ctx& c, int s, int t) { divu_to(c, 1, W(c, s), W(c, t)); }
RC_INLINE void I_ADD(Ctx& c, int d, int s, int t) { setw(c, d, W(c, s) + W(c, t)); }  // (no overflow trap)
RC_INLINE void I_ADDU(Ctx& c, int d, int s, int t) { setw(c, d, W(c, s) + W(c, t)); }
RC_INLINE void I_SUB(Ctx& c, int d, int s, int t) { setw(c, d, W(c, s) - W(c, t)); }
RC_INLINE void I_SUBU(Ctx& c, int d, int s, int t) { setw(c, d, W(c, s) - W(c, t)); }
RC_INLINE void I_AND(Ctx& c, int d, int s, int t) { setd(c, d, D(c, s) & D(c, t)); }
RC_INLINE void I_OR(Ctx& c, int d, int s, int t) { setd(c, d, D(c, s) | D(c, t)); }
RC_INLINE void I_XOR(Ctx& c, int d, int s, int t) { setd(c, d, D(c, s) ^ D(c, t)); }
RC_INLINE void I_NOR(Ctx& c, int d, int s, int t) { setd(c, d, ~(D(c, s) | D(c, t))); }
RC_INLINE void I_MFSA(Ctx& c, int d) { setd(c, d, c.sa); }
RC_INLINE void I_MTSA(Ctx& c, int s) { c.sa = D(c, s) & 15; }
RC_INLINE void I_SLT(Ctx& c, int d, int s, int t) { setd(c, d, SD(c, s) < SD(c, t) ? 1 : 0); }
RC_INLINE void I_SLTU(Ctx& c, int d, int s, int t) { setd(c, d, D(c, s) < D(c, t) ? 1 : 0); }
RC_INLINE void I_DADD(Ctx& c, int d, int s, int t) { setd(c, d, D(c, s) + D(c, t)); }
RC_INLINE void I_DADDU(Ctx& c, int d, int s, int t) { setd(c, d, D(c, s) + D(c, t)); }
RC_INLINE void I_DSUB(Ctx& c, int d, int s, int t) { setd(c, d, D(c, s) - D(c, t)); }
RC_INLINE void I_DSUBU(Ctx& c, int d, int s, int t) { setd(c, d, D(c, s) - D(c, t)); }
RC_INLINE void I_DSLL(Ctx& c, int d, int t, int sa) { setd(c, d, D(c, t) << sa); }
RC_INLINE void I_DSRL(Ctx& c, int d, int t, int sa) { setd(c, d, D(c, t) >> sa); }
RC_INLINE void I_DSRA(Ctx& c, int d, int t, int sa) { setd(c, d, static_cast<uint64_t>(SD(c, t) >> sa)); }
RC_INLINE void I_DSLL32(Ctx& c, int d, int t, int sa) { setd(c, d, D(c, t) << (sa + 32)); }
RC_INLINE void I_DSRL32(Ctx& c, int d, int t, int sa) { setd(c, d, D(c, t) >> (sa + 32)); }
RC_INLINE void I_DSRA32(Ctx& c, int d, int t, int sa) { setd(c, d, static_cast<uint64_t>(SD(c, t) >> (sa + 32))); }

// --- REGIMM / immediates ----------------------------------------------------------------------------------------
// MTSAB / MTSAH: SA = (rs XOR imm), in bytes (EE manual; PCSX2 alike)
RC_INLINE void I_MTSAB(Ctx& c, int s, uint32_t imm) { c.sa = (W(c, s) & 15) ^ (imm & 15); }
RC_INLINE void I_MTSAH(Ctx& c, int s, uint32_t imm) { c.sa = ((W(c, s) & 7) ^ (imm & 7)) * 2; }
RC_INLINE void I_ADDI(Ctx& c, int t, int s, int32_t i) { setw(c, t, W(c, s) + static_cast<uint32_t>(i)); }
RC_INLINE void I_ADDIU(Ctx& c, int t, int s, int32_t i) { setw(c, t, W(c, s) + static_cast<uint32_t>(i)); }
RC_INLINE void I_SLTI(Ctx& c, int t, int s, int32_t i) { setd(c, t, SD(c, s) < static_cast<int64_t>(i) ? 1 : 0); }
RC_INLINE void I_SLTIU(Ctx& c, int t, int s, int32_t i) { setd(c, t, D(c, s) < static_cast<uint64_t>(static_cast<int64_t>(i)) ? 1 : 0); }
RC_INLINE void I_ANDI(Ctx& c, int t, int s, uint32_t i) { setd(c, t, D(c, s) & i); }
RC_INLINE void I_ORI(Ctx& c, int t, int s, uint32_t i) { setd(c, t, D(c, s) | i); }
RC_INLINE void I_XORI(Ctx& c, int t, int s, uint32_t i) { setd(c, t, D(c, s) ^ i); }
RC_INLINE void I_LUI(Ctx& c, int t, uint32_t i) { setw(c, t, i << 16); }
RC_INLINE void I_DADDI(Ctx& c, int t, int s, int32_t i) { setd(c, t, D(c, s) + static_cast<uint64_t>(static_cast<int64_t>(i))); }
RC_INLINE void I_DADDIU(Ctx& c, int t, int s, int32_t i) { setd(c, t, D(c, s) + static_cast<uint64_t>(static_cast<int64_t>(i))); }

// --- loads / stores ---------------------------------------------------------------------------------------------
RC_INLINE void I_LB(Ctx& c, int t, int s, int32_t o) { const auto v = rd<int8_t>(EA(c, s, o)); setd(c, t, static_cast<uint64_t>(static_cast<int64_t>(v))); }
RC_INLINE void I_LBU(Ctx& c, int t, int s, int32_t o) { const auto v = rd<uint8_t>(EA(c, s, o)); setd(c, t, v); }
RC_INLINE void I_LH(Ctx& c, int t, int s, int32_t o) { const auto v = rd<int16_t>(EA(c, s, o)); setd(c, t, static_cast<uint64_t>(static_cast<int64_t>(v))); }
RC_INLINE void I_LHU(Ctx& c, int t, int s, int32_t o) { const auto v = rd<uint16_t>(EA(c, s, o)); setd(c, t, v); }
RC_INLINE void I_LW(Ctx& c, int t, int s, int32_t o) { const auto v = rd<uint32_t>(EA(c, s, o)); setw(c, t, v); }
RC_INLINE void I_LWU(Ctx& c, int t, int s, int32_t o) { const auto v = rd<uint32_t>(EA(c, s, o)); setd(c, t, v); }
RC_INLINE void I_LD(Ctx& c, int t, int s, int32_t o) { const auto v = rd<uint64_t>(EA(c, s, o)); setd(c, t, v); }
RC_INLINE void I_LQ(Ctx& c, int t, int s, int32_t o) { const u128 v = rd128(EA(c, s, o) & ~15u); setq(c, t, v); }
RC_INLINE void I_SB(Ctx& c, int t, int s, int32_t o) { wr<uint8_t>(EA(c, s, o), static_cast<uint8_t>(D(c, t))); }
RC_INLINE void I_SH(Ctx& c, int t, int s, int32_t o) { wr<uint16_t>(EA(c, s, o), static_cast<uint16_t>(D(c, t))); }
RC_INLINE void I_SW(Ctx& c, int t, int s, int32_t o) { wr<uint32_t>(EA(c, s, o), W(c, t)); }
RC_INLINE void I_SD(Ctx& c, int t, int s, int32_t o) { wr<uint64_t>(EA(c, s, o), D(c, t)); }
RC_INLINE void I_SQ(Ctx& c, int t, int s, int32_t o) { wr128(EA(c, s, o) & ~15u, c.gpr[t]); }
RC_INLINE void I_LWL(Ctx& c, int t, int s, int32_t o) {
    const uint32_t a = EA(c, s, o), sh = (a & 3) * 8, m = rd<uint32_t>(a & ~3u);
    const uint32_t v = W(c, t);
    setw(c, t, sh == 24 ? m : ((v & ((1u << (24 - sh)) - 1)) | (m << (24 - sh))));
}
RC_INLINE void I_LWR(Ctx& c, int t, int s, int32_t o) {
    const uint32_t a = EA(c, s, o), sh = (a & 3) * 8, m = rd<uint32_t>(a & ~3u);
    const uint32_t v = W(c, t);
    // (LWR with the whole word, sh 0, sign-extends; a partial one keeps the upper half as it is)
    if (sh == 0) setw(c, t, m);
    else if (t != 0) c.gpr[t].lo = (c.gpr[t].lo & 0xffffffff00000000ull) | ((v & ~(~0u >> sh)) | (m >> sh));
}
RC_INLINE void I_LDL(Ctx& c, int t, int s, int32_t o) {
    const uint32_t a = EA(c, s, o), sh = (a & 7) * 8;
    const uint64_t m = rd<uint64_t>(a & ~7u), v = D(c, t);
    setd(c, t, sh == 56 ? m : ((v & ((1ull << (56 - sh)) - 1)) | (m << (56 - sh))));
}
RC_INLINE void I_LDR(Ctx& c, int t, int s, int32_t o) {
    const uint32_t a = EA(c, s, o), sh = (a & 7) * 8;
    const uint64_t m = rd<uint64_t>(a & ~7u), v = D(c, t);
    setd(c, t, sh == 0 ? m : ((v & ~(~0ull >> sh)) | (m >> sh)));
}
RC_INLINE void I_SWL(Ctx& c, int t, int s, int32_t o) {
    const uint32_t a = EA(c, s, o), sh = (a & 3) * 8, v = W(c, t);
    uint32_t m = rd<uint32_t>(a & ~3u);
    m = sh == 24 ? v : ((m & ~(~0u >> (24 - sh))) | (v >> (24 - sh)));
    wr<uint32_t>(a & ~3u, m);
}
RC_INLINE void I_SWR(Ctx& c, int t, int s, int32_t o) {
    const uint32_t a = EA(c, s, o), sh = (a & 3) * 8, v = W(c, t);
    uint32_t m = rd<uint32_t>(a & ~3u);
    m = sh == 0 ? v : ((m & ((1u << sh) - 1)) | (v << sh));
    wr<uint32_t>(a & ~3u, m);
}
RC_INLINE void I_SDL(Ctx& c, int t, int s, int32_t o) {
    const uint32_t a = EA(c, s, o), sh = (a & 7) * 8;
    const uint64_t v = D(c, t);
    uint64_t m = rd<uint64_t>(a & ~7u);
    m = sh == 56 ? v : ((m & ~(~0ull >> (56 - sh))) | (v >> (56 - sh)));
    wr<uint64_t>(a & ~7u, m);
}
RC_INLINE void I_SDR(Ctx& c, int t, int s, int32_t o) {
    const uint32_t a = EA(c, s, o), sh = (a & 7) * 8;
    const uint64_t v = D(c, t);
    uint64_t m = rd<uint64_t>(a & ~7u);
    m = sh == 0 ? v : ((m & ((1ull << sh) - 1)) | (v << sh));
    wr<uint64_t>(a & ~7u, m);
}
RC_INLINE void I_LWC1(Ctx& c, int ft, int s, int32_t o) { const uint32_t v = rd<uint32_t>(EA(c, s, o)); std::memcpy(&c.fpr[ft], &v, 4); }
RC_INLINE void I_SWC1(Ctx& c, int ft, int s, int32_t o) { uint32_t v; std::memcpy(&v, &c.fpr[ft], 4); wr<uint32_t>(EA(c, s, o), v); }
RC_INLINE void I_LQC2(Ctx& c, int ft, int s, int32_t o) { const u128 v = rd128(EA(c, s, o) & ~15u); lqc2(ft, v); (void)c; }
RC_INLINE void I_SQC2(Ctx& c, int ft, int s, int32_t o) { wr128(EA(c, s, o) & ~15u, sqc2(ft)); }

// --- COP1 -------------------------------------------------------------------------------------------------------
RC_INLINE float u2f(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
RC_INLINE uint32_t f2u(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
RC_INLINE float ps2f(float x) {
    if (std::isnan(x) || std::isinf(x)) return std::signbit(x) ? -FLT_MAX : FLT_MAX;
    if (x != 0.0f && std::fabs(x) < FLT_MIN) return std::signbit(x) ? -0.0f : 0.0f;
    return x;
}
// a PS2 operand: exponent 255 is an ordinary number, denormals are zero
RC_INLINE double ps2in(float f) {
    const uint32_t u = f2u(f), e = u & 0x7f800000u;
    if (e == 0x7f800000u) {
        const double v = std::ldexp(1.0 + static_cast<double>(u & 0x7fffffu) / 8388608.0, 128);
        return (u >> 31) != 0 ? -v : v;
    }
    if (e == 0) return (u >> 31) != 0 ? -0.0 : 0.0;
    return static_cast<double>(f);
}
RC_INLINE float ps2d(double r) {
    if (std::fabs(r) > static_cast<double>(FLT_MAX)) return std::signbit(r) ? -FLT_MAX : FLT_MAX;
    return ps2f(static_cast<float>(r));
}
RC_INLINE void I_MFC1(Ctx& c, int t, int fs) { setw(c, t, f2u(c.fpr[fs])); }
RC_INLINE void I_MTC1(Ctx& c, int t, int fs) { c.fpr[fs] = u2f(W(c, t)); }
RC_INLINE void I_CFC1(Ctx& c, int t, int fs) { setw(c, t, fs == 31 ? (c.fcr_c ? 0x00800000u : 0u) : (fs == 0 ? 0x2e00u : 0u)); }
RC_INLINE void I_CTC1(Ctx& c, int t, int fs) { if (fs == 31) c.fcr_c = ((W(c, t) >> 23) & 1) != 0; }
RC_INLINE void I_ADD_S(Ctx& c, int d, int s, int t) { c.fpr[d] = ps2d(ps2in(c.fpr[s]) + ps2in(c.fpr[t])); }
RC_INLINE void I_SUB_S(Ctx& c, int d, int s, int t) { c.fpr[d] = ps2d(ps2in(c.fpr[s]) - ps2in(c.fpr[t])); }
RC_INLINE void I_MUL_S(Ctx& c, int d, int s, int t) { c.fpr[d] = ps2d(ps2in(c.fpr[s]) * ps2in(c.fpr[t])); }
RC_INLINE void I_DIV_S(Ctx& c, int d, int s, int t) {
    const float a = c.fpr[s], b = c.fpr[t];
    c.fpr[d] = ps2in(b) == 0.0 ? ((std::signbit(a) != std::signbit(b)) ? -FLT_MAX : FLT_MAX) : ps2d(ps2fpu::div_nearest(ps2in(a), ps2in(b)));
}
RC_INLINE void I_SQRT_S(Ctx& c, int d, int, int t) { c.fpr[d] = ps2f(ps2fpu::sqrt_nearest(std::fabs(c.fpr[t]))); }
RC_INLINE void I_RSQRT_S(Ctx& c, int d, int s, int t) {
    const float q = ps2fpu::sqrt_nearest(std::fabs(c.fpr[t]));
    c.fpr[d] = q == 0.0f ? (std::signbit(c.fpr[s]) ? -FLT_MAX : FLT_MAX) : ps2f(ps2fpu::div_nearest(c.fpr[s], q));
}
RC_INLINE void I_ABS_S(Ctx& c, int d, int s, int) { c.fpr[d] = std::fabs(c.fpr[s]); }
RC_INLINE void I_MOV_S(Ctx& c, int d, int s, int) { c.fpr[d] = c.fpr[s]; }
RC_INLINE void I_NEG_S(Ctx& c, int d, int s, int) { c.fpr[d] = -c.fpr[s]; }
RC_INLINE void I_ADDA_S(Ctx& c, int, int s, int t) { c.acc = ps2f(c.fpr[s] + c.fpr[t]); }
RC_INLINE void I_SUBA_S(Ctx& c, int, int s, int t) { c.acc = ps2f(c.fpr[s] - c.fpr[t]); }
RC_INLINE void I_MULA_S(Ctx& c, int, int s, int t) { c.acc = ps2f(c.fpr[s] * c.fpr[t]); }
RC_INLINE void I_MADD_S(Ctx& c, int d, int s, int t) { c.fpr[d] = ps2f(c.acc + ps2f(c.fpr[s] * c.fpr[t])); }
RC_INLINE void I_MSUB_S(Ctx& c, int d, int s, int t) { c.fpr[d] = ps2f(c.acc - ps2f(c.fpr[s] * c.fpr[t])); }
RC_INLINE void I_MADDA_S(Ctx& c, int, int s, int t) { c.acc = ps2f(c.acc + ps2f(c.fpr[s] * c.fpr[t])); }
RC_INLINE void I_MSUBA_S(Ctx& c, int, int s, int t) { c.acc = ps2f(c.acc - ps2f(c.fpr[s] * c.fpr[t])); }
RC_INLINE void I_CVT_W_S(Ctx& c, int d, int s, int) {
    const float v = c.fpr[s];
    int32_t w;
    if (v >= 2147483648.0f) w = INT32_MAX;
    else if (v <= -2147483648.0f) w = INT32_MIN;
    else w = static_cast<int32_t>(v);
    c.fpr[d] = u2f(static_cast<uint32_t>(w));
}
RC_INLINE void I_CVT_S_W(Ctx& c, int d, int s, int) { c.fpr[d] = static_cast<float>(static_cast<int32_t>(f2u(c.fpr[s]))); }
RC_INLINE void I_MAX_S(Ctx& c, int d, int s, int t) { c.fpr[d] = std::max(c.fpr[s], c.fpr[t]); }
RC_INLINE void I_MIN_S(Ctx& c, int d, int s, int t) { c.fpr[d] = std::min(c.fpr[s], c.fpr[t]); }
RC_INLINE void I_C_F_S(Ctx& c, int, int, int) { c.fcr_c = false; }
RC_INLINE void I_C_EQ_S(Ctx& c, int, int s, int t) { c.fcr_c = c.fpr[s] == c.fpr[t]; }
RC_INLINE void I_C_LT_S(Ctx& c, int, int s, int t) { c.fcr_c = c.fpr[s] < c.fpr[t]; }
RC_INLINE void I_C_LE_S(Ctx& c, int, int s, int t) { c.fcr_c = c.fpr[s] <= c.fpr[t]; }

// --- MMI --------------------------------------------------------------------------------------------------------
RC_INLINE uint32_t qw(const u128& v, int i) { return static_cast<uint32_t>((i < 2 ? v.lo : v.hi) >> ((i & 1) * 32)); }
RC_INLINE uint16_t qh(const u128& v, int i) { return static_cast<uint16_t>((i < 4 ? v.lo : v.hi) >> ((i & 3) * 16)); }
RC_INLINE uint8_t qb(const u128& v, int i) { return static_cast<uint8_t>((i < 8 ? v.lo : v.hi) >> ((i & 7) * 8)); }
RC_INLINE u128 mkw(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return u128{(static_cast<uint64_t>(b) << 32) | a, (static_cast<uint64_t>(d) << 32) | c}; }
RC_INLINE void sh_(u128& r, int i, uint16_t v) { (i < 4 ? r.lo : r.hi) |= static_cast<uint64_t>(v) << ((i & 3) * 16); }
RC_INLINE void sb_(u128& r, int i, uint8_t v) { (i < 8 ? r.lo : r.hi) |= static_cast<uint64_t>(v) << ((i & 7) * 8); }
// (the vector forms: a few host SIMD instructions each, with the generated code's -O1 too; tests/runtime/mmi_tests.cpp checks
// them against the scalar ones)
using MmiB = uint8_t __attribute__((vector_size(16)));
using MmiH = uint16_t __attribute__((vector_size(16)));
using MmiSH = int16_t __attribute__((vector_size(16)));
using MmiW = uint32_t __attribute__((vector_size(16)));
using MmiSW = int32_t __attribute__((vector_size(16)));
template <class V> RC_INLINE V vq(const u128& x) { V v; std::memcpy(&v, &x, 16); return v; }
template <class V> RC_INLINE u128 qv(const V& v) { u128 r; std::memcpy(&r, &v, 16); return r; }
template <class V> RC_INLINE V vmax(const V& a, const V& b) { const V m = static_cast<V>(a > b); return (a & m) | (b & ~m); }
template <class V> RC_INLINE V vmin(const V& a, const V& b) { const V m = static_cast<V>(a < b); return (a & m) | (b & ~m); }
#define RC_W4(expr) do { uint32_t r_[4]; for (int i = 0; i < 4; ++i) r_[i] = (expr); setq(c, d, mkw(r_[0], r_[1], r_[2], r_[3])); } while (0)
#define RC_H8(expr) do { u128 r_{0, 0}; for (int i = 0; i < 8; ++i) sh_(r_, i, static_cast<uint16_t>(expr)); setq(c, d, r_); } while (0)
#define RC_B16(expr) do { u128 r_{0, 0}; for (int i = 0; i < 16; ++i) sb_(r_, i, static_cast<uint8_t>(expr)); setq(c, d, r_); } while (0)
#define RC_ST const u128 s = c.gpr[rs], t = c.gpr[rt]; (void)s; (void)t

RC_INLINE void madd_to(Ctx& c, int pipe, int d, int64_t p) {
    uint64_t& L = pipe ? c.lo.hi : c.lo.lo;
    uint64_t& H = pipe ? c.hi.hi : c.hi.lo;
    const int64_t acc = static_cast<int64_t>((static_cast<uint64_t>(static_cast<uint32_t>(H)) << 32) | static_cast<uint32_t>(L));
    const int64_t r = static_cast<int64_t>(static_cast<uint64_t>(acc) + static_cast<uint64_t>(p));
    L = sx32(static_cast<uint32_t>(r));
    H = sx32(static_cast<uint32_t>(static_cast<uint64_t>(r) >> 32));
    setd(c, d, L);
}
RC_INLINE void I_MADD(Ctx& c, int d, int s, int t) { madd_to(c, 0, d, static_cast<int64_t>(SW(c, s)) * SW(c, t)); }
RC_INLINE void I_MADDU(Ctx& c, int d, int s, int t) { madd_to(c, 0, d, static_cast<int64_t>(static_cast<uint64_t>(W(c, s)) * W(c, t))); }
RC_INLINE void I_MADD1(Ctx& c, int d, int s, int t) { madd_to(c, 1, d, static_cast<int64_t>(SW(c, s)) * SW(c, t)); }
RC_INLINE void I_MADDU1(Ctx& c, int d, int s, int t) { madd_to(c, 1, d, static_cast<int64_t>(static_cast<uint64_t>(W(c, s)) * W(c, t))); }
RC_INLINE void I_MFHI1(Ctx& c, int d) { setd(c, d, c.hi.hi); }
RC_INLINE void I_MTHI1(Ctx& c, int s) { c.hi.hi = D(c, s); }
RC_INLINE void I_MFLO1(Ctx& c, int d) { setd(c, d, c.lo.hi); }
RC_INLINE void I_MTLO1(Ctx& c, int s) { c.lo.hi = D(c, s); }
RC_INLINE void I_PLZCW(Ctx& c, int d, int s, int) {
    auto cnt = [](uint32_t v) { uint32_t n = 0; const uint32_t g = v >> 31; for (int i = 30; i >= 0 && ((v >> i) & 1) == g; --i) ++n; return n; };
    setd(c, d, (static_cast<uint64_t>(cnt(static_cast<uint32_t>(D(c, s) >> 32))) << 32) | cnt(W(c, s)));
}
// shifts by immediate (d, t, sa)
RC_INLINE void I_PSLLH(Ctx& c, int d, int rt, int sa) { setq(c, d, qv(vq<MmiH>(c.gpr[rt]) << static_cast<uint16_t>(sa & 15))); }
RC_INLINE void I_PSRLH(Ctx& c, int d, int rt, int sa) { setq(c, d, qv(vq<MmiH>(c.gpr[rt]) >> static_cast<uint16_t>(sa & 15))); }
RC_INLINE void I_PSRAH(Ctx& c, int d, int rt, int sa) { setq(c, d, qv(vq<MmiSH>(c.gpr[rt]) >> static_cast<int16_t>(sa & 15))); }
RC_INLINE void I_PSLLW(Ctx& c, int d, int rt, int sa) { setq(c, d, qv(vq<MmiW>(c.gpr[rt]) << static_cast<uint32_t>(sa & 31))); }
RC_INLINE void I_PSRLW(Ctx& c, int d, int rt, int sa) { setq(c, d, qv(vq<MmiW>(c.gpr[rt]) >> static_cast<uint32_t>(sa & 31))); }
RC_INLINE void I_PSRAW(Ctx& c, int d, int rt, int sa) { setq(c, d, qv(vq<MmiSW>(c.gpr[rt]) >> static_cast<int32_t>(sa & 31))); }
// three registers (d, s, t)
RC_INLINE void I_PADDW(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vq<MmiW>(c.gpr[rs]) + vq<MmiW>(c.gpr[rt]))); }
RC_INLINE void I_PSUBW(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vq<MmiW>(c.gpr[rs]) - vq<MmiW>(c.gpr[rt]))); }
RC_INLINE void I_PCGTW(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vq<MmiSW>(c.gpr[rs]) > vq<MmiSW>(c.gpr[rt]))); }
RC_INLINE void I_PMAXW(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vmax(vq<MmiSW>(c.gpr[rs]), vq<MmiSW>(c.gpr[rt])))); }
RC_INLINE void I_PMINW(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vmin(vq<MmiSW>(c.gpr[rs]), vq<MmiSW>(c.gpr[rt])))); }
RC_INLINE void I_PADDH(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vq<MmiH>(c.gpr[rs]) + vq<MmiH>(c.gpr[rt]))); }
RC_INLINE void I_PSUBH(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vq<MmiH>(c.gpr[rs]) - vq<MmiH>(c.gpr[rt]))); }
RC_INLINE void I_PCGTH(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vq<MmiSH>(c.gpr[rs]) > vq<MmiSH>(c.gpr[rt]))); }
RC_INLINE void I_PMAXH(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vmax(vq<MmiSH>(c.gpr[rs]), vq<MmiSH>(c.gpr[rt])))); }
RC_INLINE void I_PMINH(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vmin(vq<MmiSH>(c.gpr[rs]), vq<MmiSH>(c.gpr[rt])))); }
RC_INLINE void I_PADDB(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vq<MmiB>(c.gpr[rs]) + vq<MmiB>(c.gpr[rt]))); }
RC_INLINE void I_PSUBB(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vq<MmiB>(c.gpr[rs]) - vq<MmiB>(c.gpr[rt]))); }
RC_INLINE void I_PSUBSB(Ctx& c, int d, int rs, int rt) { RC_ST; RC_B16(std::clamp(static_cast<int8_t>(qb(s, i)) - static_cast<int8_t>(qb(t, i)), -128, 127)); }
RC_INLINE void I_PADDUB(Ctx& c, int d, int rs, int rt) { RC_ST; RC_B16(std::min(qb(s, i) + qb(t, i), 0xff)); }
RC_INLINE void I_PADDUW(Ctx& c, int d, int rs, int rt) {
    RC_ST;
    RC_W4(static_cast<uint32_t>(std::min<uint64_t>(static_cast<uint64_t>(qw(s, i)) + qw(t, i), 0xffffffffull)));
}
RC_INLINE void I_PCEQW(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(vq<MmiW>(c.gpr[rs]) == vq<MmiW>(c.gpr[rt]))); }
RC_INLINE void I_PEXTLW(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, mkw(qw(t, 0), qw(s, 0), qw(t, 1), qw(s, 1))); }
RC_INLINE void I_PEXTUW(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, mkw(qw(t, 2), qw(s, 2), qw(t, 3), qw(s, 3))); }
RC_INLINE void I_PPACW(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, mkw(qw(t, 0), qw(t, 2), qw(s, 0), qw(s, 2))); }
RC_INLINE void I_PEXTLH(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(__builtin_shufflevector(vq<MmiH>(c.gpr[rt]), vq<MmiH>(c.gpr[rs]), 0, 8, 1, 9, 2, 10, 3, 11))); }
RC_INLINE void I_PEXTUH(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(__builtin_shufflevector(vq<MmiH>(c.gpr[rt]), vq<MmiH>(c.gpr[rs]), 4, 12, 5, 13, 6, 14, 7, 15))); }
RC_INLINE void I_PPACH(Ctx& c, int d, int rs, int rt) { setq(c, d, qv(__builtin_shufflevector(vq<MmiH>(c.gpr[rt]), vq<MmiH>(c.gpr[rs]), 0, 2, 4, 6, 8, 10, 12, 14))); }
RC_INLINE void I_PEXTLB(Ctx& c, int d, int rs, int rt) {
    setq(c, d, qv(__builtin_shufflevector(vq<MmiB>(c.gpr[rt]), vq<MmiB>(c.gpr[rs]), 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23)));
}
RC_INLINE void I_PEXTUB(Ctx& c, int d, int rs, int rt) {
    setq(c, d, qv(__builtin_shufflevector(vq<MmiB>(c.gpr[rt]), vq<MmiB>(c.gpr[rs]), 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31)));
}
RC_INLINE void I_PPACB(Ctx& c, int d, int rs, int rt) {
    setq(c, d, qv(__builtin_shufflevector(vq<MmiB>(c.gpr[rt]), vq<MmiB>(c.gpr[rs]), 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30)));
}
RC_INLINE void I_PEXT5(Ctx& c, int d, int, int rt) {
    const u128 t = c.gpr[rt];
    RC_W4(((qw(t, i) & 0x1fu) << 3) | ((qw(t, i) & 0x3e0u) << 6) | ((qw(t, i) & 0x7c00u) << 9) | ((qw(t, i) & 0x8000u) << 16));
}
RC_INLINE void I_PCPYLD(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, u128{t.lo, s.lo}); }
RC_INLINE void I_PCPYUD(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, u128{s.hi, t.hi}); }
RC_INLINE void I_PAND(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, u128{s.lo & t.lo, s.hi & t.hi}); }
RC_INLINE void I_POR(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, u128{s.lo | t.lo, s.hi | t.hi}); }
RC_INLINE void I_PXOR(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, u128{s.lo ^ t.lo, s.hi ^ t.hi}); }
RC_INLINE void I_PNOR(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, u128{~(s.lo | t.lo), ~(s.hi | t.hi)}); }
RC_INLINE void I_PROT3W(Ctx& c, int d, int, int rt) { const u128 t = c.gpr[rt]; setq(c, d, mkw(qw(t, 1), qw(t, 2), qw(t, 0), qw(t, 3))); }
RC_INLINE void I_PEXEW(Ctx& c, int d, int, int rt) { const u128 t = c.gpr[rt]; setq(c, d, mkw(qw(t, 2), qw(t, 1), qw(t, 0), qw(t, 3))); }
RC_INLINE void I_PEXCH(Ctx& c, int d, int, int rt) {
    const u128 t = c.gpr[rt];
    setq(c, d, qv(__builtin_shufflevector(vq<MmiH>(t), vq<MmiH>(t), 0, 2, 1, 3, 4, 6, 5, 7)));
}
RC_INLINE void I_PCPYH(Ctx& c, int d, int, int rt) {
    const u128 t = c.gpr[rt];
    uint64_t l = t.lo & 0xffff, h = t.hi & 0xffff;
    l |= l << 16; l |= l << 32; h |= h << 16; h |= h << 32;
    setq(c, d, u128{l, h});
}
RC_INLINE void I_PMULTH(Ctx& c, int d, int rs, int rt) {
    RC_ST;
    uint32_t p[8];
    for (int i = 0; i < 8; ++i) p[i] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(qh(s, i))) * static_cast<int32_t>(static_cast<int16_t>(qh(t, i))));
    c.lo = mkw(p[0], p[1], p[4], p[5]);
    c.hi = mkw(p[2], p[3], p[6], p[7]);
    setq(c, d, mkw(p[0], p[2], p[4], p[6]));
}
RC_INLINE void I_PMULTUW(Ctx& c, int d, int rs, int rt) {
    RC_ST;
    const uint64_t p0 = static_cast<uint64_t>(qw(s, 0)) * qw(t, 0), p1 = static_cast<uint64_t>(qw(s, 2)) * qw(t, 2);
    c.lo = u128{sx32(static_cast<uint32_t>(p0)), sx32(static_cast<uint32_t>(p1))};
    c.hi = u128{sx32(static_cast<uint32_t>(p0 >> 32)), sx32(static_cast<uint32_t>(p1 >> 32))};
    setq(c, d, u128{p0, p1});
}
RC_INLINE void I_PMFHL_SH(Ctx& c, int d, int, int) {
    auto s16 = [](uint32_t v) { const int32_t x = static_cast<int32_t>(v); return static_cast<uint16_t>(x > 32767 ? 32767 : x < -32768 ? -32768 : x); };
    const u128 L = c.lo, H = c.hi;
    const uint16_t r[8] = {s16(qw(L, 0)), s16(qw(L, 1)), s16(qw(H, 0)), s16(qw(H, 1)), s16(qw(L, 2)), s16(qw(L, 3)), s16(qw(H, 2)), s16(qw(H, 3))};
    RC_H8(r[i]);
}
RC_INLINE void I_PMFHL_LW(Ctx& c, int d, int, int) { setq(c, d, mkw(qw(c.lo, 0), qw(c.hi, 0), qw(c.lo, 2), qw(c.hi, 2))); }
RC_INLINE void I_PMFHL_UW(Ctx& c, int d, int, int) { setq(c, d, mkw(qw(c.lo, 1), qw(c.hi, 1), qw(c.lo, 3), qw(c.hi, 3))); }
// QFSRV: the 256 bits rs:rt shifted right by SA bytes, the low 128 bits
RC_INLINE void I_QFSRV(Ctx& c, int d, int rs, int rt) {
    RC_ST;
    uint8_t b[32];
    std::memcpy(b, &t, 16);
    std::memcpy(b + 16, &s, 16);
    u128 r;
    std::memcpy(&r, b + (c.sa & 15), 16);
    setq(c, d, r);
}
#undef RC_W4
#undef RC_H8
#undef RC_B16
#undef RC_ST

// --- COP0 / system ----------------------------------------------------------------------------------------------
RC_INLINE void I_MFC0(Ctx& c, int t, int r) { setw(c, t, mfc0(r)); }
RC_INLINE void I_MTC0(Ctx& c, int t, int r) { mtc0(r, W(c, t)); }

}  // namespace rac2::rc

#endif
