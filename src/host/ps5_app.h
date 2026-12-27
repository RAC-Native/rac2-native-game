#pragma once
// host/ps5_app.h: what the PS5's apps (ps5_title.cpp the tests, ps5_game.cpp the game) do at their start: the folder that can be
// written, their log in it, the name of the step a signal stopped. Host code, no game data.
#include <fcntl.h>
#include <ps5platform/context.h>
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
inline void put_hex(const char* what, unsigned long long a) {
    char s[17] = {};
    for (int i = 15; i >= 0; --i, a >>= 4) s[i] = "0123456789abcdef"[a & 15];
    put(what);
    put(s);
}
inline void (*g_after_stop)() = nullptr;  // (the game's: the launcher again instead of the console's error page)
inline void on_signal(int sig, siginfo_t* info, void* context) {
    static volatile sig_atomic_t dying = 0;
    if (dying++ != 0) {  // (another thread's, or this report's own: the first one's report goes on)
        sleep(10);
        _exit(1);
    }
    char n[4] = {static_cast<char>('0' + sig / 10 % 10), static_cast<char>('0' + sig % 10), '\n', 0};
    rac_ps5_log_crash();
    put("\nSTOPPED in ");
    put(g_step);
    put(" by signal ");
    put(n);
    const auto& m = static_cast<const ucontext_t*>(context)->uc_mcontext;
    put_hex("at ", reinterpret_cast<unsigned long long>(info != nullptr ? info->si_addr : nullptr));
    put_hex("; the instruction ", static_cast<unsigned long long>(m.mc_rip));
    put_hex("; on_signal ", reinterpret_cast<unsigned long long>(&on_signal));
    put("\n");
    fsync(g_log);
    // the return addresses the frame pointers give, only up the same stack
    const unsigned long long from = static_cast<unsigned long long>(m.mc_rsp);
    const auto* bp = reinterpret_cast<const unsigned long long*>(m.mc_rbp);
    for (int i = 0; i < 24; ++i) {
        const auto at = reinterpret_cast<unsigned long long>(bp);
        if (at < from || at > from + (16u << 20) || (at & 7) != 0) break;
        put_hex(i == 0 ? "called from " : " ", bp[1]);
        const auto* up = reinterpret_cast<const unsigned long long*>(bp[0]);
        if (up <= bp) break;
        bp = up;
    }
    put("\n");
    fsync(g_log);
    if (g_after_stop != nullptr) g_after_stop();
    signal(sig, SIG_DFL);
    raise(sig);
}

[[noreturn]] void leave(int status);  // (ps5_game.cpp's)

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
    static char stack[64 * 1024];
    stack_t ss{};
    ss.ss_sp = stack;
    ss.ss_size = sizeof stack;
    sigaltstack(&ss, nullptr);
    struct sigaction sa {};
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (const int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGSYS}) sigaction(s, &sa, nullptr);
}

}  // namespace rac2::ps5
