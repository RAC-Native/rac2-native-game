// The host's controls: what the PC's keyboard, mouse and gamepads press on the PS2 pad (rac1-native's
// src/host/host_input.{h,cpp}, on SDL3). The game still reads its DualShock 2 (rc::pad_set); only how that state is made
// changes here.
//
// The data model is a bindings table, PS2 control -> host inputs, kept as text in controls.txt beside settings.ini
// (docs/controls.md). The game's actions are the PS2 buttons themselves (the game maps buttons to actions per context).
//
// Nothing here calls SDL (only its scancode numbers): main.cpp samples the devices into a HostState.
#pragma once

#include <rac/control/style.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rac2::host::controls {

// The PS2 pad's controls: its 16 buttons, then the two sticks' half axes; then the PC's own actions (no pad button: PadOutput)
enum class PadControl : std::uint8_t {
    kSelect, kL3, kR3, kStart, kUp, kRight, kDown, kLeft,
    kL2, kR2, kL1, kR1, kTriangle, kCircle, kCross, kSquare,
    kLeftStickLeft, kLeftStickRight, kLeftStickUp, kLeftStickDown,
    kRightStickLeft, kRightStickRight, kRightStickUp, kRightStickDown,
    kNextWeapon, kPrevWeapon,
    kLockOn,  // (the PC's: L2 and R2 at once, the Lock-On Mod's hold on one key or button, #30)
    kCount
};
constexpr int kControlCount = static_cast<int>(PadControl::kCount);
constexpr int kButtonCount = 16;

struct ControlInfo {
    const char* name;    // the file's name ("cross", "left_stick_up")
    const char* label;   // shown ("Cross", "Left stick up")
    std::uint16_t bit;   // buttons: the game's bit (rc::PadButton)
};
const ControlInfo& control_info(PadControl c);
inline const ControlInfo& control_info(int i) { return control_info(static_cast<PadControl>(i)); }

// The gamepad's buttons and axes as HostState holds them (the positions: South is Cross on a PlayStation pad)
enum PadButtonCode : int {
    kPadSouth, kPadEast, kPadWest, kPadNorth, kPadLeftShoulder, kPadRightShoulder, kPadBack, kPadStart, kPadGuide,
    kPadLeftStick, kPadRightStick, kPadDpadUp, kPadDpadRight, kPadDpadDown, kPadDpadLeft, kPadButtonCodes
};
enum PadAxisCode : int { kAxisLeftX, kAxisLeftY, kAxisRightX, kAxisRightY, kAxisLeftTrigger, kAxisRightTrigger, kPadAxisCodes };
// The mouse's buttons (SDL's button numbers less one)
enum MouseButtonCode : int { kMouseLeft, kMouseMiddle, kMouseRight, kMouseX1, kMouseX2, kMouseButtonCodes = 8 };

// A host input. kKey: an SDL scancode.
enum class InputKind : std::uint8_t { kNone, kKey, kMouseButton, kMouseAxis, kMouseWheel, kPadButton, kPadAxis };
struct HostInput {
    InputKind kind = InputKind::kNone;
    int code = 0;  // kMouseAxis: 0 x, 1 y
    int sign = 1;  // axes: +1 the positive half, -1 the negative; kMouseWheel: +1 up, -1 down
    bool operator==(const HostInput&) const = default;
};
// "key:space", "mouse:left", "mouse:+x", "mouse:wheelup", "pad:a", "pad:-lefty", "pad:+righttrigger" (rac1-native's names: the pad's are
// the SDL controller database's, a = the bottom face button)
std::string input_to_string(const HostInput& in);
bool input_from_string(std::string_view s, HostInput& out);

struct Bindings {
    std::array<std::vector<HostInput>, kControlCount> map;
    float mouse_sensitivity = 1.0f;  // 1.0: 20 pixels in a game frame (1/60 s) tilt the stick fully
    float aim_sensitivity = 1.0f;    // the Direct mouse in the Modern aim: a factor of mouse_sensitivity (rac1-native's)
    bool mouse_look = true;          // a click in the window captures the cursor for the mouse's stick bindings
    bool menu_mouse = true;          // the mouse's pointer in the menus (host/menu_mouse.h); false: the menus by pad and keyboard only
    bool mouse_direct = true;        // the mouse's movement on the right stick turns the follow camera by its angle (game/mouse_look.h); false: a stick
    bool invert_look_y = false;      // the right stick's up / down swapped, whatever drives it (pad, mouse, keys)
    // Key sensitivity: how far the keys (and mouse buttons) bound to a stick push it, per stick (kStickLeft: movement,
    // kStickRight: the camera). 1.0 the full push; 0 .. 1.5 (compute's comment: above 1.0 they stay at full)
    std::array<float, 2> key_sensitivity{1.0f, 1.0f};
};
enum StickIndex : int { kStickLeft, kStickRight };
constexpr float kKeySensitivityMax = 1.5f;
Bindings default_bindings();
std::string bindings_to_text(const Bindings& b);
// Controls missing from the text keep their defaults; "cross =" (nothing) leaves a control unbound. Unknown lines and
// inputs are skipped with a message in *warnings.
Bindings bindings_from_text(std::string_view text, std::vector<std::string>* warnings = nullptr);

