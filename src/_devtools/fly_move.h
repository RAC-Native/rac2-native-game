// Flying Ratchet by hand, the part that knows no game (openly invented, src/_devtools/README.md): what the pad and the
// keyboard ask for, and the step it moves him by. rac1-native's debug move (its src/_devtools/dev_menu.cpp, hero_move_update),
// the same controls, speeds and headings. Nothing of RAC2's is in here, so that the games can share it.
#pragma once

#include <algorithm>
#include <cmath>

namespace rac2::devtools::fly {

constexpr float kDeadZone = 0.15f;   // the stick's
constexpr float kTrigger = 0.1f;     // R2 past this (-1 at rest, 1 pressed) is held
constexpr float kFast = 4.0f;        // the speed's factor with R2 / Shift
constexpr float kSpeed = 10.0f;      // metres a second
constexpr float kLongest = 0.1f;     // the longest step (seconds): a pause, a load is not flown through

// What the host's devices hold, by hand: the left stick (-1 .. 1, right and down positive) or WASD, R1 / L1 or E / Q, R2 or Shift
struct Held {
    float stick_x = 0.0f, stick_y = 0.0f, right_trigger = -1.0f;
    bool r1 = false, l1 = false;
    bool w = false, a = false, s = false, d = false, e = false, q = false, shift = false;
};
struct Ask {
    float right = 0.0f, forward = 0.0f, up = 0.0f;
    bool fast = false;
};
inline Ask ask(const Held& h) {
    const auto axis = [](float v) { return std::fabs(v) < kDeadZone ? 0.0f : v; };
    const auto pair = [](bool more, bool less) { return (more ? 1.0f : 0.0f) - (less ? 1.0f : 0.0f); };
    return {pair(h.d, h.a) + axis(h.stick_x), pair(h.w, h.s) - axis(h.stick_y), pair(h.e, h.q) + pair(h.r1, h.l1),
            h.shift || h.right_trigger > kTrigger};
}

struct Place {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float yaw = 0.0f;
};
// `at` moved for `seconds`: forward is from the camera towards him over the ground (his own facing with the camera right
// above), and he faces where he goes
inline void step(Place& at, const Ask& a, float camera_x, float camera_y, float speed, float seconds) {
    float fx = at.x - camera_x, fy = at.y - camera_y;
    const float l = std::sqrt(fx * fx + fy * fy);
    if (l > 0.01f) fx /= l, fy /= l;
    else fx = std::cos(at.yaw), fy = std::sin(at.yaw);
    const float way = speed * (a.fast ? kFast : 1.0f) * std::clamp(seconds, 0.0f, kLongest);
    const float dx = (fx * a.forward + fy * a.right) * way, dy = (fy * a.forward - fx * a.right) * way;
    at.x += dx;
    at.y += dy;
    at.z += a.up * way;
    if (dx != 0.0f || dy != 0.0f) at.yaw = std::atan2(dy, dx);
}

}  // namespace rac2::devtools::fly
