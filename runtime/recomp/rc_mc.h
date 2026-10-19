// The memory card server of the host IOP (rc_iop.h): the cards are directories of the host (rc_mc.cpp).
#ifndef RAC2_RUNTIME_RECOMP_RC_MC_H
#define RAC2_RUNTIME_RECOMP_RC_MC_H

namespace rac2::rc {

void mc_start();             // the server registered with the SIF RPC layer
void mc_trace(bool on);      // log every call (RAC2_TRACE_MC=1 does it too)

}  // namespace rac2::rc

#endif
