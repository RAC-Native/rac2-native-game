// See settings.h.
#include "host/settings.h"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::host {

std::string Settings::path() {
    char* dir = SDL_GetPrefPath(nullptr, "rac2-native");
    if (dir == nullptr) return {};
    std::string p = std::string(dir) + "settings.ini";
    SDL_free(dir);
    return p;
}

void Settings::load() {
    const std::string p = path();
    std::FILE* f = p.empty() ? nullptr : std::fopen(p.c_str(), "r");
    if (f == nullptr) return;
    char line[1024];
    while (std::fgets(line, sizeof line, f) != nullptr) {
        char* eq = std::strchr(line, '=');
        if (eq == nullptr) continue;
        *eq = '\0';
        char* value = eq + 1;
        value[std::strcspn(value, "\r\n")] = '\0';
        if (std::strcmp(line, "scale") == 0) scale = std::clamp(std::atoi(value), 1, kMaxScale);
        else if (std::strcmp(line, "aa") == 0) aa = std::clamp(std::atoi(value), 0, 1);
        else if (std::strcmp(line, "vibration") == 0) vibration = std::clamp(std::atoi(value), 0, 1);
        else if (std::strcmp(line, "hud") == 0) hud = std::clamp(std::atoi(value), 0, 3);
        else if (std::strcmp(line, "screen") == 0) screen = std::clamp(std::atoi(value), 0, 1);
        else if (std::strcmp(line, "fullscreen") == 0) fullscreen = std::clamp(std::atoi(value), 0, 1);
        else if (std::strcmp(line, "vsync") == 0) vsync = std::clamp(std::atoi(value), 0, 1);
        else if (std::strcmp(line, "fps_cap") == 0) fps_cap = std::clamp(std::atoi(value), 0, 5);
        else if (std::strcmp(line, "rc1_saves") == 0) rc1_saves = value;
    }
    std::fclose(f);
}

bool Settings::save() const {
    const std::string p = path();
    std::FILE* f = p.empty() ? nullptr : std::fopen(p.c_str(), "w");
    if (f == nullptr) {
        std::fprintf(stderr, "rac2-native: the settings could not be written (%s)\n", p.empty() ? SDL_GetError() : p.c_str());
        return false;
    }
    std::fprintf(f, "scale=%d\naa=%d\nvibration=%d\nscreen=%d\nhud=%d\nfullscreen=%d\nvsync=%d\nfps_cap=%d\n", scale, aa, vibration, screen, hud,
                 fullscreen, vsync, fps_cap);
    if (!rc1_saves.empty()) std::fprintf(f, "rc1_saves=%s\n", rc1_saves.c_str());
    std::fclose(f);
    return true;
}

}  // namespace rac2::host
