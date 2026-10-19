// The recompiled game's graphics: the VIF1 and GIF DMA data (rc_hw's sinks) go to the GS replica (runtime/gs/gs_emu:
// VU1 programs on the VU interpreter, GIF packets, uploads), whose primitives the software GS (gs_raster) draws into
// its local memory as they are kicked; at each vsync the picture the PCRTC shows is read.
// Testing: RAC2_DUMP_FRAMES=<dir> writes every RAC2_DUMP_EVERY-th picture (default 60) there as a PPM.
#ifndef RAC2_RUNTIME_RECOMP_RC_GPU_H
#define RAC2_RUNTIME_RECOMP_RC_GPU_H

#include <cstdint>
#include <vector>

namespace rac2::rc {

void gpu_install();  // after hw_install
// A vsync: the picture shown now, into `rgba` (w x h, 0xAABBGGRR); false when the display is off.
bool gpu_vsync(std::vector<uint32_t>& rgba, int& w, int& h);
// Primitives drawn since the start (testing).
uint64_t gpu_primitives();

}  // namespace rac2::rc

#endif
