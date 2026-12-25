// See controls_menu.h.
#include "host/controls_menu.h"

#include "game/control_style.h"
#include "host/kept_settings.h"
#include "platform/platform.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace rac2::host {

namespace {

using controls::Device;
// the rows: Device, Controller, the remapping rows, then the settings
constexpr int kDeviceRow = 0;
constexpr int kControllerRow = 1;
constexpr int kFirstRemap = 2;
constexpr int kInvertRow = kFirstRemap + controls::kRemapRowCount;
constexpr int kMouseLookRow = kInvertRow + 1;
constexpr int kMouseModeRow = kMouseLookRow + 1;   // Direct, Stick (game/mouse_look.h)
constexpr int kSensitivityRow = kMouseModeRow + 1;
constexpr int kAimSensitivityRow = kSensitivityRow + 1;  // the Direct mouse in the Modern aim, a factor of the row above
constexpr int kKeyMoveRow = kAimSensitivityRow + 1;    // Key sensitivity: the left stick's keys (movement)
constexpr int kKeyCameraRow = kKeyMoveRow + 1;     // the right stick's (the camera)
constexpr int kMenuMouseRow = kKeyCameraRow + 1;  // the mouse's pointer in the menus (host/menu_mouse.h)
constexpr int kResetRow = kMenuMouseRow + 1;
constexpr int kRows = kResetRow + 1;
// the control style's rows (rac::control's, from here on by its Row), shown after Controller
constexpr int kStyleRow = kRows;
namespace rcl = rac::control;
// what RAC2 has: its own controls and Modern; Feedback gets vibration from the display settings provider
rcl::GameRows game_rows(bool dualsense) {
    rcl::GameRows g;
    g.dualsense = dualsense;
    g.gadgets = true;  // (the Tractor Beam's Modern Gadgets row, #45)
    g.styles |= 1u << static_cast<int>(rcl::Style::kLockStrafe);  // (game/control_style.cpp lock_view)
    return g;
}

// Keep the tab order shared with RAC3. Only styles implemented by
// this game's player and camera can be selected. The bindings for both
// triggers (Lock-On) are independent of the Lock-Strafe capability.
std::vector<rcl::Style> available_styles() {
    std::vector<rcl::Style> styles;
    for (auto style : {rcl::Style::kModern, rcl::Style::kThirdPerson, rcl::Style::kLockStrafe, rcl::Style::kFirstPerson})
        if (game_rows(false).styles & (1u << static_cast<int>(style))) styles.push_back(style);
    return styles;
}

rcl::Settings step_style(rcl::Row row, rcl::Settings settings, int dir, bool dualsense) {
    if (row != rcl::Row::kStyle) return rcl::step(row, settings, dir, game_rows(dualsense));
    const auto styles = available_styles();
    const int n = int(styles.size());
    const int selected = int(std::find(styles.begin(), styles.end(), settings.style) - styles.begin());
    settings.style = styles[(selected + n + (dir < 0 ? -1 : 1)) % n];
    return settings;
}

// Mouse Sensitivity's steps (rac1-native's 0.25 .. 4)
constexpr float kSensitivities[] = {0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f};
constexpr int kSensitivityCount = static_cast<int>(sizeof kSensitivities / sizeof kSensitivities[0]);
int sensitivity_index(float v) {
    int best = 0;
    for (int i = 1; i < kSensitivityCount; ++i)
        if (std::fabs(kSensitivities[i] - v) < std::fabs(kSensitivities[best] - v)) best = i;
    return best;
}

void step_sensitivity(float& v, int dir) {
    const int k = sensitivity_index(v);
    v = kSensitivities[dir == 0 ? (k + 1) % kSensitivityCount : std::clamp(k + dir, 0, kSensitivityCount - 1)];
}
float& sensitivity(controls::Bindings& b, int row) { return row == kSensitivityRow ? b.mouse_sensitivity : b.aim_sensitivity; }

// Key sensitivity's steps: 0 .. 1.5 by 0.1 (shown x0.00 .. x1.50, as Mouse Sensitivity: the game's font has no '%')
constexpr int kKeySteps = 16;
float key_step_value(int k) { return static_cast<float>(k) / 10.0f; }
int key_step_index(float v) { return std::clamp(static_cast<int>(std::lround(v * 10.0f)), 0, kKeySteps - 1); }
void step_key(float& v, int dir) {
    const int k = key_step_index(v);
    v = key_step_value(dir == 0 ? (k + 1) % kKeySteps : std::clamp(k + dir, 0, kKeySteps - 1));
}
int key_stick(int row) { return row == kKeyMoveRow ? controls::kStickLeft : controls::kStickRight; }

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
    page_.count = &ControlsMenu::count_fn;
    page_.user = this;
    page_.section = [](const rc::MenuPage& page, rc::Section section, int language, std::vector<rc::PauseRow>& out) {
        using rc::Section;
        auto& menu = *static_cast<ControlsMenu*>(page.user);
        std::lock_guard<std::mutex> lock(menu.m_);
        const auto lang = static_cast<rcl::Lang>(language);
        const auto rows = menu.layout();
        for (size_t j = 0; j < rows.size(); ++j) {
            const int i = rows[j];
            Section group = Section::Buttons;
            if (i == kControllerRow) group = Section::Controller;
            if (i >= kInvertRow && i < kResetRow) group = Section::Mouse;
            if (i >= kStyleRow)
                group = i == kStyleRow + static_cast<int>(rcl::Row::kAdaptiveTriggers) ? Section::Feedback : Section::Style;
            if (group != section) continue;
            rc::PauseRow line{&page, static_cast<int>(j), {}, {}, {}};
            if (i >= kStyleRow) {
                const auto row = static_cast<rcl::Row>(i - kStyleRow);
                line.name = rcl::row_name(row, lang);
                line.value = rcl::row_value(row, menu.shown_.control, lang);
                line.help = rcl::row_help(row, lang);
                if (row == rcl::Row::kStyle) {
                    line.action = rc::Action::Tab;
                    auto choice = menu.shown_.control;
                    for (auto style : available_styles()) {
                        if (style == menu.shown_.control.style) line.active_tab = int(line.tabs.size());
                        choice.style = style;
                        line.tabs.push_back(rcl::row_value(row, choice, lang));
                    }
                }
            } else {
                menu.row(i, line.name, line.value);
                if (i == kResetRow) line.action = rc::Action::Reset;
                else if (i == kControllerRow) line.action = rc::Action::Detect;
                else if (i >= kFirstRemap && i < kInvertRow) line.action = rc::Action::Bind;
                line.listening = (line.action == rc::Action::Detect && line.value == "Press a button") ||
                                 (line.action == rc::Action::Bind && menu.shown_.waiting_row == i - kFirstRemap);
                if (i == kDeviceRow) line.value = menu.shown_.device == Device::kPad ? "Gamepad" : "Keyboard / Mouse";
                if (group == Section::Buttons) line.note = menu.shown_.message;  // (seen from the row stepped, not the first)
            }
            out.push_back(std::move(line));
        }
        // Match RAC3's Look, Mode, Speed (and the aim's), Invert, then the PC key speeds.
        if (section == Section::Mouse && out.size() >= 5) std::rotate(out.begin(), out.begin() + 1, out.begin() + 5);
    };
    styles_path_ = (std::filesystem::path(path_).parent_path() / "control_styles.txt").string();
    {
        std::ifstream f(styles_path_);
        std::stringstream ss;
        if (f) ss << f.rdbuf();
        styles_.load(ss.str());
    }
    styles_saved_ = styles_.revision();
    shown_.control = styles_.get(1);
    game::control_style_set(styles_.get(1));
#if RAC2_PAD_CHOOSE
    pads_path_ = (std::filesystem::path(path_).parent_path() / "pads.txt").string();
    std::ifstream f(pads_path_);
    std::stringstream ss;
    if (f) ss << f.rdbuf();
    chooser_.load(ss.str());
    chooser_saved_ = chooser_.revision();
#endif
}

