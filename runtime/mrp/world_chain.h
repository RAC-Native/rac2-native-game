// The world passes' part of the frame's chain (docs/mrp-world.md, "The world's chain"): render_frame notes where the tfrag, tie and
// shrub passes wrote their chain (rac1-native's scene_note_pass), so that the DMA's sink knows which VIF1 data is the world's.
#ifndef RAC2_RUNTIME_MRP_WORLD_CHAIN_H
#define RAC2_RUNTIME_MRP_WORLD_CHAIN_H

#include <cstdint>

namespace rac2::mrp {

// (the game's thread) a frame's passes begin: the frame before's ranges kept (its chain may still be sent), older ones dropped
void world_chain_frame();
// (the game's thread) a world pass wrote its chain's tags in [first, end) of the packet buffer
void world_chain_note(uint32_t first, uint32_t end);
// whether a chain tag at `addr` is a world pass's (the last two frames' ranges)
bool world_chain_at(uint32_t addr);

// RAC2_MRP_WORLD_CHAIN (with the world drawn natively, world_native_on): 1 (the default) the world's chain run on a VU1 of its own
// (rc_gpu.cpp: its micro memory, registers and VIF state; its data memory VU1's at each run's start, VU1's again at its end -- the
// tfrag program reads memory its records do not write), the GS registers it changed written after it as their last values; 0 on
// VU1 itself, as before. Proved by RAC2_MRP_WORLD_STATE_CHECK=1 (docs/mrp-world.md)
int world_chain_mode();

// RAC2_MRP_WORLD_STATE_CHECK (testing): 1 every primitive and record the GS stage makes hashed, a line per vsync; 2 the same, and the
// VU1's and the GS's state put back at the end of each run of the world's chain as it was at its start -- as if the world had not
// been sent. Two runs, 1 and 2, the same lines: nothing after the world reads what it leaves in VU1 or the GS.
int world_state_check();

}  // namespace rac2::mrp

#endif
