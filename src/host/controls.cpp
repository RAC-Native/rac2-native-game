// See controls.h (rac1-native's src/host/host_input.cpp, on SDL3's numbers).
#include "host/controls.h"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace rac2::host::controls {

namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }  // (::isdigit on a UTF-8 byte, a negative char, is undefined)

constexpr ControlInfo kControls[kControlCount] = {
    {"select", "Select", 0x0100},
    {"l3", "L3", 0x0200},
    {"r3", "R3", 0x0400},
    {"start", "Start", 0x0800},
    {"up", "D-pad up", 0x1000},
    {"right", "D-pad right", 0x2000},
    {"down", "D-pad down", 0x4000},
    {"left", "D-pad left", 0x8000},
    {"l2", "L2", 0x0001},
    {"r2", "R2", 0x0002},
    {"l1", "L1", 0x0004},
    {"r1", "R1", 0x0008},
    {"triangle", "Triangle", 0x0010},
    {"circle", "Circle", 0x0020},
    {"cross", "Cross", 0x0040},
    {"square", "Square", 0x0080},
    {"left_stick_left", "Left stick left", 0},
    {"left_stick_right", "Left stick right", 0},
    {"left_stick_up", "Left stick up", 0},
    {"left_stick_down", "Left stick down", 0},
    {"right_stick_left", "Right stick left", 0},
    {"right_stick_right", "Right stick right", 0},
    {"right_stick_up", "Right stick up", 0},
    {"right_stick_down", "Right stick down", 0},
    {"next_weapon", "Next weapon", 0},
    {"previous_weapon", "Previous weapon", 0},
    {"lock_on", "Lock-On (L2 + R2)", 0},
};

struct Name {
    const char* name;
    int code;
};
// the pad's buttons and axes by their controller database (SDL) names
constexpr Name kPadButtons[] = {
    {"a", kPadSouth}, {"b", kPadEast}, {"x", kPadWest}, {"y", kPadNorth}, {"leftshoulder", kPadLeftShoulder},
    {"rightshoulder", kPadRightShoulder}, {"back", kPadBack}, {"start", kPadStart}, {"guide", kPadGuide},
    {"leftstick", kPadLeftStick}, {"rightstick", kPadRightStick}, {"dpup", kPadDpadUp}, {"dpright", kPadDpadRight},
    {"dpdown", kPadDpadDown}, {"dpleft", kPadDpadLeft},
};
constexpr Name kPadAxes[] = {
    {"leftx", kAxisLeftX}, {"lefty", kAxisLeftY}, {"rightx", kAxisRightX}, {"righty", kAxisRightY},
    {"lefttrigger", kAxisLeftTrigger}, {"righttrigger", kAxisRightTrigger},
};
constexpr Name kMouseButtons[] = {
    {"left", kMouseLeft}, {"middle", kMouseMiddle}, {"right", kMouseRight}, {"button4", kMouseX1}, {"button5", kMouseX2},
    {"button6", 5}, {"button7", 6}, {"button8", 7},
};
// keys other than letters, digits and F1..F12 (made by key_name / key_code)
constexpr Name kKeys[] = {
    {"space", SDL_SCANCODE_SPACE}, {"apostrophe", SDL_SCANCODE_APOSTROPHE}, {"comma", SDL_SCANCODE_COMMA},
    {"minus", SDL_SCANCODE_MINUS}, {"period", SDL_SCANCODE_PERIOD}, {"slash", SDL_SCANCODE_SLASH},
    {"semicolon", SDL_SCANCODE_SEMICOLON}, {"equal", SDL_SCANCODE_EQUALS}, {"left_bracket", SDL_SCANCODE_LEFTBRACKET},
    {"backslash", SDL_SCANCODE_BACKSLASH}, {"right_bracket", SDL_SCANCODE_RIGHTBRACKET}, {"grave_accent", SDL_SCANCODE_GRAVE},
    {"escape", SDL_SCANCODE_ESCAPE}, {"enter", SDL_SCANCODE_RETURN}, {"tab", SDL_SCANCODE_TAB},
    {"backspace", SDL_SCANCODE_BACKSPACE}, {"insert", SDL_SCANCODE_INSERT}, {"delete", SDL_SCANCODE_DELETE},
    {"right", SDL_SCANCODE_RIGHT}, {"left", SDL_SCANCODE_LEFT}, {"down", SDL_SCANCODE_DOWN}, {"up", SDL_SCANCODE_UP},
    {"page_up", SDL_SCANCODE_PAGEUP}, {"page_down", SDL_SCANCODE_PAGEDOWN}, {"home", SDL_SCANCODE_HOME},
    {"end", SDL_SCANCODE_END}, {"caps_lock", SDL_SCANCODE_CAPSLOCK},
    {"kp_0", SDL_SCANCODE_KP_0}, {"kp_1", SDL_SCANCODE_KP_1}, {"kp_2", SDL_SCANCODE_KP_2}, {"kp_3", SDL_SCANCODE_KP_3},
    {"kp_4", SDL_SCANCODE_KP_4}, {"kp_5", SDL_SCANCODE_KP_5}, {"kp_6", SDL_SCANCODE_KP_6}, {"kp_7", SDL_SCANCODE_KP_7},
    {"kp_8", SDL_SCANCODE_KP_8}, {"kp_9", SDL_SCANCODE_KP_9}, {"kp_decimal", SDL_SCANCODE_KP_PERIOD},
    {"kp_divide", SDL_SCANCODE_KP_DIVIDE}, {"kp_multiply", SDL_SCANCODE_KP_MULTIPLY},
    {"kp_subtract", SDL_SCANCODE_KP_MINUS}, {"kp_add", SDL_SCANCODE_KP_PLUS}, {"kp_enter", SDL_SCANCODE_KP_ENTER},
    {"left_shift", SDL_SCANCODE_LSHIFT}, {"left_control", SDL_SCANCODE_LCTRL}, {"left_alt", SDL_SCANCODE_LALT},
    {"right_shift", SDL_SCANCODE_RSHIFT}, {"right_control", SDL_SCANCODE_RCTRL}, {"right_alt", SDL_SCANCODE_RALT},
};

template <size_t N>
const char* name_of(const Name (&t)[N], int code) {
    for (const Name& n : t)
        if (n.code == code) return n.name;
    return nullptr;
}
template <size_t N>
bool code_of(const Name (&t)[N], std::string_view s, int& code) {
    for (const Name& n : t)
        if (s == n.name) {
            code = n.code;
            return true;
        }
    return false;
}

