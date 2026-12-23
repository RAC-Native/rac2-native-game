// See mouse_look.h. The follow camera's code is level 1's here (its update 0x4295c8: the offset eased, the stick read 0x4281a8, the
// turn 0x428328, the collision, the place, the aim); what it reads is at the same addresses in every level.
#include "game/mouse_look.h"

#include "game/camera/cameras.h"
#include "game/fpu.h"
#include "game/math/vecmath.h"

#include <runtime/recomp/rc_runtime.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace rac2::game {

namespace {

using fpu::lwc1;
using fpu::swc1;
using rc::rd;

constexpr int16_t kFollowCamera = 0;             // the camera type
constexpr uint32_t STICK_RY = 0x00138284;        // the right stick's up / down, -1 .. 1
constexpr uint32_t INVERT_Y = 0x001a7ba4;        // the Camera options' up / down: 0x4281a8 takes the stick as it is at 0, else negated
constexpr uint32_t STRAFE = 0x0018b274;          // (halfword) frames left of the strafe: the camera is then held behind him
constexpr uint32_t CARRY_TURN = 0x00189f7c;      // the turn given to him from outside this frame (the w of 0x189f70, added to what carries
                                                 // him): the camera takes it whole (0x423ad8, then 0x428328), where its offset
                                                 // turned before its update would be eased back
constexpr uint32_t WORK_CARRY = 0x1e0;           // the camera's copy of it, kept while 0x423ad8 does not write it
constexpr uint32_t WORK_OFFSET = 0x160;          // in the camera's work block: its place from what it follows
constexpr uint32_t WORK_STICK = 0x1c0;           // the stick's springs: +8 the pitch (-1 .. 1), +0xc its speed, +0x10 flags (2: a scripted pitch)
constexpr float kPitchRange = 0.6982f;           // the elevation at a pitch of 1 (rac1's 0x3f32b8c2)
constexpr int64_t kStale = 300;                  // ms without the follow camera (a pause, a load) after which the mouse is the stick again: more
                                                 // than a frame of the slowest PC
constexpr float kDead = 0.3f;                    // the stick's dead zone (0x428328)

std::mutex g_m;
float g_yaw = 0.0f, g_pitch = 0.0f;              // the host's, not taken yet
std::atomic<int64_t> g_ran_ms{-1000000};         // when the follow camera last ran with the mouse taken (the host's clock); another
                                                 // camera's update puts it back

bool g_hold = false;                             // the mouse holds the pitch (since its last movement, until the stick's)
float g_hold_pitch = 0.0f;                       // where

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// (testing) RAC2_SIM_MOUSE=<from>:<to>:<yaw>:<pitch>[;...]: those angles at each follow camera's update from .. to-1, counted
// from the level's first; RAC2_MOUSE_LOOK_TRACE=1: the view's angles every 30 updates
struct Test {
    const char* sim = std::getenv("RAC2_SIM_MOUSE");
    bool trace = std::getenv("RAC2_MOUSE_LOOK_TRACE") != nullptr;
    unsigned long long n = 0;
    void frame(uint32_t off, uint32_t stick, float& yaw, float& pitch) {
        for (const char* p = sim; p != nullptr && *p != 0;) {
            unsigned long long a = 0, b = 0;
            float x = 0.0f, y = 0.0f;
            if (std::sscanf(p, "%llu:%llu:%f:%f", &a, &b, &x, &y) == 4 && n >= a && n < b) yaw += x, pitch += y;
            while (*p != 0 && *p != ';') ++p;
            if (*p == ';') ++p;
        }
        if (trace && n % 30 == 0)
            std::fprintf(stderr, "[mouse look] update %llu: the view's heading %.4f, its height %.3f, the pitch %.3f\n", n,
                         static_cast<double>(std::atan2(-lwc1(off + 4), -lwc1(off))), static_cast<double>(lwc1(off + 8)), static_cast<double>(lwc1(stick + 8)));
        ++n;
    }
};

}  // namespace

bool mouse_look_direct() { return now_ms() - g_ran_ms.load(std::memory_order_relaxed) < kStale; }

void mouse_look_add(float yaw, float pitch) {
    std::lock_guard<std::mutex> lock(g_m);
    g_yaw += yaw, g_pitch += pitch;
}

MouseLookScope::MouseLookScope(uint32_t cam) {
    float yaw, pitch;
    {
        std::lock_guard<std::mutex> lock(g_m);
        yaw = g_yaw, pitch = g_pitch;
        g_yaw = g_pitch = 0.0f;
    }
    if (rd<int16_t>(cam + 0x86) != kFollowCamera || rd<uint16_t>(STRAFE) != 0) {
        g_hold = false;
        g_ran_ms.store(-1000000, std::memory_order_relaxed);
        return;
    }
    const int64_t now = now_ms();
    if (now - g_ran_ms.exchange(now, std::memory_order_relaxed) >= kStale) yaw = pitch = 0.0f;  // (moved while it stood still: not a jump now)
    const uint32_t work = rd<uint32_t>(cam + 0x70), off = work + WORK_OFFSET, stick = work + WORK_STICK;
    static Test test;
    if (test.trace || test.sim != nullptr) test.frame(off, stick, yaw, pitch);
    if (yaw != 0.0f) {  // (a heading grows to the left)
        turn_ = lwc1(CARRY_TURN), work_ = work;
        swc1(CARRY_TURN, angle_add(turn_, -yaw));
    }
    const float y = lwc1(STICK_RY);
    if ((rd<uint32_t>(stick + 0x10) & 2) != 0 || std::fabs(y) > kDead) {  // a scripted pitch, or the stick's: theirs
        g_hold = false;
        return;
    }
    if (pitch != 0.0f) {  // (a positive pitch raises the camera: the view looks down)
        if (!g_hold) g_hold_pitch = lwc1(stick + 8);
        g_hold = true;
        g_hold_pitch = std::fmin(std::fmax(g_hold_pitch + pitch / kPitchRange, -1.0f), 1.0f);
    }
    if (!g_hold) return;
    // the spring where the mouse put it, at rest, and for this update the stick that asks for that pitch (0x428328's
    // (stick -+ 0.3) / 0.7): the elevation is then reached at the camera's own rate
    swc1(stick + 8, g_hold_pitch);
    swc1(stick + 0xc, 0.0f);
    const float want = g_hold_pitch == 0.0f ? 0.0f : std::copysign(std::fabs(g_hold_pitch) * (1.0f - kDead) + kDead, g_hold_pitch);
    stick_set_ = true;
    stick_ = y;
    swc1(STICK_RY, rd<uint32_t>(INVERT_Y) == 0 ? want : -want);
}

MouseLookScope::~MouseLookScope() {
    if (stick_set_) swc1(STICK_RY, stick_);
    if (work_ != 0) swc1(CARRY_TURN, turn_), swc1(work_ + WORK_CARRY, turn_);
}

}  // namespace rac2::game
