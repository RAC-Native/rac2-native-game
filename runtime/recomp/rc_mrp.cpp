// The MRP's hooks in the game's code (tools/recomp/fixes.py; docs/mrp-roadmap.md): host calls the recompiled code makes.
#include <runtime/recomp/rc_runtime.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/mrp/moby_mrp.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::rc {

// the moby skinning's loop (rac1-native's moby_skin_all 0x2558e0): after a record's pose (a0 the record), after its skinning
void moby_pose(Ctx& c) { mrp::moby_pose(static_cast<uint32_t>(c.gpr[4].lo)); }
void moby_skinned(Ctx&) { mrp::moby_skinned(); }

// (testing, RAC2_SHADOW_PROBE=1) VU0's vf25..vf27 as the shadow mesh's phase starts, which it reads as the light's rows, against the
// record's light rows on the scratchpad (0x1c00.., the record's +0x40..)
void shadow_probe(Ctx&) {
    static const bool on = std::getenv("RAC2_SHADOW_PROBE") != nullptr;
    if (!on) return;
    static uint64_t same = 0, diff = 0;
    static bool reported = [] {
        std::atexit([] { std::fprintf(stderr, "[shadow-probe] vf25..27 the record's light rows %llu times, other %llu\n", (unsigned long long)same, (unsigned long long)diff); });
        return true;
    }();
    (void)reported;
    const VUState& s = vu0_sync();
    bool eq = true;
    for (int r = 0; r < 3; ++r)
        for (int i = 0; i < 3; ++i) {
            uint32_t w;
            std::memcpy(&w, ee_detail::g_spr + 0x1c00 + 16 * r + 4 * i, 4);
            eq = eq && s.vf[25 + r].u[i] == w;
        }
    if (eq) ++same;
    else if (diff++ < 6)
        std::fprintf(stderr, "[shadow-probe] vf25 %08x %08x %08x vf26 %08x %08x %08x; the rows %08x %08x %08x\n", s.vf[25].u[0], s.vf[25].u[1],
                     s.vf[25].u[2], s.vf[26].u[0], s.vf[26].u[1], s.vf[26].u[2], *reinterpret_cast<const uint32_t*>(ee_detail::g_spr + 0x1c00),
                     *reinterpret_cast<const uint32_t*>(ee_detail::g_spr + 0x1c04), *reinterpret_cast<const uint32_t*>(ee_detail::g_spr + 0x1c08));
}

}  // namespace rac2::rc
