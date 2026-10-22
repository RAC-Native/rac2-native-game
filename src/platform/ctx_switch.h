// The hand-written context switch (coroutine_aarch64.S, coroutine_x86_64.S) of the coroutine (platform_posix.cpp) and
// the fibers (fiber_posix.cpp); ucontext where there is none. Host code.
#ifndef RAC2_PLATFORM_CTX_SWITCH_H
#define RAC2_PLATFORM_CTX_SWITCH_H

#if (defined(__aarch64__) || defined(__arm64__) || defined(__x86_64__)) && !defined(_WIN32)
#define RAC2_CTX_ASM 1

#include <cstdint>
#include <cstring>
#if defined(__x86_64__)
#include <xmmintrin.h>
#endif

extern "C" void rac2_ctx_switch(void** save_sp, void* load_sp);
extern "C" void rac2_ctx_trampoline();

namespace rac2::platform {

// A new context's first frame, below `top` (16-byte aligned), as rac2_ctx_switch leaves one: its first switch "returns"
// into the trampoline, which calls `fn` (never returning). The FPU modes are the calling thread's (the rounding of
// decision 11, carried into the new context).
inline void* ctx_new_frame(std::uintptr_t top, void (*fn)()) {
#if defined(__x86_64__)
    auto* f = reinterpret_cast<std::uint64_t*>(top - 80);  // (after the return, rsp = top - 16: the call aligned as the ABI wants)
    std::memset(f, 0, 80);
    std::uint16_t fcw = 0;
    __asm__ volatile("fnstcw %0" : "=m"(fcw));
    f[0] = _mm_getcsr() | static_cast<std::uint64_t>(fcw) << 32;
    f[5] = reinterpret_cast<std::uint64_t>(fn);                    // rbx
    f[7] = reinterpret_cast<std::uint64_t>(&rac2_ctx_trampoline);  // the return address
    return f;
#else
    auto* f = reinterpret_cast<std::uint64_t*>(top - 176);
    std::memset(f, 0, 176);
    f[0] = reinterpret_cast<std::uint64_t>(fn);                     // x19
    f[11] = reinterpret_cast<std::uint64_t>(&rac2_ctx_trampoline);  // x30
    std::uint64_t fpcr = 0;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    f[20] = fpcr;
    return f;
#endif
}

}  // namespace rac2::platform

#endif
#endif
