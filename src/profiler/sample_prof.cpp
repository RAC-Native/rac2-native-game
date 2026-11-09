// A sampling profiler for one thread (perf is not available on the development machine: perf_event_paranoid; rac1-native's
// sample_prof): RAC2_SAMPLE_PROF=<file> samples the call stack of the thread named RAC2_SAMPLE_THREAD (a prof::thread_name;
// "drawing" by default) every 0.5 ms of wall time (a POSIX timer aimed at the thread, SIGPROF, the stack unwound by glibc's
// backtrace), from vsync RAC2_SAMPLE_FROM on (0 by default), and writes the samples and /proc/self/maps to <file> at exit.
// tools/profile/sample_report.py symbolises and adds them up. Linux only.
#include "profiler/sample_prof.h"

#include "profiler/host_profiler.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#if defined(__linux__) && defined(__GLIBC__)
#include <csignal>
#include <ctime>
#include <execinfo.h>
#include <sys/syscall.h>
#include <unistd.h>
#define RAC2_SAMPLE_PROF_OK 1
#endif

namespace rac2::prof {

#ifdef RAC2_SAMPLE_PROF_OK
namespace {
constexpr int kDepth = 48;
constexpr std::size_t kWords = 400000 * 8;
std::vector<std::uintptr_t> g_buf;  // each sample: its depth, then its frames
std::atomic<std::size_t> g_used{0};
std::atomic<bool> g_started{false};
std::string g_path;
timer_t g_timer{};
std::uint64_t g_from = 0;
std::atomic<std::uint64_t> g_samples{0}, g_dropped{0};

void on_signal(int, siginfo_t*, void*) {
    if (vsyncs_total() < g_from) return;
    void* frames[kDepth];
    const int n = backtrace(frames, kDepth);
    const std::size_t at = g_used.load(std::memory_order_relaxed);
    if (at + 1 + static_cast<std::size_t>(n) > g_buf.size()) {
        g_dropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_buf[at] = static_cast<std::uintptr_t>(n);
    for (int i = 0; i < n; ++i) g_buf[at + 1 + static_cast<std::size_t>(i)] = reinterpret_cast<std::uintptr_t>(frames[i]);
    g_used.store(at + 1 + static_cast<std::size_t>(n), std::memory_order_relaxed);
    g_samples.fetch_add(1, std::memory_order_relaxed);
}

void write_out() {
    timer_delete(g_timer);
    std::ofstream out(g_path, std::ios::binary);
    std::ifstream maps("/proc/self/maps");
    std::string line;
    out << "MAPS\n";
    while (std::getline(maps, line)) out << line << "\n";
    out << "SAMPLES " << g_samples.load() << " dropped " << g_dropped.load() << "\n";
    const std::size_t used = g_used.load();
    for (std::size_t i = 0; i < used;) {
        const std::size_t n = g_buf[i];
        for (std::size_t k = 0; k < n; ++k) {
            char b[24];
            std::snprintf(b, sizeof b, "%lx ", static_cast<unsigned long>(g_buf[i + 1 + k]));
            out << b;
        }
        out << "\n";
        i += 1 + n;
    }
    std::fprintf(stderr, "[sample] %llu samples (%llu dropped) written to %s\n", static_cast<unsigned long long>(g_samples.load()),
                 static_cast<unsigned long long>(g_dropped.load()), g_path.c_str());
}
}  // namespace

void sample_thread_named(const char* name) {
    const char* path = std::getenv("RAC2_SAMPLE_PROF");
    if (path == nullptr || *path == 0) return;
    const char* want = std::getenv("RAC2_SAMPLE_THREAD");
    if (std::strcmp(name, want != nullptr && *want != 0 ? want : "drawing") != 0 || g_started.exchange(true)) return;
    g_path = path;
    if (const char* f = std::getenv("RAC2_SAMPLE_FROM")) g_from = std::strtoull(f, nullptr, 10);
    g_buf.assign(kWords, 0);
    void* warm[4];
    backtrace(warm, 4);  // (the unwinder's library loaded now, not in the handler)
    struct sigaction sa {};
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPROF, &sa, nullptr);
    struct sigevent ev {};
    ev.sigev_notify = SIGEV_THREAD_ID;
    ev.sigev_signo = SIGPROF;
    ev._sigev_un._tid = static_cast<pid_t>(syscall(SYS_gettid));
    // (RAC2_SAMPLE_CLOCK=cpu: every 0.5 ms of the thread's own CPU time instead of wall time, so that other processes' load does not
    // weigh in: docs/native-update.md's measures)
    const char* clk = std::getenv("RAC2_SAMPLE_CLOCK");
    const bool cpu = clk != nullptr && std::strcmp(clk, "cpu") == 0;
    if (timer_create(cpu ? CLOCK_THREAD_CPUTIME_ID : CLOCK_MONOTONIC, &ev, &g_timer) != 0) {
        std::fprintf(stderr, "[sample] timer_create failed\n");
        return;
    }
    struct itimerspec its {};
    its.it_interval.tv_nsec = 500000;
    its.it_value.tv_nsec = 500000;
    timer_settime(g_timer, 0, &its, nullptr);
    std::atexit(write_out);
    std::fprintf(stderr, "[sample] sampling the thread \"%s\" every 0.5 ms (%s) from vsync %llu into %s\n", name, cpu ? "of its CPU time" : "of wall time",
                 static_cast<unsigned long long>(g_from), path);
}
#else
void sample_thread_named(const char*) {}
#endif

}  // namespace rac2::prof
