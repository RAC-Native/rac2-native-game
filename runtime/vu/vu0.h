// VU0 (hardware layer): its registers and 4 KB data memory -- the one register file the EE's
// macro-mode (COP2) code and the micro programs share --, its 4 KB micro memory filled by VIF0
// (MPG), and the micro programs started by VCALLMS / VCALLMSR beside the EE. The ported EE code
// runs a started program up to the point where it waits on the EE (a busy-wait on its integer
// registers: the EE's CTC2 releases it) or ends; the program is the uploaded code on the VU
// interpreter (ADR 0005) until a port is registered for it.
#ifndef RAC2_RUNTIME_VU_VU0_H
#define RAC2_RUNTIME_VU_VU0_H

#include <runtime/vu/vu_interpreter.h>

#include <array>
#include <cstdint>
#include <memory>

namespace rac2::vu0 {

struct Vu0 {
    VUState st{};
    std::array<uint64_t, 512> micro{};
    VuMicroRun run;
    uint32_t cmsar0 = 0;
};

// (inline: the macro-mode helpers reach it for every operand)
namespace detail {
extern Vu0 g_instance;
}  // namespace detail
inline Vu0& global() { return detail::g_instance; }
// VIF0 DMA in source chain mode from `tadr` (tte: the tags carry VIF codes): MPG into the micro
// memory; NOP / STCYCL / FLUSH* without effect here.
void vif0_send_chain(uint32_t tadr, bool tte);
// VIF0's DMA data (codes and their data, in order; a code's data may continue in the next packet): STCYCL / STMOD /
// STMASK / STROW / STCOL, UNPACK into the data memory, MPG into the micro memory, MSCAL / MSCALF / MSCNT start a program.
void vif0_packet(const uint8_t* p, uint32_t n);
void vif0_packet_fresh(const uint8_t* p, uint32_t n);  // (the same, nothing pending)
// VCALLMS / VCALLMSR: a program still running goes to its end first, then this one starts at
// micro address `addr` (and runs until it waits or ends).
void call(uint32_t addr);
// The running program up to its next wait on the EE or its end.
void run_until_blocked();
// Testing (RAC2_VU0_REPLAY=<file>, rac2-boot): the releases a run recorded (RAC2_VU0_RECORD=<file>:<skip>) run again, timed and checked
int replay_releases(const char* path);
// The EE waits for the program's end (interlocked transfers, macro ops while it runs).
void drain();
bool running();
// A count that changes whenever the micro memory may have (an MPG that changed a word, a port registered, a state put back)
uint64_t micro_gen();
// Testing (RAC2_VU0_CHAIN=1): the hash of the VU0 state at the points where the program stopped (see vu0.cpp).
uint64_t chain_hash();
// Testing (RAC2_VU_FALLBACK=1): the programs that ran on the interpreter (no port for their code), per start and micro image (stderr).
void fallback_report();
// (testing, the port checker: runtime/recomp/rc_port_check.cpp) VU0 and VIF0 as they are -- the registers, both
// memories, a running program, VIF0's registers and a code's pending data --, to be put back
struct Saved;
std::shared_ptr<Saved> save();
void restore(const Saved& s);
const Vu0& saved_vu(const Saved& s);  // (its VU0)
// Registers the port of the micro program whose n instructions at micro address addr hash
// (fnv1a64 of their little-endian words) to hash: a program started inside that range while the
// code there matches runs as the port (runtime/vu/vu_native.h), else on the interpreter.
void register_program(uint32_t addr, uint32_t n, uint64_t hash, VuNativeStep step, const char* name);

}  // namespace rac2::vu0

#endif
