// The world culls' VU0 registers as the function's own (RAC2_WORLD_CULL_FAST, 1 by default; 0 the generated statements as they
// were, on VU0's state): vf0 .. vf31 and ACC in a local array (VP[32] ACC), loaded on entry, the VU0 statements on it, and written
// back whole -- every lane, w too -- before anything else may look at VU0: a generic COP2 op (rc::cop2; a VDIV / VSQRT / VRSQRT only
// the registers it reads), the level of detail's hook on VU0 (world_lod_tie_class), a return; loaded again after them. On VU0's
// state the registers sat in memory any store of the game's (through a char pointer) may alias: each statement loaded and stored
// them again. Made by tools/recomp/promote_vu.py from the ports' statements. docs/mrp-performance.md, "The game thread's world culls
// (round 8)".
#ifndef RAC2_GAME_VU_PROMOTE_H
#define RAC2_GAME_VU_PROMOTE_H

#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_runtime.h>

#include <cstdlib>
#include <cstring>

namespace rac2::game {

inline const bool g_cull_fast = std::getenv("RAC2_WORLD_CULL_FAST") == nullptr || std::atoi(std::getenv("RAC2_WORLD_CULL_FAST")) != 0;

constexpr int kVpAcc = 32;
[[gnu::always_inline]] inline void vp_load(const VUState& s, VUVector* vp) {
    std::memcpy(vp, s.vf.data(), 32 * sizeof(VUVector));
    vp[kVpAcc] = s.acc;
}
[[gnu::always_inline]] inline void vp_store(VUState& s, const VUVector* vp) {
    std::memcpy(s.vf.data(), vp, 32 * sizeof(VUVector));
    s.acc = vp[kVpAcc];
}
// one register written to VU0 (before a VDIV / VSQRT / VRSQRT that reads it)
[[gnu::always_inline]] inline void vp_put(VUState& s, const VUVector* vp, int n) { s.vf[static_cast<size_t>(n)] = vp[n]; }
// (the hook at the original's top) the copy taken when no micro program is running: none starts inside it (promote_vu.py refuses a
// VCALLMS), so its syncs -- rc::vu0_sync, an interlocked transfer -- have nothing to end and are VU0's state as it is; with one
// running (it would run at the first sync, after the transfers before it) the original is taken
[[gnu::always_inline]] inline bool vp_can() { return g_cull_fast && !vu0::global().run.running(); }
// (I_LQC2 / I_SQC2's) a quadword of memory into / from a register (vf0 not written)
[[gnu::always_inline]] inline void vp_lqc2(Ctx& c, VUVector* vp, int ft, int b, int32_t o) {
    const u128 q = rc::rd128(rc::EA(c, b, o) & ~15u);
    if (ft == 0) return;
    vp[ft].u[0] = static_cast<uint32_t>(q.lo), vp[ft].u[1] = static_cast<uint32_t>(q.lo >> 32);
    vp[ft].u[2] = static_cast<uint32_t>(q.hi), vp[ft].u[3] = static_cast<uint32_t>(q.hi >> 32);
}
[[gnu::always_inline]] inline void vp_sqc2(Ctx& c, const VUVector* vp, int ft, int b, int32_t o) {
    const VUVector& r = vp[ft];
    rc::wr128(rc::EA(c, b, o) & ~15u, u128{(static_cast<uint64_t>(r.u[1]) << 32) | r.u[0], (static_cast<uint64_t>(r.u[3]) << 32) | r.u[2]});
}

}  // namespace rac2::game

#endif
