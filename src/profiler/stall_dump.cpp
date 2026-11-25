// The stall dump (stall_dump.h). Testing only; Linux.
#include "profiler/stall_dump.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <dirent.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <link.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace rac2::stall {

namespace {

int g_seconds = -1;  // (read once) RAC2_STALL_DUMP, 0 off
std::atomic<bool> g_on{false};

std::uint64_t now_ns() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// a thread's waits (nested up to kDepth), written by that thread, read racily by the watcher
constexpr int kDepth = 4;
struct Entry {
    std::atomic<const char*> what{nullptr};
    std::atomic<std::uint64_t> obj{0}, arg{0}, since{0};
    std::atomic<FenceQuery> q{nullptr};
    std::atomic<const void*> ctx{nullptr};
};
struct Record {
    std::atomic<int> tid{0};
    std::atomic<int> depth{0};
    Entry e[kDepth];
};
constexpr int kRecords = 128;
Record g_rec[kRecords];
std::atomic<int> g_nrec{0};

int my_tid() {
#if defined(__linux__)
    return static_cast<int>(::syscall(SYS_gettid));
#else
    return 0;
#endif
}

Record* my_record() {
    thread_local Record* r = nullptr;
    if (r == nullptr) {
        const int i = g_nrec.fetch_add(1, std::memory_order_relaxed);
        if (i >= kRecords) return nullptr;
        r = &g_rec[i];
        r->tid.store(my_tid(), std::memory_order_relaxed);
    }
    return r;
}

struct Submit {
    std::atomic<const char*> who{nullptr};
    std::atomic<std::uint64_t> queue{0}, fence{0}, arg{0}, t{0};
    std::atomic<int> tid{0};
};
constexpr int kSubmits = 16;
Submit g_sub[kSubmits];
std::atomic<std::uint64_t> g_nsub{0};

#if defined(__linux__)
// one thread's stack at a time: the watcher asks a thread (g_want), the thread's signal handler fills g_frames
std::atomic<int> g_want{0}, g_got{0};
void* g_frames[64];
int g_nframes = 0;
int g_signal = 0;

void on_signal(int) {
    const int t = my_tid();
    if (t != g_want.load(std::memory_order_acquire)) return;
    g_nframes = backtrace(g_frames, 64);
    g_got.store(t, std::memory_order_release);
}

std::uintptr_t g_exe_base = 0;
int find_exe(dl_phdr_info* info, size_t, void* out) {
    *static_cast<std::uintptr_t*>(out) = info->dlpi_addr;  // (the first is the executable)
    return 1;
}

std::string read_file(const std::string& path) {
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "r")) {
        char buf[512];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
        std::fclose(f);
    }
    while (!s.empty() && (s.back() == '\n' || s.back() == '\0')) s.pop_back();
    return s;
}

void print_waits(int tid, std::uint64_t now) {
    for (int i = 0; i < std::min(g_nrec.load(), kRecords); ++i) {
        Record& r = g_rec[i];
        if (r.tid.load(std::memory_order_relaxed) != tid) continue;
        const int d = std::min(r.depth.load(std::memory_order_relaxed), kDepth);
        if (d == 0) std::fprintf(stderr, "    waits on: nothing marked\n");
        for (int k = 0; k < d; ++k) {
            Entry& e = r.e[k];
            const char* w = e.what.load(std::memory_order_relaxed);
            const std::uint64_t since = e.since.load(std::memory_order_relaxed);
            std::fprintf(stderr, "    waits on: %s obj 0x%llx arg %llu for %.1f s", w != nullptr ? w : "?",
                         static_cast<unsigned long long>(e.obj.load()), static_cast<unsigned long long>(e.arg.load()),
                         since != 0 && since < now ? static_cast<double>(now - since) * 1e-9 : 0.0);  // (a wait begun after the dump's start: 0)
            if (FenceQuery q = e.q.load()) {
                const int st = q(e.ctx.load(), e.obj.load());
                std::fprintf(stderr, ", fence %s", st > 0 ? "SIGNALLED" : st == 0 ? "not signalled" : "unknown");
            }
            std::fprintf(stderr, "\n");
        }
    }
}