std::string key_name(int code) {
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) return std::string(1, static_cast<char>('a' + (code - SDL_SCANCODE_A)));
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9) return std::string(1, static_cast<char>('1' + (code - SDL_SCANCODE_1)));
    if (code == SDL_SCANCODE_0) return "0";
    if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F12) return "f" + std::to_string(code - SDL_SCANCODE_F1 + 1);
    if (const char* n = name_of(kKeys, code)) return n;
    return std::to_string(code);  // (any other key by its scancode)
}
bool key_code(std::string_view s, int& code) {
    if (s.size() == 1 && s[0] >= 'a' && s[0] <= 'z') {
        code = SDL_SCANCODE_A + (s[0] - 'a');
        return true;
    }
    if (s.size() == 1 && s[0] >= '1' && s[0] <= '9') {
        code = SDL_SCANCODE_1 + (s[0] - '1');
        return true;
    }
    if (s == "0") {
        code = SDL_SCANCODE_0;
        return true;
    }
    if (s.size() >= 2 && s[0] == 'f' && s.size() <= 3 && std::all_of(s.begin() + 1, s.end(), is_digit)) {
        const int n = std::atoi(std::string(s.substr(1)).c_str());
        if (n < 1 || n > 12) return false;
        code = SDL_SCANCODE_F1 + n - 1;
        return true;
    }
    if (code_of(kKeys, s, code)) return true;
    if (!s.empty() && s.size() <= 3 && std::all_of(s.begin(), s.end(), is_digit)) {
        code = std::atoi(std::string(s).c_str());
        return code > 0 && code < 512;
    }
    return false;
}

std::string trim(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

HostInput key(int c) { return {InputKind::kKey, c, 1}; }
HostInput mouse(int c) { return {InputKind::kMouseButton, c, 1}; }
HostInput mouse_axis(int c, int sign) { return {InputKind::kMouseAxis, c, sign}; }
HostInput wheel(int sign) { return {InputKind::kMouseWheel, 0, sign}; }
HostInput pad(int c) { return {InputKind::kPadButton, c, 1}; }
HostInput pad_axis(int c, int sign) { return {InputKind::kPadAxis, c, sign}; }

constexpr float kMousePixelsFull = 20.0f;   // pixels in a game frame that tilt a stick fully at sensitivity 1
constexpr float kTriggerPressed = 0.1f;     // a trigger as a button (its travel past 55 %: -1..1)
constexpr float kStickPressed = 0.5f;       // a stick half axis as a button
constexpr float kMouseRadians = 0.0025f;    // the Direct mouse's angle a pixel at sensitivity 1.0 (a full turn in 2500, rac1-native's)
constexpr float kMousePressedPixels = 2.0f; // a mouse movement as a button

bool is_trigger(int axis) { return axis == kAxisLeftTrigger || axis == kAxisRightTrigger; }

}  // namespace

const ControlInfo& control_info(PadControl c) { return kControls[static_cast<int>(c)]; }

std::string input_to_string(const HostInput& in) {
    const char* sign = in.sign < 0 ? "-" : "+";
    switch (in.kind) {
    case InputKind::kKey: return "key:" + key_name(in.code);
    case InputKind::kMouseButton: {
        const char* n = name_of(kMouseButtons, in.code);
        return std::string("mouse:") + (n != nullptr ? n : "?");
    }
    case InputKind::kMouseAxis: return std::string("mouse:") + sign + (in.code == 0 ? "x" : "y");
    case InputKind::kMouseWheel: return in.sign < 0 ? "mouse:wheeldown" : "mouse:wheelup";
    case InputKind::kPadButton: {
        const char* n = name_of(kPadButtons, in.code);
        return std::string("pad:") + (n != nullptr ? n : "?");
    }
    case InputKind::kPadAxis: {
        const char* n = name_of(kPadAxes, in.code);
        return std::string("pad:") + sign + (n != nullptr ? n : "?");
    }
    default: return "none";
    }
}

bool input_from_string(std::string_view s, HostInput& out) {
    const size_t colon = s.find(':');
    if (colon == std::string_view::npos) return false;
    const std::string_view dev = s.substr(0, colon);
    std::string_view rest = s.substr(colon + 1);
    int sign = 0;
    if (!rest.empty() && (rest[0] == '+' || rest[0] == '-')) {
        sign = rest[0] == '-' ? -1 : 1;
        rest.remove_prefix(1);
    }
    int code = 0;
    if (dev == "key") {
        if (sign != 0 || !key_code(rest, code)) return false;
        out = key(code);
        return true;
    }
    if (dev == "mouse") {
        if (sign != 0 && (rest == "x" || rest == "y")) {
            out = mouse_axis(rest == "x" ? 0 : 1, sign);
            return true;
        }
        if (sign == 0 && (rest == "wheelup" || rest == "wheeldown")) {
            out = wheel(rest == "wheelup" ? 1 : -1);
            return true;
        }
        if (sign == 0 && code_of(kMouseButtons, rest, code)) {
            out = mouse(code);
            return true;
        }
        return false;
    }
    if (dev == "pad") {
        if (sign == 0 && code_of(kPadButtons, rest, code)) {
            out = pad(code);
            return true;
        }
        if (code_of(kPadAxes, rest, code)) {  // ("pad:lefttrigger" = "+")
            out = pad_axis(code, sign == 0 ? 1 : sign);
            return true;
        }
    }
    return false;
}