// The file: $RAC2_CONTROLS_FILE, else controls.txt in the settings' folder (SDL_GetPrefPath's: ~/.local/share/rac2-native on Linux)
std::string controls_path();
// Reads the file; when it does not exist, writes the defaults there and returns them.
Bindings load_or_create(const std::string& path);
bool save(const Bindings& b, const std::string& path);
// Extra gamepad mappings, read at the start when the file is there (SDL's controller database format): gamecontrollerdb.txt
// in the settings' folder
std::string gamepad_db_path();

// What the host's devices hold, sampled once a host frame.
struct HostState {
    std::array<bool, 512> keys{};  // by SDL scancode
    std::array<bool, kMouseButtonCodes> mouse_buttons{};
    float mouse_dx = 0.0f, mouse_dy = 0.0f;  // the captured cursor's movement, in pixels a game frame (1/60 s)
    float mouse_px = 0.0f, mouse_py = 0.0f;  // the same as it is, since the last host frame
    bool wheel_up = false, wheel_down = false;  // a notch of the wheel, held a moment (WheelPulse)
    bool pad_present = false;
    std::array<bool, kPadButtonCodes> pad_buttons{};
    std::array<float, kPadAxisCodes> pad_axes{0, 0, 0, 0, -1.0f, -1.0f};  // -1..1 (the triggers rest at -1)
};
// One gamepad merged into s's (every gamepad is read): the buttons OR'ed, each stick the one deflected furthest, each
// trigger the one pressed furthest
void merge_pad(HostState& s, const bool (&buttons)[kPadButtonCodes], const float (&axes)[kPadAxisCodes]);
// Whether a pad holds anything (a button, a stick past 0.3, a trigger past -0.4)
bool pad_held(const bool (&buttons)[kPadButtonCodes], const float (&axes)[kPadAxisCodes]);
// The gamepad whose labels and vibration are used: the last one that started being held (pad_held false the frame
// before, true now). held_before / held_now: every open pad's, by index; current: the one used now (-1 none). A pad held
// all along (a drifting stick) does not take it from another. Returns the index to use (current when nothing started,
// else the last that did).
int follow_pad(int current, const std::vector<bool>& held_before, const std::vector<bool>& held_now);

// The mouse wheel's notches as presses: each held, then let go, for a time the game's pad reads cannot miss (its frames are
// not the host's). A fast scroll's wait their turn, kMaxQueued at most; the other way drops those still waiting.
class WheelPulse {
public:
    static constexpr double kHoldMs = 40.0;
    static constexpr int kMaxQueued = 4;
    void scroll(double y);                    // the wheel's movement: 1 a notch, up positive (parts of a notch add up)
    void frame(HostState& s, double dt_ms);  // once a host frame (dt_ms since the last): s's wheel_up / wheel_down
    void clear() { *this = WheelPulse{}; }

private:
    double acc_ = 0.0, left_ = 0.0;
    int queued_ = 0;  // up positive
    int held_ = 0;    // the notch held: +1 up, -1 down, 0 none
};

struct PadOutput {
    std::uint16_t held = 0;                  // the game's button bits
    float lx = 0, ly = 0, rx = 0, ry = 0;    // -1..1, up negative
    float look_x = 0, look_y = 0;            // the Direct mouse's angles (radians, right / down positive)
    float aim_x = 0, aim_y = 0;              // the same at the aim sensitivity (the Modern aim's)
    bool next_weapon = false, prev_weapon = false;  // the PC's actions (src/game/hero/weapon_step.h)
};
float input_value(const HostInput& in, const HostState& s, const Bindings& b);  // 0..1
// direct: the mouse's movement bound to the right stick given as angles (look_x, look_y) instead
// Lock-On is an original-controls shortcut. Keep its saved binding dormant in other styles.
constexpr bool lock_on_available(rac::control::Style style) { return style == rac::control::Style::kThirdPerson; }
PadOutput compute(const Bindings& b, const HostState& s, bool direct = false,
                  rac::control::Style style = rac::control::Style::kThirdPerson);
