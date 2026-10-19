// The game's libkernel functions the run time replaces (tools/recomp/overrides.txt): the parts of the EE library
// that reach the PS2 kernel's internals or the IOP, which the high-level kernel (rc_kernel) and the host IOP
// servers (runtime/sif) stand in for.
#ifndef RAC2_RUNTIME_RECOMP_RC_LIBKERNEL_H
#define RAC2_RUNTIME_RECOMP_RC_LIBKERNEL_H

namespace rac2::rc {

// Registers the replacements (before the game runs).
void libkernel_register();

}  // namespace rac2::rc

#endif
