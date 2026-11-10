// The hardware registers: see rc_hw.h. Layouts: the EE User's Manual (DMAC, timers), the GS User's Manual (CSR).
#include <runtime/recomp/rc_hw.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_runtime.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <unordered_map>
#include <utility>

namespace rac2::rc {

namespace {

// The registers' storage: 0x1000_0000..0x1000_ffff (EE), 0x1200_0000..0x1200_1fff (GS privileged), else a map.
uint32_t g_ee_regs[0x10000 / 4];
uint32_t g_gs_regs[0x2000 / 4];
std::unordered_map<uint32_t, uint32_t> g_other;
bool g_trace = false;

uint32_t& reg(uint32_t a) {
    if (a - 0x10000000u < 0x10000u) return g_ee_regs[(a - 0x10000000u) >> 2];
    if (a - 0x12000000u < 0x2000u) return g_gs_regs[(a - 0x12000000u) >> 2];
    return g_other[a];
}

DmaSink g_sink[3];  // VIF0, VIF1, GIF
DmaChainHook g_vif1_hook = nullptr;
uint32_t g_chain_tag = 0;  // (hw_dma_tag) the tag of the chain's data being handed to a sink
HwGsLink g_gs;
uint64_t g_finish_seen = 0;  // the FINISH writes CSR.FINISH has shown
DmaCapture* g_cap = nullptr;  // (hw_capture)

// (a capture) the data a sink would be handed, kept; VIF0's handed on too
void capture_piece(int ch, const uint8_t* data, uint32_t addr, uint32_t qwc, bool tag) {
    DmaCapture& cap = *g_cap;
    const size_t n = tag ? 8 : qwc * 16u;
    cap.pieces.push_back({g_chain_tag, addr, tag ? 0 : qwc, tag, cap.bytes.size()});
    cap.bytes.insert(cap.bytes.end(), data, data + n);
    ++cap.transfers.back().n;
    if (ch == 0 && g_sink[0]) g_sink[0](data, qwc, tag);
}

constexpr uint32_t kDStat = 0x1000e010u, kIStat = 0x1000f000u;
// The channels' register blocks, by channel number.
constexpr uint32_t kChannel[10] = {0x10008000u, 0x10009000u, 0x1000a000u, 0x1000b000u, 0x1000b400u,
                                   0x1000c000u, 0x1000c400u, 0x1000c800u, 0x1000d000u, 0x1000d400u};
const char* const kChannelName[10] = {"VIF0", "VIF1", "GIF", "fromIPU", "toIPU", "SIF0", "SIF1", "SIF2", "fromSPR", "toSPR"};

int channel_of(uint32_t chcr_addr) {
    for (int ch = 0; ch < 10; ++ch)
        if (kChannel[ch] == chcr_addr) return ch;
    return -1;
}

// A quadword of EE memory a DMA address names: RAM (any mirror), or the scratchpad (bit 31: the SPR).
uint8_t* dma_ptr(uint32_t a) {
    if (a & 0x80000000u) return ee_detail::g_spr + (a & 0x3ff0u);
    return ee_detail::g_ram + (a & 0x01fffff0u);
}

void dma_spr(int ch) {
    const uint32_t base = kChannel[ch];
    const uint32_t chcr = reg(base);
    uint32_t madr = reg(base + 0x10), qwc = reg(base + 0x20) & 0xffff, tadr = reg(base + 0x30);
    uint32_t sadr = reg(base + 0x80) & 0x3ff0u;
    auto copy_q = [&](uint32_t ram, uint32_t n) {
        // (in runs up to the next wrap of either side's address: a quadword at a time was 0.7 % of the game's thread)
        for (uint32_t q = 0; q < n;) {
            const uint32_t a = ram + q * 16, sa = (sadr + q * 16) & 0x3ff0u;
            // (the "RAM" side in the scratchpad itself: a quadword at a time, as overlapping copies go)
            const uint32_t ram_left = (a & 0x80000000u) ? 1u : (0x02000000u - (a & 0x01fffff0u)) / 16;
            const uint32_t run = std::min({n - q, ram_left, (0x4000u - sa) / 16});
            uint8_t* r = dma_ptr(a);
            uint8_t* s = ee_detail::g_spr + sa;
            if (ch == 9) std::memcpy(s, r, run * 16);
            else std::memcpy(r, s, run * 16);
            q += run;
        }
        sadr = (sadr + n * 16) & 0x3ff0u;
        return ram + n * 16;
    };
    const uint32_t mode = (chcr >> 2) & 3;
    if (mode == 0) {  // normal
        madr = copy_q(madr, qwc);
        reg(base + 0x10) = madr;
        reg(base + 0x20) = 0;
    } else if (mode == 1 && ch == 9) {  // source chain (toSPR)
        for (int guard = 0; guard < 65536; ++guard) {
            uint64_t tag;
            std::memcpy(&tag, dma_ptr(tadr), 8);
            const uint32_t tq = static_cast<uint32_t>(tag & 0xffff), id = static_cast<uint32_t>(tag >> 28) & 7;
            const uint32_t ta = static_cast<uint32_t>(tag >> 32) & 0x7ffffff0u;
            bool end = false;
            switch (id) {
            case 0: copy_q(ta, tq); end = true; break;                  // refe
            case 1: copy_q(tadr + 16, tq); tadr += 16 + tq * 16; break;  // cnt
            case 2: copy_q(tadr + 16, tq); tadr = ta; break;             // next
            case 3: case 4: copy_q(ta, tq); tadr += 16; break;           // ref / refs
            case 7: copy_q(tadr + 16, tq); end = true; break;            // end
            default: end = true; break;                                 // call / ret: not used by the game
            }
            if (end || (((tag >> 31) & 1) && (chcr & 0x80u))) break;     // IRQ + TIE stops the chain
        }
        reg(base + 0x30) = tadr;
        reg(base + 0x20) = 0;
    } else {
        std::fprintf(stderr, "[hw] %s DMA mode %u not modelled\n", kChannelName[ch], mode);
    }
    reg(base + 0x80) = sadr;
}

// A source chain (VIF0 / VIF1 / GIF; the EE User's Manual's DMAtag): from TADR until an end tag, or a tag with IRQ
// when CHCR.TIE is set. The data go to the channel's sink; MADR / TADR / QWC / CHCR's tag field / ASR0..1 are left
// as the DMAC leaves them.
void dma_chain(int ch) {
    const uint32_t base = kChannel[ch];
    uint32_t& chcr = reg(base);
    uint32_t tadr = reg(base + 0x30);
    const bool tte = (chcr & 0x40u) != 0, tie = (chcr & 0x80u) != 0;
    const DmaSink& sink = g_sink[ch];
    for (int guard = 0; guard < 1000000; ++guard) {
        if (ch == 1 && g_vif1_hook != nullptr && g_cap == nullptr && tte) {
            const uint32_t on = g_vif1_hook(tadr);
            if (on != tadr) {
                tadr = on;
                continue;
            }
        }
        uint64_t tag[2];
        std::memcpy(tag, dma_ptr(tadr), 16);
        const uint32_t qwc = static_cast<uint32_t>(tag[0] & 0xffff), id = static_cast<uint32_t>(tag[0] >> 28) & 7;
        const uint32_t addr = static_cast<uint32_t>(tag[0] >> 32) & 0x7ffffff0u;
        const uint32_t addr_spr = static_cast<uint32_t>(tag[0] >> 32) & 0x80000000u ? addr | 0x80000000u : addr;
        chcr = (chcr & 0xffffu) | (static_cast<uint32_t>(tag[0]) & 0xffff0000u);
        uint32_t madr = tadr + 16, next = 0;
        bool end = false;
        uint32_t asp = (chcr >> 4) & 3;
        switch (id) {
        case 0: madr = addr_spr; end = true; break;           // refe
        case 1: next = tadr + 16 + qwc * 16; break;           // cnt
        case 2: next = addr; break;                           // next
        case 3: case 4: madr = addr_spr; next = tadr + 16; break;  // ref / refs
        case 5:                                               // call: the return address pushed
            reg(base + 0x40 + asp * 0x10) = tadr + 16 + qwc * 16;
            asp = std::min(asp + 1, 2u);
            next = addr;
            break;
        case 6:  // ret: popped, or the end with none
            if (asp == 0) end = true;
            else {
                --asp;
                next = reg(base + 0x40 + asp * 0x10);
            }
            break;
        case 7: end = true; break;  // end
        }
        chcr = (chcr & ~0x30u) | (asp << 4);
        if (g_cap != nullptr) {
            g_chain_tag = tadr;
            if (tte) capture_piece(ch, reinterpret_cast<const uint8_t*>(&tag[1]), tadr + 8, 0, true);
            capture_piece(ch, dma_ptr(madr), madr, qwc, false);
            g_chain_tag = 0;
        } else if (sink) {
            g_chain_tag = tadr;
            if (tte) sink(reinterpret_cast<const uint8_t*>(&tag[1]), 0, true);
            sink(dma_ptr(madr), qwc, false);
            g_chain_tag = 0;
        }
        reg(base + 0x10) = madr + qwc * 16;
        reg(base + 0x20) = 0;
        if (!end) tadr = next;
        reg(base + 0x30) = tadr;
        if (end || (tie && (tag[0] >> 31) & 1)) {
            if (ch == 1 && g_vif1_hook != nullptr && g_cap == nullptr && tte) g_vif1_hook(kDmaChainEnd);
            return;
        }
    }
    std::fprintf(stderr, "[hw] %s DMA chain at %08x does not end\n", kChannelName[ch], tadr);
}

void dma_start(int ch) {
    const uint32_t base = kChannel[ch];
    if (g_trace)
        std::fprintf(stderr, "[hw] DMA %s chcr %08x madr %08x qwc %u tadr %08x\n", kChannelName[ch], reg(base), reg(base + 0x10),
                     reg(base + 0x20) & 0xffff, reg(base + 0x30));
    const uint32_t mode = (reg(base) >> 2) & 3;
    if (g_cap != nullptr)
        g_cap->transfers.push_back({ch, reg(base), reg(base + 0x10), reg(base + 0x20) & 0xffff, reg(base + 0x30), false, g_cap->pieces.size(), 0});
    if (ch == 8 || ch == 9) {
        dma_spr(ch);
    } else if (ch == 1 && (reg(base) & 1u) == 0) {  // VIF1 towards memory: the GS's local -> host transfer
        const uint32_t qwc = reg(base + 0x20) & 0xffff;
        uint32_t madr = reg(base + 0x10), got = 0;
        if (g_gs.read != nullptr) {
            for (uint32_t q = 0; q < qwc; ++q, madr += 16)
                if (g_gs.read(dma_ptr(madr), 1) == 0) break;
                else ++got;
        }
        if (got < qwc) std::fprintf(stderr, "[hw] VIF1 DMA from the GS: %u of %u quadwords\n", got, qwc);
        reg(base + 0x10) = madr;
        reg(base + 0x20) = 0;
    } else if (ch <= 2) {
        if (!g_sink[ch]) {
            static bool said[3] = {};
            if (!said[ch]) {
                said[ch] = true;
                std::fprintf(stderr, "[hw] %s DMA: its data not taken (yet)\n", kChannelName[ch]);
            }
        }
        if (mode == 1) {
            dma_chain(ch);
        } else {  // normal (or interleave: as normal)
            const uint32_t qwc = reg(base + 0x20) & 0xffff;
            if (g_cap != nullptr) capture_piece(ch, dma_ptr(reg(base + 0x10)), reg(base + 0x10), qwc, false);
            else if (g_sink[ch]) g_sink[ch](dma_ptr(reg(base + 0x10)), qwc, false);
            reg(base + 0x10) += qwc * 16;
            reg(base + 0x20) = 0;
        }
    } else {
        reg(base + 0x20) = 0;
    }
    reg(base) &= ~0x100u;  // STR: done
    reg(kDStat) |= 1u << ch;
    if (reg(kDStat) & (1u << (16 + ch))) {
        if (g_cap != nullptr) g_cap->transfers.back().irq = true;
        else kernel_dmac(ch);
    }
}

// --- timers: counting on the EE's time --------------------------------------------------------------------------------
// The game measures time with T1 (BUSCLK / 256, 576 kHz): its clock (the VBLANK handler 0x1339b0: a 64-bit count, the
// ticks summed at each frame's start, 0x1a7200, plus T1) and each frame's length (the main loop 0x26ede8: T1 read at the
// frame's end, set to 0 at the next one's start; its ticks / 9600 the frames it took, the step its world moves by).
// On the host's clock those followed the host - a vsync late by a few ms, a slow GS stage: a longer frame, the world
// moved further, then less - so the game's speed swayed while the pictures came evenly, and headless (150 .. 400
// vsyncs a second) each vsync was a third of a frame. They count on the kernel's time instead, which moves only at
// the vsyncs (rc_kernel.h): a vsync is 9609.6 ticks of T1, exactly, whatever the host does, as on the PS2. Inside a
// vsync each read moves on a tick (up to 256: a loop waiting for the count to move still sees it move; the next
// half lines' time is more). RAC2_TIMER_HOST=1: the host's clock, as before.
struct Timer {
    uint64_t base = 0;  // the count at the restart
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();  // (RAC2_TIMER_HOST)
    uint64_t k0 = 0;      // the kernel's time at the restart (half lines)
    uint64_t k_seen = 0;  // the kernel's time at the last read
    uint32_t spin = 0;    // the reads since the kernel's time last moved (or the restart)
    uint64_t last = 0;    // the count last read (unwrapped)
};
Timer g_timer[4];
const bool g_timer_host = std::getenv("RAC2_TIMER_HOST") != nullptr && std::atoi(std::getenv("RAC2_TIMER_HOST")) != 0;

int timer_of(uint32_t a) {
    if (a < 0x10000000u || a >= 0x10002000u) return -1;
    return static_cast<int>((a - 0x10000000u) >> 11);
}

// (testing, RAC2_TIMER_STATS=1) the timers' reads: every 60 vsyncs, how many a timer had and its mode
void timer_stats(int t, uint32_t mode, uint32_t count) {
    static const bool on = std::getenv("RAC2_TIMER_STATS") != nullptr;
    if (!on) return;
    static uint64_t reads[4] = {}, last_vs = 0;
    static uint32_t modes[4] = {}, counts[4] = {};
    ++reads[t];
    modes[t] = mode;
    counts[t] = count;
    if (const uint64_t vs = kernel_vsyncs(); vs / 60 != last_vs / 60) {
        std::fprintf(stderr, "[timer] vsync %llu:", static_cast<unsigned long long>(vs));
        for (int i = 0; i < 4; ++i) std::fprintf(stderr, " T%d %llu reads (mode %03x, count %u)", i, static_cast<unsigned long long>(reads[i]), modes[i], counts[i]);
        std::fprintf(stderr, "\n");
        std::fill(std::begin(reads), std::end(reads), 0);
        last_vs = vs;
    }
}

uint32_t timer_count(int t) {
    const uint32_t mode = reg(0x10000000u + t * 0x800u + 0x10);
    Timer& tm = g_timer[t];
    if ((mode & 0x80u) == 0) return static_cast<uint32_t>(tm.base);  // CUE: stopped
    static constexpr double kHz[4] = {147456000.0, 147456000.0 / 16, 147456000.0 / 256, 15734.0};
    if (g_timer_host) {
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - tm.t0).count();
        return static_cast<uint32_t>(tm.base + static_cast<uint64_t>(s * kHz[mode & 3])) & 0xffffu;
    }
    // (HBLNK, mode 3: one a line, two half lines)
    static constexpr double kPerHalfLine[4] = {147456000.0 / (59.94 * 525), 147456000.0 / 16 / (59.94 * 525), 147456000.0 / 256 / (59.94 * 525), 0.5};
    const uint64_t now = kernel_time();
    if (now != tm.k_seen) {
        tm.k_seen = now;
        tm.spin = 0;
    }
    const uint32_t spin = tm.spin < 256 ? tm.spin++ : tm.spin;
    // (never back: a step of the kernel's time smaller than the reads' ticks)
    tm.last = std::max(tm.last, tm.base + static_cast<uint64_t>(static_cast<double>(now - tm.k0) * kPerHalfLine[mode & 3]) + spin);
    return static_cast<uint32_t>(tm.last) & 0xffffu;
}

// (testing, RAC2_TIMER_LOG=<file>) each restart of a timer: the vsync, the host's ms, the timer, the count it was
// last read at (the game's frame time: T1 read at the frame's end, set to 0 at the next one's start)
uint32_t g_last_read[4] = {};
void timer_log(int t, uint32_t count) {
    static std::FILE* const f = std::getenv("RAC2_TIMER_LOG") != nullptr ? std::fopen(std::getenv("RAC2_TIMER_LOG"), "w") : nullptr;
    if (f == nullptr) return;
    static const auto t0 = std::chrono::steady_clock::now();
    std::fprintf(f, "%llu %.3f %d %u %u\n", static_cast<unsigned long long>(kernel_vsyncs()),
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), t, g_last_read[t], count);
    std::fflush(f);  // (the window's exit does not close it)
}

