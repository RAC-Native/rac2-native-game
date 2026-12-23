// A level's core data (docs/formats/level-core.md): the index, the VRAM image (gs_ram) and the assets (core_data), read from the
// player's disc by the engine's decoder (rac/formats/level_core.h). Here: where this game's level file keeps them.
#pragma once

#include <formats/iso9660.h>
#include <rac/formats/level_core.h>

#include <array>
#include <cstdint>
#include <string>

namespace rac2::formats {

using rac::formats::ClassRecord;
using rac::formats::decode_bank_texture;
using rac::formats::decode_texture;
using rac::formats::LevelCore;
using rac::formats::palette_colour;
using rac::formats::Texture;
using rac::formats::texture_kind_name;
using rac::formats::TextureKind;
using rac::formats::TextureRecord;

// Level `level`'s core (G/LEVEL<n>.WAD). False, with `error`, when the disc's data is not as expected.
bool read_level_core(const Iso& iso, int level, LevelCore& out, std::string& error);

// A palette from the disc's order (CSM1: a Texture's) to the indices' (this game's MRPT and MRPS files'), or back: the same exchange
inline std::array<std::uint32_t, 256> palette_reordered(const std::array<std::uint32_t, 256>& p) {
    std::array<std::uint32_t, 256> to;
    for (std::uint32_t i = 0; i < 256; ++i) to[i] = p[(i & 0xe7u) | ((i & 0x08u) << 1) | ((i & 0x10u) >> 1)];
    return to;
}

}  // namespace rac2::formats
