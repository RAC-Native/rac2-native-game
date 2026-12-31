// See settings.h.
#include "host/settings.h"

#include <runtime/kernel/languages.h>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>

namespace rac2::host {

namespace {

// A setting's number: strtol's, clamped (atoi's overflow is undefined, and the nearest-value searches subtract it).
int num(const char* value) {
    const long v = std::strtol(value, nullptr, 10);
    return static_cast<int>(std::clamp(v, -1000000L, 1000000L));
}

}  // namespace

std::string Settings::path() {
    char* dir = SDL_GetPrefPath(nullptr, "rac2-native");
    if (dir == nullptr) return {};
    std::string p = std::string(dir) + "settings.ini";
    SDL_free(dir);
    return p;
}

bool Settings::load() {
    const std::string p = path();
    std::FILE* f = p.empty() ? nullptr : std::fopen(p.c_str(), "r");
    if (f == nullptr) return false;
    char line[1024];
    bool has_graphics = false, has_ao = false;
    while (std::fgets(line, sizeof line, f) != nullptr) {
        char* eq = std::strchr(line, '=');
        if (eq == nullptr) continue;
        *eq = '\0';
        char* value = eq + 1;
        value[std::strcspn(value, "\r\n")] = '\0';
        if (std::strcmp(line, "aa") == 0) aa = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "vibration") == 0) vibration = std::strcmp(value, "low") == 0 ? 1 : num(value) != 0 ? 2 : 0;
        else if (std::strcmp(line, "hd_fonts") == 0) hd_fonts = num(value) != 0;
        else if (std::strcmp(line, "hd_icons") == 0) hd_icons = num(value) != 0;
        else if (std::strcmp(line, "hd_menus") == 0) hd_menus = num(value) != 0;
        else if (std::strcmp(line, "hud") == 0) hud = hud_number(num(value));
        else if (std::strcmp(line, "screen") == 0) aspect = num(value) == 1 ? 0 : 2;  // (the old Screen: Auto / 4:3)
        else if (std::strcmp(line, "aspect") == 0) aspect = std::clamp(num(value), 0, 2);
        else if (std::strcmp(line, "fit") == 0) fit = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "fov") == 0) {  // (percent: the nearest of kFovs)
            const int pc = num(value);
            for (int i = 0; i < kFovCount; ++i)
                if (std::abs(kFovs[i] - pc) < std::abs(kFovs[fov] - pc)) fov = i;
        }
        else if (std::strcmp(line, "lod") == 0) {  // (the slider's value: the nearest of kLods)
            const int v = num(value);
            for (int i = 0; i < kLodCount; ++i)
                if (std::abs(kLods[i] - v) < std::abs(kLods[lod] - v)) lod = i;
        }
        else if (std::strcmp(line, "game_speed") == 0) {  // (percent: the nearest of kGameSpeeds)
            const int pc = num(value);
            game_speed = 0;
            for (int i = 0; i < kGameSpeedCount; ++i)
                if (std::abs(kGameSpeeds[i] - pc) < std::abs(kGameSpeeds[game_speed] - pc)) game_speed = i;
        }
        else if (std::strcmp(line, "skip_cutscenes") == 0) skip_cutscenes = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "skip_intro") == 0) skip_intro = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "fades") == 0) fades = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "vendor_buy_all") == 0) vendor_buy_all = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "quick_rings") == 0) quick_rings = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "quick_tap") == 0) quick_tap = std::clamp(num(value), 0, 2);
        else if (std::strcmp(line, "laser_mines") == 0) laser_mines = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "bugfix_museum_exit") == 0) bugfix_museum_exit = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "bugfix_sinking") == 0) bugfix_sinking = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "bugfix_outfit_message") == 0) bugfix_outfit_message = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "bugfix_camera_shots") == 0) bugfix_camera_shots = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "bugfix_aranos_wrench") == 0) bugfix_aranos_wrench = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "bugfix_silent_lines") == 0) bugfix_silent_lines = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "fireboots") == 0) fireboots = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "monitor") == 0) monitor_name = value;
        else if (std::strcmp(line, "texture_detail") == 0) texture_detail = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "world_renderer") == 0) world_renderer = std::strcmp(value, "classic") == 0 ? 0 : 1;
        else if (std::strcmp(line, "ambient_occlusion") == 0) {
            ao = std::clamp(num(value), 0, 3);
            has_ao = true;
        }
        else if (std::strcmp(line, "graphics") == 0) {
            graphics = std::clamp(num(value), 0, 1);
            has_graphics = true;
        }
        else if (std::strcmp(line, "ao_intensity") == 0) {  // (percent: the nearest of kAoIntensities)
            const int pc = num(value);
            ao_intensity = 0;
            for (int i = 0; i < 5; ++i)
                if (std::abs(kAoIntensities[i] - pc) < std::abs(kAoIntensities[ao_intensity] - pc)) ao_intensity = i;
        }
        else if (std::strcmp(line, "dynamic_shadows") == 0) sun_shadows = std::clamp(num(value), 0, 3);
        else if (std::strcmp(line, "sun_rays") == 0) sun_rays = std::clamp(num(value), 0, 3);
        else if (std::strcmp(line, "surface_detail") == 0) surface_detail = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "placed_lights") == 0) placed_lights = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "renderer") == 0) renderer = 1;  // (the MRP's: a file from when Options > Display offered the GS replica
                                                                     // starts on the MRP's -- the replica is the debug tools' now)
        else if (std::strcmp(line, "graphics_api") == 0) graphics_api = std::strcmp(value, "d3d12") == 0 ? 1 : 0;
        else if (std::strcmp(line, "render_scale") == 0) {
            const int pc = num(value);
            for (int i = 0; i < static_cast<int>(sizeof kRenderScales / sizeof kRenderScales[0]); ++i)
                if (kRenderScales[i] == pc) render_scale = i;
        } else if (std::strcmp(line, "window") == 0) {
            int w = 0, h = 0;
            window_size = -1;
            if (std::sscanf(value, "%dx%d", &w, &h) == 2)
                for (int i = 0; i < kSizeCount; ++i)
                    if (kSizes[i].w == w && kSizes[i].h == h) window_size = i;
        }
        else if (std::strcmp(line, "fullscreen") == 0) fullscreen = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "vsync") == 0) vsync = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "focus_pause") == 0) focus_pause = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "fps_cap") == 0) fps_cap = std::clamp(num(value), 0, 5);
        else if (std::strcmp(line, "audio_mix") == 0) audio_mix = num(value) == 1 ? 1 : 0;
        else if (std::strcmp(line, "audio_channels") == 0) audio_speakers = num(value) == 8 ? 2 : num(value) == 6 ? 1 : 0;
        else if (std::strcmp(line, "rc1_saves") == 0) rc1_saves = value;
        else if (std::strcmp(line, "earlier_saves") == 0) earlier_saves = std::clamp(num(value), 0, 1);
        else if (std::strcmp(line, "text_language") == 0) {
            const int l = language_from_code(value);
            for (int i = 0; i < kTextLanguageCount; ++i)
                if (kTextLanguages[i] == l) text_language = i;
        } else if (std::strcmp(line, "corrected_texts") == 0) {
            corrected_texts = std::clamp(num(value), 0, 1);
        } else if (std::strcmp(line, "voice_language") == 0) {
            const int l = language_from_code(value);
            for (int i = 0; i < kVoiceLanguageCount; ++i)
                if (kVoiceLanguages[i] == l) voice_language = i;
        }
        else if (std::strcmp(line, "video_driver") == 0) {
            for (int i = 0; i < 3; ++i)
                if (std::strcmp(value, kVideoDrivers[i]) == 0) video_driver = i;
        }
        else if (std::strcmp(line, "gpu_name") == 0) gpu_name = value;
        else if (std::strcmp(line, "gpu_uuid") == 0) gpu_uuid = value;
    }
    std::fclose(f);
    // (a file from before the Graphics switch: its ambient occlusion on means the additions were wanted, Enhanced; off, the
    // rows take the preset High, shown when Enhanced is chosen)
    if (!has_graphics) {
        graphics = has_ao && ao != 0 ? 1 : 0;
        if (graphics == 0) set_preset(2);
    }
    return true;
}