void timer_restart(int t, uint32_t count) {
    timer_log(t, count);
    Timer& tm = g_timer[t];
    tm.base = count & 0xffffu;
    tm.t0 = std::chrono::steady_clock::now();
    tm.k0 = tm.k_seen = kernel_time();
    tm.spin = 0;
    tm.last = tm.base;
}

// --- the registers ---------------------------------------------------------------------------------------------------
uint32_t hw_read32(uint32_t a) {
    if (const int t = timer_of(a); t >= 0 && (a & 0x7ffu) == 0) {
        const uint32_t n = timer_count(t);
        g_last_read[t] = n;
        timer_stats(t, reg(a + 0x10), n);
        return n;
    }
    if (a == 0x12001000u) {  // GS CSR: FIELD follows the vsyncs; FINISH set by the FINISH register; VSINT as the kernel left it
        if (g_gs.finish_count != nullptr) {
            const uint64_t n = g_gs.finish_count();
            if (n != g_finish_seen) {
                g_finish_seen = n;
                reg(a) |= 2u;
            }
        }
        return (reg(a) & ~0x2000u) | (static_cast<uint32_t>(kernel_vsyncs() & 1) << 13);
    }
    if (a == 0x10003c00u) {  // VIF1_STAT: idle; FQC (24..28) the FIFO's quadwords while the GS has data for the EE
        return g_gs.read_pending != nullptr && g_gs.read_pending() ? 0x10000000u : 0u;
    }
    if (a == 0x10003020u) return 0;  // GIF_STAT: idle
    if (a == kIStat) {  // a thread polling it waits for an interrupt (sceGsSyncV 0x11b140): the next event comes
        static int polls = 0, by = -1;
        const int t = kernel_current_thread();
        polls = t == by ? polls + 1 : 1;
        by = t;
        if (t != 0 && polls >= 3) {
            polls = 0;
            kernel_spin_wait();
        }
        return reg(a);
    }
    return reg(a);
}

