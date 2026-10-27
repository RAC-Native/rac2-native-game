// A shrub class as the MRP draws it (docs/formats/level-core.md, "Shrub classes"): its packets, each its vertices as the
// shrub program (micro image 0a0a7b2a73fe6325) has them after start 0x011 / 0x015 -- array A (x y z, w the GS packet slot) and
// B (s t q, w the colour's index, bit 15 a strip's end) -- and its strips with the texture each draws with. Decoded from the
// class's data on the disc; our own decoder.
#pragma once

#include <formats/tie_class.h>

namespace rac2::formats {

struct ShrubClass {
    std::uint32_t id = 0;
    float scale = 0, mip_distance = 0;
    std::array<float, 4> bsphere{};
    std::array<std::uint8_t, 16> textures{};  // the local texture -> the level's shrub texture (0xff none)
    std::vector<TieClassPacket> packets;      // (a strip's texture: the index of the packet's texture prim it follows)
    std::vector<std::vector<std::uint64_t>> tex0;  // per packet, its texture prims' TEX0 data (as on the disc)
};

bool decode_shrub_class(const LevelCore& core, const ClassRecord& c, ShrubClass& out, std::string& error);

}  // namespace rac2::formats
