// Checks of the PC controls (src/host/controls.{h,cpp}) with no devices: Key sensitivity's stick maths (100 % the bytes
// of the controls before the setting), its file lines, and which gamepad is the one used (follow_pad).
#include "host/controls.h"
#include <rac/control/remap.h>

#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cfenv>
#include <random>
#include <tuple>
#include <vector>

using namespace rac2::host::controls;

namespace {
int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

// compute() as it was before Key sensitivity (each stick half the furthest of its inputs, keys at 1)
PadOutput legacy_compute(const Bindings& b, const HostState& s) {
    PadOutput o = compute(b, s);  // (the buttons: unchanged)
    auto half = [&](PadControl c) {
        float v = 0.0f;
        for (const HostInput& in : b.map[static_cast<int>(c)]) v = std::max(v, input_value(in, s, b));
        return v;
    };
    using P = PadControl;
    o.lx = half(P::kLeftStickRight) - half(P::kLeftStickLeft);
    o.ly = half(P::kLeftStickDown) - half(P::kLeftStickUp);
    o.rx = half(P::kRightStickRight) - half(P::kRightStickLeft);
    o.ry = half(P::kRightStickDown) - half(P::kRightStickUp);
    if (b.invert_look_y) o.ry = -o.ry;
    stick_to_square(o.lx, o.ly);
    stick_to_square(o.rx, o.ry);
    return o;
}

bool same_bytes(const PadOutput& a, const PadOutput& b) {
    return a.held == b.held && axis_byte(a.lx) == axis_byte(b.lx) && axis_byte(a.ly) == axis_byte(b.ly) &&
           axis_byte(a.rx) == axis_byte(b.rx) && axis_byte(a.ry) == axis_byte(b.ry);
}

HostState keys(std::initializer_list<int> codes) {
    HostState s;
    for (const int c : codes) s.keys[c] = true;
    return s;
}
}  // namespace

// LockTap: L2's key tapped, then pressed again within kGapMs and held, gives L2 + R2; slow presses and other styles do not
void lock_tap_checks() {
    Bindings b = default_bindings();
    const auto l2_key = [&]() { for (const HostInput& in : b.map[static_cast<int>(PadControl::kL2)]) if (in.kind == InputKind::kKey || in.kind == InputKind::kMouseButton) return in; return HostInput{}; }();
    CHECK(l2_key.kind != InputKind::kNone);
    const std::uint16_t both = control_info(PadControl::kL2).bit | control_info(PadControl::kR2).bit;
    const auto run = [&](const std::vector<std::pair<bool, int>>& steps, rac::control::Style style) {  // (held, frames of 16 ms)
        LockTap t;
        PadOutput o;
        for (const auto& [down, frames] : steps)
            for (int f = 0; f < frames; ++f) {
                HostState s;
                if (l2_key.kind == InputKind::kKey) s.keys[l2_key.code] = down;
                else s.mouse_buttons[l2_key.code] = down;
                o = compute(b, s, false, style);
                t.frame(b, s, 16.0, style, o);
            }
        return (o.held & both) == both;
    };
    using St = rac::control::Style;
    CHECK(run({{true, 5}, {false, 5}, {true, 20}}, St::kThirdPerson));    // tap, gap, hold: locks on
    CHECK(!run({{true, 5}, {false, 5}, {true, 20}, {false, 2}}, St::kThirdPerson));  // let go: no more
    CHECK(!run({{true, 30}, {false, 5}, {true, 20}}, St::kThirdPerson));  // a long first press is no tap
    CHECK(!run({{true, 5}, {false, 30}, {true, 20}}, St::kThirdPerson));  // too long a gap
    CHECK(!run({{true, 40}}, St::kThirdPerson));                          // a plain hold: L2 only
    CHECK(!run({{true, 5}, {false, 5}, {true, 20}}, St::kModern));         // not in Modern
}

