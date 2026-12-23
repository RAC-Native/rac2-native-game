// The Modern control style on RC2 (rac-engine docs/control-styles.md: the player's style, rac::control): with a weapon in
// hand L2 aims, the view over the shoulder or centred, Ratchet faces the aim and strafes, R2 fires, the shots go to the
// screen's centre. Not a port: host code between the game's frames, nothing of it runs (nor is anything written) with the
// style Third Person, the original game's.
//
// How: camera_update's port calls control_style_view once the game's view is set and before its angles are taken; there
// the view is put on the aim, the hero turned to it with the game's own strafe, and the shots' direction written. The
// update of the weapon in hand is bracketed (from its first aim, in the dispatch's table): in it the game's first-person
// aim flag is on, so that the weapon casts its own ray through the screen's centre and draws its own reticle.
#ifndef RAC2_GAME_CONTROL_STYLE_H
#define RAC2_GAME_CONTROL_STYLE_H

#include <rac/control/feel.h>
#include <rac/control/style.h>
#include <runtime/recomp/rc_pad.h>

namespace rac2::game {

// (any thread) the player's settings, taken by the game's thread at its next frame
void control_style_set(const rac::control::Settings& s);
// the pad's filter (rc::pad_set_filter; the game's thread, once a vsync): the triggers the style takes
void control_style_install();

// (the game's thread) camera_update's, once the view is copied from the camera
void control_style_view();
// (the host's thread) Whether the aim is on, and then the Direct mouse's angles for it (radians, right and down positive; game/mouse_look.h
// takes them for the follow camera): the mouse's own, whatever the Camera options say of the stick
bool control_style_mouse_direct();
void control_style_mouse_add(float yaw, float pitch);
// (any thread) a DualSense's triggers for what the player does now (rac/control/feel.h); off outside the gameplay
rac::control::TriggerFeel control_style_triggers();

}  // namespace rac2::game

#endif
