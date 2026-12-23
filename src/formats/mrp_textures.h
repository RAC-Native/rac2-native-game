// The MRP's texture assets (docs/formats/level-core.md, "MRPT"): one file per level and texture kind
// (assets/generated/mrp/level<n>/textures_<kind>.mrpt), its textures in the index's order.
//
//   "MRPT", u32 version (1), u32 count; then per texture: u16 width, u16 height, u8 mips, 3 zero bytes, the palette
//   (256 RGBA colours in index order, the GS's alpha 0..0x80), then each mip's T8 indices (width >> m by height >> m).
#pragma once

#include <formats/level_core.h>

#include <string>
#include <vector>

namespace rac2::formats {

bool write_textures(const std::string& path, const std::vector<Texture>& textures, std::string& error);
bool read_textures(const std::string& path, std::vector<Texture>& textures, std::string& error);
// The same with the palettes in the indices' order, as the file has them: what the renderer (rac/gs_gpu's texture_asset) takes
bool read_textures_by_index(const std::string& path, std::vector<Texture>& textures, std::string& error);

}  // namespace rac2::formats