Bindings default_bindings() {
    using P = PadControl;
    Bindings b;
    auto set = [&b](P c, std::initializer_list<HostInput> in) { b.map[static_cast<int>(c)] = in; };
    // the pad: its own layout. The keyboard and mouse: WASD moves, the mouse is the right stick (a click in the window
    // captures it), the left button fires (Circle), the right one is L2, the thumb button and F swing the wrench (Square)
    set(P::kSelect, {pad(kPadBack), key(SDL_SCANCODE_TAB), key(SDL_SCANCODE_BACKSPACE)});
    set(P::kL3, {pad(kPadLeftStick), key(SDL_SCANCODE_V)});
    set(P::kR3, {pad(kPadRightStick), mouse(kMouseMiddle), key(SDL_SCANCODE_B)});
    set(P::kStart, {pad(kPadStart), key(SDL_SCANCODE_ESCAPE), key(SDL_SCANCODE_RETURN)});
    set(P::kUp, {pad(kPadDpadUp), key(SDL_SCANCODE_UP)});
    set(P::kRight, {pad(kPadDpadRight), key(SDL_SCANCODE_RIGHT)});
    set(P::kDown, {pad(kPadDpadDown), key(SDL_SCANCODE_DOWN)});
    set(P::kLeft, {pad(kPadDpadLeft), key(SDL_SCANCODE_LEFT)});
    set(P::kL2, {pad_axis(kAxisLeftTrigger, 1), mouse(kMouseRight), key(SDL_SCANCODE_Z)});
    set(P::kR2, {pad_axis(kAxisRightTrigger, 1), key(SDL_SCANCODE_C)});
    set(P::kL1, {pad(kPadLeftShoulder), key(SDL_SCANCODE_Q)});
    set(P::kR1, {pad(kPadRightShoulder), key(SDL_SCANCODE_LSHIFT), key(SDL_SCANCODE_LCTRL)});
    set(P::kTriangle, {pad(kPadNorth), key(SDL_SCANCODE_E)});
    set(P::kCircle, {pad(kPadEast), mouse(kMouseLeft)});
    set(P::kCross, {pad(kPadSouth), key(SDL_SCANCODE_SPACE)});
    set(P::kSquare, {pad(kPadWest), mouse(kMouseX1), key(SDL_SCANCODE_F)});
    set(P::kLeftStickLeft, {pad_axis(kAxisLeftX, -1), key(SDL_SCANCODE_A)});
    set(P::kLeftStickRight, {pad_axis(kAxisLeftX, 1), key(SDL_SCANCODE_D)});
    set(P::kLeftStickUp, {pad_axis(kAxisLeftY, -1), key(SDL_SCANCODE_W)});
    set(P::kLeftStickDown, {pad_axis(kAxisLeftY, 1), key(SDL_SCANCODE_S)});
    set(P::kRightStickLeft, {pad_axis(kAxisRightX, -1), mouse_axis(0, -1), key(SDL_SCANCODE_J)});
    set(P::kRightStickRight, {pad_axis(kAxisRightX, 1), mouse_axis(0, 1), key(SDL_SCANCODE_L)});
    set(P::kRightStickUp, {pad_axis(kAxisRightY, -1), mouse_axis(1, -1), key(SDL_SCANCODE_I)});
    set(P::kRightStickDown, {pad_axis(kAxisRightY, 1), mouse_axis(1, 1), key(SDL_SCANCODE_K)});
    set(P::kNextWeapon, {{InputKind::kMouseWheel, 0, -1}, key(SDL_SCANCODE_X)});  // (rac1-native's)
    set(P::kPrevWeapon, {{InputKind::kMouseWheel, 0, 1}});
    // L2 and R2 together, the weapons' Lock-On Mod, on one input: the mouse's second thumb button, G
    set(P::kLockOn, {mouse(kMouseX2), key(SDL_SCANCODE_G)});
    return b;
}

namespace {
constexpr const char* kKeySensitivityNames[2] = {"key_sensitivity_left_stick", "key_sensitivity_right_stick"};
}  // namespace

std::string bindings_to_text(const Bindings& b) {
    std::ostringstream o;
    o << "# rac2-native controls. One line per PS2 pad control: <control> = <input>, <input>, ...\n"
         "# Inputs: key:<name> (a..z, 0..9, f1..f12, space, enter, escape, tab, left_shift, up, kp_0, ...),\n"
         "#         mouse:left / right / middle / button4..8, mouse:wheelup / wheeldown (a notch is a press),\n"
         "#         mouse:+x / -x / +y / -y (movement, needs the captured cursor),\n"
         "#         pad:a / b / x / y / back / start / guide / leftshoulder / rightshoulder / leftstick / rightstick /\n"
         "#             dpup / dpdown / dpleft / dpright, pad:+leftx / -leftx / +lefty / -lefty / ... / +lefttrigger / +righttrigger\n"
         "# The pad names are positions: a = the bottom face button (Cross on a PlayStation pad).\n"
         "# A control left out keeps its default; '<control> =' with nothing leaves it unbound. Delete the file for the defaults.\n"
         "# The game's Options > PC Controls page edits this file.\n";
    char buf[64];
    std::snprintf(buf, sizeof buf, "%g", static_cast<double>(b.mouse_sensitivity));
    o << "mouse_sensitivity = " << buf << "\n";
    std::snprintf(buf, sizeof buf, "%g", static_cast<double>(b.aim_sensitivity));
    o << "aim_sensitivity = " << buf << "\n";
    o << "mouse_look = " << (b.mouse_look ? 1 : 0) << "\n";
    o << "menu_mouse = " << (b.menu_mouse ? 1 : 0) << "\n";
    o << "mouse_mode = " << (b.mouse_direct ? "direct" : "stick") << "\n";
    o << "invert_look_y = " << (b.invert_look_y ? 1 : 0) << "\n";
    for (int k = 0; k < 2; ++k) {  // (in hundredths, as integers: printf under the EE's rounding toward zero wrote 0.7 as 0.699999)
        const long h = std::lround(static_cast<double>(std::clamp(b.key_sensitivity[k], 0.0f, kKeySensitivityMax)) * 100.0);
        std::snprintf(buf, sizeof buf, "%ld.%02ld", h / 100, h % 100);
        o << kKeySensitivityNames[k] << " = " << buf << "\n";
    }
    for (int i = 0; i < kControlCount; ++i) {
        o << control_info(i).name << " =";
        for (size_t k = 0; k < b.map[i].size(); ++k) o << (k == 0 ? " " : ", ") << input_to_string(b.map[i][k]);
        o << "\n";
    }
    return o.str();
}

Bindings bindings_from_text(std::string_view text, std::vector<std::string>* warnings) {
    Bindings b = default_bindings();
    std::array<bool, kControlCount> given{};  // the controls the text has
    auto warn = [warnings](const std::string& m) {
        if (warnings != nullptr) warnings->push_back(m);
    };
    size_t pos = 0;
    int line_no = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        ++line_no;
        if (const size_t hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
        const std::string l = trim(line);
        if (l.empty()) continue;
        const std::string at = "line " + std::to_string(line_no) + ": ";
        const size_t eq = l.find('=');
        if (eq == std::string::npos) {
            warn(at + "no '='");
            continue;
        }
        const std::string name = trim(std::string_view(l).substr(0, eq));
        const std::string value = trim(std::string_view(l).substr(eq + 1));
        if (name == "mouse_sensitivity") {
            const float v = std::strtof(value.c_str(), nullptr);
            if (v > 0.0f && v <= 100.0f) b.mouse_sensitivity = v;
            else warn(at + "bad mouse_sensitivity");
            continue;
        }
        if (name == "aim_sensitivity") {
            const float v = std::strtof(value.c_str(), nullptr);
            if (v > 0.0f && v <= 100.0f) b.aim_sensitivity = v;
            else warn(at + "bad aim_sensitivity");
            continue;
        }
        if (name == "mouse_look") {
            b.mouse_look = std::atoi(value.c_str()) != 0;
            continue;
        }
        if (name == "menu_mouse") {
            b.menu_mouse = std::atoi(value.c_str()) != 0;
            continue;
        }
        if (name == "mouse_mode") {
            if (value == "direct" || value == "stick") b.mouse_direct = value == "direct";
            else warn(at + "bad mouse_mode (direct, stick)");
            continue;
        }
        if (name == "invert_look_y") {
            b.invert_look_y = std::atoi(value.c_str()) != 0;
            continue;
        }
        if (name == kKeySensitivityNames[0] || name == kKeySensitivityNames[1]) {
            char* e = nullptr;
            const float v = std::strtof(value.c_str(), &e);
            if (e != value.c_str() && v >= 0.0f && v <= kKeySensitivityMax) b.key_sensitivity[name == kKeySensitivityNames[0] ? 0 : 1] = v;
            else warn(at + "bad " + name + " (0 .. 1.5)");
            continue;
        }
        int ctl = -1;
        for (int i = 0; i < kControlCount; ++i)
            if (name == control_info(i).name) ctl = i;
        if (ctl < 0) {
            warn(at + "unknown control '" + name + "'");
            continue;
        }
        std::vector<HostInput> ins;
        size_t p = 0;
        while (p <= value.size()) {
            size_t c = value.find(',', p);
            if (c == std::string::npos) c = value.size();
            const std::string tok = trim(std::string_view(value).substr(p, c - p));
            p = c + 1;
            if (tok.empty()) continue;
            HostInput in;
            if (!input_from_string(tok, in)) warn(at + "unknown input '" + tok + "'");
            else if (std::find(ins.begin(), ins.end(), in) == ins.end()) ins.push_back(in);
        }
        b.map[ctl] = std::move(ins);
        given[ctl] = true;
    }
    // a file from before the PC's actions: their defaults, less what the player had given to something else (the wheel)
    for (const PadControl c : {PadControl::kNextWeapon, PadControl::kPrevWeapon, PadControl::kLockOn}) {
        if (given[static_cast<int>(c)]) continue;
        std::erase_if(b.map[static_cast<int>(c)], [&](const HostInput& in) {
            for (int i = 0; i < kControlCount; ++i)
                if (given[i] && std::find(b.map[i].begin(), b.map[i].end(), in) != b.map[i].end()) return true;
            return false;
        });
    }
    return b;
}

