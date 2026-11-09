// The 2D handed to the MRP by the game's own 2D calls (docs/mrp-sky-fx-hud.md, "The 2D from the game's calls"): a call that
// builds a 2D primitive's packet -- hooked by tools/recomp/fixes.py -- makes the primitive here from its own arguments, as the MRP
// draws it: the GS state its packet sets, its vertices. The DMA's sink hands that on in the place of the packet's data, and the
// MRP's 2D reader (chain_2d.cpp) draws it and keeps its register file as the packet would have left it: the packet is still
// written (the game's memory as before) but not read.
//
// The calls made so far:
//   - the textured rectangle (level 1's 0x2dd870, every image's copy: rc::d2_rect_in / out) -- the HUD's and the menus' icons and
//     panels, the vendor's pictures: a REGLIST packet of CLAMP_1 (the rectangle's REGION_CLAMP), TEX0_1, PRIM (a strip, textured,
//     blended, UV), four RGBAQ / UV / XYZ2 vertices, CLAMP_1 back to CLAMP.
//
// RAC2_MRP_2D_CALLS=1 (the default with the MRP's 2D reader, RAC2_MRP_CHAIN=mrp) / 0: the packets read; check (testing): the packets
// read and each native primitive compared with the reader's, field by field (a line every 600 vsyncs, the first differences said).
#ifndef RAC2_RUNTIME_MRP_D2_NATIVE_H
#define RAC2_RUNTIME_MRP_D2_NATIVE_H

#include <cstdint>

namespace rac2::gs {
class Gs;
}

namespace rac2::mrp {

// a textured rectangle (the game's 0x2dd870): its packet's register writes, in its order
struct D2Quad {
    uint64_t clamp = 0, tex0 = 0, prim = 0;
    uint64_t xyz[4] = {};   // XYZ2: X | Y << 16 (the GS's, XYOFFSET in) | Z << 32
    uint64_t uv[4] = {};    // UV: U | V << 16, in sixteenths
    uint32_t rgba[4] = {};  // RGBAQ (its Q 0)
    uint64_t clamp_after = 0;
    uint64_t pad[2] = {};
};
static_assert(sizeof(D2Quad) % 16 == 0, "a whole number of quadwords: the stages' records");

// 0 off (the packets read), 1 the calls' primitives drawn, 2 the check
int d2_mode();

// (the game's thread) the primitive whose packet the call wrote at [lo, hi)
void d2_note(uint32_t lo, uint32_t hi, const D2Quad& q);
// (the DMA's sink) the primitive whose packet's data -- past its DMA tag -- is the transfer at `addr` of `qwc` quadwords, while the
// memory there is as the call left it; null none
const D2Quad* d2_at(uint32_t addr, uint32_t qwc);
// (the game's thread) a vsync: the notes of the frames before forgotten; the counts every 600 vsyncs
void d2_vsync();
// (the counts) a primitive handed on in its packet's place
void d2_sent();

// (the GS stage, chain_2d.cpp) the call's primitive drawn by the 2D reader, its register file left as the packet leaves it; `check`:
// compared with the reader's from the packet that follows instead
void chain_2d_quad(gs::Gs& gs, const D2Quad& q, bool check);

}  // namespace rac2::mrp

#endif
