// A moby class as the MRP draws it (docs/formats/level-core.md, "Moby classes"): its packets per level of detail, each with its
// VIF list (the moby program's chunk: s t by V2-16 into kStq + 1.., the indices and the A+D list by V4-8 at kHead, the
// textures' A+D by V4-32) and its vertex data (the skinning's: runtime/mrp/moby_mrp.h skin_decode, the record's parts point
// at it). Decoded from the class's data on the disc; our own decoder. The classes of another layout (the hero's, its
// gadgets': their header's packet table 0) are left out.
#pragma once

#include <formats/level_core.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rac2::formats {

struct MobyPacket {
    std::uint8_t lod = 0;               // 0 high, 1 low, 2 metal
    std::vector<std::uint8_t> vif;      // the VIF list
    std::uint16_t tex_unpack = 0;       // (the entry's +6: the textures' UNPACK's offset; 0 none)
    std::vector<std::uint8_t> vdata;    // the vertex data (its header, the skinning's records)
    std::uint8_t transfer_count = 0;    // the vertices sent to VU1
};
struct MobyClass {
    std::uint32_t id = 0;
    bool decoded = false;  // (false: a class of another layout, or none in the level)
    float scale = 0;
    std::array<float, 4> bsphere{};
    std::uint8_t joint_count = 0, high_count = 0, low_count = 0, metal_count = 0;
    std::array<std::uint8_t, 16> textures{};  // the local texture -> the level's moby texture (0xff none)
    std::vector<MobyPacket> packets;          // high, then low, then metal
};

bool decode_moby_class(const LevelCore& core, const ClassRecord& c, MobyClass& out, std::string& error);
// A class at `offset` of `b` (a gadget's, decompressed from GADGET.WAD), the level's layout
bool decode_moby_class_at(const std::vector<std::uint8_t>& b, std::size_t offset, MobyClass& out, std::string& error);
// An armor's mesh (ARMOR.WAD): its 16-byte header (high / low / metal counts, the packet table) then the packets
bool decode_armor_mesh(const std::vector<std::uint8_t>& b, MobyClass& out, std::string& error);

// The hero's armors and gadgets, from their WADs: each armor its mesh and its textures (PIF2 images: T8, a CT32 palette in
// CSM1's order, one mip), each gadget its class (its textures are the level's moby textures, by the level's record of
// its class)
struct Armor {
    MobyClass mesh;
    std::vector<Texture> textures;
};
bool read_armors(const Iso& iso, std::vector<Armor>& out, std::string& error);
bool read_gadgets(const Iso& iso, std::vector<MobyClass>& out, std::string& error);

}  // namespace rac2::formats
