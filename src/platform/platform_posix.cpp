// The host's operating system on Linux and macOS (POSIX): see platform.h. Host code.
#include "platform.h"

#include <fcntl.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <pthread.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#if defined(__aarch64__) || defined(__arm64__)
#define RAC2_CO_ASM 1
#else
#include <ucontext.h>
#endif
#if defined(__GLIBC__) || defined(__APPLE__)
#include <execinfo.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <cstdlib>
#include <cstring>

extern char** environ;

namespace rac2::platform {

// ---- The coroutine: a hand-written switch on AArch64 (coroutine_aarch64.S), ucontext elsewhere ----
namespace {
constexpr std::size_t kGuard = 1u << 16;  // the guard page(s) below the stack
#if !defined(MAP_NORESERVE)
#define MAP_NORESERVE 0
#endif
#if !defined(MAP_STACK)
#define MAP_STACK 0
#endif

void* map_stack(std::size_t bytes) {
    void* p = mmap(nullptr, bytes + kGuard, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    mprotect(p, kGuard, PROT_NONE);
    return p;
}
}  // namespace

#if defined(RAC2_CO_ASM)
}  // namespace rac2::platform
extern "C" void rac2_ctx_switch(void** save_sp, void* load_sp);
extern "C" void rac2_ctx_trampoline();
namespace rac2::platform {
namespace {
struct Coroutine {
    void* host_sp = nullptr;
    void* game_sp = nullptr;
    void* stack = nullptr;
    std::size_t bytes = 0;
    void (*entry)() = nullptr;
};
Coroutine g_co;

[[noreturn]] void co_main() {
    g_co.entry();
    void* dead = nullptr;
    rac2_ctx_switch(&dead, g_co.host_sp);  // (entry returned: back to the host for good)
    __builtin_trap();
}
}  // namespace

bool coroutine_create(std::size_t bytes) {
    if (g_co.stack != nullptr) return true;
    g_co.stack = map_stack(bytes);
    if (g_co.stack == nullptr) return false;
    g_co.bytes = bytes;
    return true;
}

void coroutine_start(void (*entry)()) {
    g_co.entry = entry;
    // A frame as rac2_ctx_switch leaves it: x19 = co_main, x30 = the trampoline, FPCR = this thread's
    // (the host thread's FPU modes, the rounding of decisions 11, carried into the coroutine).
    auto top = reinterpret_cast<std::uintptr_t>(g_co.stack) + kGuard + g_co.bytes;
    top &= ~static_cast<std::uintptr_t>(15);
    auto* f = reinterpret_cast<std::uint64_t*>(top - 176);
    std::memset(f, 0, 176);
    f[0] = reinterpret_cast<std::uint64_t>(&co_main);             // x19
    f[11] = reinterpret_cast<std::uint64_t>(&rac2_ctx_trampoline);  // x30
    std::uint64_t fpcr = 0;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    f[20] = fpcr;
    g_co.game_sp = f;
}

void coroutine_resume() { rac2_ctx_switch(&g_co.host_sp, g_co.game_sp); }

void coroutine_yield() { rac2_ctx_switch(&g_co.game_sp, g_co.host_sp); }
#else
namespace {
struct Coroutine {
    ucontext_t host{};
    ucontext_t game{};
    void* stack = nullptr;
    std::size_t bytes = 0;
};
Coroutine g_co;
}  // namespace

bool coroutine_create(std::size_t bytes) {
    if (g_co.stack != nullptr) return true;
    g_co.stack = map_stack(bytes);
    if (g_co.stack == nullptr) return false;
    g_co.bytes = bytes;
    return true;
}

void coroutine_start(void (*entry)()) {
    getcontext(&g_co.game);  // (the host thread's FPU modes, the rounding of decisions 11, carried into the coroutine)
    g_co.game.uc_stack.ss_sp = static_cast<char*>(g_co.stack) + kGuard;
    g_co.game.uc_stack.ss_size = g_co.bytes;
    g_co.game.uc_link = &g_co.host;  // (entry returning resumes the host)
    makecontext(&g_co.game, entry, 0);
}

void coroutine_resume() { swapcontext(&g_co.host, &g_co.game); }

void coroutine_yield() { swapcontext(&g_co.game, &g_co.host); }
#endif

// ---- Files ----

std::FILE* open_file(const std::filesystem::path& path, const char* mode) { return std::fopen(path.c_str(), mode); }

std::int64_t read_at(std::FILE* f, std::uint64_t offset, void* dst, std::size_t n) {
    return static_cast<std::int64_t>(pread(fileno(f), dst, n, static_cast<off_t>(offset)));
}

void will_need(std::FILE* f, std::uint64_t offset, std::uint64_t bytes) {
#if defined(__APPLE__)
    radvisory ra{};
    ra.ra_offset = static_cast<off_t>(offset);
    ra.ra_count = static_cast<int>(bytes > 0x7fffffffu ? 0x7fffffffu : bytes);
    fcntl(fileno(f), F_RDADVISE, &ra);
#else
    posix_fadvise(fileno(f), static_cast<off_t>(offset), static_cast<off_t>(bytes), POSIX_FADV_WILLNEED);
#endif
}

bool map_file(const std::filesystem::path& path, const std::byte** data, std::size_t* size) {
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    struct stat st {};
    if (::fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        return false;
    }
    void* p = ::mmap(nullptr, static_cast<std::size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (p == MAP_FAILED) return false;
    *data = static_cast<const std::byte*>(p);
    *size = static_cast<std::size_t>(st.st_size);
    return true;
}

void unmap_file(const std::byte* data, std::size_t size) {
    if (data != nullptr) ::munmap(const_cast<std::byte*>(data), size);
}

// ---- The player's folders ----

std::filesystem::path config_dir() {
#if defined(__APPLE__)
    if (const char* h = std::getenv("HOME"); h != nullptr && *h != 0) return std::filesystem::path(h) / "Library" / "Application Support" / "rac2-native";
    return {};
#endif
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x != nullptr && *x != 0) return std::filesystem::path(x) / "rac2-native";
    if (const char* h = std::getenv("HOME"); h != nullptr && *h != 0) return std::filesystem::path(h) / ".config" / "rac2-native";
    return {};
}

std::filesystem::path data_dir() {
#if defined(__APPLE__)
    return config_dir();
#endif
    if (const char* x = std::getenv("XDG_DATA_HOME"); x != nullptr && *x != 0) return std::string(x) + "/rac2-native";
    if (const char* h = std::getenv("HOME"); h != nullptr && *h != 0) return std::string(h) + "/.local/share/rac2-native";
    return {};
}

std::filesystem::path executable_path() {
#if defined(__APPLE__)
    char buf[4096];
    std::uint32_t n = sizeof buf;
    if (_NSGetExecutablePath(buf, &n) != 0) return {};
    std::error_code ec;
    std::filesystem::path p = std::filesystem::canonical(buf, ec);
#else
    std::error_code ec;
    std::filesystem::path p = std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
    return ec ? std::filesystem::path() : p;
}

std::string system_language() {
    for (const char* v : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* s = std::getenv(v);
        if (s == nullptr || *s == 0) continue;
        std::string l;
        for (const char* c = s; *c >= 'a' && *c <= 'z' && l.size() < 3; ++c) l += *c;  // ("it_IT.UTF-8" -> "it")
        return l.size() == 2 ? l : std::string();
    }
    return {};
}

// ---- Processes and the environment ----

int run_quiet(const std::vector<std::string>& args) {
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    const int err = posix_spawnp(&pid, argv[0], &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    if (err != 0) return -1;
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void launch_updater(const std::vector<std::string>& args, const std::filesystem::path& cwd) {
    if (args.empty()) return;
    if (!cwd.empty()) {
        if (::chdir(cwd.c_str()) != 0) return;
    }
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    ::execvp(argv[0], argv.data());
}

std::string python_program() { return "python3"; }

std::vector<std::string> environment_names(const char* prefix) {
    std::vector<std::string> out;
    for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
        const std::string kv = *e;
        if (kv.rfind(prefix, 0) != 0) continue;
        out.push_back(kv.substr(0, kv.find('=')));
    }
    return out;
}

void unset_environment(const char* name) { unsetenv(name); }

// ---- Threads, time ----

std::uint64_t thread_id() {
#if defined(__APPLE__)
    std::uint64_t id = 0;
    pthread_threadid_np(nullptr, &id);
    return id;
#else
    return static_cast<std::uint64_t>(syscall(SYS_gettid));
#endif
}

double thread_cpu_ms() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) * 1e-6;
}

bool local_time(std::time_t t, std::tm* out) { return localtime_r(&t, out) != nullptr; }

// ---- The process's host settings ----

void process_begin() {}

void process_end() {}

// ---- Debugging ----

void print_backtrace(int frames) {
#if defined(__GLIBC__) || defined(__APPLE__)
    void* f[64];
    const int n = frames < 64 ? frames : 64;
    backtrace_symbols_fd(f, backtrace(f, n), 2);
#else
    (void)frames;
#endif
}

}  // namespace rac2::platform
