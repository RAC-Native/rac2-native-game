// See progress.h. The file, the planets reached and the time are the engine's (rac/progress/progress.h); here, this game's planets.
#include "host/progress.h"

#include <rac/progress/progress.h>
#include <runtime/recomp/rc_runtime.h>

#include <rac/crash/crash.h>

#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>

namespace rac2::host {
namespace {

// Each level's planet (the disc's level numbers): {id, name, counted in the percentage}. The story's planets count
// (Aranos once, for its two levels); the orbits, the arena-free extras and the museum do not.
constexpr ::rac::progress::Planet kLevels[27] = {
    {"aranos", "Aranos", true},       {"oozla", "Oozla", true},         {"maktar", "Maktar Nebula", true},
    {"endako", "Endako", true},       {"barlow", "Barlow", true},       {"feltzin", "Feltzin System", true},
    {"notak", "Notak", true},         {"siberius", "Siberius", true},   {"tabora", "Tabora", true},
    {"dobbo", "Dobbo", true},         {"hrugis", "Hrugis Cloud", true}, {"joba", "Joba", true},
    {"todano", "Todano", true},       {"boldan", "Boldan", true},       {"aranos", "Aranos", true},
    {"gorn", "Gorn", true},           {"snivelak", "Snivelak", true},   {"smolg", "Smolg", true},
    {"damosel", "Damosel", true},     {"grelbin", "Grelbin", true},     {"yeedil", "Yeedil", true},
    {"museum", "Insomniac Museum", false}, {"dobbo", "Dobbo", true},    {"damosel", "Damosel", true},
    {"ship_shack", "Ship Shack", false},   {"wupash", "Wupash Nebula", false}, {"jamming_array", "Jamming Array", false},
};

std::unique_ptr<::rac::progress::Progress> g_progress;  // (the time since the last write is written when it goes, at the game's end)
int g_level = -1;                                       // the level played: it stays under an overlay that is no level
bool g_from_front = false;                              // the front end's overlay a vsync ago: Aranos after it is a new game

}  // namespace

void progress_enable(const std::string& path) {
    if (path.empty()) return;
    ::rac::progress::Config config;
    config.path = path;
    config.levels = kLevels;
    config.first_level = -1;  // (told below: a run started in Aranos without the front end keeps what the file has)
    g_progress = std::make_unique<::rac::progress::Progress>(config);
    g_level = -1;
    g_from_front = false;
}

void progress_vsync() {
    const char* name = rc::overlay_name();
    static const char* said = nullptr;
    if (name != said) {  // (the crash report's level)
        said = name;
        rac::crash::set(rac::crash::Field::kState, name != nullptr ? name : "");
        rac::crash::set_level(name != nullptr && std::strncmp(name, "level", 5) == 0 ? std::atoi(name + 5) : -1);
    }
    if (g_progress == nullptr) return;
    if (name == nullptr) name = "";
    const bool front = std::strcmp(name, "front") == 0 || std::strcmp(name, "front2") == 0;
    if (!front && std::strlen(name) == 7 && std::strncmp(name, "level", 5) == 0) {
        if (const int level = std::atoi(name + 5); level >= 0 && level < static_cast<int>(std::size(kLevels))) {
            if (g_from_front && level == 0) g_progress->restart();  // a new game
            g_level = level;
        }
    }
    g_from_front = front;
    g_progress->frame(g_level, front, 1.0 / 60.0);  // (the game's time, not the host's)
}

}  // namespace rac2::host
