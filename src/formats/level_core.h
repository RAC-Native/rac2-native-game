// A level's core data (docs/formats/level-core.md): the index, the VRAM image (gs_ram) and the assets (core_data),
// read from the player's disc. Our own decoder; host code (the MRP's export). Spec: docs/formats/level-core.md.
#pragma once

#include <formats/iso9660.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rac2::formats {

// A class record of the index: its data's offset in core_data (0: none in this level), its id, its texture remap
// (the class's local texture -> an index into its kind's texture table; 0xff none)
struct ClassRecord {
    std::uint32_t offset = 0;
    std::uint32_t id = 0;
    std::array<std::uint8_t, 16> textures{};
};

// A texture record: the texels' offset from the texel base, the size, the palette's and the small mips' 256-byte
// pages of gs_ram
struct TextureRecord {
    std::uint32_t texels = 0;
    std::uint16_t width = 0, height = 0;
    std::uint16_t levels = 0;  // its mips: 0 none in this level's data (its texels elsewhere), 1 mip 0, 2 mips 0 and 1, 3 and mip 2 in gs_ram
    std::uint16_t palette = 0;
    std::uint16_t mips = 0;  // (0xffff: none)
    std::uint16_t unknown2 = 0;
};

// What the level puts in VRAM: the format (0 CT32, 0x13 T8), the size, the offset in the gs_ram blob, its destination
struct GsRamEntry {
    std::uint32_t psm = 0;
    std::uint16_t width = 0, height = 0;
    std::uint32_t offset = 0;
    std::uint32_t dest = 0;
};

enum class TextureKind : int { Tfrag, Moby, Tie, Shrub, Particle, Effect, Count };
const char* texture_kind_name(TextureKind k);

struct LevelCore {
    int level = 0;
    std::vector<std::uint8_t> index, gs_ram, data;  // (decompressed)
    std::vector<GsRamEntry> gs_ram_table;
    std::uint32_t tfrags = 0, occlusion = 0, sky = 0, collision = 0;  // (offsets in data)
    std::vector<ClassRecord> moby_classes, tie_classes, shrub_classes;
    std::array<std::vector<TextureRecord>, static_cast<int>(TextureKind::Count)> textures;
    std::uint32_t texel_base = 0;
    std::uint32_t particle_bank = 0, effect_bank = 0;  // (offsets in data)
};

// Level `level`'s core (G/LEVEL<n>.WAD). False, with `error`, when the disc's data is not as expected.
bool read_level_core(const Iso& iso, int level, LevelCore& out, std::string& error);

// A texture decoded: its palette (256 RGBA colours in index order, the GS's alpha 0..0x80) and its mips (T8 indices;
// 0 and 1 from core_data, then the one gs_ram holds). No mips: a texture whose texels are not in this level's data.
struct Texture {
    std::uint16_t width = 0, height = 0;
    std::array<std::uint32_t, 256> palette{};
    std::vector<std::vector<std::uint8_t>> mips;
};
bool decode_texture(const LevelCore& core, const TextureRecord& t, Texture& out, std::string& error);
// A particle's or an effect's texture (index +0x50 / +0x58, 16 bytes each, from their banks at +0x64 / +0x68): a particle's
// (palette, 0, texels, side), an effect's (palette, texels, width, height); T8, the palette CT32 in CSM1's order, one mip
bool decode_bank_texture(const LevelCore& core, TextureKind kind, std::size_t index, Texture& out, std::string& error);

}  // namespace rac2::formats
