// The tfrag pass's records made on the game's thread (docs/mrp-world.md, "The tfrags straight from the chain"): the DMAC's walk
// (world_direct.h) hands the tags of the tfrag pass's chain here, where a VU1 of the walk's own takes their VIF codes -- the view and
// the constants unpacked, each piece's unpacks, its program start -- and a start's record is made from that VU1's memory as the VU1
// stage makes it (vu1_tfrag.cpp: the input buffer, the constants; the buffer then left as the program leaves it, tfrag_after).
//
// The tfrag program reads memory a piece's unpacks do not write: what the pieces before it in the run left (the walk's VU1 has that),
// and now and then what other programs left there (the ties', shrubs', mobys' of the frame before: only VU1 has that). So a record is
// made here only when every quadword its expansion reads (tfrag_touched) was written in this run; any other piece goes to VU1 as
// before, after the VU1 stage has been told what the run wrote so far (TfragSync: the quadwords, the starts' swaps of the double
// buffer, the VIF's registers). The VU1 stage then holds what VU1 would have held, quadword for quadword.
#ifndef RAC2_RUNTIME_MRP_WORLD_TFRAG_DIRECT_H
#define RAC2_RUNTIME_MRP_WORLD_TFRAG_DIRECT_H

#include <cstdint>

namespace rac2::vu1 {
struct Vu1;
}

namespace rac2::mrp {

struct TfragRecord;

// The VIF's state the walk's VU1 has (compared with the VU1 stage's in the shadow mode; applied by a sync)
struct TfragVif {
    uint32_t cl = 1, wl = 1, mode = 0, mask = 0, row[4] = {}, col[4] = {};
    uint32_t base = 0, ofst = 0, tops = 0, top = 0, itops = 0, itop = 0, dbf = 0, xtop = 0;
};
void tfrag_vif_of(const vu1::Vu1& vu, TfragVif& v);
// the fields `set` names (kTfragSet*) into `vu`
void tfrag_vif_to(const TfragVif& v, uint32_t set, vu1::Vu1& vu);
enum : uint32_t {
    kTfragSetCycle = 1, kTfragSetMode = 2, kTfragSetMask = 4, kTfragSetRow = 8, kTfragSetCol = 16, kTfragSetBase = 32,
    kTfragSetOfst = 64,    // (OFFSET: ofst, and dbf / tops reset)
    kTfragSetItops = 128,
    kTfragSetStart = 256,  // (a start: top, itop, dbf, tops, xtop)
};

// What the VU1 stage applies where the walk's records end (in the data's order): `nq` quadwords (their addresses, then their words),
// the VIF's fields the walk's codes set, data_gen's rise
struct TfragSync {
    TfragVif vif;
    uint32_t set = 0, gen = 0, nq = 0;
    uint32_t next_pc = 0;  // (with kTfragSetStart: the last start, MSCNT's)
};

struct TfragDirectLink {
    // a run of the tfrag pass's chain begins: the walk's VIF state then (RAC2_MRP_WORLD_TFRAG_SHADOW: compared with VU1's)
    void (*begin)(const TfragVif& v) = nullptr;
    // a record made here (`own`: per image quadword, written in this run -- the shadow's comparison tells the reads apart)
    void (*record)(const TfragRecord& r, const uint8_t* own, bool shadow) = nullptr;
    // the memory and state the records made here left (`q`: the nq addresses, padded to a quadword, then the nq quadwords)
    void (*sync)(const TfragSync& s, const uint32_t* q, bool shadow) = nullptr;
    // (lean) a record straight from the walk's VU1 memory (16 KB): its image at `base`, the constants at 0x290
    void (*record_raw)(uint32_t start, uint32_t base, const uint8_t* mem) = nullptr;
    // (lean, tfrag_stage_on) a tag the walk takes (`how` 0: its pieces' unpacks; 2: and a start that makes a record) or follows (1),
    // handed on as it is with the VIF's state before it: `n` bytes, a multiple of 16 (the tag's quadword -- followed: its two codes
    // after 8 zero bytes -- then its data)
    void (*raw)(const TfragVif& v, uint32_t how, const uint8_t* p, uint32_t n) = nullptr;
};
void tfrag_direct_install(const TfragDirectLink& link);

// (RAC2_MRP_WALK_FAST bit 2, the lean walk) the pieces' unpacks and records on the VU1 stage: the game's thread keeps the VIF's state
// only, the VU1 stage a VU1 of the walk's whose memory the tags handed on (TfragDirectLink::raw) fill as the walk's would
bool tfrag_stage_on();
// (the VU1 stage's thread) such a tag (`d`: the TfragVif's 5 quadwords, then the tag's bytes; `qwc` in all) on that VU1: each start of
// the tfrag program `emit`s its record as record_raw would (the start, the base, the VU1's memory)
void tfrag_stage_tag(const uint8_t* d, uint32_t qwc, bool follow, void (*emit)(uint32_t start, uint32_t base, const uint8_t* mem));

// (the game's thread, world_direct.cpp) a tag of the tfrag pass's chain at `tadr`: where the DMAC goes on (tadr: it takes it)
uint32_t tfrag_direct_tag(uint32_t tadr, bool dump);
// (the same) the walk left the tfrag pass's chain, or the DMAC's chain ended: what the run wrote handed on
void tfrag_direct_end();

// RAC2_MRP_WORLD_TFRAG=1 (with the native world's walk, world_direct.h): the tfrags' records made here -- off by default: the game's
// thread then spends about what the VU1 stage saves (docs/mrp-world.md); RAC2_MRP_WORLD_TFRAG_SHADOW=1 (testing): the records made here
// only compared with VU1's (the chain sent as before)
bool tfrag_direct_on();
bool tfrag_direct_shadow();
// (world_direct.h world_resident_mode bit 2, the default) the records made by the walk lean: the run's setup VU1's (and followed), the
// pieces the walk's alone -- no tfrag_after, nothing of their memory handed on (nothing reads it), each record put straight from the
// walk's VU1 memory (TfragDirectLink::record_raw) --, the clipping program's part VU1's (docs/mrp-world.md, "The world off VU1");
// RAC2_MRP_WORLD_TFRAG=0 turns the walk's tfrags off
bool tfrag_direct_lean();

}  // namespace rac2::mrp

#endif
