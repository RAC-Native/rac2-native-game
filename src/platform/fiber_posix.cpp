// Fibers (platform.h): the AArch64 switch of coroutine_aarch64.S, ucontext elsewhere.
#include <platform/platform.h>

#include <sys/mman.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>

#if defined(__aarch64__)
#define RAC2_FIBER_ASM 1
extern "C" void rac2_ctx_switch(void** save_sp, void* load_sp);
extern "C" void rac2_ctx_trampoline();
#else
#include <ucontext.h>
#endif

namespace rac2::platform {

namespace {
constexpr std::size_t kGuard = 1u << 16;
#if !defined(MAP_NORESERVE)
#define MAP_NORESERVE 0
#endif
}  // namespace

struct Fiber {
    void* stack = nullptr;
    std::size_t bytes = 0;
    void (*entry)(void*) = nullptr;
    void* arg = nullptr;
#if defined(RAC2_FIBER_ASM)
    void* sp = nullptr;
#else
    ucontext_t uc{};
#endif
};

namespace {
Fiber g_host;
Fiber* g_starting = nullptr;  // (the fiber whose entry runs next: the trampoline's argument)

[[noreturn]] void fiber_main() {
    Fiber* f = g_starting;
    f->entry(f->arg);
    std::abort();  // (an entry must not return)
}
}  // namespace

Fiber* fiber_host() { return &g_host; }

Fiber* fiber_create(std::size_t bytes, void (*entry)(void*), void* arg) {
    void* p = mmap(nullptr, bytes + kGuard, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    mprotect(p, kGuard, PROT_NONE);
    auto* f = new Fiber;
    f->stack = p;
    f->bytes = bytes;
    f->entry = entry;
    f->arg = arg;
#if defined(RAC2_FIBER_ASM)
    auto top = (reinterpret_cast<std::uintptr_t>(p) + kGuard + bytes) & ~static_cast<std::uintptr_t>(15);
    auto* fr = reinterpret_cast<std::uint64_t*>(top - 176);
    std::memset(fr, 0, 176);
    fr[0] = reinterpret_cast<std::uint64_t>(&fiber_main);            // x19: the trampoline's call
    fr[11] = reinterpret_cast<std::uint64_t>(&rac2_ctx_trampoline);  // x30
    std::uint64_t fpcr = 0;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    fr[20] = fpcr;
    f->sp = fr;
#else
    getcontext(&f->uc);
    f->uc.uc_stack.ss_sp = static_cast<char*>(p) + kGuard;
    f->uc.uc_stack.ss_size = bytes;
    f->uc.uc_link = nullptr;
    makecontext(&f->uc, reinterpret_cast<void (*)()>(&fiber_main), 0);
#endif
    return f;
}

void fiber_destroy(Fiber* f) {
    if (f == nullptr || f == &g_host) return;
    munmap(f->stack, f->bytes + kGuard);
    delete f;
}

void fiber_switch(Fiber* from, Fiber* to) {
    if (from == to) return;
    g_starting = to;  // (read only by a fiber's first run)
#if defined(RAC2_FIBER_ASM)
    rac2_ctx_switch(&from->sp, to->sp);
#else
    swapcontext(&from->uc, &to->uc);
#endif
}

}  // namespace rac2::platform
