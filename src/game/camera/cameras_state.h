// The cameras' storage (rac1-native's src/game/camera/cameras_state.h, docs/native.md stage C): where the fields
// cameras.h names live. RAC2 keeps them in EE memory only, as rac1's RAC1_CAMERAS=ee (its default): every field is read
// and written at its EE address. rac1's native storage (a host object for the live flags, the fixed words and the
// per-frame copies) comes to RAC2 with the engine's shared view and storage (rac-engine docs/camera.md, step D1), not
// before; until then cameras.h's `native()` is false at compile time and its branches fold away.
#ifndef RAC2_GAME_CAMERA_CAMERAS_STATE_H
#define RAC2_GAME_CAMERA_CAMERAS_STATE_H

namespace rac2::game {

// the cameras' fields in a host object (rac1: RAC1_CAMERAS=native); RAC2: never (EE memory only)
inline constexpr bool g_cameras_native = false;

}  // namespace rac2::game

#endif
