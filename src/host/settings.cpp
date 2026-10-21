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
    char line[256];
    while (std::fgets(line, sizeof line, f) != nullptr) {
        char* eq = std::strchr(line, '=');
        if (eq == nullptr) continue;
        *eq = '\0';
        const char* value = eq + 1;
        if (std::strcmp(line, "scale") == 0) scale = std::clamp(std::atoi(value), 1, 4);
        else if (std::strcmp(line, "aa") == 0) aa = std::clamp(std::atoi(value), 0, 1);
        else if (std::strcmp(line, "aspect") == 0) aspect = std::clamp(std::atoi(value), 0, 2);
        else if (std::strcmp(line, "vibration") == 0) vibration = std::clamp(std::atoi(value), 0, 1);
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
    std::fprintf(f, "scale=%d\naa=%d\naspect=%d\nvibration=%d\n", scale, aa, aspect, vibration);
    std::fclose(f);
    return true;
}

}  // namespace rac2::host
