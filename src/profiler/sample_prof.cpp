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

#if defined(__linux__) && defined(__GLIBC__) && defined(__x86_64__)  // (the fault handler reads x86-64 registers)
#include <csignal>
#include <ctime>
#include <execinfo.h>
#include <setjmp.h>
#include <unwind.h>
#include <signal.h>
#include <ucontext.h>
#include <sys/syscall.h>
#include <unistd.h>
#define RAC2_SAMPLE_PROF_OK 1
extern "C" char __executable_start;  // (the linker's: at global scope, so not taken for a name of the unnamed namespace below)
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
// (RAC2_SAMPLE_VSYNCS=<a>-<b>,<c>,...: only during those vsyncs -- a spike's own; testing)
std::vector<std::pair<unsigned long long, unsigned long long>> g_only;
std::atomic<std::uint64_t> g_samples{0}, g_dropped{0};
volatile bool g_in_handler = false;  // (on_fault: the fault inside the unwinder's walk)
volatile std::uintptr_t g_at_rip = 0, g_at_rsp = 0;  // (on_fault) where the sample interrupted the thread
// A walk that faults (a place whose unwind table is wrong: GCC's CFI misses an epilogue's `add rsp` the scheduler moved before a
// tail call's compare, Stage::put's at +0x1fe8a4e6 in round 7's build) is dropped: on_fault jumps back into on_signal
sigjmp_buf g_walk_jb;
std::atomic<std::uint64_t> g_faulted{0};
bool g_fault_stop = false;  // (RAC2_SAMPLE_FAULT_STOP=1: stop at a walk's fault, the frames it reached printed)
// the walk's frames as it goes (on_fault prints those it reached)
void* volatile g_walk[kDepth];
volatile int g_walk_n = 0;
_Unwind_Reason_Code walk_one(_Unwind_Context* ctx, void*) {
    if (g_walk_n >= kDepth) return _URC_END_OF_STACK;
    g_walk[g_walk_n] = reinterpret_cast<void*>(_Unwind_GetIP(ctx));
    g_walk_n = g_walk_n + 1;
    return _URC_NO_REASON;
}
int walk(void** frames) {  // (backtrace's walk, its frames kept as they are found)
    g_walk_n = 0;
    _Unwind_Backtrace(walk_one, nullptr);
    const int n = g_walk_n;
    for (int i = 0; i < n; ++i) frames[i] = g_walk[i];
    return n;
}

