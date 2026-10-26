// The port checker (docs/oracle.md, "Ports that start DMA"): a hand port proved against the generated function it
// replaces, both run natively on the game's own calls. With RAC2_PORT_CHECK naming a port, a checked call runs the
// generated function from a snapshot of the state (EE RAM, the scratchpad, VU0 and VIF0, the hardware registers), its
// DMA transfers captured as the DMAC walks them; then the snapshot is put back and the port runs, captured the same
// way; the memory each left, the transfers each started (their chains' bytes) and the registers the caller reads
// must be the same. Then the kept run's VIF1 / GIF transfers go on to the GS and its held interrupts are raised.
#ifndef RAC2_RUNTIME_RECOMP_RC_PORT_CHECK_H
#define RAC2_RUNTIME_RECOMP_RC_PORT_CHECK_H

#include <runtime/recomp/rc_oracle.h>

#include <vector>

namespace rac2::rc {

// (rc_oracle.cpp's register_port) RAC2_PORT_CHECK names this port: it is reached through the checker at its sites.
bool port_check_wanted(const char* name);
void port_check_add(const char* image, uint32_t addr, const std::vector<Site>& sites, Fn port, const char* name, Ret ret);

}  // namespace rac2::rc

#endif
