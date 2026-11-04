// See controls_menu.h.
#include "host/controls_menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rac2::host {

namespace {

using controls::Device;
// the rows: Device, the remapping rows, then the settings
constexpr int kDeviceRow = 0;
constexpr int kFirstRemap = 1;
constexpr int kInvertRow = kFirstRemap + controls::kRemapRowCount;
constexpr int kMouseLookRow = kInvertRow + 1;
constexpr int kSensitivityRow = kMouseLookRow + 1;
constexpr int kResetRow = kSensitivityRow + 1;
constexpr int kRows = kResetRow + 1;

// Mouse Sensitivity's steps (rac1-native's 0.25 .. 4)
constexpr float kSensitivities[] = {0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f};
constexpr int kSensitivityCount = static_cast<int>(sizeof kSensitivities / sizeof kSensitivities[0]);
int sensitivity_index(float v) {
    int best = 0;
    for (int i = 1; i < kSensitivityCount; ++i)
        if (std::fabs(kSensitivities[i] - v) < std::fabs(kSensitivities[best] - v)) best = i;
    return best;
}

const char* const kDirections[4] = {"Up", "Down", "Left", "Right"};

}  // namespace

ControlsMenu::ControlsMenu() : path_(controls::controls_path()) {
    bindings_ = controls::load_or_create(path_);
    shown_.bindings = bindings_;
    page_.entry = "PC Controls";
    page_.help = "Keyboard, mouse and gamepad bindings.";
    page_.rows = kRows;
    page_.row = &ControlsMenu::row_fn;
    page_.step = &ControlsMenu::step_fn;
    page_.user = this;
}

void ControlsMenu::row_fn(void* self, int i, std::string& name, std::string& value) {
    auto* m = static_cast<ControlsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    m->row(i, name, value);
}

void ControlsMenu::row(int i, std::string& name, std::string& value) const {
    const Shown& s = shown_;
    const bool pad = s.device == Device::kPad;
    name.clear();
    value.clear();
    if (i == kDeviceRow) {
        name = "Device";
        value = !s.message.empty() ? s.message : pad ? "Gamepad" : "Keyboard / Mouse";
    } else if (i >= kFirstRemap && i < kInvertRow) {
        const int r = i - kFirstRemap;
        name = controls::remap_row(r).name;
        if (s.waiting_row == r) {
            const bool group = controls::remap_row(r).count == 4;
            if (pad) value = group ? "Move a stick or the D-pad" : "Press a button";
            else if (group) value = std::string("Press ") + kDirections[std::clamp(s.waiting_step, 0, 3)] + (s.waiting_step == 0 && r != 12 ? " or move the mouse" : "");
            else value = "Press a key";
        } else {
            value = controls::row_label(s.bindings, r, s.device, s.style);
        }
    } else if (i == kInvertRow) {
        name = "Invert Look";
        value = s.bindings.invert_look_y ? "On" : "Off";
    } else if (i == kMouseLookRow) {
        name = "Mouse Look";
        value = s.bindings.mouse_look ? "On" : "Off";
    } else if (i == kSensitivityRow) {
        name = "Mouse Sensitivity";
        char b[16];
        std::snprintf(b, sizeof b, "x%.2f", static_cast<double>(kSensitivities[sensitivity_index(s.bindings.mouse_sensitivity)]));
        value = b;
    } else if (i == kResetRow) {
        name = "Reset to Defaults";
        value = pad ? "Gamepad" : "Keyboard / Mouse";
    }
}

void ControlsMenu::step_fn(void* self, int i, int dir) {
    auto* m = static_cast<ControlsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    m->steps_.push_back({i, dir});
    // (the simple rows shown at once; the settings' own at frame)
    Shown& s = m->shown_;
    s.message.clear();
    if (i == kDeviceRow) s.device = s.device == Device::kPad ? Device::kKeyboardMouse : Device::kPad;
    else if (i == kInvertRow) s.bindings.invert_look_y = !s.bindings.invert_look_y;
    else if (i == kMouseLookRow) s.bindings.mouse_look = !s.bindings.mouse_look;
    else if (i == kSensitivityRow) {
        const int k = sensitivity_index(s.bindings.mouse_sensitivity);
        const int n = dir == 0 ? (k + 1) % kSensitivityCount : std::clamp(k + dir, 0, kSensitivityCount - 1);
        s.bindings.mouse_sensitivity = kSensitivities[n];
    } else if (i >= kFirstRemap && i < kInvertRow && dir == 0) {
        s.waiting_row = i - kFirstRemap;
        s.waiting_step = 0;
    }
}

bool ControlsMenu::frame(const controls::HostState& hs, double dt_ms, controls::PadStyle style) {
    std::vector<Step> steps;
    {
        std::lock_guard<std::mutex> lock(m_);
        steps.swap(steps_);
    }
    bool changed = false;
    for (const Step& st : steps) {
        message_.clear();
        if (st.row == kDeviceRow) {
            remap_.cancel();
            device_ = device_ == Device::kPad ? Device::kKeyboardMouse : Device::kPad;
        } else if (st.row == kInvertRow) {
            bindings_.invert_look_y = !bindings_.invert_look_y;
            changed = true;
        } else if (st.row == kMouseLookRow) {
            bindings_.mouse_look = !bindings_.mouse_look;
            changed = true;
        } else if (st.row == kSensitivityRow) {
            const int k = sensitivity_index(bindings_.mouse_sensitivity);
            const int n = st.dir == 0 ? (k + 1) % kSensitivityCount : std::clamp(k + st.dir, 0, kSensitivityCount - 1);
            bindings_.mouse_sensitivity = kSensitivities[n];
            changed = true;
        } else if (st.row == kResetRow && st.dir == 0) {
            controls::reset_device(bindings_, device_);
            message_ = "Defaults restored";
            changed = true;
        } else if (st.row >= kFirstRemap && st.row < kInvertRow && st.dir == 0) {
            remap_.begin(st.row - kFirstRemap, device_);
        }
    }
    const bool idle = remap_.frame(bindings_, hs, dt_ms);
    std::vector<int> swapped;
    switch (remap_.take_result(&swapped)) {
    case controls::Remapper::Result::kDone:
        changed = true;
        if (!swapped.empty()) {  // (the page says what the input was taken from)
            message_ = "Swapped with ";
            for (size_t k = 0; k < swapped.size(); ++k) message_ += (k == 0 ? "" : ", ") + std::string(controls::control_info(swapped[k]).label);
            if (message_.size() > 60) message_ = message_.substr(0, 58) + "..";
        }
        break;
    case controls::Remapper::Result::kCancelled: message_ = "Not changed"; break;
    default: break;
    }
    if (changed && !controls::save(bindings_, path_)) std::fprintf(stderr, "rac2-native: the controls could not be written to %s\n", path_.c_str());
    std::lock_guard<std::mutex> lock(m_);
    if (steps_.empty()) {  // (a step since: its own view until the next frame)
        shown_.bindings = bindings_;
        shown_.device = device_;
        shown_.waiting_row = remap_.waiting() ? remap_.row() : -1;
        shown_.waiting_step = remap_.step();
        shown_.message = message_;
    }
    shown_.style = style;
    return idle;
}

}  // namespace rac2::host
