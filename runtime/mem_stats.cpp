// See mem_stats.h.
#include <runtime/mem_stats.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace rac2 {

namespace {
struct Told {
    std::size_t n = 0, bytes = 0;
    bool part = false;  // (of another line: not in the sum)
};
std::mutex g_mu;
std::map<std::string, Told> g_told;
std::vector<void (*)()> g_tells;

// /proc/self/status's lines of the resident memory, MB: all, the process's own (the heaps, the stacks), files mapped, shared with the driver
void print_process() {
#if defined(__linux__)
    if (std::FILE* f = std::fopen("/proc/self/status", "r")) {
        char line[256];
        while (std::fgets(line, sizeof line, f) != nullptr) {
            char name[32];
            unsigned long long kb = 0;
            if (std::sscanf(line, "%31[^:]: %llu kB", name, &kb) != 2) continue;
            for (const char* want : {"VmRSS", "RssAnon", "RssFile", "RssShmem"})
                if (std::strcmp(name, want) == 0) std::fprintf(stderr, " %s %.1f", name, static_cast<double>(kb) / 1024.0);
        }
        std::fclose(f);
    }
#endif
}
constexpr double kMb = 1024.0 * 1024.0;
}  // namespace

uint64_t mem_stats_every() {
    static const uint64_t every = [] {
        const char* e = std::getenv("RAC2_MEM_STATS");
        const long long v = e != nullptr ? std::atoll(e) : 0;
        return v > 0 ? static_cast<uint64_t>(v) : uint64_t{0};
    }();
    return every;
}

void mem_stats_tell(const char* what, std::size_t n, std::size_t bytes) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_told[what] = {n, bytes, false};
}

void mem_stats_part(const char* what, std::size_t n, std::size_t bytes) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_told[what] = {n, bytes, true};
}

void mem_stats_caches(void (*tell)()) {
    if (mem_stats_on()) g_tells.push_back(tell);
}

void mem_stats_vsync(uint64_t vsync) {
    static uint64_t calls = 0;
    if (!mem_stats_due(calls)) return;
    for (void (*tell)() : g_tells) tell();
    std::lock_guard<std::mutex> lock(g_mu);
    std::fprintf(stderr, "[mem] vsync %llu, MB:", static_cast<unsigned long long>(vsync));
    print_process();
#if defined(__GLIBC__)
    static const bool trim = std::getenv("RAC2_MEM_TRIM") != nullptr && std::atoi(std::getenv("RAC2_MEM_TRIM")) != 0;
    if (trim) {
        malloc_trim(0);
        std::fprintf(stderr, "; after malloc_trim:");
        print_process();
    }
#if __GLIBC_PREREQ(2, 33)
    const struct mallinfo2 mi = mallinfo2();
    std::fprintf(stderr, "; malloc: in use %.1f, free %.1f, large blocks %.1f", static_cast<double>(mi.uordblks) / kMb, static_cast<double>(mi.fordblks) / kMb,
                 static_cast<double>(mi.hblkhd) / kMb);
#endif
#endif
    std::fprintf(stderr, "\n");
    std::size_t sum = 0;
    for (const auto& [what, t] : g_told) {
        std::fprintf(stderr, "[mem]   %8.2f MB  %8zu  %s\n", static_cast<double>(t.bytes) / kMb, t.n, what.c_str());
        if (!t.part) sum += t.bytes;
    }
    std::fprintf(stderr, "[mem]   %8.2f MB            in all\n", static_cast<double>(sum) / kMb);
}

}  // namespace rac2
