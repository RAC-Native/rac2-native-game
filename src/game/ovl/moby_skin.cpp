// The moby skinning (rac1-native's 0x1ee858: every level's and the front end's copy, tools/recomp/overrides.txt)
// replaced by the MRP's reference where RAC2_MRP_MOBY asks (runtime/mrp/moby_mrp.h): docs/mrp-roadmap.md, phase 4 (B).
// Each copy keeps its generated function: a trampoline per copy calls it when the reference does not do the record (a
// shadow mesh), or always (RAC2_MRP_MOBY unset, 2, or 3: the reference's result compared with it).
#include "game/ports.h"

#include <runtime/mrp/moby_mrp.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/vu/vu1.h>

#include <array>
#include <cstdlib>
#include <cstdio>
#include <vector>
#include <utility>

namespace rac2::game {

namespace {

constexpr int kSites = 40;
rc::Fn g_original[kSites] = {};

void skin(Ctx& c, rc::Fn original) {
    const uint32_t rec = static_cast<uint32_t>(c.gpr[4].lo);
    const int mode = mrp::moby_mode();
    uint32_t next = 0;
    if ((mode == 1 && mrp::moby_skin_record(rec, &next)) || ((mode == 4 || mode == 5) && mrp::moby_job_record(rec, &next))) {
        c.set32(2, static_cast<int32_t>(next));
        return;
    }
    if (mode == 3) mrp::moby_skin_verify_begin(rec);
    static const bool shadow_check = std::getenv("RAC2_MRP_SHADOW_CHECK") != nullptr;
    if (shadow_check) mrp::moby_shadow_verify_begin(rec, mrp::moby_record_parts_end(rec));
    original(c);
    if (shadow_check) mrp::moby_shadow_verify_end(static_cast<uint32_t>(c.gpr[2].lo));
    if (mode == 3) mrp::moby_skin_verify_end(static_cast<uint32_t>(c.gpr[2].lo));
}

template <int N>
void site(Ctx& c) {
    skin(c, g_original[N]);
}
template <int... I>
constexpr std::array<rc::Fn, sizeof...(I)> sites_of(std::integer_sequence<int, I...>) {
    return {&site<I>...};
}
constexpr auto kSiteFns = sites_of(std::make_integer_sequence<int, kSites>{});

}  // namespace

// the skinning in each image (the call in the skinning's loop, tools/recomp/fixes.py _SKIN_LOOP; tools/recomp/overrides.txt
// lists the same: the copies differ in their globals' addresses, so no `same`). SCUS-97268 v1.01.
const rc::Site kSkinSites[] = {
    {"front", 0x274d90}, {"level00", 0x2dd048}, {"level01", 0x2d2818}, {"level02", 0x2e0560}, {"level03", 0x2ddbd0}, {"level04", 0x2fd8a8},
    {"level05", 0x2f57e8}, {"level06", 0x31c730}, {"level07", 0x2d30a8}, {"level08", 0x2e8e98}, {"level09", 0x2d9158}, {"level10", 0x2f7ce8},
    {"level11", 0x2eeeb0}, {"level12", 0x2e0760}, {"level13", 0x2e7b38}, {"level14", 0x2e4948}, {"level15", 0x2f5de8}, {"level16", 0x2d6328},
    {"level17", 0x2de108}, {"level18", 0x2f78f8}, {"level19", 0x2daaf0}, {"level20", 0x2f1050}, {"level21", 0x2e3f00}, {"level22", 0x2e32a0},
    {"level23", 0x2e7980}, {"level24", 0x2dc068}, {"level25", 0x2f0168}, {"level26", 0x2dd6e8},
    {"front2", 0x2709d0},
};

void moby_skin_register() {
    if (mrp::moby_mode() != 1 && mrp::moby_mode() != 3 && mrp::moby_mode() != 4 && mrp::moby_mode() != 5) return;  // (otherwise the generated functions, as they are)
    if (mrp::moby_mode() >= 4) vu1::g_unpack_hook = mrp::moby_job_unpack;
    int n = 0;
    for (const rc::Site& s : kSkinSites) {
        const rc::Fn fn = rc::generated(s.image, s.addr);
        if (fn == nullptr || n == kSites) continue;
        g_original[n] = fn;
        rc::register_override(s.image, s.addr, kSiteFns[static_cast<size_t>(n)]);
        ++n;
    }
    std::fprintf(stderr, "[mrp-moby] the skinning's %d copies %s\n", n, mrp::moby_mode() == 3 ? "checked against the reference" : mrp::moby_mode() >= 4 ? "replaced by the reference, the vertices on the VU1 stage" : "replaced by the reference");
}

}  // namespace rac2::game
