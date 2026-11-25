// The EE's hardware registers for the recompiled code (rc_runtime.h's g_hw): the DMAC, the timers, the GS's
// privileged registers, the rest as plain storage. A DMA transfer runs whole when its CHCR.STR is set, then its
// D_STAT bit is set and its interrupt raised (rc_kernel's handlers) as the transfer's end would.
//   - fromSPR / toSPR (ch 8 / 9): normal and source chain modes, as the EE interpreter does them.
//   - VIF0, VIF1, GIF: normal and source chain modes (tags, call / ret, IRQ + TIE stops), their data to a sink.
//   - IPU, SIF: complete at once.
#ifndef RAC2_RUNTIME_RECOMP_RC_HW_H
#define RAC2_RUNTIME_RECOMP_RC_HW_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace rac2::rc {

void hw_install();  // into g_hw

// The kernel's interrupts: INTC_STAT's bit `cause` set (the game clears it, writing a 1).
void hw_intc_raise(int cause);

// Where a channel's data go (VIF0 0, VIF1 1, GIF 2): `qwc` quadwords at `data`, or (tag) the upper 8 bytes of a
// chain's tag when CHCR.TTE sends them (qwc 0). None: the data are dropped.
using DmaSink = std::function<void(const uint8_t* data, uint32_t qwc, bool tag)>;
// (a sink) the address of the chain tag whose data it is handed now (a ref's data are elsewhere); 0 outside a chain
uint32_t hw_dma_tag();
void hw_set_dma_sink(int ch, DmaSink sink);
// (the MRP's world, runtime/mrp/world_direct.h) asked at each VIF1 chain tag before the DMAC reads it: the tag address the walk goes on
// from -- `tadr` itself when the hook takes nothing, else past the tags it took (their data handed on, or not, by the hook)
using DmaChainHook = uint32_t (*)(uint32_t tadr);
// (asked with it once more where the DMAC's chain stops: its end, or a tag's IRQ; what it returns then is not read)
constexpr uint32_t kDmaChainEnd = 0xffffffffu;
void hw_set_vif1_chain_hook(DmaChainHook hook);

// The GS's side of what the EE reads back from it: CSR.FINISH (the FINISH register's writes) and the local -> host
// transfer's data (through the VIF1 FIFO: a VIF1 DMA towards memory, the FIFO register, VIF1_STAT.FQC).
struct HwGsLink {
    uint64_t (*finish_count)() = nullptr;
    bool (*read_pending)() = nullptr;
    uint32_t (*read)(uint8_t* dst, uint32_t qwc) = nullptr;  // the quadwords given
};
void hw_set_gs_link(const HwGsLink& link);

// A GS privileged register (offset from 0x12000000: PMODE 0, SMODE2 0x20, DISPFB1 0x70, DISPLAY1 0x80, ...) as the game
// wrote it (64 bits).
uint64_t hw_gs_priv(uint32_t offset);

// (the port checker, rc_port_check.cpp) The DMA transfers started while a capture is on, as the DMAC walked them.
// VIF1's and GIF's data are kept instead of handed to their sinks (hw_replay hands them on); VIF0's (the code waits for
// VU0) and the scratchpad's run as always and are kept too. The transfers' end interrupts wait for the replay.
struct DmaCapture {
    struct Piece {
        uint32_t tag;   // hw_dma_tag as the sink sees it (0: not a chain)
        uint32_t addr;  // the data's EE address (a tag's codes: the tag's address + 8)
        uint32_t qwc;   // (a tag's codes: 0, 8 bytes)
        bool is_tag;    // a tag's upper 8 bytes (CHCR.TTE)
        size_t off;     // its bytes in `bytes`
    };
    struct Transfer {
        int ch;
        uint32_t chcr, madr, qwc, tadr;  // as the code started it
        bool irq;                        // its end interrupt, held back
        size_t first, n;                 // its pieces
    };
    std::vector<Transfer> transfers;
    std::vector<Piece> pieces;
    std::vector<uint8_t> bytes;
    void clear() {
        transfers.clear();
        pieces.clear();
        bytes.clear();
    }
    size_t piece_bytes(const Piece& p) const { return p.is_tag ? 8 : p.qwc * 16u; }
};
void hw_capture(DmaCapture* cap);  // (nullptr: off)
// The captured transfers handed on, in their order: VIF1's and GIF's data to their sinks (from the memory where it
// still holds them, else from the capture), then each held end interrupt.
void hw_replay(const DmaCapture& cap);
const char* hw_channel_name(int ch);

// (the port checker) The registers' state: the EE's (0x1000_xxxx), the GS's privileged ones, the rest, the timers'.
struct HwState {
    std::vector<uint32_t> ee, gs;
    std::unordered_map<uint32_t, uint32_t> other;
    std::vector<uint8_t> timers;
    uint64_t finish_seen = 0;
};
void hw_save(HwState& s);
void hw_restore(const HwState& s);

// Testing: log every DMA transfer (RAC2_TRACE_DMA=1 does it too).
void hw_trace_dma(bool on);

}  // namespace rac2::rc

#endif
