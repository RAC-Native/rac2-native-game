// The behaviour trace (RAC2_BEHAV_TRACE=<file>; docs/verify.md): at the end of each vsync the game ran, a snapshot of what the game
// does -- the level, the game's mode, its random number generator, the bolts; the hero's position, angles, velocity, nanotech, item in
// hand and its ammo, his moby's state and animation; every live moby's class, uid, state, position, angles, scale and animation, sorted
// by uid (then slot, class); the camera's position, rows and the view's tangents; the sound commands that started, stopped or paused a
// sound or a stream during the vsync -- written in a binary format of its own (R2BT) that does not depend on where the game keeps
// them. tools/test/verify_trace.py compares two traces and names the first frame, entity and field that differ. rac1-native's stage 1
// (RAC1_BEHAV_TRACE, R1BT) is the model.
#ifndef RAC2_HOST_BEHAV_TRACE_H
#define RAC2_HOST_BEHAV_TRACE_H

#include <cstdint>

namespace rac2::host {

// RAC2_BEHAV_TRACE opened and its header written (nothing without it).
void behav_trace_init();
void behav_trace_shutdown();
bool behav_trace_active();
// The vsync's snapshot, with the sound commands gathered since the last (game_vsync's end).
void behav_trace_frame(uint64_t vsync);

}  // namespace rac2::host

#endif