void hw_write32(uint32_t a, uint32_t v) {
    if (a == kIStat) {  // a 1 clears
        reg(a) &= ~v;
        return;
    }
    if (a == kDStat) {  // CIS (0..9): a 1 clears; CIM (16..25): a 1 flips
        uint32_t& s = reg(a);
        s = (s & ~(v & 0xffffu)) ^ (v & 0xffff0000u);
        return;
    }
    if (const int t = timer_of(a); t >= 0) {
        if ((a & 0x7ffu) == 0) timer_restart(t, v);
        else if ((a & 0x7ffu) == 0x10) {
            const uint32_t count = timer_count(t);
            reg(a) = v & 0x3ffu;  // (the interrupt flags, written 1 to clear, not kept)
            timer_restart(t, count);
            return;
        }
    }
    if (a == 0x12001000u) {  // GS CSR: SIGNAL / FINISH / HSINT / VSINT are written 1 to clear; RESET clears it all
        reg(a) = (v & 0x200u) ? 0 : reg(a) & ~(v & 0x1fu);
        return;
    }
    reg(a) = v;
    if ((v & 0x100u) != 0) {
        const int ch = channel_of(a);
        if (ch >= 0) dma_start(ch);
    }
}

void hw_write128(uint32_t a, const u128& v) {  // the FIFOs (VIF0 / VIF1 / GIF / IPU): not taken yet
    static bool said = false;
    if (!said) {
        said = true;
        std::fprintf(stderr, "[hw] FIFO write at %08x: not taken (yet)\n", a);
    }
    (void)v;
}

