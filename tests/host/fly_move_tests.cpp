// Moving Ratchet by hand (src/_devtools/fly_move.h): rac1-native's controls, speeds and headings.
#include "_devtools/fly_move.h"

#include <cmath>
#include <cstdio>

namespace {
namespace fly = rac2::devtools::fly;
int g_failed = 0;
void check(bool ok, const char* what) {
    if (ok) return;
    ++g_failed;
    std::printf("FAILED: %s\n", what);
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
}  // namespace

int main() {
    {  // the pad: the stick's up is negative, a drift inside the dead zone nothing, R1 up, L1 down, R2 fast
        fly::Held h;
        h.stick_x = 0.14f, h.stick_y = -1.0f, h.r1 = true;
        fly::Ask a = fly::ask(h);
        check(a.right == 0.0f && a.forward == 1.0f && a.up == 1.0f && !a.fast, "the stick up and R1");
        h = {};
        h.stick_x = 0.5f, h.l1 = true, h.right_trigger = 0.2f;
        a = fly::ask(h);
        check(a.right == 0.5f && a.forward == 0.0f && a.up == -1.0f && a.fast, "the stick right, L1 and R2");
        a = fly::ask({});
        check(a.right == 0.0f && a.forward == 0.0f && a.up == 0.0f && !a.fast, "nothing held");
    }
    {  // the keyboard
        fly::Held h;
        h.w = h.a = h.e = h.shift = true;
        const fly::Ask a = fly::ask(h);
        check(a.right == -1.0f && a.forward == 1.0f && a.up == 1.0f && a.fast, "W, A, E and Shift");
    }
    // the camera behind him on x: forward is +x, right is -y; 10 metres a second, 40 fast, the longest step a tenth of a second
    fly::Place at{5.0f, 2.0f, 3.0f, 1.0f};
    fly::step(at, {0.0f, 1.0f, 0.0f, false}, 0.0f, 2.0f, fly::kSpeed, 0.05f);
    check(near(at.x, 5.5f) && near(at.y, 2.0f) && near(at.z, 3.0f) && near(at.yaw, 0.0f), "forward, away from the camera");
    fly::step(at, {1.0f, 0.0f, 0.0f, true}, 0.0f, 2.0f, fly::kSpeed, 0.05f);
    check(near(at.x, 5.5f) && near(at.y, 0.0f) && near(at.yaw, -1.570796f), "right, fast");
    fly::step(at, {0.0f, 0.0f, 1.0f, false}, 0.0f, 0.0f, fly::kSpeed, 5.0f);
    check(near(at.x, 5.5f) && near(at.y, 0.0f) && near(at.z, 4.0f) && near(at.yaw, -1.570796f), "up: his facing kept, a long wait not flown through");
    at.yaw = 0.0f;
    fly::step(at, {0.0f, 1.0f, 0.0f, false}, at.x, at.y, fly::kSpeed, 0.1f);
    check(near(at.x, 6.5f) && near(at.y, 0.0f), "the camera right above: his own facing");
    std::printf("%s\n", g_failed == 0 ? "fly move: all passed" : "fly move: FAILED");
    return g_failed == 0 ? 0 : 1;
}