void ControlsMenu::put_control(const rcl::Settings& s) {
    styles_.set(1, s);
    styles_saved_ = styles_.revision();
    game::control_style_set(s);
}

void ControlsMenu::row_fn(void* self, int i, std::string& name, std::string& value) {
    auto* m = static_cast<ControlsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    const std::vector<int> rows = m->layout();
    if (i >= 0 && i < static_cast<int>(rows.size())) m->row(rows[static_cast<size_t>(i)], name, value);
    else name.clear(), value.clear();
}

int ControlsMenu::count_fn(void* self) {
    auto* m = static_cast<ControlsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    return static_cast<int>(m->layout().size());
}

std::vector<int> ControlsMenu::layout() const {
    std::vector<int> rows = {kDeviceRow, kControllerRow};
    for (int r = 0; r < static_cast<int>(rcl::Row::kCount); ++r) {
        const rcl::Row row = static_cast<rcl::Row>(r);
        if (row != rcl::Row::kVibration && rcl::shown(row, shown_.control, game_rows(shown_.dualsense))) rows.push_back(kStyleRow + r);
    }
    for (int i = kFirstRemap; i < kRows; ++i) {
        if (i < kInvertRow && controls::remap_row(i - kFirstRemap).controls[0] == controls::PadControl::kLockOn &&
            !controls::lock_on_available(shown_.control.style)) continue;
        rows.push_back(i);
    }
    return rows;
}

