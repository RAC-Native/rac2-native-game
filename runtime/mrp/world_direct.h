// The world's instances handed to the MRP without the PS2's packet round trip (docs/mrp-world.md, "The instances straight from
// the passes"): the DMAC's walk of the frame's VIF1 chain asks this at every tag (rc_hw.h hw_set_vif1_chain_hook); in the tie
// pass's part of it (world_tie_chain_a's, noted by world_tie_pass) and the shrub pass's the instances of a class whose template is known become the
// MRP's records right there -- their rows, morph factor, fog and colours read from where the chain's tags point -- and their tags
// are not handed to the VU1 stage at all. Anything else in the world's chain goes on as before.
#ifndef RAC2_RUNTIME_MRP_WORLD_DIRECT_H
#define RAC2_RUNTIME_MRP_WORLD_DIRECT_H

namespace rac2 {
struct VUState;
}

#include <runtime/mrp/template_life.h>

#include <cstdint>

namespace rac2::vu1 {
struct Vu1;
}

namespace rac2::mrp {

struct TieTemplate;

// (the VU1 stage's thread; src/game/render/vu1_tie.cpp) `n` tie instances whose records were made from the chain: their effects on VU1 and
// the VIF besides memory, as their tags and starts would leave them
extern void (*g_tie_skip)(vu1::Vu1& vu, uint32_t n);
// (the same, src/game/render/vu1_shrub.cpp) shrub batches of `counts[i]` instances whose records were made from the chain
extern void (*g_shrub_skip)(vu1::Vu1& vu, const uint32_t* counts, uint32_t n);
// (the same, src/game/render/vu1_tie.cpp) the template of the tie class the tie program's class start just unpacked into `s` (world_tie_chain_a's
// program, 884397c4944830c3: its instance draw's first steps, nothing drawn), as the instance draw learns it; nullptr if it would not
extern const TieTemplate* (*g_tie_learn)(const VUState& s);

// (the game's thread, world_tie.cpp) world_tie_chain_a wrote its chain in [first, end) of the packet buffer
void world_direct_tie_note(uint32_t first, uint32_t end);
// (the game's thread, world_shrub.cpp) the shrub pass's cull wrote its chain in [first, end)
void world_direct_shrub_note(uint32_t first, uint32_t end);
// (the game's thread, world_tfrag.cpp) the tfrag pass wrote its chain in [first, end) (world_tfrag_direct.h)
void world_direct_tfrag_note(uint32_t first, uint32_t end);
// (the game's thread, world_tie.cpp) world_tie_chain_b wrote its chain in [first, end) (the world off VU1: world_resident_mode)
void world_direct_tie_b_note(uint32_t first, uint32_t end);
// (the game's thread, rc_hw.cpp's DMAC) the tag at `tadr` of the VIF1 chain: where the walk goes on (tadr: nothing taken)
uint32_t world_direct_chain(uint32_t tadr);

// What the walk needs from the stages (rc_gpu.cpp): the VIF1 data handed on as the DMAC hands them (the tag's codes, then its data),
// a tie record put in the VU1 stage's queue (in the data's order), the world's mark
struct WorldDirectLink {
    void (*vif1)(uint32_t tag_addr, const uint8_t* codes, const uint8_t* data, uint32_t qwc) = nullptr;
    void (*tie)(const TieTemplate* t, uint32_t start, const uint32_t rec[24], const uint8_t* col, uint32_t ncol) = nullptr;
    void (*key)(uint64_t key) = nullptr;
    // (a shrub's: `rec`'s fog word +4.w, its fog worked out on the VU1 stage with the pass's constants: world_direct_shrub_fog)
    void (*shrub)(const TieTemplate* t, uint32_t start, const uint32_t rec[24], const uint8_t* col, uint32_t ncol) = nullptr;
    // (RAC2_MRP_WORLD_SHADOW=1, testing) a record made here only to be compared with the VU1 stage's for the same instance (the
    // block drawn as before), and a block's start
    void (*shadow)(bool shrub, const TieTemplate* t, uint32_t start, const uint32_t rec[24], const uint8_t* col, uint32_t ncol) = nullptr;
    void (*shadow_mark)() = nullptr;
    // the VU1 stage told to leave out `n` tie instances (g_tie_skip) there, in the data's order
    void (*tie_skip)(uint32_t n) = nullptr;
    void (*shrub_skip)(const uint32_t* counts, uint32_t n) = nullptr;
    // (world_tie_b_learn) the VU1 stage told to keep a copy of its VU1 (at world_tie_chain_a's first block: its program and constants
    // loaded), and to learn the class `key` from `vif` (`bytes`: chain a's form of a chain b block's class part, its tags' codes and
    // data) replayed on that copy
    void (*tie_snap)() = nullptr;
    void (*tie_learn)(uint64_t key, const uint8_t* vif, uint32_t bytes) = nullptr;
};
void world_direct_install(const WorldDirectLink& link);
// (the VU1 stage's thread, rc_gpu.cpp tie_put) the class key the game's thread sent last (0: none), and a record's template found
// for it: the next walks draw that class's instances themselves
uint64_t world_direct_pending_key();
void world_direct_learn(const TieTemplate* t, uint32_t start);
void world_direct_set_pending(uint64_t key);
// (the VU1 stage's thread) a shrub instance's fog from its row 3's w, as the shrub program works it out: r3w * vf30.z + vf30.w, clamped
// to [vf29.x, vf29.y], FTOI4 (src/game/render/vu1_shrub.cpp)
uint32_t world_direct_shrub_fog(const VUState& s, uint32_t r3w);

// (the game's thread, template_life.h) at a chain's end: no block is waiting for its turn with a template (the chain stopped inside one);
// then the templates to let go forgotten: the walk makes nothing with them from here on
bool world_direct_between();
void world_direct_forget(const TieDead& dead);

// RAC2_MRP_WORLD_DIRECT (with the world drawn natively): bit 1 the ties' instances as records from the chain, bit 2 the shrubs'; 3 by
// default; 0 as before. RAC2_MRP_WORLD_SHADOW=1 (testing): the records made and compared with the VU1 stage's, the chain drawn as before
int world_direct_mode();
bool world_direct_shadow();

// RAC2_MRP_WORLD_RESIDENT (with the walk above; docs/mrp-world.md, "The world off VU1"): bit 1 a known class's block taken whole --
// its class part and every instance, nothing of it on VU1 (the class's geometry the template the GPU keeps: per frame only the
// instances' records) --, bit 2 the tfrag pieces' records made by the walk without keeping VU1's memory the original's
// (world_tfrag_direct.h); bit 4 (with bit 1) the near-camera variants too -- world_tie_chain_b's ties (the clipping program
// 736ffd33c9602310) and the shrub chain's second program's blocks (202c265b05300479) drawn with the classes' templates, their rows
// turned from the view's clip space to the GS's by the programs' viewport, the GPU clipping them; 7 by default; 0 as before (the
// world's VU1 kept quadword for quadword the original's)
int world_resident_mode();
// RAC2_MRP_TIE_B_LEARN (with bit 4 above; docs/mrp-world.md, "The classes seen only near the camera"): a world_tie_chain_b class not
// learnt from chain a -- its blocks VU1's, the clipping program having no hand port to learn from -- learnt on the VU1 stage from its own
// class part, replayed on a copy of VU1 that still holds chain a's program (its class start, then the instance draw's template); 1 by
// default, 0 as before; 2 (testing) also the classes chain a taught, a few times each: the template learnt so compared with chain a's
// (the same template, interned: the same pointer), nothing learnt for them
bool world_tie_b_learn();
int world_tie_b_learn_mode();
// (the VU1 stage's thread) the template the walk knows for `key` (nullptr: none)
const TieTemplate* world_direct_known(uint64_t key);

// RAC2_MRP_WALK_FAST (docs/mrp-world.md, "The world's walk on the game's thread"): bit 1 the walk's bookkeeping cheaper on the game's
// thread -- a class's key, template and vertex count found in one flat table, the instances' tags read once, the records written
// straight into the VU1 stage's batch --; bit 2 (with the lean tfrag walk) the tfrag pieces' unpacks and records on the VU1 stage,
// the game's thread handing on the tags as they are (world_tfrag_direct.h); 3 by default, 0 as before. The same records, the same
// order.
int world_walk_fast_mode();
bool world_walk_fast();
// (RAC2_MEM_STATS, the game's thread) the walk's tables told (runtime/mem_stats.h)
void world_direct_mem();

}  // namespace rac2::mrp

#endif
