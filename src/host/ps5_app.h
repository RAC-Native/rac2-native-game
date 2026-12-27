#pragma once
// host/ps5_app.h: what the PS5's apps (ps5_title.cpp the tests, ps5_game.cpp the game) do at their start: the folder that can be
// written, their log in it, the name of the step a signal stopped. Host code, no game data.
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {  // (tools/ps5/title/ps5_log.c: what is printed, written by a thread of its own)
void rac_ps5_log_start(int fd);
void rac_ps5_log_flush(void);
void rac_ps5_log_crash(void);
}

namespace rac2::ps5 {

inline const char* g_step = "start";
inline int g_log = STDERR_FILENO;

// (signal-safe: write only)
inline void put(const char* s) { (void)!write(g_log, s, std::strlen(s)); }
inline void on_signal(int sig) {
    char n[4] = {static_cast<char>('0' + sig / 10 % 10), static_cast<char>('0' + sig % 10), '\n', 0};
    rac_ps5_log_crash();
    put("\nSTOPPED in ");
    put(g_step);
    put(" by signal ");
    put(n);
    fsync(g_log);
    signal(sig, SIG_DFL);
    raise(sig);
}

inline bool writable(const std::string& dir) {
    mkdir(dir.c_str(), 0777);
    const std::string probe = dir + "/.write-test";
    const int fd = open(probe.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return false;
    const bool ok = write(fd, "ok", 2) == 2;
    close(fd);
    unlink(probe.c_str());
    return ok;
}

inline std::string pick_folder() {
    if (const char* d = std::getenv("RAC2_TITLE_DATA"); d != nullptr) return d;
    for (const char* d : {"/app0/data", "/download0"})
        if (writable(d)) return d;
    return {};
}

inline void open_log(const std::string& dir, const std::string& name) {
    const std::string file = dir + "/" + name + ".txt";
    std::rename(file.c_str(), (dir + "/" + name + ".prev.txt").c_str());
    const int fd = open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0666);
    if (fd < 0) return;
    g_log = fd;
    // (by freopen: the console's C library does not have to write through the descriptors 1 and 2)
    if (std::freopen(file.c_str(), "a", stdout) == nullptr || std::freopen(file.c_str(), "a", stderr) == nullptr) put("no output of the tests\n");
    rac_ps5_log_start(fd);
}
inline void start_log(const std::string& dir, const std::string& name) {
    if (!dir.empty()) open_log(dir, name);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    for (const int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGSYS}) signal(s, on_signal);
}

}  // namespace rac2::ps5
