// The MRP's world assets (docs/formats/level-core.md, "MRPW"): one file per level (assets/generated/mrp/level<n>/
// world.mrpw): its tie and shrub classes (src/formats/tie_class.h, shrub_class.h), each in the index's order.
//
//   "MRPW", u32 version (3), u32 tie classes; per class: u32 id, f32 scale, near, mid, far, bsphere[4], 16 bytes of
//   texture remap, then per LOD a u32 packet count and its packets. Then u32 shrub classes; per class: u32 id, f32 scale,
//   mip distance, bsphere[4], 16 bytes of texture remap, u32 packets, each a packet then u32 texture prims and their
//   TEX0s (u64). A packet: u32 count[4], u32 vertices, each 13 words (pos[4], delta[4], stq[4], morph), u32 strips, each
//   u16 tag, u8 texture, u8 0, u32 n, n u16 vertex indices (padded to 4 bytes). Then u32 tfrags; per entry: u32 index,
//   its 0x40-byte header, u32 data bytes and the data (padded to 4 bytes), per LOD its refs (4 u16) and colours (2 u16),
//   u32 texture prims and their words.
#pragma once

#include <formats/shrub_class.h>
#include <formats/tfrag.h>
#include <formats/tie_class.h>

#include <string>
#include <vector>

namespace rac2::formats {

struct World {
    std::vector<TieClass> ties;
    std::vector<ShrubClass> shrubs;
    std::vector<TfragEntry> tfrags;
};
bool write_world(const std::string& path, const World& w, std::string& error);
bool read_world(const std::string& path, World& w, std::string& error);

// A tie packet's content, as the MRP's checks match it against the templates the game's draw makes: its vertices (x y z of
// the position, the delta's when morphing, s t q, the morph flag) and its strips' vertex indices
std::uint64_t tie_packet_key(const TieClassPacket& p);

}  // namespace rac2::formats
