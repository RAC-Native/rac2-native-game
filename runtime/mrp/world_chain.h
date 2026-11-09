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
void world_chain_vsync();

// RAC2_MRP_WORLD_CHAIN (with the world drawn natively, world_native_on): 1 (the default) the world's chain run on a VU1 of its own
// (rc_gpu.cpp: its micro memory, registers and VIF state; its data memory VU1's at each run's start, VU1's again at its end -- the
// tfrag program reads memory its records do not write), the GS registers it changed written after it as their last values; 0 on
// VU1 itself, as before. Proved by RAC2_MRP_WORLD_STATE_CHECK=1 (docs/mrp-world.md)
int world_chain_mode();
int world_state_check();
// (with the world drawn natively) the tie and tfrag culls send an instance that crosses only the sides of the PS2's guard band (not
// the near plane) to the plain program, not the clipping one: the GPU clips it (and the clipping list's 64 entries, full at 32:9,
// no longer drop ties). The port checker sees it as a difference from the original (docs/mrp-world.md). RAC2_MRP_WORLD_SIDES=0
// (testing): as the original
bool world_sides_on();
bool world_native_on();

}  // namespace rac2::mrp

#endif
