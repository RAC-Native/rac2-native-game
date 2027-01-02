// (testing, Linux with glibc) Who holds the heap: a sampled profiler of malloc, preloaded, so that the game, the engine, the C++
// library and the GPU driver are all seen. RAC2_MEM_STATS (runtime/mem_stats.h) names the port's own caches; this names the rest.
//
//   g++ -std=c++20 -O2 -fPIC -shared -o heap_sites.so tools/profile/heap_sites.cpp
//   LD_PRELOAD=$PWD/heap_sites.so HEAP_SITES=/tmp/heap ./rac2-native ...
//   python3 tools/profile/heap_sites_report.py /tmp/heap.rac2-native.<pid>.txt
//
// About one allocation in HEAP_SITES_STEP bytes (65536) is noted with its call stack until it is freed; it stands for as many bytes as
// its size makes likely, so the sums are the heap's, within some percent for a site that holds MBs. Every HEAP_SITES_EVERY seconds (60)
// and at the exit, what is held then is written by call stack, to a file for each program started (a shell, timeout: theirs are small).
// An allocation or a free that is not noted costs a counter, or a look into a table.
#include <dlfcn.h>
#include <execinfo.h>
#include <malloc.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" {
void* __libc_malloc(std::size_t);
void __libc_free(void*);
void* __libc_calloc(std::size_t, std::size_t);
void* __libc_realloc(void*, std::size_t);
void* __libc_memalign(std::size_t, std::size_t);
}

namespace {

constexpr int kFrames = 28, kSkip = 2;  // (kSkip: note() and the hook)
constexpr std::size_t kFilter = 1u << 20;

struct Site {
    double bytes = 0;
    long n = 0;
};
struct Live {
    Site* site;
    double bytes;
};
struct State {
    std::mutex mu;
    std::mutex out_mu;  // (never waited for: print)
    std::map<std::vector<void*>, Site> sites;
    std::unordered_map<void*, Live> live;
    std::FILE* out = nullptr;
    double step = 65536;
    time_t every = 60, start = 0, next = 0;
};
State* g_state = nullptr;  // (never freed: other threads allocate until the end)
std::atomic<bool> g_on{false};
std::atomic<std::uint16_t> g_filter[kFilter];  // the noted pointers by hash: a free finds out without the lock that it is none of them

// (initial-exec: reading them allocates nothing)
__attribute__((tls_model("initial-exec"))) thread_local bool t_inside = false;  // the profiler's own allocations
__attribute__((tls_model("initial-exec"))) thread_local double t_left = 0;      // bytes until this thread's next sample
__attribute__((tls_model("initial-exec"))) thread_local std::uint64_t t_rng = 0;

std::atomic<std::uint16_t>& filter(const void* p) { return g_filter[(reinterpret_cast<std::uintptr_t>(p) * 0x9e3779b97f4a7c15ull) >> 44]; }
time_t now() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC_COARSE, &t);
    return t.tv_sec;
}
double next_gap() {  // (exponential: every byte as likely to be the sampled one)
    if (t_rng == 0) t_rng = reinterpret_cast<std::uintptr_t>(&t_rng) * 0x9e3779b97f4a7c15ull | 1;
    t_rng ^= t_rng << 13, t_rng ^= t_rng >> 7, t_rng ^= t_rng << 17;
    return -std::log((static_cast<double>(t_rng >> 11) + 1.0) / 9007199254740993.0) * g_state->step;
}

// What is held now, written. The lock is only held to copy it: dladdr takes the loader's, and a thread that loads a library allocates
// with that one held
void print(State& s, time_t at) {
    std::unique_lock<std::mutex> out(s.out_mu, std::try_to_lock);
    if (!out.owns_lock()) return;
    std::vector<std::pair<std::vector<void*>, Site>> sites;
    {
        std::lock_guard<std::mutex> lock(s.mu);
        for (const auto& [k, v] : s.sites)
            if (v.n != 0) sites.emplace_back(k, v);
    }
    double sum = 0;
    for (const auto& [k, v] : sites) sum += v.bytes;
    const struct mallinfo2 mi = mallinfo2();
    std::fprintf(s.out, "snapshot %ld %.0f %zu\n", static_cast<long>(at - s.start), sum, mi.uordblks + mi.hblkhd);
    for (const auto& [k, v] : sites) {
        std::fprintf(s.out, "%.0f %ld", v.bytes, v.n);
        for (void* a : k) {
            Dl_info d{};
            if (dladdr(a, &d) != 0 && d.dli_fname != nullptr)
                std::fprintf(s.out, "\t%s+%zx", d.dli_fname, static_cast<std::size_t>(static_cast<char*>(a) - static_cast<char*>(d.dli_fbase)));
            else
                std::fprintf(s.out, "\t?+%zx", reinterpret_cast<std::size_t>(a));
        }
        std::fputc('\n', s.out);
    }
    std::fflush(s.out);
}