void ControlsMenu::row(int i, std::string& name, std::string& value) const {
    const Shown& s = shown_;
    const bool pad = s.device == Device::kPad;
    name.clear();
    value.clear();
    if (i == kDeviceRow) {
        name = "Device";
        value = !s.message.empty() ? s.message : pad ? "Gamepad" : "Keyboard / Mouse";
    } else if (i == kControllerRow) {
        name = "Controller";
        value = s.controller;
    } else if (i >= kStyleRow) {
        const rcl::Row r = static_cast<rcl::Row>(i - kStyleRow);
        name = rcl::row_name(r, rcl::Lang::kEn);
        value = rcl::row_value(r, s.control, rcl::Lang::kEn);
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
    } else if (i == kMouseModeRow) {
        name = "Mouse Mode";
        value = s.bindings.mouse_direct ? "Direct" : "Stick";
    } else if (i == kSensitivityRow || i == kAimSensitivityRow) {
        name = i == kSensitivityRow ? "Mouse Sensitivity" : "Aim Sensitivity";
        char b[16];
        const float v = i == kSensitivityRow ? s.bindings.mouse_sensitivity : s.bindings.aim_sensitivity;
        std::snprintf(b, sizeof b, "x%.2f", static_cast<double>(kSensitivities[sensitivity_index(v)]));
        value = b;
    } else if (i == kKeyMoveRow || i == kKeyCameraRow) {
        name = i == kKeyMoveRow ? "Key Movement" : "Key Camera";
        char b[16];  // (from the step's number: the game's thread may round floats toward zero, 0.7 printed 0.69)
        const int k = key_step_index(s.bindings.key_sensitivity[key_stick(i)]);
        std::snprintf(b, sizeof b, "x%d.%d0", k / 10, k % 10);
        value = b;
    } else if (i == kMenuMouseRow) {
        name = "Mouse in Menus";
        value = s.bindings.menu_mouse ? "On" : "Off";
    } else if (i == kResetRow) {
        name = "Reset to Defaults";
        value = pad ? "Gamepad" : "Keyboard / Mouse";
    }
}

