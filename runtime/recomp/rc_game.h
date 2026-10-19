// The game's own functions the run time replaces (tools/recomp/overrides.txt), where the host stands in for a
// piece of hardware the generated code would drive (SCUS-97268 v1.01 addresses).
//   front 0x34ef58  the movie player (libmpeg on the IPU): no IPU model yet, so a movie is "not opened" and the
//                   game goes on as it does for a movie it cannot open
#ifndef RAC2_RUNTIME_RECOMP_RC_GAME_H
#define RAC2_RUNTIME_RECOMP_RC_GAME_H

namespace rac2::rc {

// Registers the replacements (before the game runs).
void game_register();

}  // namespace rac2::rc

#endif
