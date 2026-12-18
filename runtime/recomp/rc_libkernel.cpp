// The replaced libkernel functions: see rc_libkernel.h. Addresses: SCUS-97268 v1.01 (tools/recomp/overrides.txt).
#include <runtime/recomp/rc_libkernel.h>
#include <runtime/recomp/rc_runtime.h>
#include <rac/ps2/iop_modules.h>
#include <runtime/sif/sif_rpc.h>

namespace rac2::rc {

namespace {

uint32_t arg(const Ctx& c, int i) { return static_cast<uint32_t>(c.gpr[4 + i].lo); }  // a0..a3, t0..t3
void ret(Ctx& c, int32_t v) { c.set32(2, v); }

// 0x11f718 (libkernel init): searches the kernel's code (0x80000000..0x80080000) for two known words to find the
// kernel's thread data and stores where it is (0x134da0), for its later patches of the kernel. The HLE kernel has
// no such code or data: nothing to find, nothing patched.
void kernel_patch_finder(Ctx&) {}

// --- SIF RPC: the IOP's servers are host code (runtime/sif/sif_rpc.h, rc_iop.h) and answer at once ------------------
// The library's own (SIF commands to the IOP, the replies' DMAC handler) has no IOP to talk to; the client
// structures keep the fields the game's code reads: +0x24 the server once bound, +0x1c / +0x20 the end function.

// 0x11cf78 sceSifInitRpc(mode): (the library's sends the IOP its buffers and waits for its answer)
void sif_init_rpc_fn(Ctx& c) {
    wr<uint32_t>(0x001346a0u, 1);  // (the library's "initialised" flag, which sceSifExitRpc clears)
    ret(c, 0);
}

// 0x11d450 sceSifBindRpc(client, sid, mode)
void sif_bind_rpc_fn(Ctx& c) { ret(c, sif_bind_rpc(arg(c, 0), arg(c, 1), arg(c, 2))); }

// 0x11d620 sceSifCallRpc(client, fno, mode, send, ssize, recv, rsize, end, end_param (the 9th: the caller's 0(sp)))
// The call is complete on return: the end function (its argument end_param) runs now, as the reply's handler would.
void sif_call_rpc_fn(Ctx& c) {
    const uint32_t end = arg(c, 7), end_param = rd<uint32_t>(static_cast<uint32_t>(c.gpr[29].lo));
    const int32_t r = sif_call_rpc(arg(c, 0), arg(c, 1), arg(c, 2), arg(c, 3), arg(c, 4), arg(c, 5), arg(c, 6), end, end_param);
    if (r >= 0 && end != 0) {
        c.set32(4, static_cast<int32_t>(end_param));
        call(c, end);
    }
    ret(c, r);
}

// 0x11d810 sceSifCheckStatRpc(client): 0, no call in flight.
void sif_check_stat_rpc_fn(Ctx& c) { ret(c, sif_check_stat_rpc(arg(c, 0))); }

// 0x11b500 InvalidDCache(start, end): the host has no cache, nothing to drop. The game reads an IOP status word
// right after it (989snd's disc read, 0x133580): the read's time passing.
void invalid_dcache_fn(Ctx& c) {
    // (the engine's group iop: a read is done when the IOP's time moves on, iop_advance; the second poll of the game's wait)
    (void)c;
    static int polls = 0;
    if (!iop_busy()) {
        polls = 0;
        return;
    }
    if (++polls >= 2) {
        polls = 0;
        iop_advance();
    }
}

}  // namespace

void libkernel_register() {
    register_override("core", 0x0011b500u, invalid_dcache_fn);
    register_override("core", 0x0011f718u, kernel_patch_finder);
    register_override("core", 0x0011cf78u, sif_init_rpc_fn);
    register_override("core", 0x0011d450u, sif_bind_rpc_fn);
    register_override("core", 0x0011d620u, sif_call_rpc_fn);
    register_override("core", 0x0011d810u, sif_check_stat_rpc_fn);
}

}  // namespace rac2::rc
