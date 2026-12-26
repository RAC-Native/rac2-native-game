// The game's own functions the run time replaces (tools/recomp/overrides.txt), where the host stands in for a
// piece of hardware the generated code would drive (SCUS-97268 v1.01 addresses).
//   front 0x34ef58  the movie player (libmpeg on the IPU): no IPU model yet, so a movie is "not opened" and the
//                   game goes on as it does for a movie it cannot open
#ifndef RAC2_RUNTIME_RECOMP_RC_GAME_H
#define RAC2_RUNTIME_RECOMP_RC_GAME_H

#include <cstdint>
#include <string>

namespace rac2::rc {

// Registers the replacements (before the game runs).
void game_register();

// The picture's aspect the game's 3D view is made for (width / height): 4:3 the game's own; wider, its horizontal view
// widened by aspect / (4:3), the vertical kept (the picture is then shown stretched to that aspect, the 2D overlays too).
void set_view_aspect(float aspect);
float view_aspect();
// The field of view: the game's own times `scale` (both angles; 1 the original), in the widened copy as the shape is
void set_view_fov(float scale);
// Options > Advanced > Skip Cutscenes: Start ends any scene or movie (the game's own skip). Off: the game's rule.
void set_skip_scenes(bool always);
// Options > Advanced > Intro Movies: Skip, the front end's movies that no press asked for (rc_intro.h) end before their first
// picture, as START ends one. Off: the game's.
void set_skip_intro(bool skip);
void intro_vsync();  // (once a vsync on the game's thread, after pad_vsync)
// Options > Advanced > Fades: Fast, the fades to black without their frames. Off: the game's.
void set_fast_fades(bool fast);
// Options > Advanced > Buy All Ammo: the vendor opens on an entry that buys all the ammo missing (rc_vendor.cpp)
void set_vendor_buy_all(bool on);
// Options > Advanced > Quick Select Rings: 1, or 3 (rc_rings.cpp). The item at a place of the ring shown; rings 2 and 3 beside a
// save's file, as the game reads and writes it
void set_quick_rings(bool on);
// An item over a place of the ring shown (rc_recovered.h) without it being the ring's, so not a save's (0 none), its ammo, and what puts
// the save's words back in the copy a save is made from: both stay until the item is out of his hands. The game's thread
void set_quick_extra(uint32_t item, uint32_t (*ammo)() = nullptr,
                     void (*save_copy)(uint32_t, uint32_t, uint32_t) = nullptr);
uint32_t quick_rows();  // the level's table of the items' versions, 0 before the quick select's first use of it
uint32_t quick_item(uint32_t place);
bool quick_open(bool& chosen);  // (the game's thread) the quick select is open, or was a few vsyncs ago; a place chosen on it
bool quick_let_go();  // (the game's thread) once: Triangle was let go before the quick select it asked for had opened
void rings_load(const std::string& save);
void rings_store(const std::string& save);
// How wide the HUD spreads in a picture wider than 4:3 (Options > Graphics > HUD): the shape of the box its side
// elements are anchored to, centred in the picture and never wider than it (0 or 4:3: the original, in the 4:3 middle;
// a huge value: the picture's whole width).
void set_hud_aspect(float aspect);
// (the DMA's sinks, the game thread) the mark of the HUD element whose packets are at EE address `a`: its side in the low byte
// (1 left, 2 right, 3 the HUD's where it is, 4 by its primitives' places -- the ship's HUD --, 5 narrowed about its middle -- a
// lock-on box --, 0 not the HUD's), a lock-on box's middle above it (x on the 512-wide screen, in sixteenths); gs::Gs::set_hud_side
uint32_t hud_mark_at(uint32_t a);

}  // namespace rac2::rc

#endif
