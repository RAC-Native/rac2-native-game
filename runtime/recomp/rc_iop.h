// The IOP of the recompiled game, on the host (ADR 1): the RPC servers the EE libraries of SCUS-97268 bind
// (runtime/sif/sif_rpc.h), each answering at once.
//   0x80000592 cdvd init, 0x80000593 S commands, 0x80000595 N commands (the reads), 0x8000059a disk ready
//   0x80000001 fileio (open / close / read of cdrom0: files), 0x80000003 iopheap, 0x80000006 loadfile
//   0x80000400 the memory card (rc_mc.h), 0x11 the stash daemon, 0x123456 / 0x123457 989snd (rac1's runtime/iop)
// Servers not here (the pad 0x900 / 0x91b) are bound all the same and answer zeros
// (sif_rpc.cpp) until they are.
#ifndef RAC2_RUNTIME_RECOMP_RC_IOP_H
#define RAC2_RUNTIME_RECOMP_RC_IOP_H

namespace rac::io {
class IsoImage;
}
namespace rac2::formats {
using Iso = rac::io::IsoImage;  // (formats/iso9660.h)
}

namespace rac2::rc {

// `iso`: the disc the CD reads come from (kept, not owned); `iso_path`: the same image, for rac1's modules (989snd's
// bank loads and streams read it through runtime/kernel/disc.h).
void iop_start(const formats::Iso* iso, const char* iso_path);
const formats::Iso* iop_disc();  // (the image the game reads, null before iop_start; any thread may read it)

// Testing: log every RPC call the servers here answer (RAC2_TRACE_IOP=1 does it too).
void iop_trace(bool on);

}  // namespace rac2::rc

#endif
