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

#include <runtime/mrp/template_life.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace rac2::vu1 {
struct Vu1;
}

namespace rac2::mrp {

struct TieTemplate;
struct MobyNativeMoby;

// What the VU1 stage learnt of a chunk whose class packet has a key (src/game/render/vu1_moby.cpp): the template's packets as the MRP draws
// them, its occurrences (a vertex and its flags), their s t q integers as the class packet unpacks them, the program's start
struct MobyDirectTemplate {
    TiePin mt;
    uint32_t start = 0;     // 0x00e, or 0x00a (the clipping start: its record drawn with 0x00e's template, clipped by the GPU)
    uint32_t max_vert = 0;  // (the highest vertex an occurrence reads: the part must send that many)
    std::vector<uint16_t> vert;
    std::vector<uint8_t> flags;
    std::vector<uint32_t> stq;  // three words an occurrence
    bool q_same = false;        // (every occurrence's q the same: the mask's, as an UNPACK of s t from the chain leaves it)
    uint64_t consts = 0;        // (the chunk's tags and constants, B+647 .. 652, when it was learnt: testing)
    // (its index block's B+657.x: 0x00a's winding -- 0 or 2, or a positive even value its A+D list's entries bring there, culls the strips'
    // triangles by their facing on the screen; a negative one never does)
    uint32_t winding = 0;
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
    mutable std::vector<std::pair<std::vector<uint32_t>, TiePin>> variants;  // (the VU1 stage's thread; those drawn lately)
    mutable std::vector<uint32_t> mv_made;  // (the VU1 stage's thread: its occurrences as a record's, vu1_moby.cpp direct_mv)
};

// (the game's thread, rc_hw.cpp's DMAC) the tag at `tadr` of the VIF1 chain: where the walk goes on (tadr: nothing taken)
uint32_t moby_direct_chain(uint32_t tadr);

// What the walk needs from the game's side (src/game/ovl/moby_native.cpp): the moby whose chain begins at `tadr` -- this frame's, not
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
// (RAC2_MEM_STATS, the game's thread) the classes and the templates learnt told (runtime/mem_stats.h)
void moby_direct_mem();
// (the VU1 stage's thread, src/game/render/vu1_moby.cpp sets it) an item of the walk's: its records made, VU1's state as its starts leave it
extern void (*g_moby_direct_run)(vu1::Vu1& vu, const uint8_t* item, uint32_t qwc);

// The item: a header quadword (the mark, a MobyNativeMoby* owned by the item, the entries' count), then its entries, each a quadword
// (its kind, its quadwords) and those: a chunk -- its template (a MobyDirectTemplate* the known table keeps), its start, its part,
// its rows, then its A+D list as unpacked --, or VIF codes and data handed on as they are (waits, the GS's path 2; a chunk VU1 draws itself), or the cursor before such a chunk
enum : uint32_t {
    kDirectPart = 0,     // a part's chunk drawn natively (its vertices the pose's)
    kDirectData = 1,     // a chunk drawn from its vertices as the chain has them (a shadow mesh's: the reference wrote them)
    kDirectDropped = 2,  // a skipped moby's part the native draw cannot draw (VU1's way: not drawn either)
};
struct MobyDirectChunk {
    uint64_t t;
    uint32_t start, part;
    uint32_t nad;     // (its A+D list's quadwords, after it: the template's ad0 / nad, as the moby's class packets unpacked them)
    uint32_t kind;    // (kDirect...)
    uint32_t nverts;  // (its vertices as the chain has them, after the A+D list -- 0: none, the skinning skipped --, a quadword each:
                      // the position's integers, the colour's bytes)
    uint32_t repeat;  // (a part sent again)
    uint32_t rows[16];
    uint32_t nstq;    // (its s t's as the chain has them -- a masked V2-16 of the moby's own, q the template's --, after the vertices: two
                      // words a vertex, four vertices a quadword; 0: the class packet's)
    uint32_t nown;    // (its class packet's A+D lists as it unpacks them into VU1's memory, last: per quadword its address past TOPS, then
                      // the quadwords -- a chunk handed on to VU1 reads them)
    uint64_t cull;    // (a clipping chunk whose winding culls back faces: its rule, a const std::vector<uint8_t>* -- kept for good --; 0 none)
};
static_assert(sizeof(MobyDirectChunk) == 112, "seven quadwords a chunk, then its A+D list, its vertices, its s t's, its own lists");

// (an item's entry of kind 2, before a chunk handed on to VU1 as the chain has it -- a clipping start the native draw does not draw, which
// the generated program clips --: the moby, its next part and chunk, as the VU1 stage's cursor must have them for that start)
struct MobyDirectCursor {
    uint32_t part, chunk;
    uint64_t key;  // (the chunk's key, for its back-face rule to be learnt from VU1's run of it -- moby_direct_learn_cull --; 0 none)
};

// 0x00a's back faces (docs/mrp-frame.md, "The back faces of the clipping chunks"): a chunk whose winding (B+657.x) is 0 or 2 culls a
// strip's triangle by the sign flag its fsand reads -- the screen area's sign (the cross product's MSUBy) where the program's timing
// lets that result through, another FMAC's where a kick's or an A+D list's stalls do. The control flow does not depend on the
// vertices, so which, and with which winding, is the template's: per triangle of its plan (gs_core's references) one of these, learnt
// once from two runs of the generated 0x00a (the vertices as they are, and the rows' x negated: every area's sign the other)
enum : uint8_t {
    kCullNever = 0,
    kCullAlways = 1,
    kCullIfNegative = 2,  // (the area, (b - a) x (c - b) with VU1's roundings, below 0)
    kCullIfPositive = 3,
};
// (the VU1 stage's thread) chunk key `key`'s rule learnt; (the walk, the game's thread) the rule known for `key`, null: none yet
void moby_direct_learn_cull(uint64_t key, std::shared_ptr<const std::vector<uint8_t>> rule);
const std::vector<uint8_t>* moby_direct_cull(uint64_t key);
// RAC2_MRP_MOBYS_BACKFACE: 0 (the default) a clipping chunk whose winding culls back faces handed on to VU1, as before; 1 drawn natively
// once its rule is learnt -- not exact: which FMAC's status fsand reads follows the loop's timing, which the culls before change (the
// branch at 0x08d skips 0x08f); the rules learnt from one instance agree with VU1's on 99.2 % of level 1's triangles, 84 % of level 7's
// (RAC2_MRP_MOBYS_CULL_CHECK=1: every such chunk through VU1, its rule's triangles checked against the run's)
bool moby_direct_backface_on();

// RAC2_MRP_MOBYS_DIRECT: 1 (the default with the native mobys and the skinning skipped) the mobys straight from the chain; 0 as before
bool moby_direct_on();
// RAC2_MRP_MOBYS_CLIP_DIRECT: 1 (the default) a clipping chunk not drawn natively (kDirectData at start 0x00a: a shadow mesh's, a record
// the game's code skins) whose winding never culls by facing drawn from the chain's vertices with 0x00e's template, as 0x00a draws it: its
// fog per vertex, the triangles its clipper rejects not drawn, the others clipped by the GPU; 0 handed on to VU1 (the cursor), as before
bool moby_direct_clip_on();

}  // namespace rac2::mrp

#endif
