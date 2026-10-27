// The MRP's tfrags (docs/mrp-roadmap.md, phase 1): the terrain's VU1 program (micro image c7b7978a49046dbd, the same
// program as Ratchet & Clank 1's: rac1-native's src/formats/world_mrp.cpp tfrag_kick) as a record and its expansion.
//
// A record is what one start of the program reads: the piece's image (the input buffer at XTOP, 0x148 quadwords: the
// header, the view matrix at +5..+8, the records, the vertex infos, the parent and index lists, the strip list, the
// texture table) and the pass's constants (0x290..0x29d). tfrag_expand makes the GIF packets the program kicks for it,
// with the VU's arithmetic (vu_native_fast.h: operands clamped, IEEE single rounding, no fused multiply-add, results
// clamped), so the program's own run can be left out where the record is drawn.
//
// The starts (the program's jump table): 0x008 / 0x00a / 0x00e / 0x010 the morphed levels of detail (the emitter 0x45d),
// 0x006 / 0x00c / 0x014 the far image with the guard band (0x652). 0x004 (0x51d) and 0x012 (0x382) were never met; they
// stay with the generated port.
#ifndef RAC2_RUNTIME_MRP_TFRAG_MRP_H
#define RAC2_RUNTIME_MRP_TFRAG_MRP_H

#include <cstdint>
#include <vector>

namespace rac2::mrp {

constexpr uint32_t kTfragImageQw = 0x148;  // an input buffer (the double buffer's halves: 0x000, 0x148)
constexpr uint32_t kTfragConstQw = 14;     // 0x290..0x29d

struct TfragRecord {
    uint32_t start = 0;  // the program's start (micro address)
    uint32_t base = 0;   // XTOP: 0x000 or 0x148
    uint32_t image[kTfragImageQw * 4] = {};
    uint32_t consts[kTfragConstQw * 4] = {};
};

// The packet one kick sends: its quadwords, and per quadword what it is (for a comparison: the ST quadwords' w is the
// program's leftover, the GS reads it not).
struct TfragPacket {
    std::vector<uint32_t> q;     // four words a quadword
    std::vector<uint8_t> part;   // 0 a GIF tag, 1 an A+D quadword, 2 ST, 3 RGBAQ, 4 XYZF2
};

// Whether the record's start is one tfrag_expand stands for.
bool tfrag_start_known(uint32_t start);
// The packets the program kicks for `r`, in order; false when the start is not one it stands for, or the image is not one
// it can walk (a list past the buffer: the generated port then).
bool tfrag_expand(const TfragRecord& r, std::vector<TfragPacket>& out);

// (the GS threads, rc_gpu.cpp) where the program's starts hand their records instead of kicking their packets; null: the
// packets kicked
using TfragSink = void (*)(const TfragRecord& r);
extern TfragSink g_tfrag_sink;

// RAC2_MRP_TFRAG: 0 off (the default for now), 1 on (the records drawn), 2 check: every start's packets expanded from its
// record and compared with the program's (testing; the program's packets drawn)
int tfrag_mode();
// (testing) each record a start makes, the MRP's asset check's (runtime/mrp/asset_check.cpp)
using TfragRecordHook = void (*)(const TfragRecord& r);
extern TfragRecordHook g_tfrag_record_hook;
// (testing, mode 2) a comparison: `program` the kicks the generated port made; counted, the first differences printed
void tfrag_check(const TfragRecord& r, const std::vector<std::vector<uint32_t>>& program);
// (testing) the comparisons' counts on stderr (at exit)
void tfrag_check_report();

}  // namespace rac2::mrp

#endif
