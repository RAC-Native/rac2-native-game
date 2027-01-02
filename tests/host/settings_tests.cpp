// Checks of the settings' file (src/host/settings.{h,cpp}) in a folder of its own: the system's language at the first start of a
// new install, and only there. Linux: SDL's preferences folder follows XDG_DATA_HOME.
#include "host/settings.h"
#include "native/look_files.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

using rac2::host::Settings;

namespace {
int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)
}  // namespace

int main() {
    namespace fs = std::filesystem;
    char dir[] = "/tmp/rac2-settings-XXXXXX";
    if (mkdtemp(dir) == nullptr) return 1;
    setenv("XDG_DATA_HOME", dir, 1);
    const std::string ini = Settings::path();
    CHECK(ini.rfind(dir, 0) == 0);
    if (g_fail != 0) return 1;  // (never the player's file)
    const std::string controls = (fs::path(ini).parent_path() / "controls.txt").string();

    // a new install: the system's language, English when the disc has not its texts (or it is not known)
    for (const auto& [system, code] : {std::pair{"it", 5}, {"fr", 2}, {"de", 3}, {"es", 4}, {"en", 0}, {"pt", 0}, {"ja", 0}, {"", 0}}) {
        Settings s;
        CHECK(!s.load());
        CHECK(s.first_start(controls, system));
        CHECK(s.text_language_value() == code);
        CHECK(s.voice_language == 0);  // (the same as the texts)
    }
    // kept: the next start is not new, whatever the system's language is then, and nothing else changed
    {
        Settings s;
        CHECK(s.first_start(controls, "it") && s.save());
        std::ofstream(controls) << "\n";  // (the first start writes it)
        Settings r;
        CHECK(r.load() && r.text_language_value() == 5);
        CHECK(!r.first_start(controls, "fr") && r.text_language_value() == 5);
        const Settings d;
        CHECK(r.aa == d.aa && r.aspect == d.aspect && r.fov == d.fov && r.window_size == d.window_size && r.graphics == d.graphics &&
              r.ao == d.ao && r.ao_intensity == d.ao_intensity && r.render_scale == d.render_scale && r.fps_cap == d.fps_cap &&
              r.skip_cutscenes == d.skip_cutscenes && r.vibration == d.vibration && r.hud == d.hud);
    }
    {
        Settings s;
        CHECK(!s.surface_detail && !s.placed_lights && !s.materials_available(0));
        s.graphics = 1;
        CHECK(s.materials_available(0) && !s.materials_available(1));
        s.world_renderer = 0;
        CHECK(!s.materials_available(0));
        s.world_renderer = 1;
        for (int i = 0; i < Settings::kPresetCount; ++i) {
            s.set_preset(i);
            CHECK(!s.surface_detail && !s.placed_lights);
        }
        s.surface_detail = 1;
        s.set_preset(0);
        Settings r;
        CHECK(s.save() && r.load() && r.surface_detail == 1 && r.placed_lights == 0);
        r.placed_lights = 1;
        r.set_preset(1);
        CHECK(r.save() && s.load() && s.placed_lights == 1 && s.surface_detail == 1);
    }
    // Surface Detail and Placed Lights are shown once a level has a line: not for comments, other names or no folder
    {
        const fs::path look = fs::path(dir) / "look";
        const auto marked = [&] { return rac2::native::look_files_in(look); };
        CHECK(!marked());
        fs::create_directories(look);
        CHECK(!marked());
        std::ofstream(look / "level01.txt") << "# nothing yet\n\n  \t\n";
        std::ofstream(look / "level01.txt.bak") << "light 0 0 0 1 1 1 1 5 0 1\n";
        std::ofstream(look / "readme.txt") << "words\n";
        CHECK(!marked());
        std::ofstream(look / "level01.txt", std::ios::app) << "light 0 0 0 1 1 1 1 5 0 1\n";
        CHECK(marked());
        fs::remove(look / "level01.txt");
        CHECK(!marked());
        std::ofstream(look / "classes.txt") << "material moby 1 tex 0 metal\n";
        CHECK(marked());
    }
    // World Renderer: Native until the player chooses, then kept; what is not one of its names is Native
    {
        Settings s;
        CHECK(s.load() && s.world_renderer == 1);
        s.world_renderer = 0;
        CHECK(s.save());
        Settings r;
        CHECK(r.load() && r.world_renderer == 0);
        std::ofstream(ini, std::ios::app) << "world_renderer=other\n";
        Settings o;
        CHECK(o.load() && o.world_renderer == 1);
    }
    // a player from before who never changed an option (controls.txt, no settings.ini): English as until now
    {
        fs::remove(ini);
        Settings s;
        CHECK(!s.load() && !s.first_start(controls, "it") && s.text_language_value() == 0);
    }
    // Fireboots, LaserMines: off unless asked for, and kept
    {
        Settings s;
        CHECK(s.fireboots == 0 && s.laser_mines == 0);
        s.fireboots = 1;
        Settings r;
        CHECK(s.save() && r.load() && r.fireboots == 1 && r.laser_mines == 0);
        s.fireboots = 0, s.laser_mines = 1;
        CHECK(s.save() && r.load() && r.fireboots == 0 && r.laser_mines == 1);
    }
    fs::remove_all(dir);
    std::printf(g_fail == 0 ? "settings tests: ok\n" : "settings tests: %d failed\n", g_fail);
    return g_fail != 0;
}
