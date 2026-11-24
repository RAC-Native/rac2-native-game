// Checks of the PC controls (src/host/controls.{h,cpp}) with no devices: Key sensitivity's stick maths (100 % the bytes
// of the controls before the setting), its file lines, and which gamepad is the one used (follow_pad).
#include "host/controls.h"

#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cfenv>
#include <random>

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

int main() {
    Bindings b = default_bindings();
    CHECK(b.key_sensitivity[kStickLeft] == 1.0f && b.key_sensitivity[kStickRight] == 1.0f);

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

    std::printf(g_fail == 0 ? "controls tests: ok\n" : "controls tests: %d failed\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
