// The player's settings, kept between runs in settings.ini in the app's preferences folder
// (~/Library/Application Support/rac2-native/ on macOS): one "key=value" a line.
#pragma once

#include <string>

namespace rac2::host {

struct Settings {
    int scale = 1;  // the GS's resolution times n (1..4)
    int aa = 0;     // the picture's anti-aliasing: 0 none, 1 FXAA
    int vibration = 1;  // the gamepad's rumble: 0 off, 1 on
    // (the picture's shape is the window's: main.cpp window_aspect)

    // From the file (missing or unreadable: the defaults).
    void load();
    // To the file; false (and a message) when it cannot be written.
    bool save() const;

private:
    static std::string path();
};

}  // namespace rac2::host
