// host/ps5_game.cpp: rac2-native as a PS5 app (docs/ps5.md): the game's own main (host/main.cpp, renamed by CMakeLists.txt) with
// what the other systems' folders and environment give it. Two places: an app of its own (/app0/eboot.bin: rac2.iso and assets/mrp
// beside it, its data in /app0/data), or a program of the launcher's app (rac-native-launcher's ps5/README.md: /app0/games/rac2/
// rac2.bin, started with --launcher: its assets beside it, its data in /app0/data/rac2, the disc image named by launch.txt there),
// which becomes the launcher again at its end. The data: the settings, the saves, the log (game.txt), the shaders' cache.
// env.txt there, NAME=value a line: the game's variables, for a test without another build. Host code.
#include "host/ps5_app.h"

#include <pthread.h>

#include <fstream>

int rac2_native_main(int argc, char** argv);
extern "C" int sceSystemServiceHideSplashScreen(void);
extern "C" struct SDL_Environment* SDL_GetEnvironment(void);  // (SDL3's, without its headers)
extern "C" bool SDL_SetEnvironmentVariable(struct SDL_Environment* env, const char* name, const char* value, bool overwrite);
extern "C" int sceSystemServiceLoadExec(const char* path, const char* const* argv);

namespace {
using namespace rac2::ps5;

int g_status = 1;
bool g_launcher = false;
int load_next(const char* status) {
    const char* const back[] = {"--from=rac2", status, nullptr};
    return g_launcher ? sceSystemServiceLoadExec("/app0/eboot.bin", back) : sceSystemServiceLoadExec("exit", nullptr);
}
void after_stop() {
    if (load_next("--status=139") >= 0) sleep(10);  // (accepted: the process is replaced a moment later)
}
void* run(void*) {
    std::string name = "rac2-native";
    char* argv[] = {name.data(), nullptr};
    // (SDL's own copy of the environment is empty here: the folder of the settings and the controls)
    if (const char* d = std::getenv("XDG_DATA_HOME"); d != nullptr) SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XDG_DATA_HOME", d, true);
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
        std::fprintf(stderr, "%s: %s\n", file.c_str(), line.c_str());
    }
}
}  // namespace

// The app's end, from any thread: nothing of the game is taken down (the console frees it all with the process). An app does not
// end by itself: it becomes the launcher again, or asks to be closed. (Accepted, the call returns, and the process is replaced a
// moment later.)
[[noreturn]] void rac2::ps5::leave(int status) {
    std::fprintf(stderr, "rac2-native: ended with %d\n", status);
    std::fflush(nullptr);
    rac_ps5_log_flush();
    fsync(g_log);
    g_step = "the return to the launcher";
    if (const int r = load_next(("--status=" + std::to_string(status)).c_str()); r < 0) std::fprintf(stderr, "LoadExec: 0x%08x\n", static_cast<unsigned>(r));
    rac_ps5_log_flush();
    for (;;) sleep(1);
}

int main(int argc, char** argv) {
    bool launcher = false;  // (the arguments are all of argv: no program's name first)
    for (int i = 0; i < argc; ++i) launcher = launcher || (argv[i] != nullptr && std::strcmp(argv[i], "--launcher") == 0);
    g_launcher = launcher;
    g_after_stop = after_stop;
    std::string dir = pick_folder();
    if (launcher && !dir.empty()) {
        dir += "/rac2";
        mkdir(dir.c_str(), 0777);
    }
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
    setenv("RAC2_MOVIE_FILL", "1", 0);  // (a television: the movies' own black bars go, the picture as wide as the screen)
    setenv("RAC2_ISO", "/app0/rac2.iso", 0);
    setenv("RAC2_MRP_ASSETS", launcher ? "/app0/games/rac2/assets/mrp" : "/app0/assets/mrp", 0);
    if (launcher) setenv("RAC2_RC1_SAVES", "/app0/data/rac1", 0);  // (Ratchet & Clank 1's saves: the discount at Megacorp's)
    if (launcher && !dir.empty()) read_env(dir + "/launch.txt");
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
    rac2::ps5::leave(g_status);
}
