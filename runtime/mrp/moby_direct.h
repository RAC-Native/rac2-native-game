// The mobys handed to the MRP without their chain going through VU1 (docs/mrp-frame.md, "The mobys straight from the chain"):
// the DMAC's walk of the frame's VIF1 chain asks this at every tag (rc_hw.h hw_set_vif1_chain_hook, ahead of the world's walk). At
// the first tag of a moby drawn natively -- its skinning skipped, no shadow mesh, every part resolved -- it reads the moby's chain
// (per chunk the rows' CNT, the positions' REF, the colours', the class packet's REF, the start's MSCAL) and, when every chunk's
// class packet is one the VU1 stage has learnt, puts one item in the VU1 stage's queue in the chain's place: per chunk its learnt
// template, its part and its rows. None of the moby's tags is handed on: its positions and colours (never written, the skinning
// skipped) and its class packets are not copied, not unpacked, and no moby program runs for them. A moby with a class packet not
// learnt yet goes through VU1 as before, each part's key with its mark: the VU1 stage learns them from its chunks.
#ifndef RAC2_RUNTIME_MRP_MOBY_DIRECT_H
#define RAC2_RUNTIME_MRP_MOBY_DIRECT_H

#include <cstdint>
#include <memory>
#include <vector>

namespace rac2::vu1 {
struct Vu1;
}

namespace rac2::mrp {

struct TieTemplate;
struct MobyNativeMoby;

// What the VU1 stage learnt of a chunk whose class packet has a key (src/game/vu1_moby.cpp): the template's packets as the MRP draws
// them, its occurrences (a vertex and its flags), their s t q integers as the class packet unpacks them, the program's start
struct MobyDirectTemplate {
    const TieTemplate* mt = nullptr;
    uint32_t start = 0;     // 0x00e, or 0x00a (the clipping start: its record drawn with 0x00e's template, clipped by the GPU)
    uint32_t max_vert = 0;  // (the highest vertex an occurrence reads: the part must send that many)
    std::vector<uint16_t> vert;
    std::vector<uint8_t> flags;
    std::vector<uint32_t> stq;  // three words an occurrence
    uint64_t consts = 0;        // (the chunk's tags and constants, B+647 .. 652, when it was learnt: testing)
    // (a chunk whose walk reads an A+D list beyond its index block: the list's quadwords -- `nad` from `ad0`, past TOPS -- as they were
    // when it was learnt, and where the template's packet holds their data: per quadword of `mt->skel` whose first two words a list
    // quadword's were, those quadwords (one or more: the list may hold the same data twice). A list of the same shape whose data are
    // other -- texture addresses -- is the same template with those words replaced, where each such quadword's candidates agree)
    bool ad = false;
    uint32_t ad0 = 0, nad = 0;
    std::vector<uint32_t> ad_seen;  // (four words a quadword)
    std::vector<uint32_t> ad_at;    // (per skel quadword holding list data: its index, its candidates' count, then the candidates)
    bool variant_ok(const uint32_t* ad_words) const;
    const TieTemplate* variant(const uint32_t* ad_words) const;
    mutable std::vector<std::pair<std::vector<uint32_t>, const TieTemplate*>> variants;  // (the VU1 stage's thread)
};

// (the game's thread, rc_hw.cpp's DMAC) the tag at `tadr` of the VIF1 chain: where the walk goes on (tadr: nothing taken)
uint32_t moby_direct_chain(uint32_t tadr);

// What the walk needs from the game's side (src/game/moby_native.cpp): the moby whose chain begins at `tadr` -- this frame's, not
// marked yet --, a copy of its mark (owned by the caller), null when none or not one drawn natively; then, the moby taken or let
// through with its parts' keys (the keys go with its mark)
struct MobyDirectGame {
    MobyNativeMoby* (*at)(uint32_t tadr) = nullptr;
    void (*taken)(uint32_t tadr) = nullptr;
    void (*keys)(uint32_t tadr, const std::vector<uint64_t>& keys) = nullptr;
};
void moby_direct_install_game(const MobyDirectGame& g);
// What the walk needs from the stages (rc_gpu.cpp): the item put in the VU1 stage's queue (`qwc` quadwords)
void moby_direct_install_put(void (*put)(const void* item, uint32_t qwc));

// (the VU1 stage's thread) a chunk of a moby that went through VU1 with its parts' keys: its template learnt for `key`
void moby_direct_learn(uint64_t key, std::shared_ptr<const MobyDirectTemplate> t);
// (the VU1 stage's thread, src/game/vu1_moby.cpp sets it) an item of the walk's: its records made, VU1's state as its starts leave it
extern void (*g_moby_direct_run)(vu1::Vu1& vu, const uint8_t* item, uint32_t qwc);

// The item: a header quadword (the mark, a MobyNativeMoby* owned by the item, the entries' count), then its entries, each a quadword
// (its kind, its quadwords) and those: a chunk -- its template (a MobyDirectTemplate* the known table keeps), its start, its part,
// its rows, then its A+D list as unpacked --, or VIF codes and data handed on as they are (waits, the GS's path 2)
struct MobyDirectChunk {
    uint64_t t;
    uint32_t start, part;
    uint32_t nad, pad[3];  // (its A+D list's quadwords, after it: the template's ad0 / nad, as the moby's class packets unpacked them)
    uint32_t rows[16];
};
static_assert(sizeof(MobyDirectChunk) == 96, "six quadwords a chunk, then its A+D list");

// RAC2_MRP_MOBYS_DIRECT: 1 (the default with the native mobys and the skinning skipped) the mobys straight from the chain; 0 as before
bool moby_direct_on();

}  // namespace rac2::mrp

#endif
