// The MRP's reader of the 2D (docs/mrp-sky-fx-hud.md, "The 2D read by the MRP"), after rac1-native's mrp_chain (its commit 2066123):
// the GIF data the GS stage receives -- DIRECT (path 2), path 3, the VU1 programs' kicks (path 1) -- read by a parser of its own,
// with a register file of its own (the GS's when it starts, then every register the data write, and the writes the records and the
// world's hand-off make), its own vertex queue and primitive assembly. The primitives not kicked by a VU1 program -- the 2D: the HUD,
// the text, the menus, the fades, the game's copies of its frame and its passes over it -- are drawn in the place of the replica's,
// with the GS state the reader read. The GS replica keeps what is game state or the 3D's: the uploads into the local memory (the
// game reads them back), the texture decodes from it, and the 3D's state (the VU1 programs' kicks, the records).
//
// RAC2_MRP_CHAIN=mrp (the default with RAC2_RENDERER=mrp) / replica (or 0): the replica's 2D primitives, as before.
// RAC2_MRP_CHAIN_CHECK=1 (testing): the replica's drawn, each compared with the reader's field by field (rac1's RAC1_MRP_CHAIN_CHECK);
// a line every 600 vsyncs, the first differences printed.
#ifndef RAC2_RUNTIME_MRP_CHAIN_2D_H
#define RAC2_RUNTIME_MRP_CHAIN_2D_H

namespace rac2::gs {
class Gs;
}

namespace rac2::mrp {

// 0 off (the replica's 2D), 1 the reader's 2D drawn, 2 the check
int chain_2d_mode();
// (the GS stage set up) the reader attached to `gs`, its registers the GS's now
void chain_2d_install(gs::Gs& gs);
// (a vsync, the GS stage's thread) the check's counts printed every 600 vsyncs
void chain_2d_vsync(gs::Gs& gs);

}  // namespace rac2::mrp

#endif