void ControlsMenu::step_fn(void* self, int i, int dir) {
    auto* m = static_cast<ControlsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    const std::vector<int> rows = m->layout();
    if (i < 0 || i >= static_cast<int>(rows.size())) return;
    i = rows[static_cast<size_t>(i)];
    m->steps_.push_back({i, dir});
    // (the simple rows shown at once; the settings' own at frame)
    Shown& s = m->shown_;
    s.message.clear();
    if (i >= kStyleRow) s.control = step_style(static_cast<rcl::Row>(i - kStyleRow), s.control, dir, s.dualsense);
    else if (i == kDeviceRow) s.device = s.device == Device::kPad ? Device::kKeyboardMouse : Device::kPad;
    else if (i == kInvertRow) s.bindings.invert_look_y = !s.bindings.invert_look_y;
    else if (i == kMouseLookRow) s.bindings.mouse_look = !s.bindings.mouse_look;
    else if (i == kMenuMouseRow) s.bindings.menu_mouse = !s.bindings.menu_mouse;
    else if (i == kMouseModeRow) s.bindings.mouse_direct = !s.bindings.mouse_direct;
    else if (i == kSensitivityRow || i == kAimSensitivityRow) {
        step_sensitivity(sensitivity(s.bindings, i), dir);
    } else if (i == kKeyMoveRow || i == kKeyCameraRow) {
        step_key(s.bindings.key_sensitivity[key_stick(i)], dir);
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
        if (st.row >= kStyleRow) {
            styles_.set(1, step_style(static_cast<rcl::Row>(st.row - kStyleRow), styles_.get(1), st.dir, dualsense_));
        } else if (st.row == kDeviceRow) {
            remap_.cancel();
            device_ = device_ == Device::kPad ? Device::kKeyboardMouse : Device::kPad;
        } else if (st.row == kControllerRow) {
#if RAC2_PAD_CHOOSE
            // left / right: Auto, each pad connected; Cross: the next pad pressed (engine docs/pad-choose.md)
            if (st.dir == 0) chooser_.listen(1);
            else chooser_.set_choice(1, chooser_.step(1, st.dir));
#endif
        } else if (st.row == kInvertRow) {
            bindings_.invert_look_y = !bindings_.invert_look_y;
            changed = true;
        } else if (st.row == kMouseLookRow) {
            bindings_.mouse_look = !bindings_.mouse_look;
            changed = true;
        } else if (st.row == kMenuMouseRow) {
            bindings_.menu_mouse = !bindings_.menu_mouse;
            changed = true;
        } else if (st.row == kMouseModeRow) {
            bindings_.mouse_direct = !bindings_.mouse_direct;
            changed = true;
        } else if (st.row == kSensitivityRow || st.row == kAimSensitivityRow) {
            step_sensitivity(sensitivity(bindings_, st.row), st.dir);
            changed = true;
        } else if (st.row == kKeyMoveRow || st.row == kKeyCameraRow) {
            step_key(bindings_.key_sensitivity[key_stick(st.row)], st.dir);
            changed = true;
        } else if (st.row == kResetRow && st.dir == 0) {
            controls::reset_device(bindings_, device_);
            message_ = "Defaults restored";
            changed = true;
        } else if (st.row >= kFirstRemap && st.row < kInvertRow && st.dir == 0) {
            remap_.begin(st.row - kFirstRemap, device_);
        }
    }
    if (styles_.revision() != styles_saved_) {
        styles_saved_ = styles_.revision();
        game::control_style_set(styles_.get(1));
        rcl::Profiles file = styles_;
        if (kept_ != nullptr) {
            kept_->choose(kept_values(styles_.get(1)));
            rcl::Settings general = styles_.get(1);
            kept_apply(kept_->general(), general);
            file.set(1, general);
        }
        if (!platform::write_file_replace(styles_path_, file.save())) std::fprintf(stderr, "rac2-native: the control style could not be written to %s\n", styles_path_.c_str());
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
    std::string controller = "Auto";
#if RAC2_PAD_CHOOSE
    if (chooser_.revision() != chooser_saved_) {
        chooser_saved_ = chooser_.revision();
        if (!platform::write_file_replace(pads_path_, chooser_.save())) std::fprintf(stderr, "rac2-native: the gamepad choice could not be written to %s\n", pads_path_.c_str());
    }
    {  // the Controller row: Auto (the pad it reads now), the pad chosen (not connected: said), the wait for a press
        const rac::pad::Choice c = chooser_.choice(1);
        if (chooser_.listening() != 0) controller = "Press a button";
        else if (c.kind == rac::pad::Choice::Kind::kPad) controller = chooser_.label(c) + (chooser_.present(c) ? "" : " (not connected)");
        else
            for (const rac::pad::Entry& e : chooser_.list())
                if (e.handle == chooser_.lead(1)) controller = "Auto (" + e.label + ")";
    }
#endif
    if (changed && !controls::save(bindings_, path_)) std::fprintf(stderr, "rac2-native: the controls could not be written to %s\n", path_.c_str());
    std::lock_guard<std::mutex> lock(m_);
    if (steps_.empty()) {  // (a step since: its own view until the next frame)
        shown_.bindings = bindings_;
        shown_.control = styles_.get(1);
        shown_.dualsense = dualsense_;
        shown_.device = device_;
        shown_.waiting_row = remap_.waiting() ? remap_.row() : -1;
        shown_.waiting_step = remap_.step();
        shown_.message = message_;
    }
    shown_.controller = controller;
    shown_.style = style;
    return idle;
}

}  // namespace rac2::host
