// Options > PC Controls: the bindings (controls.h) as a page of the game's own pause menu (runtime/recomp/rc_menu.h),
// rac1-native's Controls page (its src/game/enhance/controls.cpp). The game's own Controls page, the pad's picture, stays.
//
// Rows: Device (the gamepad's bindings or the keyboard and mouse's, shown and edited), a row per PS2 button and the
// D-pad and sticks (Cross: press the new input), Invert Look, Mouse Look, Mouse Sensitivity, Key Movement and Key
// Camera (how far keys bound to the left / right stick push it), Reset to Defaults.
//
// The game's thread reads the rows and steps them; the host's applies the steps, runs the rebinding and saves the file
// (frame, once a host frame).
#pragma once

#include "host/controls.h"

#include <mutex>
#include <string>
#include <vector>

#include <runtime/recomp/rc_menu.h>

namespace rac2::host {

class ControlsMenu {
public:
    // The bindings from the file (controls::controls_path), written with the defaults when there is none.
    ControlsMenu();

    const rc::MenuPage* page() const { return &page_; }

    // (host thread, once a frame) The player's steps applied, the rebinding fed the devices (dt_ms since the last frame),
    // the file saved on a change. True while the game's pad is to be held idle (a rebinding).
    bool frame(const controls::HostState& s, double dt_ms, controls::PadStyle style);
    const controls::Bindings& bindings() const { return bindings_; }

private:
    static void row_fn(void* self, int i, std::string& name, std::string& value);
    static void step_fn(void* self, int i, int dir);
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
    } shown_;
    controls::Device device_ = controls::Device::kPad;
    std::vector<Step> steps_;
};

}  // namespace rac2::host
