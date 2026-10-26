// The EE kernel at a high level, for the recompiled code (ADR 1): the syscalls the game's libkernel stubs make
// (threads, semaphores, interrupt / DMA handlers, alarms, caches, SIF DMA), each EE thread on a host fiber of its
// own, scheduled by priority as the PS2 kernel does: a thread runs until it waits (a semaphore, a sleep), yields
// (RotateThreadReadyQueue) or makes a higher priority thread ready.
//
// Time passes only at the vsyncs (and alarms between them): kernel_frame runs the EE for one vsync period, the
// threads until every one of them waits.
#ifndef RAC2_RUNTIME_RECOMP_RC_KERNEL_H
#define RAC2_RUNTIME_RECOMP_RC_KERNEL_H

#include <runtime/recomp/rc_runtime.h>

#include <cstdint>
#include <string>

namespace rac2::rc {

// INTC causes
constexpr int kIntcGs = 0, kIntcVblankStart = 2, kIntcVblankEnd = 3;

// The main thread (id 1) that will run the boot ELF from `entry`, argv[0] = boot_path.
void kernel_boot(uint32_t entry, const std::string& boot_path);
// One vsync period: VBLANK start (its handlers, SetVSyncFlag), the threads until all wait (alarms due in the
// period fire as the time reaches them), VBLANK end. False once the main thread exited.
bool kernel_frame();
// The vsyncs so far.
uint64_t kernel_vsyncs();
// The EE's time in half lines (NTSC: 525 a vsync, 59.94 vsyncs a second): it moves only at the vsyncs, VBLANK's end
// and the alarms (the EE timers count on it: rc_hw.cpp).
uint64_t kernel_time();
// An interrupt raised by the hardware layer: the handlers run now (on the current fiber); the woken threads run
// at the next scheduling point.
void kernel_intc(int cause);
void kernel_dmac(int channel);
// The id of the running thread (0: none, the host).
int kernel_current_thread();
// The switches from one thread (or the host) to another so far (the port checker: a call that let another thread run).
uint64_t kernel_switches();
// SignalSema(id) from the host (an IOP reply): a waiting thread runs at the next scheduling point. False: no
// such semaphore.
bool kernel_signal_sema(int id);
// The running thread polls the hardware for an event (INTC_STAT's VBLANK bit): it gives the host the rest of the
// period up to the next event (an alarm, VBLANK start / end), the first of its priority then. Nothing outside a
// thread.
void kernel_spin_wait();

// (rc_runtime.cpp's syscall entry)
void kernel_syscall(Ctx& c, uint32_t pc);

// Testing: trace every syscall (RAC2_TRACE_SYSCALLS=1 does it too).
void kernel_trace(bool on);

}  // namespace rac2::rc

#endif
