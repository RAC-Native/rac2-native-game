// The MRP's moby assets (docs/formats/level-core.md, "MRPM"): one file per level (assets/generated/mrp/level<n>/mobys.mrpm),
// its moby classes (src/formats/moby_class.h) in the index's order.
//
//   "MRPM", u32 version (1), u32 classes; per class: u32 id, u8 decoded, joints, high, low, metal counts, 3 zero bytes,
//   f32 scale, bsphere[4], 16 bytes of texture remap, u32 packets; per packet: u8 lod, u8 transfer count, u16 the textures'
//   UNPACK offset, u32 VIF bytes and the VIF list, u32 vertex data bytes and the vertex data.
#pragma once

#include <formats/moby_class.h>

#include <string>
#include <vector>

namespace rac2::formats {

bool write_mobys(const std::string& path, const std::vector<MobyClass>& mobys, std::string& error);
bool read_mobys(const std::string& path, std::vector<MobyClass>& mobys, std::string& error);

}  // namespace rac2::formats
