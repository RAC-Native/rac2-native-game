// The MRP's world assets (docs/formats/level-core.md, "MRPW"): one file per level (assets/generated/mrp/level<n>/
// world.mrpw). For now its tie classes (src/formats/tie_class.h), in the index's order.
//
//   "MRPW", u32 version (1), u32 tie classes; per class: u32 id, f32 scale, near, mid, far, bsphere[4], 16 bytes of
//   texture remap, then per LOD a u32 packet count and its packets: u32 count[4], u32 vertices, each 13 words (pos[4],
//   delta[4], stq[4], morph), u32 strips, each u16 tag, u8 texture, u8 0, u32 n, n u16 vertex indices (padded to 4 bytes).
#pragma once

#include <formats/tie_class.h>

#include <string>
#include <vector>

namespace rac2::formats {

bool write_world(const std::string& path, const std::vector<TieClass>& ties, std::string& error);
bool read_world(const std::string& path, std::vector<TieClass>& ties, std::string& error);

// A tie packet's content, as the MRP's checks match it against the templates the game's draw makes: its vertices (x y z of
// the position, the delta's when morphing, s t q, the morph flag) and its strips' vertex indices
std::uint64_t tie_packet_key(const TieClassPacket& p);

}  // namespace rac2::formats
