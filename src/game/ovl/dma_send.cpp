// The engine's DMA kicks: libdma's chain send (the frame's VIF1 chain goes through it), a GIF packet sent from the
// resident code (libgraph), the VIF0 chain the frame's drawing sends. Both start DMA: they are proved by the port checker (docs/oracle.md, "Ports that start DMA"), not the oracle.
#include "game/ports.h"

#include <runtime/recomp/rc_oracle.h>

#include <cstdlib>
#include <string>

namespace rac2::game {

namespace {
constexpr uint32_t kVif0Chcr = 0x10008000u, kVif0Qwc = 0x10008020u, kVif0Tadr = 0x10008030u;
constexpr uint32_t kGifChcr = 0x1000a000u, kGifMadr = 0x1000a010u, kGifQwc = 0x1000a020u;
constexpr uint32_t kStr = 0x100u;  // CHCR.STR: the transfer runs

bool busy(uint32_t chcr) { return (rc::rd<uint32_t>(chcr) & kStr) != 0; }

// (gif_send) the previous GIF transfer's end, waited for; false when it does not come
bool gif_wait(Ctx& c) {
    if (!busy(kGifChcr)) return true;
    for (uint32_t n = 0;; ++n) {
        if (n > 0x01000000u) {
            c.set32(4, 0x0013b390);  // (its message: the GIF does not end)
            rc::call(c, 0x0011c820);  // printf
            return false;
        }
        if (!busy(kGifChcr)) return true;
    }
}

// (vif0_send) the VIF0 transfer's end, waited for with a short delay between the looks
void vif0_wait(Ctx& c) {
    while (busy(kVif0Chcr)) {
        c.set32(4, 0x10);
        rc::call(c, 0x002e31d0);
    }
}
}  // namespace

// orig: 0x00127220
// dma_send(channel a0, chain a1) (libdma's sceDmaSend, guess): the channel (a0: its CHCR's address) in source chain mode
// from the chain at a1 (a scratchpad address, 0x7xxxxxxx, as the DMAC's: bit 31), once its previous transfer ended
// (0x126e60 waits). CHCR's other bits (TTE, TIE) as they were; TADR left alone when it reads -1. Returns the CHCR
// written. (The frame's VIF1 chain, 0x354000 / 0x4d4000 in turn.)
void dma_send(Ctx& c) {
    const uint32_t ch = c.r32(4), chain = c.r32(5);
    const uint32_t tadr = chain >> 28 == 7 ? (chain & 0x0fffffffu) | 0x80000000u : chain;
    rc::call(c, 0x00126e60);  // (a0: the channel)
    if (rc::rd<uint32_t>(ch + 0x30) != 0xffffffffu) rc::wr<uint32_t>(ch + 0x30, tadr);
    rc::wr<uint32_t>(ch + 0x20, 0);  // QWC
    const uint32_t chcr = (rc::rd<uint32_t>(ch) & ~0xcu) | 0x105u;  // source chain, STR
    rc::wr<uint32_t>(ch, chcr);
    c.set32(2, static_cast<int32_t>(chcr));
}

// orig: 0x00126108
// gif_send(packet a0): the packet to the GIF by DMA in normal mode, after the previous GIF transfer. The packet's first
// quadword is a GIF tag: NLOOP + 1 quadwords go. A packet in the scratchpad (0x7xxxxxxx) goes from there. 0, or -1 (its
// message printed) when the previous transfer does not end.
void gif_send(Ctx& c) {
    const uint32_t pkt = c.r32(4);
    if (!gif_wait(c)) {
        c.set32(2, -1);
        return;
    }
    rc::wr<uint32_t>(kGifQwc, (rc::rd<uint32_t>(pkt) & 0x7fffu) + 1);
    rc::wr<uint32_t>(kGifMadr, (pkt & 0x70000000u) == 0x70000000u ? (pkt & 0x0fffffffu) | 0x80000000u : pkt & 0x0fffffffu);
    rc::wr<uint32_t>(kGifChcr, 0x101u);  // normal mode, from memory, STR
    c.set32(2, 0);
}

// orig: L1:0x003712d8
// vif0_send(chain a0): VIF0's DMA in source chain mode from the chain at a0, its tags' upper halves sent as VIF codes
// (TTE), waited for before and after (the frame's drawing sends 0x100ae0 with it: VU0's programs and data).
void vif0_send(Ctx& c) {
    const uint32_t chain = c.r32(4);
    vif0_wait(c);
    rc::wr<uint32_t>(kVif0Qwc, 0);
    rc::wr<uint32_t>(kVif0Tadr, chain & 0x0fffffffu);
    rc::wr<uint32_t>(kVif0Chcr, 0x145u);  // source chain, TTE, STR
    vif0_wait(c);
}

// --- (testing, RAC2_PORT_CHECK_SELFTEST=1) ports broken on purpose, for the port checker to catch -------------

namespace {
// The packet's second quadword changed while the GIF reads it, then put back: the memory each leaves is the same,
// only what the DMA carried differs.
void gif_send_broken(Ctx& c) {
    const uint32_t q1 = c.r32(4) + 16;
    const uint32_t was = rc::rd<uint32_t>(q1);
    rc::wr<uint32_t>(q1, was ^ 1u);
    gif_send(c);
    rc::wr<uint32_t>(q1, was);
}
// A VIF code in the chain's first tag (its upper half: TTE sends it) changed while the DMA walks the chain, then put
// back: as gif_send_broken, only the transfer differs.
void dma_send_broken(Ctx& c) {
    const uint32_t tag = (c.r32(5) >> 28 == 7 ? (c.r32(5) & 0x3fffu) | 0x70000000u : c.r32(5) & 0x01ffffffu) + 12;
    const uint32_t was = rc::rd<uint32_t>(tag);
    rc::wr<uint32_t>(tag, was ^ 0x10000u);
    dma_send(c);
    rc::wr<uint32_t>(tag, was);
}
// The chain sent without TTE: VU0 is handed the chain's data without the tags' VIF codes.
void vif0_send_broken(Ctx& c) {
    const uint32_t chain = c.r32(4);
    vif0_wait(c);
    rc::wr<uint32_t>(kVif0Qwc, 0);
    rc::wr<uint32_t>(kVif0Tadr, chain & 0x0fffffffu);
    rc::wr<uint32_t>(kVif0Chcr, 0x105u);
    vif0_wait(c);
}
// (no DMA: the oracle and the port checker must catch the same calls) rand's result off by one when its low byte is 0
void rand_broken(Ctx& c) {
    rand_(c);
    if ((c.r32(2) & 0xffu) == 0) c.set32(2, c.s32(2) ^ 1);
}

// (one the checker or the oracle checks: the others would run broken)
bool checked(const char* name) {
    for (const char* var : {"RAC2_PORT_CHECK", "RAC2_ORACLE"}) {
        const char* v = std::getenv(var);
        if (v != nullptr && (std::string(",") + v + ",").find(std::string(",") + name + ",") != std::string::npos) return true;
    }
    return false;
}
}  // namespace

void dma_send_selftest_register() {
    if (std::getenv("RAC2_PORT_CHECK_SELFTEST") == nullptr) return;
    // (registered after the real ones: in their place)
    const auto broken = [](const char* image, uint32_t addr, rc::Fn fn, const char* name, rc::Ret ret) {
        if (checked(name)) rc::register_port(image, addr, fn, name, ret);
    };
    broken("core", 0x00127220u, dma_send_broken, "dma_send_broken", rc::Ret::Int);
    broken("core", 0x00126108u, gif_send_broken, "gif_send_broken", rc::Ret::Int);
    broken("level01", 0x003712d8u, vif0_send_broken, "vif0_send_broken", rc::Ret::None);
    broken("core", 0x001163b0u, rand_broken, "rand_broken", rc::Ret::Int);
}

}  // namespace rac2::game
