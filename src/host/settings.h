// The player's settings, kept between runs in settings.ini in the app's preferences folder
// (~/Library/Application Support/rac2-native/ on macOS): one "key=value" a line.
#pragma once

#include <string>

namespace rac2::host {

struct Settings {
    int scale = 1;  // the GS's resolution times n (1..kMaxScale; 5: 2240 rows, 4K's 2160 covered)
    static constexpr int kMaxScale = 5;
    int aa = 0;     // the picture's anti-aliasing: 0 none, 1 FXAA
    int vibration = 1;  // the gamepad's rumble: 0 off, 1 on
    int hud = 0;        // how wide the HUD spreads in a wide picture: 0 4:3 (the original), 1 16:9, 2 21:9, 3 the picture's width
    int screen = 0;     // the picture's shape: 0 the window's (main.cpp window_aspect), 1 4:3 (bars at the sides)
    int fullscreen = 0;  // the window: 0 a window, 1 full screen (F11 changes it too)
    int vsync = 1;       // the present waits for the display's refresh: 0 off (no wait, may tear), 1 on
    // the window's frames a second at most (kFpsCaps), V-Sync off; with V-Sync on only 30 applies (the display paces the
    // window, and the game's vsyncs on its refresh: main.cpp DisplayPace)
    int fps_cap = 5;
    static constexpr int kFpsCaps[] = {30, 60, 120, 144, 240, 0};  // (0: unlimited)
    int fps_cap_value() const { return kFpsCaps[fps_cap < 0 || fps_cap > 5 ? 5 : fps_cap]; }
    // the cap the window applies: with V-Sync on, a timer's slots would drift from the refresh (the pictures 1 or 3
    // refreshes of a 120 Hz display), so only a cap below the game's 60 a second
    int fps_cap_applied() const {
        const int c = fps_cap_value();
        return vsync != 0 && (c == 0 || c >= 60) ? 0 : c;
    }
    // where Ratchet & Clank 1's saves are (rac1-native's memcard folder, or its game folder): RC2's discount for them
    // (rc::mc_set_rc1_saves); empty: rac1-native's default place
    std::string rc1_saves;

    // the HUD's box (rc::set_hud_aspect): 0 the original
    float hud_aspect() const { return hud == 1 ? 16.0f / 9.0f : hud == 2 ? 64.0f / 27.0f : hud == 3 ? 1.0e6f : 0.0f; }
    // a HUD value the picture (`picture_aspect`, main.cpp window_aspect) shows differently from the others: 16:9 and 21:9
    // only when narrower than the picture (else they are Fit Screen's). The menus list those only; a value chosen before
    // (another display) stays, shown as it is
    static bool hud_supported(int value, float picture_aspect) {
        constexpr float kSlack = 0.01f;
        if (value == 1) return 16.0f / 9.0f < picture_aspect - kSlack;
        if (value == 2) return 64.0f / 27.0f < picture_aspect - kSlack;
        return true;
    }

    // From the file (missing or unreadable: the defaults).
    void load();
    // To the file; false (and a message) when it cannot be written.
    bool save() const;

private:
    static std::string path();
};

}  // namespace rac2::host
