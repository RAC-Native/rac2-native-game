// host/ps5_title.cpp: the PS5 test app (docs/ps5.md): the platform's test, the runtime's, the MMI operations' and, with the
// disc image beside the program, the game without a picture, one after the other in one program started from the home screen.
// Each one's output and result go to results.txt in the first folder that can be written: the app's own (/app0, the folder
// in /data/homebrew when the loader mounts it writable, so FTP reads it), else the title's storage (/download0). The file is
// written as it goes: a program that stops leaves the name of the test it was in. The results are on the screen too, drawn by
// the CPU (PS5_Vulkan's small renderer, RAC2_TITLE_SCREEN). Host code, no game data.
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <thread>
#include <vector>

#if defined(RAC2_TITLE_SCREEN)
#include "demo_renderer.hpp"  // (PS5_Vulkan's, from its checkout: tools/ps5/title.sh)
#endif

// (the programs' own main functions, renamed by CMakeLists.txt)
int platform_smoke_main();
int runtime_tests_main();
int mmi_tests_main();
#if defined(RAC2_TITLE_BOOT)
int rac2_boot_main(int argc, char** argv);
#endif

namespace {

const char* g_step = "start";
int g_log = STDERR_FILENO;

// (signal-safe: write only)
void put(const char* s) { (void)!write(g_log, s, std::strlen(s)); }
void on_signal(int sig) {
    char n[4] = {static_cast<char>('0' + sig / 10 % 10), static_cast<char>('0' + sig % 10), '\n', 0};
    put("\nSTOPPED in ");
    put(g_step);
    put(" by signal ");
    put(n);
    fsync(g_log);
    signal(sig, SIG_DFL);
    raise(sig);
}

bool writable(const std::string& dir) {
    mkdir(dir.c_str(), 0777);
    const std::string probe = dir + "/.write-test";
    const int fd = open(probe.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return false;
    const bool ok = write(fd, "ok", 2) == 2;
    close(fd);
    unlink(probe.c_str());
    return ok;
}

std::string pick_folder() {
    if (const char* d = std::getenv("RAC2_TITLE_DATA"); d != nullptr) return d;
    for (const char* d : {"/app0/data", "/download0"})
        if (writable(d)) return d;
    return {};
}

// The tests' states, read by the screen while another thread runs them
enum State { kWaiting, kRunning, kPass, kFail, kLeftOut };
struct Test {
    const char* name;
    std::atomic<int> state{kWaiting};
};
Test g_tests[] = {{"PLATFORM"}, {"RUNTIME"}, {"MMI"}, {"GAME"}};
std::atomic<bool> g_done{false};

template <class F>
void step(Test& t, F&& f) {
    const char* const name = g_step = t.name;
    t.state = kRunning;
    std::printf("\n==== %s\n", name);
    const auto t0 = std::chrono::steady_clock::now();
    int code = -1;
    try {
        code = f();
    } catch (const std::exception& e) {
        std::printf("exception: %s\n", e.what());
    }
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("==== %s: %s (%d) in %.1f s\n", name, code == 0 ? "PASS" : "FAIL", code, s);
    std::fflush(stdout);
    fsync(g_log);
    t.state = code == 0 ? kPass : kFail;
}

void open_log(const std::string& dir) {
    const std::string file = dir + "/results.txt";
    std::rename(file.c_str(), (dir + "/results.prev.txt").c_str());
    const int fd = open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0666);
    if (fd < 0) return;
    g_log = fd;
    // (by freopen: the console's C library does not have to write through the descriptors 1 and 2)
    if (std::freopen(file.c_str(), "a", stdout) == nullptr || std::freopen(file.c_str(), "a", stderr) == nullptr) put("no output of the tests\n");
}

int run_all(const std::string& dir) {
    std::printf("rac2-native: the PS5 test app\nfolder: %s\n", dir.empty() ? "(none can be written)" : dir.c_str());
    step(g_tests[0], platform_smoke_main);
    step(g_tests[1], runtime_tests_main);
    step(g_tests[2], mmi_tests_main);
#if defined(RAC2_TITLE_BOOT)
    const char* iso = std::getenv("RAC2_TITLE_ISO");
    std::string image = iso != nullptr ? iso : "/app0/rac2.iso";
    struct stat st {};
    if (stat(image.c_str(), &st) == 0) {  // (not access(): a title is refused it for every path)
        step(g_tests[3], [&] {
            std::string name = "rac2-boot", frames = "--frames", count = "600";
            char* argv[] = {name.data(), image.data(), frames.data(), count.data(), nullptr};
            return rac2_boot_main(4, argv);
        });
    } else {
        g_tests[3].state = kLeftOut;
        std::printf("\n==== GAME: left out, no %s\n", image.c_str());
    }
#else
    g_tests[3].state = kLeftOut;
#endif
    g_step = "the end";
    int failed = 0;
    std::printf("\nSUMMARY\n");
    for (const Test& t : g_tests) {
        const int st = t.state;
        std::printf("  %-10s %s\n", t.name, st == kPass ? "PASS" : st == kFail ? "FAIL" : "left out");
        failed += st == kFail;
    }
    std::printf("%s\n", failed == 0 ? "ALL PASS" : "SOME FAILED");
    std::fflush(stdout);
    fsync(g_log);
    g_done = true;
    return failed;
}

#if defined(RAC2_TITLE_SCREEN)
using ps5::demo::Canvas;
using ps5::demo::Color;
Canvas* g_canvas = nullptr;  // (the buffer shown: the renderer draws it first and keeps it to the program's end)
const char* g_where = "";
int g_shown[4] = {-1, -1, -1, -1};
bool g_shown_done = false;

void draw_states(Canvas& c) noexcept {
    for (unsigned i = 0; i < 4; ++i) {
        const int st = g_tests[i].state;
        if (st == g_shown[i]) continue;
        g_shown[i] = st;
        static constexpr const char* kText[] = {"WAITING", "RUNNING", "PASS", "FAIL", "NO DISC IMAGE"};
        static constexpr Color kColor[] = {Color::panel, Color::yellow, Color::cyan, Color::magenta, Color::white};
        const unsigned y = 330 + i * 120;
        c.rectangle(760, y, 1040, 70, Color::background);
        c.text(760, y, kText[st], 8, kColor[st]);
    }
    if (g_done && !g_shown_done) {
        g_shown_done = true;
        c.text(120, 850, "FINISHED", 8, Color::white);
    }
    __asm__ volatile("sfence" ::: "memory");  // (write-combining memory)
}
void draw_scene(Canvas& c) noexcept {
    c.clear(Color::background);
    c.text(120, 90, "RAC2 NATIVE PS5 TEST", 10, Color::white);
    c.text(120, 200, g_where, 4, Color::white);
    c.rectangle(120, 270, 1680, 6, Color::white);
    for (unsigned i = 0; i < 4; ++i) c.text(120, 330 + i * 120, g_tests[i].name, 8, Color::white);
    if (g_canvas == nullptr) g_canvas = &c;
}
void update() noexcept { draw_states(*g_canvas); }
#endif

}  // namespace

int main() {
    const std::string dir = pick_folder();
    if (!dir.empty()) {
        open_log(dir);
        setenv("RAC2_HOME", dir.c_str(), 1);
        // (the EE's memory with no room for a mod's level: 64 MB, not 256, of the 400 MB a title has of this kind)
        setenv("RAC2_SESSION_RAM_MB", "64", 0);
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    for (const int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGSYS}) signal(s, on_signal);
#if defined(RAC2_TITLE_SCREEN)
    g_where = dir.empty() ? "NO FOLDER FOR THE RESULTS" : dir[1] == 'a' ? "RESULTS IN THE APP FOLDER DATA RESULTS TXT" : "RESULTS IN DOWNLOAD0 RESULTS TXT";
    std::thread(run_all, dir).detach();
    ps5::demo::run(draw_scene, "rac2-native test", update);  // (does not return: a title is closed from the home screen)
#else
    return run_all(dir);
#endif
}
