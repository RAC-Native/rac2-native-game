// The particles drawn from their records (docs/mrp-sky-fx-hud.md, "The particles from their records"): the particle VU1 program
// (fe3067f86e1fab03, start 0x15: particles_draw's batches, level 1's 0x325b58) stood in for by a hand port (src/game/render/vu1_particles.cpp)
// that reads the batch's records in VU memory, works out each particle's vertices as the program does (the VU's arithmetic) and
// hands them on as primitives instead of building their GIF packet and kicking it. The GS stage's 2D reader (chain_2d.cpp) draws
// them as it draws the kick's: the same register writes, the same vertex queue, the same marks.
//
// A record's kinds (its first quadword's w), as the program draws them:
//   0  a billboard (4 qw: place, colour, half sizes, TEX0): ALPHA, TEX0, RGBAQ, then a strip of 4 ST / XYZF2 round the projected place
//   1  a quad in the world (5 qw: place, colour, offset, TEX0): ALPHA, TEX0, then 4 ST(Q) / RGBAQ / XYZF2, each corner projected
//   -1 a line (4 qw: two places, two colours): ALPHA 0x44, then 2 RGBAQ / XYZF2
//   -2 a streak (6 qw: two places, an offset, two colours, TEX0): ALPHA, TEX0, RGBAQ, 2 ST / XYZF2, RGBAQ, 2 ST / XYZF2
//
// RAC2_MRP_FX_PARTICLES=1 (the default with the MRP's 2D reader) / 0: the generated port of the program; check (testing): the
// program's kicks read, and each particle's primitives compared with the reader's from the kick (a line every 600 vsyncs).
// Without the reader (RAC2_RENDERER=replica, RAC2_MRP_CHAIN=replica) or with RAC2_VU1_HAND_VERIFY the hand port writes the
// program's packet and kicks it (the verify compares it with the generated port's, bit for bit).
#ifndef RAC2_RUNTIME_MRP_FX_PARTICLES_H
#define RAC2_RUNTIME_MRP_FX_PARTICLES_H

#include <cstdint>

namespace rac2::gs {
class Gs;
}

namespace rac2::mrp {

// one particle's primitive: its packet's register writes, in its order (the words as the packet holds them: the GS reads their
// low bytes / bits)
struct FxParticle {
    int32_t kind = 0;
    uint32_t pad0[3] = {};
    uint64_t prim = 0;                 // the tag's PRIM (PRE)
    uint64_t alpha = 0, tex0 = 0;      // the two A+D writes' data (the line: ALPHA only)
    uint32_t alpha_reg = 0, tex0_reg = 0;
    uint32_t rgba[2][4] = {};          // RGBAQ (the line and the streak: two)
    uint32_t st[4][4] = {};            // ST (S, T, Q)
    uint32_t xyz[4][4] = {};           // XYZF2 (X, Y, Z << 4, the fog << 4; bit 15 ADC)
};
static_assert(sizeof(FxParticle) % 16 == 0, "a whole number of quadwords: the stages' records");

// 0 off, 1 the particles drawn from their records, 2 the check
int fx_particles_mode();

// (the VU1 stage's thread) the hand port's particles of one batch, handed to the GS stage (rc_gpu.cpp sets it; null: the hand
// port kicks its packet); `check`: compared with the kick that follows
using FxParticleSink = void (*)(const FxParticle* p, uint32_t n, bool check);
extern FxParticleSink g_particle_sink;

// (the GS stage, chain_2d.cpp) a batch's particles drawn by the 2D reader as their kick would be; `check`: compared with the
// primitives the reader makes from the kick that follows
void chain_2d_particles(gs::Gs& gs, const FxParticle* p, uint32_t n, uint32_t start, bool check);
// (the GS stage, the check) the kick being read is the one a checked batch's particles are compared with (on), or no more (off)
void chain_2d_particles_kick(bool on);

}  // namespace rac2::mrp

#endif