std::string controls_path() {
    if (const char* f = std::getenv("RAC2_CONTROLS_FILE"); f != nullptr && *f != 0) return f;
    char* dir = SDL_GetPrefPath(nullptr, "rac2-native");  // (settings.ini's folder)
    if (dir == nullptr) return "controls.txt";
    std::string p = std::string(dir) + "controls.txt";
    SDL_free(dir);
    return p;
}

std::string gamepad_db_path() {
    char* dir = SDL_GetPrefPath(nullptr, "rac2-native");  // (settings.ini's folder)
    if (dir == nullptr) return "gamecontrollerdb.txt";
    std::string p = std::string(dir) + "gamecontrollerdb.txt";
    SDL_free(dir);
    return p;
}

bool save(const Bindings& b, const std::string& path) {
    std::error_code ec;
    const std::filesystem::path p(path);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    const std::filesystem::path tmp = p.string() + ".tmp";  // (through a temporary file: never half written)
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << bindings_to_text(b);
        f.close();  // (the text is written here: a full disk fails now, not in the destructor)
        if (f.fail()) {
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    std::filesystem::rename(tmp, p, ec);
    return !ec;
}

Bindings load_or_create(const std::string& path) {
    std::ifstream f(path);
    if (!f) {
        const Bindings d = default_bindings();
        std::error_code ec;
        if (std::filesystem::exists(path, ec) || ec) {  // (there but unreadable: the player's bindings are not overwritten)
            std::fprintf(stderr, "rac2-native: %s could not be read: the default controls, not saved\n", path.c_str());
            return d;
        }
        if (save(d, path)) std::fprintf(stderr, "rac2-native: the default controls written to %s\n", path.c_str());
        return d;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    std::vector<std::string> warnings;
    Bindings b = bindings_from_text(ss.str(), &warnings);
    for (const std::string& w : warnings) std::fprintf(stderr, "rac2-native: %s: %s\n", path.c_str(), w.c_str());
    return b;
}

float input_value(const HostInput& in, const HostState& s, const Bindings& b) {
    switch (in.kind) {
    case InputKind::kKey: return in.code >= 0 && in.code < static_cast<int>(s.keys.size()) && s.keys[in.code] ? 1.0f : 0.0f;
    case InputKind::kMouseButton:
        return in.code >= 0 && in.code < static_cast<int>(s.mouse_buttons.size()) && s.mouse_buttons[in.code] ? 1.0f : 0.0f;
    case InputKind::kMouseAxis: {
        const float d = (in.code == 0 ? s.mouse_dx : s.mouse_dy) * static_cast<float>(in.sign);
        return std::clamp(d * b.mouse_sensitivity / kMousePixelsFull, 0.0f, 1.0f);
    }
    case InputKind::kMouseWheel: return (in.sign < 0 ? s.wheel_down : s.wheel_up) ? 1.0f : 0.0f;
    case InputKind::kPadButton:
        return s.pad_present && in.code >= 0 && in.code < kPadButtonCodes && s.pad_buttons[in.code] ? 1.0f : 0.0f;
    case InputKind::kPadAxis: {
        if (!s.pad_present || in.code < 0 || in.code >= kPadAxisCodes) return 0.0f;
        const float v = s.pad_axes[in.code];
        if (is_trigger(in.code)) return in.sign > 0 ? std::clamp((v + 1.0f) * 0.5f, 0.0f, 1.0f) : std::clamp((1.0f - v) * 0.5f, 0.0f, 1.0f);
        return std::clamp(v * static_cast<float>(in.sign), 0.0f, 1.0f);
    }
    default: return 0.0f;
    }
}

namespace {
// whether an input holds a button (the thresholds of the analogue inputs)
bool input_pressed(const HostInput& in, const HostState& s, const Bindings& b) {
    switch (in.kind) {
    case InputKind::kPadAxis: {
        if (!s.pad_present || in.code < 0 || in.code >= kPadAxisCodes) return false;
        return s.pad_axes[in.code] * static_cast<float>(in.sign) > (is_trigger(in.code) ? kTriggerPressed : kStickPressed);
    }
    case InputKind::kMouseAxis: return (in.code == 0 ? s.mouse_dx : s.mouse_dy) * static_cast<float>(in.sign) > kMousePressedPixels;
    default: return input_value(in, s, b) > 0.0f;
    }
}
}  // namespace

// Key sensitivity (Bindings::key_sensitivity, per stick). The keys and mouse buttons bound to a stick's halves are
// on / off: at 1.0 (100 %) a key pushes its half fully, as before the setting (the bytes the same, whatever else drives
// the stick). Below 1.0 the keys' push is scaled: a key alone tilts the stick that far (0.5: half way, 0: not at all), and
// two keys at a diagonal are first taken to the round stick's unit circle (each half 1/sqrt 2) so that, through
// stick_to_square, the diagonal reaches the same distance on the DualShock's square travel ((0.5, 0.5) at 0.5) instead
// of further. Above 1.0 the push stays the full one: the PS2 stick's range ends there (0..255 a byte, the diagonal's
// corner already reached at 1.0), so 1.1 .. 1.5 drive the stick as 1.0 does; the extra is clamped, never sent past the
// range. Analogue inputs (pad sticks and triggers, the mouse's movement) are not scaled. Each half: the furthest of its
// inputs, as before.
namespace {
bool is_key_like(const HostInput& in) { return in.kind == InputKind::kKey || in.kind == InputKind::kMouseButton || in.kind == InputKind::kMouseWheel; }

void stick_from(const Bindings& b, const HostState& s, PadControl left, PadControl right, PadControl up, PadControl down,
                float sensitivity, float& x, float& y, bool no_mouse = false) {
    float analog[4] = {}, key[4] = {};  // left, right, up, down
    const PadControl halves[4] = {left, right, up, down};
    for (int h = 0; h < 4; ++h)
        for (const HostInput& in : b.map[static_cast<int>(halves[h])]) {
            if (no_mouse && in.kind == InputKind::kMouseAxis) continue;
            const float v = input_value(in, s, b);
            float& to = is_key_like(in) ? key[h] : analog[h];
            to = std::max(to, v);
        }
    float g = std::clamp(sensitivity, 0.0f, 1.0f);
    const float kx = key[1] - key[0], ky = key[3] - key[2];
    if (g < 1.0f && kx != 0.0f && ky != 0.0f) g *= 0.70710678f;  // (a diagonal: on the unit circle, then to the square)
    for (float& k : key) k *= g;
    x = std::max(analog[1], key[1]) - std::max(analog[0], key[0]);
    y = std::max(analog[3], key[3]) - std::max(analog[2], key[2]);
}
}  // namespace

PadOutput compute(const Bindings& b, const HostState& s, bool direct, rac::control::Style style) {
    PadOutput o;
    for (int i = 0; i < kButtonCount; ++i)
        for (const HostInput& in : b.map[i])
            if (input_pressed(in, s, b)) {
                o.held |= control_info(i).bit;
                break;
            }
    using P = PadControl;
    if (lock_on_available(style)) {
        for (const HostInput& in : b.map[static_cast<int>(P::kLockOn)])
            if (input_pressed(in, s, b)) o.held |= control_info(P::kL2).bit | control_info(P::kR2).bit;
    }
    stick_from(b, s, P::kLeftStickLeft, P::kLeftStickRight, P::kLeftStickUp, P::kLeftStickDown, b.key_sensitivity[kStickLeft], o.lx, o.ly);
    stick_from(b, s, P::kRightStickLeft, P::kRightStickRight, P::kRightStickUp, P::kRightStickDown, b.key_sensitivity[kStickRight], o.rx, o.ry, direct);
    if (direct) {
        const struct { P half; float& to; float sign; } halves[4] = {
            {P::kRightStickLeft, o.look_x, -1.0f}, {P::kRightStickRight, o.look_x, 1.0f}, {P::kRightStickUp, o.look_y, -1.0f}, {P::kRightStickDown, o.look_y, 1.0f}};
        for (const auto& h : halves)
            for (const HostInput& in : b.map[static_cast<int>(h.half)]) {
                if (in.kind != InputKind::kMouseAxis) continue;
                const float d = (in.code == 0 ? s.mouse_px : s.mouse_py) * static_cast<float>(in.sign);
                if (d > 0.0f) h.to += h.sign * d * b.mouse_sensitivity * kMouseRadians;
            }
    }
    if (b.invert_look_y) o.ry = -o.ry, o.look_y = -o.look_y;
    o.aim_x = o.look_x * b.aim_sensitivity;
    o.aim_y = o.look_y * b.aim_sensitivity;
    for (const HostInput& in : b.map[static_cast<int>(P::kNextWeapon)]) o.next_weapon |= input_pressed(in, s, b);
    for (const HostInput& in : b.map[static_cast<int>(P::kPrevWeapon)]) o.prev_weapon |= input_pressed(in, s, b);
    stick_to_square(o.lx, o.ly);
    stick_to_square(o.rx, o.ry);
    return o;
}

void stick_to_square(float& x, float& y) {
    const float mag = std::sqrt(x * x + y * y);
    const float big = std::max(std::fabs(x), std::fabs(y));
    if (big <= 0.0f) return;
    const float k = std::min(mag, 1.0f) / big;
    x = std::clamp(x * k, -1.0f, 1.0f);
    y = std::clamp(y * k, -1.0f, 1.0f);
}

std::uint8_t axis_byte(float v) {
    const float m = (v + 1.0f) * 127.5f + 0.5f;
    return m < 0.0f ? 0 : m > 255.0f ? 255 : static_cast<std::uint8_t>(m);
}

bool uses_mouse_axes(const Bindings& b) {
    for (const std::vector<HostInput>& v : b.map)
        for (const HostInput& in : v)
            if (in.kind == InputKind::kMouseAxis) return true;
    return false;
}

// --- The remapping page ---

namespace {
using P = PadControl;
constexpr RemapRow kRows[kRemapRowCount] = {
    {"Cross", {P::kCross}, 1},   {"Circle", {P::kCircle}, 1}, {"Square", {P::kSquare}, 1}, {"Triangle", {P::kTriangle}, 1},
    {"L1", {P::kL1}, 1},         {"R1", {P::kR1}, 1},         {"L2", {P::kL2}, 1},         {"R2", {P::kR2}, 1},
    {"L3", {P::kL3}, 1},         {"R3", {P::kR3}, 1},         {"Start", {P::kStart}, 1},   {"Select", {P::kSelect}, 1},
    {"D-pad", {P::kUp, P::kDown, P::kLeft, P::kRight}, 4},
    {"Left Stick", {P::kLeftStickUp, P::kLeftStickDown, P::kLeftStickLeft, P::kLeftStickRight}, 4},
    {"Right Stick", {P::kRightStickUp, P::kRightStickDown, P::kRightStickLeft, P::kRightStickRight}, 4},
    {"Next Weapon", {P::kNextWeapon}, 1}, {"Previous Weapon", {P::kPrevWeapon}, 1},
    {"Lock-On (L2 + R2)", {P::kLockOn}, 1},
};

bool contains(const std::vector<HostInput>& v, const HostInput& in) { return std::find(v.begin(), v.end(), in) != v.end(); }

// the groups of four (up, down, left, right) the page knows by one name
constexpr HostInput kLeftStick[4] = {{InputKind::kPadAxis, kAxisLeftY, -1}, {InputKind::kPadAxis, kAxisLeftY, 1},
                                     {InputKind::kPadAxis, kAxisLeftX, -1}, {InputKind::kPadAxis, kAxisLeftX, 1}};
constexpr HostInput kRightStick[4] = {{InputKind::kPadAxis, kAxisRightY, -1}, {InputKind::kPadAxis, kAxisRightY, 1},
                                      {InputKind::kPadAxis, kAxisRightX, -1}, {InputKind::kPadAxis, kAxisRightX, 1}};
constexpr HostInput kDpad[4] = {{InputKind::kPadButton, kPadDpadUp, 1}, {InputKind::kPadButton, kPadDpadDown, 1},
                                {InputKind::kPadButton, kPadDpadLeft, 1}, {InputKind::kPadButton, kPadDpadRight, 1}};
constexpr HostInput kMouse[4] = {{InputKind::kMouseAxis, 1, -1}, {InputKind::kMouseAxis, 1, 1}, {InputKind::kMouseAxis, 0, -1},
                                 {InputKind::kMouseAxis, 0, 1}};
constexpr HostInput kArrows[4] = {{InputKind::kKey, SDL_SCANCODE_UP, 1}, {InputKind::kKey, SDL_SCANCODE_DOWN, 1},
                                  {InputKind::kKey, SDL_SCANCODE_LEFT, 1}, {InputKind::kKey, SDL_SCANCODE_RIGHT, 1}};

std::string title_case(std::string s) {  // "page_up" -> "Page Up"
    bool start = true;
    for (char& c : s) {
        if (c == '_') {
            c = ' ';
            start = true;
            continue;
        }
        if (start) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        start = false;
    }
    return s;
}

std::string key_label(int code) {
    if (code >= SDL_SCANCODE_KP_1 && code <= SDL_SCANCODE_KP_9) return "Num " + std::to_string(code - SDL_SCANCODE_KP_1 + 1);
    switch (code) {
    case SDL_SCANCODE_KP_0: return "Num 0";
    case SDL_SCANCODE_LSHIFT: return "L Shift";
    case SDL_SCANCODE_RSHIFT: return "R Shift";
    case SDL_SCANCODE_LCTRL: return "L Ctrl";
    case SDL_SCANCODE_RCTRL: return "R Ctrl";
    case SDL_SCANCODE_LALT: return "L Alt";
    case SDL_SCANCODE_RALT: return "R Alt";
    case SDL_SCANCODE_GRAVE: return "`";
    case SDL_SCANCODE_APOSTROPHE: return "'";
    case SDL_SCANCODE_COMMA: return "Comma";
    case SDL_SCANCODE_MINUS: return "-";
    case SDL_SCANCODE_PERIOD: return ".";
    case SDL_SCANCODE_SLASH: return "/";
    case SDL_SCANCODE_SEMICOLON: return ";";
    case SDL_SCANCODE_EQUALS: return "=";
    case SDL_SCANCODE_LEFTBRACKET: return "[";
    case SDL_SCANCODE_RIGHTBRACKET: return "]";
    case SDL_SCANCODE_BACKSLASH: return "\\";
    case SDL_SCANCODE_RETURN: return "Enter";
    default: break;
    }
    return title_case(key_name(code));
}

// the pad's buttons as each style names them (in PadButtonCode's order). The game's font is ASCII: the PlayStation's
// symbols by name
constexpr const char* kPadNames[4][kPadButtonCodes] = {
    {"Cross", "Circle", "Square", "Triangle", "L1", "R1", "Share", "Options", "PS", "L3", "R3", "D-pad Up", "D-pad Right", "D-pad Down", "D-pad Left"},
    {"A", "B", "X", "Y", "LB", "RB", "View", "Menu", "Guide", "LS", "RS", "D-pad Up", "D-pad Right", "D-pad Down", "D-pad Left"},
    {"B", "A", "Y", "X", "L", "R", "-", "+", "Home", "LS", "RS", "D-pad Up", "D-pad Right", "D-pad Down", "D-pad Left"},
    {"A", "B", "X", "Y", "LB", "RB", "Back", "Start", "Guide", "LS", "RS", "D-pad Up", "D-pad Right", "D-pad Down", "D-pad Left"},
};
constexpr const char* kTriggerNames[4][2] = {{"L2", "R2"}, {"LT", "RT"}, {"ZL", "ZR"}, {"LT", "RT"}};
std::string stick_name(bool left, PadStyle) { return left ? "Left Stick" : "Right Stick"; }

// a layer of a group (one input per direction: up, down, left, right) as one name, "" when it is no known set
std::string group_name(const HostInput (&in)[4], PadStyle st) {
    auto same = [&in](const HostInput (&g)[4]) { return std::equal(std::begin(in), std::end(in), std::begin(g)); };
    if (same(kLeftStick)) return stick_name(true, st);
    if (same(kRightStick)) return stick_name(false, st);
    if (same(kDpad)) return "D-pad";
    if (same(kMouse)) return "Mouse";
    if (same(kArrows)) return "Arrow Keys";
    return "";
}

constexpr float kCaptureStick = 0.6f;          // a stick past this picks it
constexpr float kCaptureMousePixels = 60.0f;   // a mouse movement this long picks the mouse
}  // namespace

const RemapRow& remap_row(int i) { return kRows[std::clamp(i, 0, kRemapRowCount - 1)]; }

bool on_device(const HostInput& in, Device d) {
    const bool pad_in = in.kind == InputKind::kPadButton || in.kind == InputKind::kPadAxis;
    const bool kbm = in.kind == InputKind::kKey || in.kind == InputKind::kMouseButton || in.kind == InputKind::kMouseAxis ||
                     in.kind == InputKind::kMouseWheel;
    return d == Device::kPad ? pad_in : kbm;
}

std::vector<HostInput> device_inputs(const Bindings& b, PadControl c, Device d) {
    std::vector<HostInput> v;
    for (const HostInput& in : b.map[static_cast<int>(c)])
        if (on_device(in, d)) v.push_back(in);
    return v;
}

PadStyle pad_style(std::string_view name) {
    std::string n(name);
    for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    auto has = [&n](const char* w) { return n.find(w) != std::string::npos; };
    if (has("ps3") || has("ps4") || has("ps5") || has("playstation") || has("dualshock") || has("dualsense") || has("sony"))
        return PadStyle::kPlayStation;
    if (has("xbox") || has("xinput") || has("x-box")) return PadStyle::kXbox;
    if (has("nintendo") || has("switch") || has("joy-con")) return PadStyle::kNintendo;
    return PadStyle::kGeneric;
}

std::string input_label(const HostInput& in, PadStyle st) {
    const int s = static_cast<int>(st);
    switch (in.kind) {
    case InputKind::kKey: return key_label(in.code);
    case InputKind::kMouseButton:
        switch (in.code) {
        case kMouseLeft: return "Left Click";
        case kMouseRight: return "Right Click";
        case kMouseMiddle: return "Middle Click";
        default: return "Mouse " + std::to_string(in.code + 1);
        }
    case InputKind::kMouseAxis:
        return in.code == 0 ? (in.sign < 0 ? "Mouse Left" : "Mouse Right") : (in.sign < 0 ? "Mouse Up" : "Mouse Down");
    case InputKind::kMouseWheel: return in.sign < 0 ? "Wheel Down" : "Wheel Up";
    case InputKind::kPadButton: return in.code >= 0 && in.code < kPadButtonCodes ? kPadNames[s][in.code] : "?";
    case InputKind::kPadAxis: {
        if (is_trigger(in.code)) return kTriggerNames[s][in.code == kAxisRightTrigger ? 1 : 0];
        const bool left = in.code == kAxisLeftX || in.code == kAxisLeftY;
        const bool x = in.code == kAxisLeftX || in.code == kAxisRightX;
        return stick_name(left, st) + " " + (x ? (in.sign < 0 ? "Left" : "Right") : (in.sign < 0 ? "Up" : "Down"));
    }
    default: return "-";
    }
}

std::string row_label(const Bindings& b, int row, Device d, PadStyle st) {
    const RemapRow& r = remap_row(row);
    std::string out;
    auto add = [&out](const std::string& s) { out += (out.empty() ? "" : ", ") + s; };
    if (r.count == 1) {
        for (const HostInput& in : device_inputs(b, r.controls[0], d)) add(input_label(in, st));
        return out.empty() ? "-" : out;
    }
    std::vector<HostInput> v[4];
    size_t layers = 0;
    for (int k = 0; k < 4; ++k) {
        v[k] = device_inputs(b, r.controls[k], d);
        layers = std::max(layers, v[k].size());
    }
    for (size_t l = 0; l < layers; ++l) {  // the n-th input of each direction together: "Mouse", "IJKL"
        HostInput layer[4];
        bool whole = true;
        for (int k = 0; k < 4; ++k) {
            if (l < v[k].size()) layer[k] = v[k][l];
            else whole = false;
        }
        const std::string g = whole ? group_name(layer, st) : "";
        if (!g.empty()) {
            add(g);
            continue;
        }
        // up, left, down, right: "WASD" (single letters together), else "Up Left Down Right"
        std::string labels[4];
        bool letters = true;
        for (int k = 0; k < 4; ++k) {
            labels[k] = l < v[k].size() ? input_label(v[k][l], st) : std::string("-");
            letters &= labels[k].size() == 1;
        }
        add(letters ? labels[0] + labels[2] + labels[1] + labels[3] : labels[0] + " " + labels[2] + " " + labels[1] + " " + labels[3]);
    }
    return out.empty() ? "-" : out;
}

void rebind(Bindings& b, PadControl c, Device d, const HostInput& in, std::vector<int>* swapped) {
    const int ci = static_cast<int>(c);
    const std::vector<HostInput> old = device_inputs(b, c, d);
    for (int x = 0; x < kControlCount; ++x) {
        if (x == ci || !contains(b.map[x], in)) continue;
        std::vector<HostInput>& v = b.map[x];
        v.erase(std::remove(v.begin(), v.end(), in), v.end());
        size_t at = 0;  // (the pad's inputs first, as in the defaults)
        for (const HostInput& o : old)
            if (!contains(v, o)) {
                if (d == Device::kPad) v.insert(v.begin() + static_cast<std::ptrdiff_t>(at++), o);
                else v.push_back(o);
            }
        if (swapped != nullptr && std::find(swapped->begin(), swapped->end(), x) == swapped->end()) swapped->push_back(x);
    }
    std::vector<HostInput>& v = b.map[ci];
    v.erase(std::remove_if(v.begin(), v.end(), [d](const HostInput& h) { return on_device(h, d); }), v.end());
    if (d == Device::kPad) v.insert(v.begin(), in);
    else v.push_back(in);
}

void reset_device(Bindings& b, Device d) {
    const Bindings def = default_bindings();
    for (int i = 0; i < kControlCount; ++i) {
        std::vector<HostInput> v;
        for (const Device k : {Device::kPad, Device::kKeyboardMouse})
            for (const HostInput& in : (k == d ? def : b).map[i])
                if (on_device(in, k)) v.push_back(in);
        b.map[i] = std::move(v);
    }
    if (d == Device::kKeyboardMouse) {
        b.mouse_sensitivity = def.mouse_sensitivity;
        b.aim_sensitivity = def.aim_sensitivity;
        b.mouse_look = def.mouse_look;
        b.menu_mouse = def.menu_mouse;
        b.mouse_direct = def.mouse_direct;
        b.key_sensitivity = def.key_sensitivity;
    }
    b.invert_look_y = def.invert_look_y;
}

void merge_pad(HostState& s, const bool (&buttons)[kPadButtonCodes], const float (&axes)[kPadAxisCodes]) {
    s.pad_present = true;
    for (int b = 0; b < kPadButtonCodes; ++b) s.pad_buttons[b] = s.pad_buttons[b] || buttons[b];
    for (const int x : {kAxisLeftX, kAxisRightX}) {  // (the stick's y axis follows its x)
        const float had = s.pad_axes[x] * s.pad_axes[x] + s.pad_axes[x + 1] * s.pad_axes[x + 1];
        if (axes[x] * axes[x] + axes[x + 1] * axes[x + 1] > had) {
            s.pad_axes[x] = axes[x];
            s.pad_axes[x + 1] = axes[x + 1];
        }
    }
    for (const int t : {kAxisLeftTrigger, kAxisRightTrigger}) s.pad_axes[t] = std::max(s.pad_axes[t], axes[t]);
}

bool pad_held(const bool (&buttons)[kPadButtonCodes], const float (&axes)[kPadAxisCodes]) {
    for (const bool p : buttons)
        if (p) return true;
    for (int a = 0; a < kPadAxisCodes; ++a)
        if (is_trigger(a) ? axes[a] > -0.4f : std::fabs(axes[a]) > 0.3f) return true;
    return false;
}

int follow_pad(int current, const std::vector<bool>& held_before, const std::vector<bool>& held_now) {
    const int n = static_cast<int>(held_now.size());
    if (current >= n) current = -1;
    for (int i = 0; i < n; ++i) {
        const bool before = i < static_cast<int>(held_before.size()) && held_before[i];
        if (held_now[i] && !before) current = i;
    }
    if (current < 0 && n > 0) current = 0;
    return current;
}

bool any_held(const HostState& s) {
    for (const bool k : s.keys)
        if (k) return true;
    for (const bool m : s.mouse_buttons)
        if (m) return true;
    if (s.wheel_up || s.wheel_down) return true;
    if (!s.pad_present) return false;
    for (const bool p : s.pad_buttons)
        if (p) return true;
    for (int a = 0; a < kPadAxisCodes; ++a)
        if (is_trigger(a) ? s.pad_axes[a] > -0.4f : std::fabs(s.pad_axes[a]) > 0.3f) return true;
    return false;
}

void WheelPulse::scroll(double y) {
    if ((y > 0.0 && (acc_ < 0.0 || queued_ < 0)) || (y < 0.0 && (acc_ > 0.0 || queued_ > 0))) {  // (turned back)
        acc_ = 0.0;
        queued_ = 0;
    }
    acc_ += y;
    const double n = std::trunc(acc_);
    acc_ -= n;
    queued_ = static_cast<int>(std::clamp(static_cast<double>(queued_) + n, -static_cast<double>(kMaxQueued), static_cast<double>(kMaxQueued)));
}

void WheelPulse::frame(HostState& s, double dt_ms) {
    left_ -= dt_ms;
    if (left_ <= 0.0) {
        if (held_ != 0) {  // let go, as long
            held_ = 0;
            left_ = kHoldMs;
        } else if (queued_ != 0) {
            held_ = queued_ > 0 ? 1 : -1;
            queued_ -= held_;
            left_ = kHoldMs;
        } else {
            left_ = 0.0;
        }
    }
    s.wheel_up = held_ > 0;
    s.wheel_down = held_ < 0;
}

void LockTap::frame(const Bindings& b, const HostState& s, double dt_ms, rac::control::Style style, PadOutput& o) {
    using P = PadControl;
    if (!lock_on_available(style)) {
        clear();
        return;
    }
    const P triggers[2] = {P::kL2, P::kR2};
    bool lock = false;
    for (int i = 0; i < 2; ++i) {
        bool down = false;  // (its keys and mouse buttons only)
        for (const HostInput& in : b.map[static_cast<int>(triggers[i])])
            if (is_key_like(in) && input_pressed(in, s, b)) down = true;
        Trigger& t = t_[i];
        if (down && !t.held) {  // pressed: a second press soon after a tap locks on
            t.locking = t.since_tap_ms <= kGapMs;
            t.held_ms = 0.0;
            t.since_tap_ms = 1e9;
        } else if (down) {
            t.held_ms += dt_ms;
        } else if (t.held) {  // let go: a short press that did not lock is a tap
            t.since_tap_ms = !t.locking && t.held_ms <= kTapMs ? 0.0 : 1e9;
            t.locking = false;
        } else if (t.since_tap_ms < 1e9) {
            t.since_tap_ms += dt_ms;
        }
        t.held = down;
        lock = lock || t.locking;
    }
    if (lock) o.held |= control_info(P::kL2).bit | control_info(P::kR2).bit;
}

void Remapper::begin(int row, Device d) {
    row_ = std::clamp(row, 0, kRemapRowCount - 1);
    device_ = d;
    step_ = 0;
    waited_ = 0.0;
    armed_ = releasing_ = false;
    mouse_x_ = mouse_y_ = 0.0f;
    result_ = Result::kNone;
    swapped_.clear();
}

void Remapper::cancel() {
    if (row_ < 0) return;
    row_ = -1;
    releasing_ = true;
    release_waited_ = 0.0;
    result_ = Result::kCancelled;
}

Remapper::Result Remapper::take_result(std::vector<int>* swapped) {
    const Result r = result_;
    result_ = Result::kNone;
    if (swapped != nullptr) *swapped = swapped_;
    return r;
}

bool Remapper::frame(Bindings& b, const HostState& s, double dt_ms) {
    // (Waiting for everything to be let go gives up after kTimeoutMs too: a pad whose worn stick rests past the dead
    // zone would otherwise keep the game's input idle for the rest of the session.)
    if (releasing_) {  // (the frame everything is let go is still idle: the game sees no press of the new input)
        release_waited_ += dt_ms;
        releasing_ = any_held(s) && release_waited_ <= kTimeoutMs;
        if (!releasing_) release_waited_ = 0.0;
        return true;
    }
    if (row_ < 0) return false;
    if (!armed_) {  // everything let go first (the button that started it, the last direction's key)
        waited_ += dt_ms;
        if (!any_held(s) || waited_ > kTimeoutMs) {
            armed_ = true;
            waited_ = 0.0;
            mouse_x_ = mouse_y_ = 0.0f;
        }
        return true;
    }
    waited_ += dt_ms;
    if (waited_ > kTimeoutMs) {
        cancel();
        return true;
    }
    const RemapRow& r = remap_row(row_);
    const bool group = r.count == 4;
    auto done = [&]() {
        std::vector<int> keep;  // (a group's own directions swapping among themselves are not reported)
        for (const int x : swapped_) {
            bool own = false;
            for (int k = 0; k < r.count; ++k) own |= static_cast<int>(r.controls[k]) == x;
            if (!own) keep.push_back(x);
        }
        swapped_ = keep;
        row_ = -1;
        releasing_ = true;
        result_ = Result::kDone;
    };
    auto bind_group = [&](const HostInput (&g)[4]) {
        for (int k = 0; k < 4; ++k) rebind(b, r.controls[k], device_, g[k], &swapped_);
        done();
    };
    if (device_ == Device::kPad) {
        if (!s.pad_present) return true;
        if (group) {  // a stick or the D-pad: the whole group
            for (int a = kAxisLeftX; a <= kAxisRightY; ++a)
                if (std::fabs(s.pad_axes[a]) > kCaptureStick) {
                    bind_group(a == kAxisLeftX || a == kAxisLeftY ? kLeftStick : kRightStick);
                    return true;
                }
            for (const HostInput& in : kDpad)
                if (s.pad_buttons[in.code]) {
                    bind_group(kDpad);
                    return true;
                }
            return true;
        }
        for (int k = 0; k < kPadButtonCodes; ++k)
            if (s.pad_buttons[k] && k != kPadGuide) {
                rebind(b, r.controls[0], device_, pad(k), &swapped_);
                done();
                return true;
            }
        for (const int a : {kAxisLeftTrigger, kAxisRightTrigger})
            if (s.pad_axes[a] > 0.0f) {  // (more than half pressed)
                rebind(b, r.controls[0], device_, pad_axis(a, 1), &swapped_);
                done();
                return true;
            }
        return true;
    }
    // the keyboard and mouse: the first key or mouse button held
    HostInput in;
    bool found = false;
    for (int k = 1; k < static_cast<int>(s.keys.size()) && !found; ++k)
        if (s.keys[k]) {
            in = key(k);
            found = true;
        }
    for (int m = 0; m < kMouseButtonCodes && !found; ++m)
        if (s.mouse_buttons[m]) {
            in = mouse(m);
            found = true;
        }
    if (!found && (s.wheel_up || s.wheel_down)) {  // (a notch of the wheel)
        in = wheel(s.wheel_up ? 1 : -1);
        found = true;
    }
    // a mouse movement before the first key: the mouse as the stick (the sticks only: the D-pad bound to the mouse would
    // lose the arrow keys the menus are moved with)
    if (group && step_ == 0 && !found && r.controls[0] != PadControl::kUp) {
        mouse_x_ += s.mouse_dx;
        mouse_y_ += s.mouse_dy;
        if (std::fabs(mouse_x_) > kCaptureMousePixels || std::fabs(mouse_y_) > kCaptureMousePixels) {
            bind_group(kMouse);
            return true;
        }
    }
    if (!found) return true;
    if (!group) {
        rebind(b, r.controls[0], device_, in, &swapped_);
        done();
        return true;
    }
    group_[step_] = in;  // a group's directions in turn: up, down, left, right
    if (++step_ == 4) {
        bind_group(group_);
        return true;
    }
    armed_ = false;
    waited_ = 0.0;
    return true;
}

}  // namespace rac2::host::controls
