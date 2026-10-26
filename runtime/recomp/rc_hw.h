// The EE's hardware registers for the recompiled code (rc_runtime.h's g_hw): the DMAC, the timers, the GS's
// privileged registers, the rest as plain storage. A DMA transfer runs whole when its CHCR.STR is set, then its
// D_STAT bit is set and its interrupt raised (rc_kernel's handlers) as the transfer's end would.
//   - fromSPR / toSPR (ch 8 / 9): normal and source chain modes, as the EE interpreter does them.
//   - VIF0, VIF1, GIF: normal and source chain modes (tags, call / ret, IRQ + TIE stops), their data to a sink.
//   - IPU, SIF: complete at once.
#ifndef RAC2_RUNTIME_RECOMP_RC_HW_H
#define RAC2_RUNTIME_RECOMP_RC_HW_H

#include <cstdint>
#include <functional>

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

// Testing: log every DMA transfer (RAC2_TRACE_DMA=1 does it too).
void hw_trace_dma(bool on);

}  // namespace rac2::rc

#endif