int main() {
    lock_tap_checks();
    Bindings b = default_bindings();
    CHECK(b.key_sensitivity[kStickLeft] == 1.0f && b.key_sensitivity[kStickRight] == 1.0f);

    // Default navigation must reach the same PS2 button from either device.
    for (auto [key, pad, button] : {
             std::tuple{SDL_SCANCODE_UP, kPadDpadUp, PadControl::kUp},
             std::tuple{SDL_SCANCODE_DOWN, kPadDpadDown, PadControl::kDown},
             std::tuple{SDL_SCANCODE_LEFT, kPadDpadLeft, PadControl::kLeft},
             std::tuple{SDL_SCANCODE_RIGHT, kPadDpadRight, PadControl::kRight},
             std::tuple{SDL_SCANCODE_SPACE, kPadSouth, PadControl::kCross},
             std::tuple{SDL_SCANCODE_E, kPadNorth, PadControl::kTriangle},
             std::tuple{SDL_SCANCODE_Q, kPadLeftShoulder, PadControl::kL1},
             std::tuple{SDL_SCANCODE_LSHIFT, kPadRightShoulder, PadControl::kR1},
             std::tuple{SDL_SCANCODE_ESCAPE, kPadStart, PadControl::kStart}}) {
        HostState keyboard{}, controller{};
        keyboard.keys[key] = true;
        controller.pad_present = true;
        controller.pad_buttons[pad] = true;
        CHECK(compute(b, keyboard).held == control_info(button).bit);
        CHECK(compute(b, controller).held == control_info(button).bit);
    }

    // --- 100 %: the bytes of before, over random keys, pad sticks, mouse and settings ---
    {
        std::mt19937 rng(12345);
        std::uniform_real_distribution<float> axis(-1.0f, 1.0f), mouse(-60.0f, 60.0f);
        const int ks[] = {SDL_SCANCODE_W, SDL_SCANCODE_A, SDL_SCANCODE_S, SDL_SCANCODE_D, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN,
                          SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_I, SDL_SCANCODE_J, SDL_SCANCODE_K, SDL_SCANCODE_L};
        Bindings kb = default_bindings();  // (the camera on keys too: I J K L)
        kb.map[static_cast<int>(PadControl::kRightStickUp)].push_back({InputKind::kKey, SDL_SCANCODE_I, 1});
        kb.map[static_cast<int>(PadControl::kRightStickLeft)].push_back({InputKind::kKey, SDL_SCANCODE_J, 1});
        kb.map[static_cast<int>(PadControl::kRightStickDown)].push_back({InputKind::kKey, SDL_SCANCODE_K, 1});
        kb.map[static_cast<int>(PadControl::kRightStickRight)].push_back({InputKind::kKey, SDL_SCANCODE_L, 1});
        int differ = 0;
        for (int n = 0; n < 200000; ++n) {
            HostState s;
            for (const int k : ks) s.keys[k] = (rng() & 3) == 0;
            s.pad_present = (rng() & 1) != 0;
            for (int a = 0; a < 4; ++a) s.pad_axes[a] = (rng() & 1) ? axis(rng) : 0.0f;
            s.mouse_dx = (rng() & 1) ? mouse(rng) : 0.0f;
            s.mouse_dy = (rng() & 1) ? mouse(rng) : 0.0f;
            kb.invert_look_y = (rng() & 1) != 0;
            if (!same_bytes(compute(kb, s), legacy_compute(kb, s))) ++differ;
        }
        CHECK(differ == 0);
    }

    // --- below 100 %: a key alone that far, a diagonal the same distance on the square ---
    b.key_sensitivity[kStickLeft] = 0.5f;
    {
        const PadOutput o = compute(b, keys({SDL_SCANCODE_D}));
        CHECK(near(o.lx, 0.5f) && near(o.ly, 0.0f));
        const PadOutput d = compute(b, keys({SDL_SCANCODE_W, SDL_SCANCODE_D}));
        CHECK(near(d.lx, 0.5f) && near(d.ly, -0.5f));
        const PadOutput c = compute(b, keys({SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_D}));  // (W and S cancel)
        CHECK(near(c.lx, 0.5f) && near(c.ly, 0.0f));
        const PadOutput r = compute(b, keys({SDL_SCANCODE_W}));  // (the right stick not touched by the left's setting)
        CHECK(near(r.rx, 0.0f) && near(r.ly, -0.5f));
    }
    // a pad stick on the same stick: not scaled
    {
        HostState s = keys({SDL_SCANCODE_D});
        s.pad_present = true;
        s.pad_axes[kAxisLeftX] = 0.9f;
        CHECK(near(compute(b, s).lx, 0.9f));
    }
    // 0 %: the keys do not move the stick
    b.key_sensitivity[kStickLeft] = 0.0f;
    {
        const PadOutput o = compute(b, keys({SDL_SCANCODE_W, SDL_SCANCODE_D}));
        CHECK(o.lx == 0.0f && o.ly == 0.0f);
    }
    // above 100 %: full, never past the range
    b.key_sensitivity[kStickLeft] = 1.5f;
    {
        const PadOutput o = compute(b, keys({SDL_SCANCODE_D}));
        CHECK(near(o.lx, 1.0f) && axis_byte(o.lx) == 255);
        const PadOutput d = compute(b, keys({SDL_SCANCODE_W, SDL_SCANCODE_A}));
        CHECK(near(d.lx, -1.0f) && near(d.ly, -1.0f) && axis_byte(d.lx) == 0 && axis_byte(d.ly) == 0);
    }
    // the right stick's own setting (the mouse not scaled: its own sensitivity)
    {
        Bindings c = default_bindings();
        c.map[static_cast<int>(PadControl::kRightStickRight)].push_back({InputKind::kKey, SDL_SCANCODE_L, 1});
        c.key_sensitivity[kStickRight] = 0.3f;
        CHECK(near(compute(c, keys({SDL_SCANCODE_L})).rx, 0.3f));
        HostState s;
        s.mouse_dx = 1000.0f;
        CHECK(near(compute(c, s).rx, 1.0f));
    }

    // --- the file ---
    {
        Bindings c = default_bindings();
        c.key_sensitivity = {0.7f, 1.3f};
        const Bindings r = bindings_from_text(bindings_to_text(c));
        CHECK(near(r.key_sensitivity[kStickLeft], 0.7f) && near(r.key_sensitivity[kStickRight], 1.3f));
        CHECK(bindings_to_text(c).find("key_sensitivity_left_stick = 0.70\n") != std::string::npos);
        std::vector<std::string> w;
        const Bindings bad = bindings_from_text("key_sensitivity_left_stick = 2\nkey_sensitivity_right_stick = x\n", &w);
        CHECK(w.size() == 2 && bad.key_sensitivity[kStickLeft] == 1.0f && bad.key_sensitivity[kStickRight] == 1.0f);
        const Bindings old = bindings_from_text("mouse_sensitivity = 2\n");  // (a file from before: 100 %)
        CHECK(old.key_sensitivity[kStickLeft] == 1.0f && old.key_sensitivity[kStickRight] == 1.0f);
        // Reset to Defaults on the keyboard / mouse: 100 %; on the gamepad: kept
        reset_device(c, Device::kPad);
        CHECK(near(c.key_sensitivity[kStickLeft], 0.7f));
        reset_device(c, Device::kKeyboardMouse);
        CHECK(c.key_sensitivity[kStickLeft] == 1.0f && c.key_sensitivity[kStickRight] == 1.0f);
    }

    // the file's numbers under rounding toward zero (the EE's mode, which the host's thread may run in)
    {
        std::fesetround(FE_TOWARDZERO);
        Bindings c = default_bindings();
        volatile float nine = 9.0f, eleven = 11.0f, ten = 10.0f;  // (divided at run time, under that mode: 0.89999998)
        c.key_sensitivity = {nine / ten, eleven / ten};
        const std::string t = bindings_to_text(c);
        std::fesetround(FE_TONEAREST);
        CHECK(t.find("key_sensitivity_left_stick = 0.90\n") != std::string::npos);
        CHECK(t.find("key_sensitivity_right_stick = 1.10\n") != std::string::npos);
    }

    // --- the mouse wheel: a notch is a press, held long enough for the game's reads whatever the host's frame ---
    {
        HostInput in;
        CHECK(input_from_string("mouse:wheelup", in) && in.kind == InputKind::kMouseWheel && in.sign == 1 && input_to_string(in) == "mouse:wheelup");
        CHECK(input_from_string("mouse:wheeldown", in) && in.sign == -1 && input_to_string(in) == "mouse:wheeldown");
        CHECK(!input_from_string("mouse:+wheelup", in));
        const double frames[] = {1000.0 / 240.0, 1000.0 / 60.0, 1000.0 / 30.0, 100.0};
        for (const double dt : frames) {
            WheelPulse w;
            w.scroll(10.0);  // (a fast scroll: kMaxQueued presses)
            int presses = 0;
            double held = 0.0, gap = 0.0, shortest = 1e9;
            bool was = false;
            for (int i = 0; i < 400; ++i) {
                HostState s;
                w.frame(s, dt);
                CHECK(!s.wheel_down);
                if (s.wheel_up && !was) {
                    ++presses;
                    if (presses > 1) shortest = std::min(shortest, gap);
                    held = 0.0;
                }
                if (!s.wheel_up && was) {
                    shortest = std::min(shortest, held);
                    gap = 0.0;
                }
                (s.wheel_up ? held : gap) += dt;
                was = s.wheel_up;
            }
            CHECK(presses == WheelPulse::kMaxQueued && !was);
            CHECK(shortest >= 1000.0 / 30.0);  // (a game frame at 30 a second)
        }
        WheelPulse w;
        HostState s;
        w.scroll(0.5);
        w.frame(s, 16.0);
        CHECK(!s.wheel_up);
        w.scroll(0.5);  // (two halves: a notch)
        w.frame(s, 16.0);
        CHECK(s.wheel_up && any_held(s));
        w.scroll(3.0);
        w.scroll(-1.0);  // (turned back: those waiting dropped)
        int up = 0, down = 0;
        bool u = true, d = false;
        for (int i = 0; i < 50; ++i) {
            w.frame(s, 16.0);
            up += s.wheel_up && !u;
            down += s.wheel_down && !d;
            u = s.wheel_up;
            d = s.wheel_down;
        }
        CHECK(up == 0 && down == 1);
        // the page: a notch bound to a button, then pressing it
        Bindings c = default_bindings();
        Remapper r;
        HostState none, notch;
        notch.wheel_down = true;
        r.begin(7, Device::kKeyboardMouse);  // R2
        r.frame(c, none, 16.0);
        r.frame(c, notch, 16.0);
        CHECK(r.take_result(nullptr) == Remapper::Result::kDone);
        CHECK((compute(c, notch).held & control_info(PadControl::kR2).bit) != 0);
        CHECK((compute(c, none).held & control_info(PadControl::kR2).bit) == 0);
        CHECK(row_label(c, 7, Device::kKeyboardMouse, PadStyle::kGeneric) == "Wheel Down");
        CHECK((compute(bindings_from_text(bindings_to_text(c)), notch).held & control_info(PadControl::kR2).bit) != 0);
    }

    // --- a stick on the keyboard: its four directions bound together, or none of them when it is cancelled part way ---
    {
        int stick = 0;
        while (remap_row(stick).count != 4) ++stick;
        const int keys[] = {SDL_SCANCODE_Z, SDL_SCANCODE_Z, SDL_SCANCODE_SPACE, SDL_SCANCODE_X};  // (the same key twice: it changes place)
        const HostState idle;
        for (const int pressed : {0, 1, 3, 4}) {
            Bindings b = default_bindings(), want = b;
            for (int k = 0; k < 4 && pressed == 4; ++k)
                rebind(want, remap_row(stick).controls[k], Device::kKeyboardMouse, {InputKind::kKey, keys[k], 1}, nullptr);
            Remapper r;
            r.begin(stick, Device::kKeyboardMouse);
            r.frame(b, idle, 16.0);
            for (int k = 0; k < pressed; ++k) {
                HostState s;
                s.keys[static_cast<size_t>(keys[k])] = true;
                r.frame(b, s, 16.0);
                r.frame(b, idle, 16.0);
            }
            if (pressed < 4) r.frame(b, idle, Remapper::kTimeoutMs + 1.0);
            CHECK(r.take_result(nullptr) == (pressed < 4 ? Remapper::Result::kCancelled : Remapper::Result::kDone));
            CHECK(bindings_to_text(b) == bindings_to_text(want));
        }
    }

    // --- the PC's actions: the wheel's by default, also with a file from before them, unless it had given the wheel to something ---
    {
        HostState down, up;
        down.wheel_down = true, up.wheel_up = true;
        const Bindings d = default_bindings();
        CHECK(compute(d, down).next_weapon && !compute(d, down).prev_weapon && compute(d, down).held == 0);
        CHECK(compute(d, up).prev_weapon && !compute(d, up).next_weapon);
        const Bindings old = bindings_from_text("cross = key:space, pad:a\nr2 = mouse:wheeldown\n");
        CHECK(!compute(old, down).next_weapon && (compute(old, down).held & control_info(PadControl::kR2).bit) != 0);
        CHECK(compute(old, up).prev_weapon);
        const Bindings none = bindings_from_text("next_weapon =\nprevious_weapon =\n");
        CHECK(!compute(none, down).next_weapon && !compute(none, up).prev_weapon);
        CHECK(compute(bindings_from_text(bindings_to_text(d)), down).next_weapon);
        CHECK(std::string(remap_row(15).name) == "Next Weapon" && row_label(d, 16, Device::kKeyboardMouse, PadStyle::kGeneric) == "Wheel Up");
        // the Lock-On key: L2 and R2 at once (#30); an older file keeps it, less an input the player gave to something else
        HostState g;
        g.keys[SDL_SCANCODE_G] = true;
        const auto both = control_info(PadControl::kL2).bit | control_info(PadControl::kR2).bit;
        CHECK((compute(d, g).held & both) == both && std::string(remap_row(17).name) == "Lock-On (L2 + R2)");
        CHECK((compute(bindings_from_text("cross = key:space\n"), g).held & both) == both);
        CHECK((compute(bindings_from_text("cross = key:g\n"), g).held & both) == 0);

        // A dormant shortcut must never become an aim + fire macro.
        namespace rc = rac::control;
        HostState thumb;
        thumb.mouse_buttons[kMouseX2] = true;
        for (const auto& shortcut : {g, thumb}) {
            CHECK((compute(d, shortcut, false, rc::Style::kThirdPerson).held & both) == both);
            CHECK((compute(d, shortcut, true, rc::Style::kModern).held & both) == 0);
        }
        const auto triggers = compute(d, keys({SDL_SCANCODE_Z, SDL_SCANCODE_C}), false, rc::Style::kModern).held;
        CHECK((triggers & both) == both);
        rc::Settings settings;
        settings.style = rc::Style::kModern;
        for (bool fire : {false, true}) {
            settings.trigger_fire = fire;
            const auto mapped = rc::remap(triggers, true, settings);
            CHECK(mapped.aim && (mapped.held & both) == 0);
            CHECK(((mapped.held & rc::ps2::kCircle) != 0) == fire);
        }
        CHECK(rc::remap(triggers, false, settings).held == triggers);
    }

    // --- the gamepad used: the last that started being held ---
    CHECK(follow_pad(-1, {}, {}) == -1);
    CHECK(follow_pad(-1, {}, {false}) == 0);                       // (one pad: it)
    CHECK(follow_pad(0, {false, false}, {false, true}) == 1);       // the second pressed: it
    CHECK(follow_pad(1, {false, true}, {true, true}) == 0);         // the first pressed while the second held: the first
    CHECK(follow_pad(0, {true, true}, {true, true}) == 0);          // both held all along (a drifting stick): kept
    CHECK(follow_pad(0, {false, true}, {false, true}) == 0);        // a pad held all along does not take it
    CHECK(follow_pad(1, {false, false}, {false}) == 0);             // the one used removed: the first left
    CHECK(follow_pad(0, {false, false, false}, {false, true, true}) == 2);  // two at once: the last
    CHECK(follow_pad(2, {true}, {true, false, false}) == 2);        // (indices past the old frame's: not held before)

    // the Direct mouse: the movement bound to the right stick as angles, the stick left to the others
    {
        Bindings b = default_bindings();
        HostState s;
        s.mouse_dx = s.mouse_px = 10.0f;
        s.mouse_dy = s.mouse_py = -4.0f;
        const PadOutput d = compute(b, s, true), k = compute(b, s, false);
        CHECK(near(d.look_x, 0.025f) && near(d.look_y, -0.01f) && d.rx == 0.0f && d.ry == 0.0f);
        CHECK(k.look_x == 0.0f && k.look_y == 0.0f && k.rx > 0.0f && k.ry < 0.0f);
        b.invert_look_y = true;
        b.mouse_sensitivity = 2.0f;
        CHECK(near(compute(b, s, true).look_y, 0.02f) && near(compute(b, s, true).look_x, 0.05f));
        s.keys[SDL_SCANCODE_L] = true;
        CHECK(compute(b, s, true).rx > 0.9f);
        b.mouse_direct = false;
        CHECK(!bindings_from_text(bindings_to_text(b)).mouse_direct && bindings_from_text("").mouse_direct);
    }
    // Aim Sensitivity: a factor of the mouse's, on the aim's angles only; kept, x1 with the keyboard and mouse's defaults
    {
        Bindings b = bindings_from_text("mouse_sensitivity = 2\n");
        CHECK(b.aim_sensitivity == 1.0f);
        HostState s;
        s.mouse_dx = s.mouse_px = 10.0f;
        s.mouse_dy = s.mouse_py = -4.0f;
        const PadOutput one = compute(b, s, true);
        CHECK(one.aim_x == one.look_x && one.aim_y == one.look_y && one.look_x != 0.0f);
        b.aim_sensitivity = 0.5f;
        b.invert_look_y = true;
        const PadOutput half = compute(b, s, true), stick = compute(b, s, false);
        CHECK(half.look_x == one.look_x && near(half.aim_x, one.look_x * 0.5f) && near(half.aim_y, -one.look_y * 0.5f));
        CHECK(stick.aim_x == 0.0f && stick.aim_y == 0.0f && same_bytes(stick, compute(bindings_from_text("mouse_sensitivity = 2\ninvert_look_y = 1\n"), s, false)));
        CHECK(near(bindings_from_text(bindings_to_text(b)).aim_sensitivity, 0.5f));
        std::vector<std::string> w;
        CHECK(bindings_from_text("aim_sensitivity = 0\n", &w).aim_sensitivity == 1.0f && w.size() == 1);
        reset_device(b, Device::kPad);
        CHECK(near(b.aim_sensitivity, 0.5f));
        reset_device(b, Device::kKeyboardMouse);
        CHECK(b.aim_sensitivity == 1.0f);
    }
    // Mouse in Menus: On unless the file says, kept, On again with the keyboard and mouse's defaults
    {
        Bindings b = bindings_from_text("menu_mouse = 0\n");
        CHECK(bindings_from_text("").menu_mouse && !b.menu_mouse && !bindings_from_text(bindings_to_text(b)).menu_mouse);
        reset_device(b, Device::kPad);
        CHECK(!b.menu_mouse);
        reset_device(b, Device::kKeyboardMouse);
        CHECK(b.menu_mouse);
    }
    std::printf(g_fail == 0 ? "controls tests: ok\n" : "controls tests: %d failed\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
