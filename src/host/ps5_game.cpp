// host/ps5_game.cpp: rac2-native as a PS5 app (docs/ps5.md): the game's own main (host/main.cpp, renamed by CMakeLists.txt) with
// what the other systems' folders and environment give it. The disc image is rac2.iso beside the program, the renderer's assets
// in assets/mrp; the settings, the saves, the log (game.txt) and the shaders' cache in the first folder that can be written
// (host/ps5_app.h). env.txt there, NAME=value a line: the game's variables, for a test without another build. Host code.
#include "host/ps5_app.h"

#include <pthread.h>

#include <fstream>

int rac2_native_main(int argc, char** argv);
extern "C" int sceSystemServiceHideSplashScreen(void);

namespace {
using namespace rac2::ps5;

int g_status = 1;
void* run(void*) {
    std::string name = "rac2-native";
    char* argv[] = {name.data(), nullptr};
    g_status = rac2_native_main(1, argv);
    return nullptr;
}

void read_env(const std::string& file) {
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const std::size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos || eq == 0) continue;
        setenv(line.substr(0, eq).c_str(), line.c_str() + eq + 1, 1);
        std::fprintf(stderr, "env.txt: %s\n", line.c_str());
    }
}
}  // namespace

int main() {
    const std::string dir = pick_folder();
    start_log(dir, "game");
    std::fprintf(stderr, "rac2-native on the PS5; folder: %s\n", dir.empty() ? "(none can be written)" : dir.c_str());
    if (!dir.empty()) {
        setenv("RAC2_HOME", dir.c_str(), 1);
        setenv("XDG_DATA_HOME", dir.c_str(), 1);  // (SDL_GetPrefPath: settings.ini)
        const std::string cache = dir + "/shaders";
        mkdir(cache.c_str(), 0777);
        setenv("MESA_SHADER_CACHE_DIR", cache.c_str(), 1);
        if (getegid() != getgid()) (void)!setegid(getgid());  // (Mesa keeps no cache for a program whose two groups differ)
    }
    setenv("RAC2_SESSION_RAM_MB", "64", 0);  // (the EE's memory with no room for a mod's level: a title has 400 MB of this kind)
    setenv("RAC2_ISO", "/app0/rac2.iso", 0);
    setenv("RAC2_MRP_ASSETS", "/app0/assets/mrp", 0);
    if (!dir.empty()) read_env(dir + "/env.txt");
    struct stat st {};
    if (stat(std::getenv("RAC2_ISO"), &st) != 0) {
        std::fprintf(stderr, "no disc image: %s\n", std::getenv("RAC2_ISO"));
        unsetenv("RAC2_ISO");
    }
    sceSystemServiceHideSplashScreen();
    g_step = "the game";
    // (on a stack larger than a title's first thread has, 2 MB)
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16u << 20);
    pthread_t t{};
    if (pthread_create(&t, &attr, run, nullptr) == 0) pthread_join(t, nullptr);
    else run(nullptr);
    std::fprintf(stderr, "rac2-native: ended with %d\n", g_status);
    std::fflush(nullptr);
    fsync(g_log);
    for (;;) sleep(1);  // (a title does not end by itself: closed from the home screen)
}
