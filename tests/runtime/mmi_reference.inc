// The MMI instructions' scalar forms (runtime/recomp/rc_ops.h before its vector forms), the reference of tests/runtime/mmi_tests.cpp
// --- MMI --------------------------------------------------------------------------------------------------------
RC_INLINE uint32_t qw(const u128& v, int i) { return static_cast<uint32_t>((i < 2 ? v.lo : v.hi) >> ((i & 1) * 32)); }
RC_INLINE uint16_t qh(const u128& v, int i) { return static_cast<uint16_t>((i < 4 ? v.lo : v.hi) >> ((i & 3) * 16)); }
RC_INLINE uint8_t qb(const u128& v, int i) { return static_cast<uint8_t>((i < 8 ? v.lo : v.hi) >> ((i & 7) * 8)); }
RC_INLINE u128 mkw(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return u128{(static_cast<uint64_t>(b) << 32) | a, (static_cast<uint64_t>(d) << 32) | c}; }
RC_INLINE void sh_(u128& r, int i, uint16_t v) { (i < 4 ? r.lo : r.hi) |= static_cast<uint64_t>(v) << ((i & 3) * 16); }
RC_INLINE void sb_(u128& r, int i, uint8_t v) { (i < 8 ? r.lo : r.hi) |= static_cast<uint64_t>(v) << ((i & 7) * 8); }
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
RC_INLINE void I_PSLLH(Ctx& c, int d, int rt, int sa) { const u128 t = c.gpr[rt]; RC_H8(qh(t, i) << (sa & 15)); }
RC_INLINE void I_PSRLH(Ctx& c, int d, int rt, int sa) { const u128 t = c.gpr[rt]; RC_H8(qh(t, i) >> (sa & 15)); }
RC_INLINE void I_PSRAH(Ctx& c, int d, int rt, int sa) { const u128 t = c.gpr[rt]; RC_H8(static_cast<int16_t>(qh(t, i)) >> (sa & 15)); }
RC_INLINE void I_PSLLW(Ctx& c, int d, int rt, int sa) { const u128 t = c.gpr[rt]; RC_W4(qw(t, i) << sa); }
RC_INLINE void I_PSRLW(Ctx& c, int d, int rt, int sa) { const u128 t = c.gpr[rt]; RC_W4(qw(t, i) >> sa); }
RC_INLINE void I_PSRAW(Ctx& c, int d, int rt, int sa) { const u128 t = c.gpr[rt]; RC_W4(static_cast<uint32_t>(static_cast<int32_t>(qw(t, i)) >> sa)); }
// three registers (d, s, t)
RC_INLINE void I_PADDW(Ctx& c, int d, int rs, int rt) { RC_ST; RC_W4(qw(s, i) + qw(t, i)); }
RC_INLINE void I_PSUBW(Ctx& c, int d, int rs, int rt) { RC_ST; RC_W4(qw(s, i) - qw(t, i)); }
RC_INLINE void I_PCGTW(Ctx& c, int d, int rs, int rt) { RC_ST; RC_W4(static_cast<int32_t>(qw(s, i)) > static_cast<int32_t>(qw(t, i)) ? 0xffffffffu : 0u); }
RC_INLINE void I_PMAXW(Ctx& c, int d, int rs, int rt) { RC_ST; RC_W4(static_cast<uint32_t>(std::max(static_cast<int32_t>(qw(s, i)), static_cast<int32_t>(qw(t, i))))); }
RC_INLINE void I_PMINW(Ctx& c, int d, int rs, int rt) { RC_ST; RC_W4(static_cast<uint32_t>(std::min(static_cast<int32_t>(qw(s, i)), static_cast<int32_t>(qw(t, i))))); }
RC_INLINE void I_PADDH(Ctx& c, int d, int rs, int rt) { RC_ST; RC_H8(qh(s, i) + qh(t, i)); }
RC_INLINE void I_PSUBH(Ctx& c, int d, int rs, int rt) { RC_ST; RC_H8(qh(s, i) - qh(t, i)); }
RC_INLINE void I_PCGTH(Ctx& c, int d, int rs, int rt) { RC_ST; RC_H8(static_cast<int16_t>(qh(s, i)) > static_cast<int16_t>(qh(t, i)) ? 0xffff : 0); }
RC_INLINE void I_PMAXH(Ctx& c, int d, int rs, int rt) { RC_ST; RC_H8(std::max(static_cast<int16_t>(qh(s, i)), static_cast<int16_t>(qh(t, i)))); }
RC_INLINE void I_PMINH(Ctx& c, int d, int rs, int rt) { RC_ST; RC_H8(std::min(static_cast<int16_t>(qh(s, i)), static_cast<int16_t>(qh(t, i)))); }
RC_INLINE void I_PADDB(Ctx& c, int d, int rs, int rt) { RC_ST; RC_B16(qb(s, i) + qb(t, i)); }
RC_INLINE void I_PSUBB(Ctx& c, int d, int rs, int rt) { RC_ST; RC_B16(qb(s, i) - qb(t, i)); }
RC_INLINE void I_PSUBSB(Ctx& c, int d, int rs, int rt) { RC_ST; RC_B16(std::clamp(static_cast<int8_t>(qb(s, i)) - static_cast<int8_t>(qb(t, i)), -128, 127)); }
RC_INLINE void I_PADDUB(Ctx& c, int d, int rs, int rt) { RC_ST; RC_B16(std::min(qb(s, i) + qb(t, i), 0xff)); }
RC_INLINE void I_PADDUW(Ctx& c, int d, int rs, int rt) {
    RC_ST;
    RC_W4(static_cast<uint32_t>(std::min<uint64_t>(static_cast<uint64_t>(qw(s, i)) + qw(t, i), 0xffffffffull)));
}
RC_INLINE void I_PCEQW(Ctx& c, int d, int rs, int rt) { RC_ST; RC_W4(qw(s, i) == qw(t, i) ? 0xffffffffu : 0u); }
RC_INLINE void I_PEXTLW(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, mkw(qw(t, 0), qw(s, 0), qw(t, 1), qw(s, 1))); }
RC_INLINE void I_PEXTUW(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, mkw(qw(t, 2), qw(s, 2), qw(t, 3), qw(s, 3))); }
RC_INLINE void I_PPACW(Ctx& c, int d, int rs, int rt) { RC_ST; setq(c, d, mkw(qw(t, 0), qw(t, 2), qw(s, 0), qw(s, 2))); }
RC_INLINE void I_PEXTLH(Ctx& c, int d, int rs, int rt) { RC_ST; RC_H8((i & 1) ? qh(s, i >> 1) : qh(t, i >> 1)); }
RC_INLINE void I_PEXTUH(Ctx& c, int d, int rs, int rt) { RC_ST; RC_H8((i & 1) ? qh(s, 4 + (i >> 1)) : qh(t, 4 + (i >> 1))); }
RC_INLINE void I_PPACH(Ctx& c, int d, int rs, int rt) { RC_ST; RC_H8(i < 4 ? qh(t, i * 2) : qh(s, (i - 4) * 2)); }
RC_INLINE void I_PEXTLB(Ctx& c, int d, int rs, int rt) { RC_ST; RC_B16((i & 1) ? qb(s, i >> 1) : qb(t, i >> 1)); }
RC_INLINE void I_PEXTUB(Ctx& c, int d, int rs, int rt) { RC_ST; RC_B16((i & 1) ? qb(s, 8 + (i >> 1)) : qb(t, 8 + (i >> 1))); }
RC_INLINE void I_PPACB(Ctx& c, int d, int rs, int rt) { RC_ST; RC_B16(i < 8 ? qb(t, i * 2) : qb(s, (i - 8) * 2)); }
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
    static constexpr int o[8] = {0, 2, 1, 3, 4, 6, 5, 7};
    RC_H8(qh(t, o[i]));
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
