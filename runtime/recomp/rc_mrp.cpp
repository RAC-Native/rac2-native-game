// The MRP's hooks in the game's code (tools/recomp/fixes.py; docs/mrp-roadmap.md): host calls the recompiled code makes.
#include <runtime/recomp/rc_runtime.h>

#include <runtime/mrp/moby_mrp.h>

namespace rac2::rc {

// the moby skinning's loop (rac1-native's moby_skin_all 0x2558e0): after a record's pose (a0 the record), after its skinning
void moby_pose(Ctx& c) { mrp::moby_pose(static_cast<uint32_t>(c.gpr[4].lo)); }
void moby_skinned(Ctx&) { mrp::moby_skinned(); }

}  // namespace rac2::rc
