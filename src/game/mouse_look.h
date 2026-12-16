// The Direct mouse (rac1-native's #117, its docs/input.md): the mouse's movement turns the follow camera by an angle
// proportional to it, with no stick in between. The host gives the angles (host/controls.h: Bindings::mouse_direct); they are
// taken at the follow camera's next update, whole. Without mouse movement nothing here runs.
#ifndef RAC2_GAME_MOUSE_LOOK_H
#define RAC2_GAME_MOUSE_LOOK_H

#include <cstdint>

namespace rac2::game {

// (the host's thread) Whether the game takes the mouse's angles now: the follow camera is the one playing. If not (the first-person
// view, the strafe, the menus, cutscenes, the levels' own cameras) the mouse is the right stick.
bool mouse_look_direct();
// (the host's thread) The view turned by `yaw` (radians, right positive) and `pitch` (down positive) at its next update
void mouse_look_add(float yaw, float pitch);

// (the game's thread, camera_select) Around the active camera's type update
class MouseLookScope {
public:
    explicit MouseLookScope(uint32_t cam);
    ~MouseLookScope();
    MouseLookScope(const MouseLookScope&) = delete;
    MouseLookScope& operator=(const MouseLookScope&) = delete;

private:
    bool stick_set_ = false;
    float stick_ = 0.0f;
    uint32_t work_ = 0;   // (the turn lent: the camera's work block)
    float turn_ = 0.0f;
};

}  // namespace rac2::game

#endif