void dump(std::uint64_t vs, int secs) {
    const std::uint64_t now = now_ns();
    std::fprintf(stderr, "\n[stall] ==== the game's vsync stayed at %llu for %d s: the dump ====\n", static_cast<unsigned long long>(vs), secs);
    char exe[1024] = {};
    const ssize_t el = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (el > 0) exe[el] = 0;
    std::fprintf(stderr, "[stall] executable %s, loaded at 0x%llx (addresses below: offsets into it, for addr2line -Cfip -e)\n", exe,
                 static_cast<unsigned long long>(g_exe_base));
    // the last submits
    const std::uint64_t ns = g_nsub.load();
    std::fprintf(stderr, "[stall] the last Vulkan submits (newest last):\n");
    for (std::uint64_t i = ns > kSubmits ? ns - kSubmits : 0; i < ns; ++i) {
        Submit& s = g_sub[i % kSubmits];
        const char* w = s.who.load();
        std::fprintf(stderr, "    #%llu %s: tid %d queue 0x%llx fence 0x%llx arg %llu, %.3f s ago\n", static_cast<unsigned long long>(i),
                     w != nullptr ? w : "?", s.tid.load(), static_cast<unsigned long long>(s.queue.load()),
                     static_cast<unsigned long long>(s.fence.load()), static_cast<unsigned long long>(s.arg.load()),
                     static_cast<double>(now - s.t.load()) * 1e-9);
    }
    // the threads
    std::vector<int> tids;
    if (DIR* d = opendir("/proc/self/task")) {
        while (dirent* e = readdir(d))
            if (e->d_name[0] >= '0' && e->d_name[0] <= '9') tids.push_back(std::atoi(e->d_name));
        closedir(d);
    }
    const int me = my_tid();
    for (int tid : tids) {
        const std::string base = "/proc/self/task/" + std::to_string(tid);
        const std::string stat = read_file(base + "/stat");
        const size_t rp = stat.rfind(')');
        const char state = rp != std::string::npos && rp + 2 < stat.size() ? stat[rp + 2] : '?';
        std::fprintf(stderr, "[stall] thread %d \"%s\" state %c wchan %s%s\n", tid, read_file(base + "/comm").c_str(), state,
                     read_file(base + "/wchan").c_str(), tid == me ? " (the watcher)" : "");
        print_waits(tid, now);
        if (tid == me) continue;
        g_got.store(0, std::memory_order_relaxed);
        g_want.store(tid, std::memory_order_release);
        syscall(SYS_tgkill, getpid(), tid, g_signal);
        bool got = false;
        for (int i = 0; i < 40 && !got; ++i) {
            if (g_got.load(std::memory_order_acquire) == tid) got = true;
            else std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        g_want.store(0, std::memory_order_release);
        if (!got) {
            std::fprintf(stderr, "    (no stack: the thread did not take the signal in 0.2 s: it blocks it)\n");
            continue;
        }
        // the frames in order (the first two: the signal's handler and its return): the libraries' by symbol, the executable's
        // through one addr2line (its inlined callers on lines of their own, " (inlined by) ...")
        std::vector<std::string> lines(static_cast<size_t>(g_nframes));
        std::vector<int> exe_frames;
        std::string offs;
        for (int i = 2; i < g_nframes; ++i) {
            const auto a = reinterpret_cast<std::uintptr_t>(g_frames[i]);
            Dl_info di{};
            const bool in_lib = dladdr(g_frames[i], &di) != 0 && di.dli_fbase != nullptr &&
                                reinterpret_cast<std::uintptr_t>(di.dli_fbase) != g_exe_base;
            char o[512];
            if (in_lib) {
                const char* f = di.dli_fname != nullptr ? std::strrchr(di.dli_fname, '/') : nullptr;
                std::snprintf(o, sizeof o, "%s+0x%llx %s", f != nullptr ? f + 1 : "?",
                              static_cast<unsigned long long>(a - reinterpret_cast<std::uintptr_t>(di.dli_fbase)),
                              di.dli_sname != nullptr ? di.dli_sname : "");
                lines[static_cast<size_t>(i)] = o;
            } else {
                std::snprintf(o, sizeof o, " 0x%llx", static_cast<unsigned long long>(a - g_exe_base - 1));
                offs += o;
                exe_frames.push_back(i);
                lines[static_cast<size_t>(i)] = "exe" + std::string(o);
            }
        }
        if (!exe_frames.empty() && el > 0) {
            const std::string cmd = "LC_ALL=C timeout 120 addr2line -Cfips -e '" + std::string(exe) + "'" + offs + " 2>/dev/null";
            if (FILE* p = popen(cmd.c_str(), "r")) {
                char buf[4096];
                int k = -1;
                while (std::fgets(buf, sizeof buf, p) != nullptr) {
                    std::string l(buf);
                    while (!l.empty() && l.back() == '\n') l.pop_back();
                    if (l.rfind(" (inlined by) ", 0) == 0) {
                        if (k >= 0) lines[static_cast<size_t>(exe_frames[static_cast<size_t>(k)])] += "\n         " + l;
                    } else if (++k < static_cast<int>(exe_frames.size())) {
                        lines[static_cast<size_t>(exe_frames[static_cast<size_t>(k)])] = l;
                    }
                }
                pclose(p);
            }
        }
        for (int i = 2; i < g_nframes; ++i) std::fprintf(stderr, "    #%-2d %s\n", i - 2, lines[static_cast<size_t>(i)].c_str());
    }
    std::fprintf(stderr, "[stall] ==== the end of the dump: the process ends (exit 86) ====\n");
    std::fflush(stderr);
    std::fflush(stdout);
    _exit(86);
}
#endif

}  // namespace

