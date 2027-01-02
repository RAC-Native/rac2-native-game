// Options > PC Controls: the bindings (controls.h) as a page of the game's own pause menu (runtime/recomp/rc_menu.h),
// rac1-native's Controls page (its src/game/enhance/controls.cpp). The game's own Controls page, the pad's picture, stays.
//
// Rows: Device (the gamepad's bindings or the keyboard and mouse's, shown and edited), (2026-12-15) Controller (which
// gamepad plays: Auto or one pad, Cross waits for a press; the engine's rac::pad::Chooser, kept in pads.txt), a row per PS2 button and the
// D-pad and sticks (Cross: press the new input), Invert Look, Mouse Look, Mouse Sensitivity, Key Movement and Key
// Camera (how far keys bound to the left / right stick push it), Reset to Defaults.
//
// After Controller, the control style's rows (2026-12-16; rac-engine docs/control-styles.md, rac::control's menu.h: their order,
// values and words, those the style uses): Control Style (Third Person, the game's own; Modern, src/game/control_style.h), Aim View, Aim
// Distance, Aim Side Offset, Aim Speed H / V, Trigger Fire, Aim in Fixed Cameras, Adaptive Triggers (a DualSense in use). Kept in
// control_styles.txt beside controls.txt, a line per player (rac::control::Profiles; the game has one).
//
// The game's thread reads the rows and steps them; the host's applies the steps, runs the rebinding and saves the file
// (frame, once a host frame).
#pragma once

#include "host/controls.h"

#include <mutex>
#include <string>
#include <vector>

#include <rac/control/menu.h>
#include <rac/control/style.h>
#include <rac/kept/kept.h>
#include <runtime/recomp/rc_menu.h>

#if __has_include(<rac/pad/choose.h>)  // (the engine's gamepad choice, engine docs/pad-choose.md; older engines: every pad)
#include <rac/pad/choose.h>
#define RAC2_PAD_CHOOSE 1
#else
#define RAC2_PAD_CHOOSE 0
#endif

namespace rac2::host {

class ControlsMenu {
public:
    // The bindings from the file (controls::controls_path), written with the defaults when there is none.
    ControlsMenu();

    const rc::MenuPage* page() const { return &page_; }

    // (host thread, once a frame) The player's steps applied, the rebinding fed the devices (dt_ms since the last frame),
    // the file saved on a change. True while the game's pad is to be held idle (a rebinding).
    bool frame(const controls::HostState& s, double dt_ms, controls::PadStyle style);
    rac::control::Style control_style() const { return styles_.get(1).style; }
    const rac::control::Settings& control_settings() const { return styles_.get(1); }
    // (host thread) the settings kept with each save (host/kept_settings.h): told the player's changes of the style, and what is
    // general is what the file holds; a save's style put in place (the file left)
    void keep_with(rac::kept::Kept* kept) { kept_ = kept; }
    void put_control(const rac::control::Settings& s);
    const controls::Bindings& bindings() const { return bindings_; }
    // (host thread) whether a DualSense plays (the Adaptive Triggers row)
    void set_dualsense(bool on) { dualsense_ = on; }
#if RAC2_PAD_CHOOSE
    // (host thread) which gamepad plays: Input::sample gives it the pads each frame and reads player 1's
    rac::pad::Chooser& chooser() { return chooser_; }
#endif

private:
    static void row_fn(void* self, int i, std::string& name, std::string& value);
    static void step_fn(void* self, int i, int dir);
    static int count_fn(void* self);
    std::vector<int> layout() const;  // the page's rows now (m_ held): controls_menu.cpp's row numbers
    void row(int i, std::string& name, std::string& value) const;

    struct Step {
        int row, dir;
    };
    rc::MenuPage page_{};
    std::string path_;
    controls::Bindings bindings_;  // (host thread)
    controls::Remapper remap_;     // (host thread)
    std::string message_;          // the last rebinding's end, shown on the Device row until the next step
    std::mutex m_;
    // the game thread's copy (frame's)
    struct Shown {
        controls::Bindings bindings;
        controls::Device device = controls::Device::kPad;
        controls::PadStyle style = controls::PadStyle::kPlayStation;
        int waiting_row = -1, waiting_step = 0;
        std::string message;
        std::string controller = "Auto";  // the Controller row's value
        rac::control::Settings control;   // the style's rows
        bool dualsense = false;
    } shown_;
    controls::Device device_ = controls::Device::kPad;
    std::vector<Step> steps_;
    rac::control::Profiles styles_;  // (host thread)
    std::string styles_path_;
    uint64_t styles_saved_ = 0;
    rac::kept::Kept* kept_ = nullptr;
    bool dualsense_ = false;  // (host thread)
#if RAC2_PAD_CHOOSE
    rac::pad::Chooser chooser_;  // (host thread)
    std::string pads_path_;
    uint32_t chooser_saved_ = 0;
#endif
};

}  // namespace rac2::host
