// The tfrag program's starts (VU1, micro image c7b7978a49046dbd: the terrain), as the MRP's records (docs/mrp-roadmap.md,
// phase 1; runtime/mrp/tfrag_mrp.h). The generated port still runs each start, so VU1's state (its memory, the output
// buffers' rotation in vf3, the registers) stays the original's; what changes is where its kicks go:
//   RAC2_MRP_TFRAG=1: the start's record handed on (mrp::g_tfrag_sink), its packets made from it where it is drawn;
//   RAC2_MRP_TFRAG=2: the packets expanded from the record and compared with the program's (which are kicked).
#include "game/ports.h"

#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/vu/vu1.h>

#include <cstdio>
#include <cstdlib>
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
    // (testing) RAC2_MRP_TFRAG_LOG=<file>: each record's start, base and hash, in order
    static FILE* const rlog = [] {
        const char* e = std::getenv("RAC2_MRP_TFRAG_LOG");
        return e != nullptr ? std::fopen(e, "w") : nullptr;
    }();
    if (rlog != nullptr) {
        uint64_t h = 0xcbf29ce484222325ull;
        auto mix = [&](const void* p, size_t n) {
            for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 0x100000001b3ull;
        };
        mix(rec.image, sizeof rec.image);
        mix(rec.consts, sizeof rec.consts);
        std::fprintf(rlog, "%03x %03x %016llx\n", start, base, static_cast<unsigned long long>(h));
    }
    // The generated port's run left out where the record is handed on: what it leaves that the next starts read is the input
    // buffer (its transform, morphs and fixes write into it; the next records read what their unpacks do not write over),
    // made by the reference (mrp::tfrag_after). Its output buffers and registers no start reads (the records alone make the
    // reference's packets bit for bit). RAC2_MRP_TFRAG_RUN=1 (testing): the generated port runs; =2 it runs and the model is
    // compared with what it left.
    static const int run_mode = std::getenv("RAC2_MRP_TFRAG_RUN") != nullptr ? std::atoi(std::getenv("RAC2_MRP_TFRAG_RUN")) : 0;
    if (run_mode == 0 && sink) {
        thread_local mrp::TfragRecord after;
        if (mrp::tfrag_after(rec, after.image)) {
            std::memcpy(&s.mem[base * 16], after.image, sizeof after.image);
            s.clipflag = 0;  // (every start leaves it so; the clipping program, next in the chain, tests its first vertices with it)
            mrp::g_tfrag_sink(rec);
            return true;
        }
    }
    thread_local std::vector<std::vector<uint32_t>> kicked;
    kicked.clear();
    vu1::run_original(s, [&](uint32_t a) {
        if (mode == 2) {
            kicked.emplace_back();
            packet_at(s, a, kicked.back());
        }
        if (!sink) kick(a);
    });
    if (run_mode == 2) {  // (testing) the model of what the run leaves in the input buffer against the run's
        static uint64_t checked = 0, bad = 0;
        thread_local mrp::TfragRecord after;
        ++checked;
        if (s.clipflag != 0) {
            static int said = 0;
            if (said++ < 10) std::fprintf(stderr, "[tfrag-after] start %03x: the clip flag left %06x, not 0\n", start, s.clipflag);
        }
        if (mrp::tfrag_after(rec, after.image)) {
            if (std::memcmp(after.image, &s.mem[base * 16], sizeof after.image) != 0 && ++bad <= 10) {
                std::fprintf(stderr, "[tfrag-after] start %03x base %03x: differs at quadwords", start, base);
                for (uint32_t q = 0; q < mrp::kTfragImageQw; ++q)
                    if (std::memcmp(&after.image[q * 4], &s.mem[(base + q) * 16], 16) != 0) std::fprintf(stderr, " %03x", q);
                std::fprintf(stderr, "\n");
            }
        }
        if ((checked & (checked - 1)) == 0 && checked >= 1024)
            std::fprintf(stderr, "[tfrag-after] %llu checked, %llu different\n", (unsigned long long)checked, (unsigned long long)bad);
    }
    if (mode == 2) mrp::tfrag_check(rec, kicked);
    if (sink) mrp::g_tfrag_sink(rec);
    return true;
}

}  // namespace rac2::game
