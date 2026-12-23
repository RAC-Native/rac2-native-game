// The C library (newlib) linked into the game's boot ELF.
#include "game/ports.h"
#include <runtime/recomp/rc_kernel.h>
#include <cstdio>
#include <cstdlib>

namespace rac2::game {

using rc::rd;
using rc::wr;

// The C library's per-thread state (newlib's struct _reent), _impure_ptr's: rand's seed at +0x58.
constexpr uint32_t kImpurePtr = 0x00133e74u;
constexpr uint32_t kReentRandNext = 0x58u;

// orig: 0x001163b0
// rand(): the next random number, 0 .. 0x7fffffff. One step of a 32-bit linear congruential generator; the seed keeps
// all 32 bits, the result drops the top one. The game's own randomness (drops, particles, the enemies' choices).
void rand_(Ctx& c) {
    const uint32_t reent = rd<uint32_t>(kImpurePtr);
    const uint32_t next = rd<uint32_t>(reent + kReentRandNext) * 1103515245u + 12345u;
    wr<uint32_t>(reent + kReentRandNext, next);
    // (testing) RAC2_RAND_LOG=1: every call, with its vsync and caller (two runs' sequences compared: docs/widescreen.md)
    static const bool log = std::getenv("RAC2_RAND_LOG") != nullptr;
    if (log) std::fprintf(stderr, "[rand] vsync %llu ra %08x\n", static_cast<unsigned long long>(rc::kernel_vsyncs()), static_cast<uint32_t>(c.gpr[31].lo));
    c.set32(2, static_cast<int32_t>(next & 0x7fffffffu));
}

}  // namespace rac2::game
