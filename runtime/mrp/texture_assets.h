// The MRP's full textures (rac1-native's "full texture", docs/mrp-parity.md): every T8 texture the level exports (its
// `.mrpt` files, docs/formats/level-core.md "MRPT"), every mip, found by the content of what the GS replica decodes.
//
// The PS2 kept only what fitted in the GS's 4 MB: a far object's texture is streamed as its small mip only. The GS's
// decode of a texture is the exported texture's mip m, colour for colour (proved by RAC2_MRP_ASSET_CHECK): looked up by
// that image's hash, the MRP draws the whole texture instead (mip 0 and its levels, the mip chosen from the screen).
//
// The index (each image's hash -> its file, texture and mip) is built once, on a thread of its own, from every level's
// files; a file's textures are read when one of them is first asked for, and kept.
#pragma once

#include <formats/level_core.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace rac2::mrp {

// An image's hash: its size and its RGBA pixels (FNV-1a over the words; asset_check.cpp's)
inline std::uint64_t image_hash(int w, int h, const std::uint32_t* px, std::size_t n) {
    std::uint64_t k = 0xcbf29ce484222325ull ^ (static_cast<std::uint64_t>(w) << 32 | static_cast<std::uint32_t>(h));
    for (std::size_t i = 0; i < n; ++i) k = (k ^ px[i]) * 0x100000001b3ull;
    return k;
}

// The assets' directory (RAC2_MRP_ASSETS, else assets/generated/mrp next to the executable's folder or the current one; empty: none)
std::filesystem::path assets_dir();

// The assets' directory (RAC2_MRP_ASSETS, else assets/generated/mrp next to the executable's folder or the current one):
// the index starts building (a second call: nothing). False: no assets there.
bool texture_assets_start();

// The index built (a texture not found before that may be found after)
bool texture_assets_ready();

// The exported texture whose mip `mip` is the image of hash `hash` (nullptr: none, or the index is not built yet). The
// texture lives as long as the program; `id` is its own (for a cache's key).
const formats::Texture* texture_asset(std::uint64_t hash, int& mip, std::uint64_t& id);

}  // namespace rac2::mrp
