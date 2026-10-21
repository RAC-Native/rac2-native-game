// Who draws the GS replica's primitives: the software GS (gs_raster, into the replica's local memory) or a GPU
// renderer (src/render/), which keeps the frames it draws in its own images. A GPU backend must keep the local memory
// and its images in step where the game can tell the difference:
//   - an upload into a frame the GPU holds (the game putting a picture back) reaches its image before the next draw;
//   - a read of the local memory (the GS -> EE transfer, a texture read in a format the GPU cannot sample) first gets
//     the GPU's pixels;
//   - the PCRTC shows the GPU's frame.
#ifndef RAC2_RUNTIME_GS_GS_BACKEND_H
#define RAC2_RUNTIME_GS_GS_BACKEND_H

#include <runtime/gs/gs_emu.h>
#include <runtime/gs/gs_raster.h>

#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

namespace rac2::gs {

class Backend {
public:
    virtual ~Backend() = default;
    // A primitive at its kick (on the game's thread, in the GS's order).
    virtual void draw(Gs& gs, const Primitive& p) = 0;
    // A host -> local transfer starts: the rectangle (x, y, w, h) of the buffer at block `bp` (`bw` x 64 pixels wide,
    // format `psm`) is about to be written into the local memory (its data follow, before any later primitive).
    virtual void upload(Gs& gs, uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) = 0;
    // The local memory at block `bp` is about to be read by the EE (a local -> host transfer): the frame drawn there,
    // if the GPU holds it, is written into the local memory first.
    virtual void store(Gs& gs, uint32_t bp, uint32_t bw, uint32_t psm) = 0;
    // A vsync: the picture the PCRTC shows now (`crtc`) is published to the host's window.
    virtual void vsync(Gs& gs, const Pcrtc& crtc) = 0;
    // (testing) every frame the GPU drew written into the local memory
    virtual void sync_all(Gs& gs) { (void)gs; }
    // (threads: the drawing on its own thread, the GS replica on another) the local memory's lock, held around the
    // backend's reads and writes of the local memory and of the replica's texture decodes; and the count of the backend's
    // writes into the local memory (a decode made before one may be stale: the drawing decodes it again)
    virtual void set_memory_lock(std::mutex* m) { (void)m; }
    virtual uint32_t memory_writes() const { return 0; }
    // (threads, with the drawing idle) the local memory's bytes [lo, hi) that uploads marked and the backend has not
    // read yet: it reads them from the memory when it next draws into, samples or shows their frame
    virtual void pending_uploads(std::vector<std::pair<uint32_t, uint32_t>>& out) const { out.clear(); }
};

}  // namespace rac2::gs

#endif
