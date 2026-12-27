#include "native/moby_cast.h"

#include <formats/moby_class.h>

namespace rac2::native {

bool moby_source(const formats::MobyClass& c, rac::level::MobySource& out, std::string& error) {
    if (!c.decoded) return error = "no mesh of its own", false;
    rac::level::MobyPackets of;
    of.high = c.high_count, of.low = c.low_count, of.joints = c.joint_count, of.scale = c.scale, of.bounds = c.bsphere;
    for (const formats::MobyPacket& p : c.packets) of.packets.push_back({p.lod, p.vif, p.vdata});
    return rac::level::moby_source(c.id, of, c.textures, out, error);
}

}  // namespace rac2::native