bool on() {
    if (g_seconds < 0) {
        const char* e = std::getenv("RAC2_STALL_DUMP");
        g_seconds = e != nullptr ? std::max(0, std::atoi(e)) : 0;
        g_on.store(g_seconds > 0, std::memory_order_relaxed);
    }
    return g_seconds > 0;
}

void start(std::uint64_t (*vsyncs)()) {
#if defined(__linux__)
    static bool started = false;
    if (started || !on()) return;
    started = true;
    dl_iterate_phdr(find_exe, &g_exe_base);
    void* prime[2];
    backtrace(prime, 2);  // (loads libgcc's unwinder now, not inside a signal handler)
    g_signal = SIGRTMIN + 7;
    struct sigaction sa{};
    sa.sa_handler = on_signal;
    sa.sa_flags = SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(g_signal, &sa, nullptr);
    const int secs = g_seconds;
    std::fprintf(stderr, "[stall] RAC2_STALL_DUMP: a dump if the vsync stays the same %d s\n", secs);
    std::thread([vsyncs, secs] {
        std::uint64_t last = vsyncs();
        int same = 0;
        bool moved = false;  // (only once the vsyncs run: the boot's loading is not a stall)
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            const std::uint64_t v = vsyncs();
            if (v != last) {
                last = v;
                same = 0;
                moved = true;
            } else if (moved && ++same >= secs) {
                dump(v, secs);
            }
        }
    }).detach();
#else
    (void)vsyncs;
#endif
}

Wait::Wait(const char* what, std::uint64_t obj, std::uint64_t arg, FenceQuery q, const void* ctx) : armed_(false) {
    if (!g_on.load(std::memory_order_relaxed)) return;
    Record* r = my_record();
    if (r == nullptr) return;
    const int d = r->depth.load(std::memory_order_relaxed);
    if (d < kDepth) {
        Entry& e = r->e[d];
        e.what.store(what, std::memory_order_relaxed);
        e.obj.store(obj, std::memory_order_relaxed);
        e.arg.store(arg, std::memory_order_relaxed);
        e.q.store(q, std::memory_order_relaxed);
        e.ctx.store(ctx, std::memory_order_relaxed);
        e.since.store(now_ns(), std::memory_order_relaxed);
    }
    r->depth.store(d + 1, std::memory_order_release);
    armed_ = true;
}

Wait::~Wait() {
    if (!armed_) return;
    Record* r = my_record();
    r->depth.fetch_sub(1, std::memory_order_release);
}

void test_point(std::uint64_t vsync) {
    static const std::uint64_t at = [] {
        const char* e = std::getenv("RAC2_STALL_TEST");
        return e != nullptr ? std::strtoull(e, nullptr, 10) : 0ull;
    }();
    if (at == 0 || vsync != at) return;
    std::fprintf(stderr, "[stall] RAC2_STALL_TEST: the game's thread stops at vsync %llu\n", static_cast<unsigned long long>(vsync));
    Wait sw("RAC2_STALL_TEST's stop");
    for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
}

void submit(const char* who, std::uint64_t queue, std::uint64_t fence, std::uint64_t arg) {
    if (!g_on.load(std::memory_order_relaxed)) return;
    Submit& s = g_sub[g_nsub.fetch_add(1, std::memory_order_relaxed) % kSubmits];
    s.who.store(who, std::memory_order_relaxed);
    s.queue.store(queue, std::memory_order_relaxed);
    s.fence.store(fence, std::memory_order_relaxed);
    s.arg.store(arg, std::memory_order_relaxed);
    s.tid.store(my_tid(), std::memory_order_relaxed);
    s.t.store(now_ns(), std::memory_order_relaxed);
}

}  // namespace rac2::stall
