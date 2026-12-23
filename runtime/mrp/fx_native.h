// The effects' producers in the frame's chain (docs/mrp-sky-fx-hud.md, "The effects"): render_frame notes the packet buffer's range
// each producer of the effects' part of the frame writes (rac1-native's mrp_fx_note), the DMA's sink marks the data of those ranges
// through the stages, and the GS replica gives their primitives the producer's kind (Primitive::fx). The kinds whose primitives are
// the world's -- projected by the game in the frame's widened view -- are drawn where the game put them, not narrowed with the 2D.
#ifndef RAC2_RUNTIME_MRP_FX_NATIVE_H
#define RAC2_RUNTIME_MRP_FX_NATIVE_H

#include <cstdint>

namespace rac2::mrp {

// the producers (render_frame's effects part, in its order)
enum : uint8_t {
    kFxListD880 = 1,   // the draw list before the effects (draw_list_d880)
    kFxLensFlare = 2,  // the lens flares (lens_flare_draw)
    kFxDecals = 3,     // the decals (decals_draw)
    kFxParticles = 4,  // the particles (particles_draw: their VU1 program)
    kFxListDa80 = 5,   // the draw list after them (draw_list_da80)
    kFxSparkles = 6,   // the sparkles (sparkles_draw)
    kFxCallbacks = 7,  // RC2's fifth list (callbacks_draw)
    kFxScreen = 8,     // the screen effects (screen_effects_draw: full-screen 2D)
    kFxKinds = 9,
};
const char* fx_kind_name(uint8_t kind);

// RAC2_MRP_FX=native (the default with RAC2_RENDERER=mrp) / replica (or 0): the effects' primitives as the replica draws them, the
// world's narrowed with the 2D where the 2D's rules take them
bool fx_native_on();
// whether the producers are marked (with the MRP's frame, either way: Primitive::fx, RAC2_MRP_FX_STATS). (Asked for every transfer
// the DMA's sink hands on: inline, made at the first call -- the host sets RAC2_RENDERER from its settings in main --; the call was
// 0.3 % of the game's thread on level 7)
bool fx_marks_env();
inline bool fx_marks_on() {
    static const bool on = fx_marks_env();
    return on;
}

// (the game's thread) a frame's effects begin: the frame before's notes kept (its chain may still be sent), older ones dropped
void fx_frame();
// (the game's thread) producer `kind` wrote its chain into [first, end) of the packet buffer
void fx_note(uint8_t kind, uint32_t first, uint32_t end);
// the producer of a chain tag at `addr` (the last two frames' notes), 0 none
uint8_t fx_at(uint32_t addr);
void fx_vsync();
// whether a producer's primitives are the world's: projected in the frame's widened view (all but the screen effects and RC2's fifth
// list: its callbacks are the levels' own 2D, Maktar's arena's challenge menu (level 2's 0x3fe250, registered by 0x2ea180) among
// them -- its panels and texts were stretched with the picture --; they take the 2D's rules, which leave the world's to the world:
// fogged, depth tested at its depths)
inline bool fx_world(uint8_t kind) { return kind != 0 && kind != kFxScreen && kind != kFxCallbacks; }

}  // namespace rac2::mrp

#endif
