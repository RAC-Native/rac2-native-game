// The recompiled game's graphics: the VIF1 and GIF DMA data (rc_hw's sinks) go to the GS replica (runtime/gs/gs_emu:
// VU1 programs on the VU interpreter, GIF packets, uploads), whose primitives the software GS (gs_raster) draws into
// its local memory as they are kicked; at each vsync the picture the PCRTC shows is read.
// Testing: RAC2_DUMP_FRAMES=<dir> writes every RAC2_DUMP_EVERY-th picture (default 60) there as a PPM.
#ifndef RAC2_RUNTIME_RECOMP_RC_GPU_H
#define RAC2_RUNTIME_RECOMP_RC_GPU_H

#include <cstdint>
#include <vector>

namespace rac::gs_gpu {
class Backend;
}
namespace rac2::gs {
using rac::gs_gpu::Backend;
}

namespace rac2::rc {

// The GPU renderer that draws the primitives instead of the software GS (null: the software GS). Set before the game
// starts; it lives until the game ends. gpu_vsync then hands it the PCRTC and reads no picture.
void gpu_set_backend(gs::Backend* backend);

void gpu_install();  // after hw_install
// The GS thread (rc_gpu.cpp) drained and stopped, the GS back on the caller's thread: before the backend goes.
void gpu_stop();
// (the game's thread) Waits until the GS stage has taken all it was sent: its local memory (gs_global().vram()) can then be read,
// but for what the drawing writes back of its targets.
void gpu_drain();
// A vsync: the picture shown now, into `rgba` (w x h, 0xAABBGGRR); false when the display is off.
bool gpu_vsync(std::vector<uint32_t>& rgba, int& w, int& h);
// (RAC2_GS_DEPTH 2 or more, the GS threads on) `fn(arg)` called on the GS threads each time they finish a vsync (its picture
// published) instead of by the caller after gpu_vsync: true when so (src/host/game.cpp's pacing); false: the caller's, as before.
bool gpu_vsync_drawn_async(void (*fn)(void*), void* arg);
// (any thread) The vsyncs whose picture the GPU renderer has published: the n-th's shows what the game sent before its n-th gpu_vsync.
uint64_t gpu_vsyncs_published();
// Primitives drawn since the start (testing).
uint64_t gpu_primitives();

}  // namespace rac2::rc

#endif
