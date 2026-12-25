// See progress.h.
#include "host/progress.h"

#include <runtime/recomp/rc_runtime.h>

#include <rac/crash/crash.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace rac2::host {
namespace {

// Each level's planet (the disc's level numbers): {id, name, counted in the percentage}. The story's planets count
// (Aranos once, for its two levels); the orbits, the arena-free extras and the museum do not.
struct Planet {
    const char* id;
    const char* name;
    bool main;
};
constexpr Planet kLevels[27] = {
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
constexpr int kMainPlanets = 20;  // the distinct ids above with main set
constexpr std::uint64_t kVsyncsASecond = 60;  // (59.94: the time played is rounded down anyway)
constexpr std::uint64_t kWriteEvery = 60 * kVsyncsASecond;

struct State {
    bool on = false;
    std::string path;
    std::string overlay;  // the overlay seen last ("" before the first)
    int level = -1;
    std::vector<std::string> visited;
    std::uint64_t vsyncs = 0;  // in levels, since the game started (the time played)
    std::uint64_t unwritten = 0;
};
State g;

bool has(const std::string& id) {
    for (const std::string& v : g.visited)
        if (v == id) return true;
    return false;
}

// The two lists kept from the last run: "visited" and "playtime_s" (the file is the one written below).
void load() {
    std::FILE* f = std::fopen(g.path.c_str(), "rb");
    if (f == nullptr) return;
    std::string s;
    char buf[4096];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
    std::fclose(f);
    if (std::size_t v = s.find("\"visited\""); v != std::string::npos) {
        const std::size_t open = s.find('[', v), close = s.find(']', v);
        for (std::size_t i = open; open != std::string::npos && close != std::string::npos && i < close;) {
            const std::size_t a = s.find('"', i + 1);
            if (a == std::string::npos || a > close) break;
            const std::size_t b = s.find('"', a + 1);
            if (b == std::string::npos || b > close) break;
            const std::string id = s.substr(a + 1, b - a - 1);
            if (!id.empty() && !has(id)) g.visited.push_back(id);
            i = b;
        }
    }
    if (std::size_t t = s.find("\"playtime_s\""); t != std::string::npos) {
        if (std::size_t c = s.find(':', t); c != std::string::npos) g.vsyncs = std::strtoull(s.c_str() + c + 1, nullptr, 10) * kVsyncsASecond;
    }
}

int percent() {
    std::vector<std::string> main;
    for (const Planet& p : kLevels)
        if (p.main && has(p.id)) {
            bool dup = false;
            for (const std::string& m : main) dup = dup || m == p.id;
            if (!dup) main.emplace_back(p.id);
        }
    return static_cast<int>(main.size() * 100 / kMainPlanets);
}

// Written to a temporary file and renamed over the old one: the launcher never reads half a file.
void write() {
    g.unwritten = 0;
    std::string s = "{";
    if (g.level >= 0) {
        s += "\"planet\": \"" + std::string(kLevels[g.level].id) + "\", \"planet_name\": \"" + kLevels[g.level].name +
             "\", \"level\": " + std::to_string(g.level) + ", ";
    }
    s += "\"visited\": [";
    for (std::size_t i = 0; i < g.visited.size(); ++i) s += (i ? ", \"" : "\"") + g.visited[i] + "\"";
    s += "], \"percent\": " + std::to_string(percent()) + ", \"playtime_s\": " + std::to_string(g.vsyncs / kVsyncsASecond);
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    std::strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", &utc);
    s += ", \"updated\": \"" + std::string(when) + "\"}\n";

    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(g.path).parent_path(), ec);
    const std::string tmp = g.path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "wb");
    if (f == nullptr) return;
    const bool ok = std::fwrite(s.data(), 1, s.size(), f) == s.size();
    if (std::fclose(f) != 0 || !ok) return;
    std::filesystem::rename(tmp, g.path, ec);
}

}  // namespace

void progress_enable(const std::string& path) {
    if (path.empty()) return;
    g = State{};
    g.on = true;
    g.path = path;
    load();
    // the time played since the last write, when the game closes (its thread is joined before)
    std::atexit([] {
        if (g.on && g.level >= 0 && g.unwritten > 0) write();
    });
}

void progress_vsync() {
    const char* name = rc::overlay_name();
    static const char* said = nullptr;
    if (name != said) {  // (the crash report's level)
        said = name;
        rac::crash::set(rac::crash::Field::kState, name != nullptr ? name : "");
        rac::crash::set_level(name != nullptr && std::strncmp(name, "level", 5) == 0 ? std::atoi(name + 5) : -1);
    }
    if (!g.on) return;
    const std::string now = name != nullptr ? name : "";
    if (now != g.overlay) {
        const bool from_front = g.overlay == "front" || g.overlay == "front2";
        g.overlay = now;
        int level = -1;
        if (now.size() == 7 && now.compare(0, 5, "level") == 0) level = std::atoi(now.c_str() + 5);
        if (level >= 0 && level < 27) {
            if (from_front && level == 0) {  // a new game
                g.visited.clear();
                g.vsyncs = 0;
            }
            g.level = level;
            if (!has(kLevels[level].id)) g.visited.emplace_back(kLevels[level].id);
            write();
        }
    }
    if (g.level >= 0 && g.overlay != "front" && g.overlay != "front2") {
        ++g.vsyncs;
        if (++g.unwritten >= kWriteEvery) write();
    }
}

}  // namespace rac2::host