// Lock-On by a double tap (issue 30, Anya's): on the keyboard and the mouse, L2's or R2's key or button tapped, then pressed
// again within kGapMs and held, holds both L2 and R2 as long as it is held: the weapons' Lock-On Mod without a key of its own.
// Third Person only (lock_on_available); a pad's triggers are left alone (both are under the fingers there).
class LockTap {
public:
    static constexpr double kTapMs = 250.0;  // a press at most this long is a tap
    static constexpr double kGapMs = 250.0;  // from the tap's release to the press that holds
    void frame(const Bindings& b, const HostState& s, double dt_ms, rac::control::Style style, PadOutput& o);
    void clear() { *this = LockTap{}; }

private:
    struct Trigger {
        bool held = false, locking = false;
        double held_ms = 0.0, since_tap_ms = 1e9;  // how long held; since a tap ended (1e9: none)
    };
    Trigger t_[2];  // L2, R2
};
// The round stick's travel taken to the DualShock's square one (as the pad reports its corners)
void stick_to_square(float& x, float& y);
std::uint8_t axis_byte(float v);  // -1..1 -> 0..255, 0x80 at rest

// Whether a binding uses the mouse's movement (the cursor is captured for it)
bool uses_mouse_axes(const Bindings& b);

// --- The remapping page (controls_menu.cpp shows it) ---
// A device's inputs: the gamepad's, or the keyboard's and the mouse's. The page shows and rebinds one at a time.
enum class Device : std::uint8_t { kPad, kKeyboardMouse };
bool on_device(const HostInput& in, Device d);
std::vector<HostInput> device_inputs(const Bindings& b, PadControl c, Device d);

// The page's rows: a PS2 button (one control), or a group of four (the D-pad, a stick: up, down, left, right)
struct RemapRow {
    const char* name;
    PadControl controls[4];
    int count;
};
constexpr int kRemapRowCount = 18;
const RemapRow& remap_row(int i);

// The pad's face labels: the controller database's names are positions; shown as the pad's own names
enum class PadStyle : std::uint8_t { kPlayStation, kXbox, kNintendo, kGeneric };
PadStyle pad_style(std::string_view gamepad_name);
std::string input_label(const HostInput& in, PadStyle style);
// A row's value: its device inputs ("Space", "Escape, Enter", "WASD", "Mouse", "Left Stick", "-" unbound)
std::string row_label(const Bindings& b, int row, Device d, PadStyle style);

// Control c's inputs on device d replaced by `in`. Controls `in` was bound to get c's old inputs in its place (a swap):
// their indices added to *swapped. The other device's inputs are kept.
void rebind(Bindings& b, PadControl c, Device d, const HostInput& in, std::vector<int>* swapped = nullptr);
// A device's inputs back to the defaults (the other's kept); the keyboard / mouse: the mouse's settings too
void reset_device(Bindings& b, Device d);

bool any_held(const HostState& s);

// A rebinding in progress: the page asks for a row on a device, the host feeds it the devices once a frame (the game is
// given an idle pad meanwhile, and until everything is let go after it ends). The new input is the first one pressed on
// that device after everything was let go: a button or key; for a group row on the pad a stick or the D-pad (the whole
// group), on the keyboard / mouse four keys in turn (up, down, left, right; bound together at the fourth) or a mouse movement (the mouse as that
// stick). Nothing pressed for kTimeoutMs: cancelled.
class Remapper {
public:
    static constexpr double kTimeoutMs = 5000.0;
    enum class Result : std::uint8_t { kNone, kDone, kCancelled };
    void begin(int row, Device d);
    void cancel();
    // One host frame (dt_ms since the last): true while the game's pad is to be held idle
    bool frame(Bindings& b, const HostState& s, double dt_ms);
    bool waiting() const { return row_ >= 0; }
    bool active() const { return row_ >= 0 || releasing_; }
    int row() const { return row_; }
    int step() const { return step_; }  // a group on the keyboard: the direction awaited (0 up, 1 down, 2 left, 3 right)
    Device device() const { return device_; }
    Result take_result(std::vector<int>* swapped);

private:
    int row_ = -1, step_ = 0;
    HostInput group_[4];  // a group on the keyboard: the directions pressed so far, bound together at the last (cancelled: none is)
    double waited_ = 0.0;
    double release_waited_ = 0.0;  // (how long the end's wait for everything let go has lasted)
    Device device_ = Device::kPad;
    bool armed_ = false, releasing_ = false;
    float mouse_x_ = 0.0f, mouse_y_ = 0.0f;
    Result result_ = Result::kNone;
    std::vector<int> swapped_;
};

}  // namespace rac2::host::controls
