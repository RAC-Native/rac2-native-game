// The game's own functions the run time replaces (tools/recomp/overrides.txt), where the host stands in for a
// piece of hardware the generated code would drive (SCUS-97268 v1.01 addresses).
//   front 0x34ef58  the movie player (libmpeg on the IPU): no IPU model yet, so a movie is "not opened" and the
//                   game goes on as it does for a movie it cannot open
#ifndef RAC2_RUNTIME_RECOMP_RC_GAME_H
#define RAC2_RUNTIME_RECOMP_RC_GAME_H

namespace rac2::rc {

// Registers the replacements (before the game runs).
void game_register();

// The picture's aspect the game's 3D view is made for (width / height): 4:3 the game's own; wider, its horizontal view
// widened by aspect / (4:3), the vertical kept (the picture is then shown stretched to that aspect, the 2D overlays too).
void set_view_aspect(float aspect);
float view_aspect();

}  // namespace rac2::rc

#endif