u128 hw_read128(uint32_t a) {
    if (a == 0x10005000u && g_gs.read != nullptr) {  // the VIF1 FIFO: the GS's local -> host data
        uint8_t q[16] = {};
        g_gs.read(q, 1);
        u128 v;
        std::memcpy(&v, q, 16);
        return v;
    }
    return u128{hw_read32(a) | (static_cast<uint64_t>(hw_read32(a + 4)) << 32), hw_read32(a + 8) | (static_cast<uint64_t>(hw_read32(a + 12)) << 32)}; }

}  // namespace

void hw_trace_dma(bool on) { g_trace = on; }

void hw_capture(DmaCapture* cap) { g_cap = cap; }

void hw_replay(const DmaCapture& cap) {
    for (const DmaCapture::Transfer& t : cap.transfers) {
        if ((t.ch == 1 || t.ch == 2) && g_sink[t.ch]) {
            for (size_t i = t.first; i < t.first + t.n; ++i) {
                const DmaCapture::Piece& p = cap.pieces[i];
                const uint8_t* kept = cap.bytes.data() + p.off;
                const size_t n = cap.piece_bytes(p);
                // (from the memory when it still holds them: a sink may tell the data by their address, rc_gpu's hud_mark)
                const uint8_t* at = p.is_tag ? kept : dma_ptr(p.addr);
                if (!p.is_tag && ((p.addr & 0x80000000u) != 0 || (p.addr & 0x01fffff0u) + n > 0x02000000u || std::memcmp(at, kept, n) != 0))
                    at = kept;
                g_chain_tag = p.tag;
                g_sink[t.ch](at, p.qwc, p.is_tag);
                g_chain_tag = 0;
            }
        }
        if (t.irq) kernel_dmac(t.ch);
    }
}