void on_signal(int, siginfo_t*, void* ucv) {
    if (vsyncs_total() < g_from) return;
    if (!g_only.empty()) {
        const unsigned long long v = vsyncs_total();
        bool in = false;
        for (const auto& [a, b] : g_only) in = in || (v >= a && v <= b);
        if (!in) return;
    }
    void* frames[kDepth];
    g_at_rip = static_cast<std::uintptr_t>(static_cast<const ucontext_t*>(ucv)->uc_mcontext.gregs[REG_RIP]);
    g_at_rsp = static_cast<std::uintptr_t>(static_cast<const ucontext_t*>(ucv)->uc_mcontext.gregs[REG_RSP]);
    if (sigsetjmp(g_walk_jb, 1) != 0) {  // (on_fault: the walk faulted)
        g_in_handler = false;
        g_faulted.fetch_add(1, std::memory_order_relaxed);
        g_dropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_in_handler = true;
    const int n = walk(frames);
    g_in_handler = false;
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

// A fault while sampling (testing: the sampler's runs end with a segfault now and then): where, on stderr, before the default action.
// On a stack of its own (sigaltstack on the sampled thread), the executable's offsets beside the addresses (addr2line -e the binary).
void on_fault(int sig, siginfo_t* si, void* ucv) {
    const auto* uc = static_cast<const ucontext_t*>(ucv);
    const auto base = reinterpret_cast<std::uintptr_t>(&__executable_start);
    const auto rip = static_cast<std::uintptr_t>(uc->uc_mcontext.gregs[REG_RIP]);
    char b[200];
    const int n = std::snprintf(b, sizeof b, "[sample] signal %d at %p: rip %lx (+%lx), rsp %lx, in the sampler's handler %d\n", sig, si->si_addr,
                                static_cast<unsigned long>(rip), static_cast<unsigned long>(rip - base),
                                static_cast<unsigned long>(uc->uc_mcontext.gregs[REG_RSP]), g_in_handler ? 1 : 0);
    if (n > 0) (void)!write(2, b, static_cast<std::size_t>(n));
    if (g_in_handler && !g_fault_stop) siglongjmp(g_walk_jb, 1);
    if (g_in_handler) {  // (the sample's own place: the walk started there)
        const int m = std::snprintf(b, sizeof b, "[sample] the sample interrupted rip %lx (+%lx), rsp %lx\n", static_cast<unsigned long>(g_at_rip),
                                    static_cast<unsigned long>(g_at_rip - base), static_cast<unsigned long>(g_at_rsp));
        if (m > 0) (void)!write(2, b, static_cast<std::size_t>(m));
        for (int i = 0; i < g_walk_n; ++i) {
            const auto ip = reinterpret_cast<std::uintptr_t>(g_walk[i]);
            const int k = std::snprintf(b, sizeof b, "[sample]   frame %d: %lx (+%lx)\n", i, static_cast<unsigned long>(ip), static_cast<unsigned long>(ip - base));
            if (k > 0) (void)!write(2, b, static_cast<std::size_t>(k));
        }
        signal(sig, SIG_DFL);
        raise(sig);
    }
    void* frames[64];
    backtrace_symbols_fd(frames, backtrace(frames, 64), 2);
    signal(sig, SIG_DFL);
    raise(sig);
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
    std::fprintf(stderr, "[sample] %llu samples (%llu dropped, %llu of them walks that faulted) written to %s\n",
                 static_cast<unsigned long long>(g_samples.load()), static_cast<unsigned long long>(g_dropped.load()),
                 static_cast<unsigned long long>(g_faulted.load()), g_path.c_str());
}
}  // namespace

void sample_thread_named(const char* name) {
    const char* path = std::getenv("RAC2_SAMPLE_PROF");
    if (path == nullptr || *path == 0) return;
    const char* want = std::getenv("RAC2_SAMPLE_THREAD");
    if (std::strcmp(name, want != nullptr && *want != 0 ? want : "drawing") != 0 || g_started.exchange(true)) return;
    g_path = path;
    if (const char* f = std::getenv("RAC2_SAMPLE_FROM")) g_from = std::strtoull(f, nullptr, 10);
    if (const char* f = std::getenv("RAC2_SAMPLE_FAULT_STOP")) g_fault_stop = f[0] == '1';
    if (const char* f = std::getenv("RAC2_SAMPLE_VSYNCS")) {
        for (const char* q = f; *q != 0;) {
            char* e = nullptr;
            const unsigned long long a = std::strtoull(q, &e, 10);
            unsigned long long b = a;
            if (*e == '-') b = std::strtoull(e + 1, &e, 10);
            g_only.emplace_back(a, b);
            q = *e == ',' ? e + 1 : e;
            if (e == q && *q != 0) break;
        }
    }
    g_buf.assign(kWords, 0);
    void* warm[4];
    backtrace(warm, 4);  // (the unwinder's library loaded now, not in the handler)
    struct sigaction sa {};
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPROF, &sa, nullptr);
    static std::vector<char> alt(256u << 10);
    stack_t ss {};
    ss.ss_sp = alt.data();
    ss.ss_size = alt.size();
    sigaltstack(&ss, nullptr);
    struct sigaction fa {};
    fa.sa_sigaction = on_fault;
    fa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&fa.sa_mask);
    sigaction(SIGSEGV, &fa, nullptr);
    sigaction(SIGBUS, &fa, nullptr);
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