__attribute__((noinline)) void note(void* p, std::size_t size) {
    t_inside = true;
    const int err = errno;
    State& s = *g_state;
    if (t_rng == 0) {  // (the thread's first: its gap drawn, this one counted against it)
        t_left = next_gap() - static_cast<double>(size);
        if (t_left > 0) {
            t_inside = false;
            return;
        }
    }
    t_left = next_gap();
    void* f[kFrames + kSkip];
    const int n = backtrace(f, kFrames + kSkip);
    const double bytes = static_cast<double>(size) / -std::expm1(-static_cast<double>(size) / s.step);
    const time_t at = now();
    bool out = false;
    {
        std::lock_guard<std::mutex> lock(s.mu);
        Site& site = s.sites[std::vector<void*>(f + (n > kSkip ? kSkip : 0), f + n)];
        site.bytes += bytes;
        ++site.n;
        s.live[p] = {&site, bytes};
        filter(p).fetch_add(1, std::memory_order_relaxed);
        if (at >= s.next) s.next = at + s.every, out = true;
    }
    if (out) print(s, at);
    errno = err;
    t_inside = false;
}
__attribute__((noinline)) void forget_noted(void* p) {
    t_inside = true;
    {
        State& s = *g_state;
        std::lock_guard<std::mutex> lock(s.mu);
        if (const auto it = s.live.find(p); it != s.live.end()) {
            it->second.site->bytes -= it->second.bytes;
            if (--it->second.site->n == 0) it->second.site->bytes = 0;
            s.live.erase(it);
            filter(p).fetch_sub(1, std::memory_order_relaxed);
        }
    }
    t_inside = false;
}
inline bool due(const void* p, std::size_t size) {
    if (!g_on.load(std::memory_order_acquire) || t_inside || p == nullptr || size == 0) return false;
    t_left -= static_cast<double>(size);
    return t_left <= 0;
}
inline void forget(void* p) {
    if (p != nullptr && g_on.load(std::memory_order_acquire) && !t_inside && filter(p).load(std::memory_order_relaxed) != 0) forget_noted(p);
}

__attribute__((constructor)) void start() {
    const char* path = std::getenv("HEAP_SITES");
    if (path == nullptr || *path == 0) return;
    t_inside = true;
    auto* s = new State;
    const std::string file = std::string(path) + "." + program_invocation_short_name + "." + std::to_string(getpid()) + ".txt";
    s->out = std::fopen(file.c_str(), "w");
    if (s->out != nullptr) {
        if (const char* e = std::getenv("HEAP_SITES_STEP"); e != nullptr && std::atof(e) >= 1) s->step = std::atof(e);
        if (const char* e = std::getenv("HEAP_SITES_EVERY"); e != nullptr && std::atoi(e) > 0) s->every = std::atoi(e);
        s->start = now(), s->next = s->start + s->every;
        void* f[2];
        backtrace(f, 2);  // (its first call loads libgcc)
        g_state = s;
        g_on.store(true, std::memory_order_release);
    } else {
        std::fprintf(stderr, "[heap-sites] %s cannot be written\n", file.c_str());
    }
    t_inside = false;
}
__attribute__((destructor)) void finish() {
    if (!g_on.load()) return;
    t_inside = true;
    print(*g_state, now());
    t_inside = false;
}

}  // namespace

extern "C" {
__attribute__((visibility("default"))) void* malloc(std::size_t n) {
    void* p = __libc_malloc(n);
    if (due(p, n)) note(p, n);
    return p;
}
__attribute__((visibility("default"))) void free(void* p) {
    forget(p);
    __libc_free(p);
}
__attribute__((visibility("default"))) void* calloc(std::size_t a, std::size_t b) {
    void* p = __libc_calloc(a, b);
    if (due(p, a * b)) note(p, a * b);
    return p;
}
__attribute__((visibility("default"))) void* realloc(void* old, std::size_t n) {
    forget(old);
    void* p = __libc_realloc(old, n);
    if (due(p, n)) note(p, n);
    return p;
}
__attribute__((visibility("default"))) void* memalign(std::size_t al, std::size_t n) {
    void* p = __libc_memalign(al, n);
    if (due(p, n)) note(p, n);
    return p;
}
__attribute__((visibility("default"))) void* aligned_alloc(std::size_t al, std::size_t n) {
    void* p = __libc_memalign(al, n);
    if (due(p, n)) note(p, n);
    return p;
}
__attribute__((visibility("default"))) int posix_memalign(void** out, std::size_t al, std::size_t n) {
    if (al < sizeof(void*) || (al & (al - 1)) != 0) return EINVAL;
    void* p = __libc_memalign(al, n);
    if (p == nullptr) return ENOMEM;
    if (due(p, n)) note(p, n);
    *out = p;
    return 0;
}
}