bool Settings::first_start(const std::string& controls_path, const std::string& system) {
    std::error_code ec;
    const std::string p = path();
    // (there but unreadable, or not known: not new)
    if (p.empty() || std::filesystem::exists(p, ec) || ec || std::filesystem::exists(controls_path, ec) || ec) return false;
    for (int i = 0; i < kTextLanguageCount; ++i)
        if (system == language_code(kTextLanguages[i])) text_language = i;
    return true;
}

bool Settings::save() const {
    const std::string p = path();
    const std::string tmp = p + ".tmp";  // (through a temporary file: a full disk or a crash never leaves it half written)
    std::FILE* f = p.empty() ? nullptr : std::fopen(tmp.c_str(), "w");
    if (f == nullptr) {
        std::fprintf(stderr, "rac2-native: the settings could not be written (%s)\n", p.empty() ? SDL_GetError() : p.c_str());
        return false;
    }
    std::fprintf(f, "hd_fonts=%d\n", hd_fonts);
    std::fprintf(f, "hd_icons=%d\n", hd_icons);
    std::fprintf(f, "hd_menus=%d\n", hd_menus);
    std::fprintf(f, "focus_pause=%d\n", focus_pause);
    std::fprintf(f, "aa=%d\nvibration=%s\naspect=%d\nfit=%d\nhud=%d\nfullscreen=%d\nvsync=%d\nfps_cap=%d\nrender_scale=%d\n", aa,
                 vibration <= 0 ? "0" : vibration == 1 ? "low" : "1", aspect, fit, hud_number(hud), fullscreen, vsync, fps_cap, kRenderScales[std::clamp(render_scale, 0, 6)]);
    std::fprintf(f, "fov=%d\nlod=%d\ngame_speed=%d\nskip_cutscenes=%d\nfades=%d\nvendor_buy_all=%d\nquick_rings=%d\n", kFovs[std::clamp(fov, 0, kFovCount - 1)], lod_value(),
                 game_speed_value(), skip_cutscenes, fades, vendor_buy_all, quick_rings);
    std::fprintf(f, "skip_intro=%d\n", skip_intro);
    std::fprintf(f, "quick_tap=%d\n", quick_tap);
    std::fprintf(f, "laser_mines=%d\n", laser_mines);
    std::fprintf(f, "bugfix_museum_exit=%d\nbugfix_sinking=%d\nbugfix_outfit_message=%d\nbugfix_camera_shots=%d\nbugfix_aranos_wrench=%d\nbugfix_silent_lines=%d\n",
                 bugfix_museum_exit, bugfix_sinking, bugfix_outfit_message, bugfix_camera_shots, bugfix_aranos_wrench, bugfix_silent_lines);
    std::fprintf(f, "fireboots=%d\n", fireboots);
    if (window_size >= 0 && window_size < kSizeCount) std::fprintf(f, "window=%dx%d\n", kSizes[window_size].w, kSizes[window_size].h);
    if (!monitor_name.empty()) std::fprintf(f, "monitor=%s\n", monitor_name.c_str());
    std::fprintf(f, "texture_detail=%d\nrenderer=%s\n", texture_detail, renderer != 0 ? "mrp" : "replica");
    std::fprintf(f, "world_renderer=%s\n", world_renderer != 0 ? "native" : "classic");
    std::fprintf(f, "graphics=%d\nambient_occlusion=%d\nao_intensity=%d\n", graphics, ao, ao_intensity_value());
    std::fprintf(f, "dynamic_shadows=%d\nsun_rays=%d\n", sun_shadows, sun_rays);
    std::fprintf(f, "surface_detail=%d\nplaced_lights=%d\n", surface_detail, placed_lights);
    if (!gpu_name.empty() || !gpu_uuid.empty()) std::fprintf(f, "gpu_name=%s\ngpu_uuid=%s\n", gpu_name.c_str(), gpu_uuid.c_str());
    std::fprintf(f, "audio_mix=%d\naudio_channels=%d\n", audio_mix, audio_channels());
    std::fprintf(f, "earlier_saves=%d\n", earlier_saves);
    if (!rc1_saves.empty()) std::fprintf(f, "rc1_saves=%s\n", rc1_saves.c_str());
    if (graphics_api != 0) std::fprintf(f, "graphics_api=d3d12\n");
    if (video_driver != 0) std::fprintf(f, "video_driver=%s\n", kVideoDrivers[std::clamp(video_driver, 0, 2)]);
    std::fprintf(f, "corrected_texts=%d\n", corrected_texts);
    std::fprintf(f, "text_language=%s\nvoice_language=%s\n", language_code(text_language_value()), language_code(voice_language_value()));
    const bool written = std::ferror(f) == 0;
    if (std::fclose(f) != 0 || !written) {
        std::fprintf(stderr, "rac2-native: the settings could not be written (%s)\n", tmp.c_str());
        std::remove(tmp.c_str());
        return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, p, ec);  // (replaces the old file, on Windows too)
    if (ec) {
        std::fprintf(stderr, "rac2-native: the settings could not be written (%s: %s)\n", p.c_str(), ec.message().c_str());
        std::remove(tmp.c_str());
        return false;
    }
    return true;
}

}  // namespace rac2::host
