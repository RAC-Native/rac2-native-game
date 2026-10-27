// A VU1 of its own for this thread's work (the MRP's native world, docs/mrp-world.md: the world passes' chain run on a VU1 of
// its own, as rac1-native's world walk): while set, vu1_global() on this thread is `vu`. Null: the VU1 itself again.
#ifndef RAC2_RUNTIME_VU_VU1_INSTEAD_H
#define RAC2_RUNTIME_VU_VU1_INSTEAD_H

#include <runtime/vu/vu1.h>

namespace rac2::vu1 {

void set_vu1_instead(Vu1* vu);

}  // namespace rac2::vu1

#endif
