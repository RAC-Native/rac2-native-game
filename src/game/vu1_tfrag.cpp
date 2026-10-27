// The tfrag program's starts (VU1, micro image c7b7978a49046dbd: the terrain), as the MRP's records (docs/mrp-roadmap.md,
// phase 1; runtime/mrp/tfrag_mrp.h). The generated port still runs each start, so VU1's state (its memory, the output
// buffers' rotation in vf3, the registers) stays the original's; what changes is where its kicks go:
//   RAC2_MRP_TFRAG=1: the start's record handed on (mrp::g_tfrag_sink), its packets made from it where it is drawn;
//   RAC2_MRP_TFRAG=2: the packets expanded from the record and compared with the program's (which are kicked).
#include "game/ports.h"

#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/vu/vu1.h>

#include <cstring>
#include <vector>

namespace rac2::game {

namespace {

// a GIF packet in VU memory from `addr` to its EOP, as XGKICK reads it (the address wraps at 16 KB)
void packet_at(const VUState& s, uint32_t addr, std::vector<uint32_t>& out) {
    out.clear();
    uint32_t a = addr & 0x3ff;
    auto qword = [&](uint32_t at) {
        uint32_t q[4];
        std::memcpy(q, &s.mem[(at & 0x3ff) * 16], 16);
        out.insert(out.end(), q, q + 4);
    };
    for (int tags = 0; tags < 1024; ++tags) {
        uint64_t lo;
        std::memcpy(&lo, &s.mem[(a & 0x3ff) * 16], 8);
        qword(a++);
        const uint32_t nloop = static_cast<uint32_t>(lo & 0x7fff), flg = static_cast<uint32_t>((lo >> 58) & 3);
        const uint32_t nreg = static_cast<uint32_t>(lo >> 60) == 0 ? 16u : static_cast<uint32_t>(lo >> 60);
        const uint32_t qwc = flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop;
        for (uint32_t i = 0; i < qwc && out.size() < 4 * 0x400; ++i) qword(a++);
        if ((lo & 0x8000) != 0) return;
    }
}

}  // namespace

// orig: (vu1) micro image c7b7978a49046dbd, starts 0x006 0x008 0x00a 0x00c 0x00e 0x010 0x014 (tools/codegen/vu/vu1.txt)
bool vu1_tfrag(VUState& s, const std::function<void(uint32_t)>& kick) {
    const int mode = mrp::tfrag_mode();
    const uint32_t start = vu1::g_last_start;
    const uint32_t base = s.xtop & 0x3ff;
    if (mode == 0 || !mrp::tfrag_start_known(start) || (base != 0 && base != mrp::kTfragImageQw)) return false;
    // the record: what the start reads, before it changes it in place
    thread_local mrp::TfragRecord rec;
    rec.start = start;
    rec.base = base;
    std::memcpy(rec.image, &s.mem[base * 16], sizeof rec.image);
    std::memcpy(rec.consts, &s.mem[0x290 * 16], sizeof rec.consts);
    if (mrp::g_tfrag_record_hook != nullptr) mrp::g_tfrag_record_hook(rec);
    const bool sink = mode == 1 && mrp::g_tfrag_sink != nullptr;
    thread_local std::vector<std::vector<uint32_t>> kicked;
    kicked.clear();
    vu1::run_original(s, [&](uint32_t a) {
        if (mode == 2) {
            kicked.emplace_back();
            packet_at(s, a, kicked.back());
        }
        if (!sink) kick(a);
    });
    if (mode == 2) mrp::tfrag_check(rec, kicked);
    if (sink) mrp::g_tfrag_sink(rec);
    return true;
}

}  // namespace rac2::game
