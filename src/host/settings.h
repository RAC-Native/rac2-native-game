// The player's settings, kept between runs in settings.ini in the app's preferences folder
// (~/Library/Application Support/rac2-native/ on macOS): one "key=value" a line.
#pragma once

#include <string>

namespace rac2::host {

struct Settings {
    int scale = 1;  // the GS's resolution times n (1..4)
    int aa = 0;     // the picture's anti-aliasing: 0 none, 1 FXAA
    int aspect = 0;     // the picture's shape: 0 4:3 (the PS2's), 1 16:9, 2 21:9 (the game's view widened, Hor+)
    int vibration = 1;  // the gamepad's rumble: 0 off, 1 on

    // the picture's width over its height (aspect's)
    float aspect_ratio() const { return aspect == 1 ? 16.0f / 9.0f : aspect == 2 ? 64.0f / 27.0f : 4.0f / 3.0f; }

    // From the file (missing or unreadable: the defaults).
    void load();
    // To the file; false (and a message) when it cannot be written.
    bool save() const;

private:
    static std::string path();
};

}  // namespace rac2::host
