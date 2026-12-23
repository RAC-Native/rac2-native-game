// The controllers: the game's libpad2 (scePad2*, on the IOP's dbcman / pad2 modules) replaced by host state
// (tools/recomp/overrides.txt, core):
//   0x128900 CreateSocket(param, buf) -> the port (param's second word)
//   0x128c18 GetState(socket)         -> 1 (stable) for a connected port, else 0
//   0x128b28 GetButtonProfile(socket, out) / 0x128f50 GetActProfile(socket, out) -> a DualShock 2's
//   0x128a50 Read(socket, out)        -> 18 bytes: buttons (2, active low), sticks (4: rx ry lx ly), pressures (12)
//   0x128fd0 SetAct(...)              -> 1, the motors' levels kept (pad_motors)
// The host sets the state (pad_set); testing: RAC2_PAD_SCRIPT="<vsync>:<buttons>,..." presses buttons from a vsync on
// (names: start select cross circle square triangle up down left right l1 l2 r1 r2 l3 r3, next / prev (the weapon), '+' joined; '-' none), e.g.
// "600:start,610:-,900:cross,910:-".
#ifndef RAC2_RUNTIME_RECOMP_RC_PAD_H
#define RAC2_RUNTIME_RECOMP_RC_PAD_H

#include <cstdint>

namespace rac2 {
struct EeCpu;
}

namespace rac2::rc {

// The game's button bits (libpad's, as the game reads them: 1 = pressed)
enum PadButton : uint16_t {
    kPadL2 = 0x0001, kPadR2 = 0x0002, kPadL1 = 0x0004, kPadR1 = 0x0008,
    kPadTriangle = 0x0010, kPadCircle = 0x0020, kPadCross = 0x0040, kPadSquare = 0x0080,
    kPadSelect = 0x0100, kPadL3 = 0x0200, kPadR3 = 0x0400, kPadStart = 0x0800,
    kPadUp = 0x1000, kPadRight = 0x2000, kPadDown = 0x4000, kPadLeft = 0x8000,
};

struct PadState {
    bool connected = false;
    uint16_t buttons = 0;                        // PadButton bits
    uint8_t lx = 0x80, ly = 0x80, rx = 0x80, ry = 0x80;  // sticks, 0x80 centred
    bool next_weapon = false, prev_weapon = false;       // the PC's own actions, not the pad's (src/game/hero/weapon_step.h)
};

void pad_register();                    // the overrides (before the game runs)
void pad_set(int port, const PadState& s);
void pad_vsync();                       // (the script's presses; the filter)
// The host's look at the first port's state before the game reads it, once a vsync on the game's thread (the script's presses
// included): what it returns is what the game sees (the host's own menus over the game's take their buttons).
using PadFilter = PadState (*)(const PadState& in, void* user);
void pad_set_filter(PadFilter f, void* user);
// What the game reads from a port this vsync (the filter's and the script's result).
PadState pad_seen(int port);
// The shoulder buttons that turn the quick select's ring while it is open never reach the game (rc_rings.cpp).
PadState rings_pad(const PadState& in);
// The vibration the game last set on a port: the small motor on / off, the big one's level.
struct PadMotors {
    bool small = false;
    uint8_t big = 0;
};
PadMotors pad_motors(int port);
// (the debug tools, src/_devtools) called on the game's thread at each Read the game makes (its pad poll, once a frame
// while it runs), with the game's context: where the host may call the game's own functions (on a copy of it) and write
// its memory between two of its reads. Null: none.
using GameHook = void (*)(EeCpu& c);
void pad_set_game_hook(GameHook hook);
// The PC's actions, called the same way (before the debug tools' hook): the game's own additions (src/game/hero/weapon_step.cpp)
void pad_set_action_hook(GameHook hook);

}  // namespace rac2::rc

#endif
