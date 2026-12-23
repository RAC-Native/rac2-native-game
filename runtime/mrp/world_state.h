// The GS state the world's groups are drawn with, made by the MRP (docs/mrp-world.md, "The world's own drawing state"): a register
// file of the world's own -- the GS's at the start of each run of the world's chain, then every register write the world's GIF data
// make (read here: the tags' PRE, PACKED's PRIM, TEX0 / CLAMP and A+D, REGLIST) and each group's A+D writes and PRIM from its record
// (a tie's or shrub's plan, a tfrag's layout) -- and a group's drawing state from it, as the GS reads it at a kick. At the world's
// end the registers it changed are written into the GS's as their last values (rc_gpu.cpp, the element after the world).
#ifndef RAC2_RUNTIME_MRP_WORLD_STATE_H
#define RAC2_RUNTIME_MRP_WORLD_STATE_H

#include <cstdint>

namespace rac::gs {
struct DrawState;
}
namespace rac2::gs {
using rac::gs::DrawState;
}

namespace rac2::mrp {

struct TieDraw;
struct TfragDraw;

constexpr uint32_t kWorldRegs = 0x80;

// (the GS stage's thread) a run of the world's chain begins: its register file the GS's `regs`
void world_state_begin(const uint64_t* regs);
// GIF data the world sends the GS (a VU1 kick, DIRECT, PATH3), in order
void world_state_gif(const uint8_t* p, uint32_t qwc);
// group `group` of a record (a tie's / shrub's or a tfrag's: one of the two): its A+D writes and PRIM applied, `st` its drawing
// state as the GS takes it at the group's kick
void world_state_group(const TieDraw* tie, const TfragDraw* tfrag, uint32_t group, gs::DrawState& st);
// the world's register file now
const uint64_t* world_state_regs();
// whether register `r` is one the file follows (the drawing state's and the context's; not the vertices' RGBAQ, ST, UV, XYZ*, FOG)
bool world_state_follows(uint32_t r);

}  // namespace rac2::mrp

#endif
