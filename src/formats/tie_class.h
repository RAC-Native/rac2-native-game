// A tie class as the MRP draws it (docs/formats/level-core.md, "Tie classes"): per LOD its packets, each its vertices
// as the tie program (micro image 884397c4944830c3) has them after start 6 -- in its lists' order (singles, duals,
// morphing singles, morphing duals), which is the order of an instance's colours -- and its strips, the vertices of each
// in the GS packet's order, with the texture each draws with. Decoded from the class's data on the disc; our own decoder.
#pragma once

#include <formats/level_core.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rac2::formats {

struct TieClassVertex {
    std::uint32_t pos[4] = {};    // x y z as floats (ITOF0 of the s16s), w the GS packet slot (a float)
    std::uint32_t delta[4] = {};  // (morphing) the delta, ITOF0
    std::uint32_t stq[4] = {};    // s t q (ITOF12), w the second slot (a float; duals)
    std::uint8_t morph = 0;
};
struct TieClassStrip {
    std::uint16_t tag = 0;      // its GIF tag's quadword in the GS packet
    std::uint8_t texture = 0;   // the class's local texture it draws with
    std::vector<std::uint16_t> vidx;  // its vertices (indices into the packet's), in the strip's order
};
struct TieClassPacket {
    std::vector<TieClassVertex> verts;
    std::array<std::uint32_t, 4> count{};  // the lists' vertices (singles, duals, morph singles, morph duals)
    std::vector<TieClassStrip> strips;
};
struct TieClass {
    std::uint32_t id = 0;
    float scale = 0;
    float near_dist = 0, mid_dist = 0, far_dist = 0;
    std::array<float, 4> bsphere{};
    std::array<std::uint8_t, 16> textures{};  // the local texture -> the level's tie texture (0xff none)
    std::array<std::vector<TieClassPacket>, 3> lods;
};

// The class `c` of `core` (its data in core_data). False, with `error`, when it is not one this decodes.
bool decode_tie_class(const LevelCore& core, const ClassRecord& c, TieClass& out, std::string& error);

}  // namespace rac2::formats
