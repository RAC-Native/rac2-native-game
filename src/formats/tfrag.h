// A level's tfrags as the MRP draws them (docs/formats/level-core.md, "Tfrags"): the block's 0x40-byte entries, each with its
// data (its VIF lists, its colours, its texture prims) and, per level of detail, the lists the tfrag pass sends for it. The
// program (micro image c7b7978a49046dbd) is Ratchet & Clank 1's, and so is the block: rac1-native's decode_tfrag_block.
// The images the lists unpack are derived where they are used (runtime/mrp/tfrag_assets.h), as rac1-native's derive_images.
#pragma once

#include <formats/level_core.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rac2::formats {

struct TfragLod {
    std::array<std::array<std::uint16_t, 2>, 2> refs{};  // the chain's REFs: (quadword in the entry's data, quadwords); 0: none
    std::uint16_t colour_addr = 0, colour_count = 0;      // the lit colours' UNPACK: address (buffer-relative), count
};
struct TfragEntry {
    std::uint32_t index = 0;
    std::array<std::uint8_t, 0x40> header{};  // the entry as the block stores it
    std::vector<std::uint8_t> data;             // its data (the VIF lists, the colours' base, the texture prims)
    std::array<TfragLod, 3> lods;               // far, mid, near
    std::vector<std::uint32_t> textures;        // its texture prims' first words: the level's tfrag texture
};

bool decode_tfrags(const LevelCore& core, std::vector<TfragEntry>& out, std::string& error);

}  // namespace rac2::formats