const char* hw_channel_name(int ch) { return ch >= 0 && ch < 10 ? kChannelName[ch] : "?"; }

void hw_save(HwState& s) {
    s.ee.assign(std::begin(g_ee_regs), std::end(g_ee_regs));
    s.gs.assign(std::begin(g_gs_regs), std::end(g_gs_regs));
    s.other = g_other;
    s.timers.resize(sizeof g_timer);
    std::memcpy(s.timers.data(), g_timer, sizeof g_timer);
    s.finish_seen = g_finish_seen;
}

void hw_restore(const HwState& s) {
    std::copy(s.ee.begin(), s.ee.end(), g_ee_regs);
    std::copy(s.gs.begin(), s.gs.end(), g_gs_regs);
    g_other = s.other;
    std::memcpy(g_timer, s.timers.data(), sizeof g_timer);
    g_finish_seen = s.finish_seen;
}

void hw_set_gs_link(const HwGsLink& link) { g_gs = link; }

void hw_intc_raise(int cause) { reg(kIStat) |= 1u << cause; }

uint64_t hw_gs_priv(uint32_t offset) {
    const uint32_t i = (offset & 0x1ff8u) >> 2;
    return g_gs_regs[i] | (static_cast<uint64_t>(g_gs_regs[i + 1]) << 32);
}

uint32_t hw_dma_tag() { return g_chain_tag; }

void hw_set_dma_sink(int ch, DmaSink sink) {
    if (ch >= 0 && ch < 3) g_sink[ch] = std::move(sink);
}

void hw_set_vif1_chain_hook(DmaChainHook hook) { g_vif1_hook = hook; }

void hw_install() {
    if (const char* e = std::getenv("RAC2_TRACE_DMA")) g_trace = g_trace || std::atoi(e) != 0;
    g_hw.read32 = hw_read32;
    g_hw.write32 = hw_write32;
    g_hw.write128 = hw_write128;
    g_hw.read128 = hw_read128;
}

}  // namespace rac2::rc
