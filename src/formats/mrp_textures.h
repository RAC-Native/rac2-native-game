// The MRP's texture assets (docs/formats/level-core.md, "MRPT"): one file per level and texture kind
// (assets/generated/mrp/level<n>/textures_<kind>.mrpt), its textures in the index's order.
//
//   "MRPT", u32 version (1), u32 count; then per texture: u16 width, u16 height, u8 mips, 3 zero bytes, the palette
//   (256 RGBA colours in index order, the GS's alpha 0..0x80), then each mip's T8 indices (width >> m by height >> m).
#pragma once

#include <formats/level_core.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rac2::formats {

bool write_textures(const std::string& path, const std::vector<Texture>& textures, std::string& error);
bool read_textures(const std::string& path, std::vector<Texture>& textures, std::string& error);
// The same with the palettes in the indices' order, as the file has them: what the renderer (rac/gs_gpu's texture_asset) takes
bool read_textures_by_index(const std::string& path, std::vector<Texture>& textures, std::string& error);

// A file whose textures are read one at a time, as they are asked for: only those are held, not the whole file, each at an address
// of its own for as long as this. The palettes in the indices' order (read_textures_by_index's). Not locked: the caller's.
class TextureFile {
public:
    explicit TextureFile(std::string path) : path_(std::move(path)) {}
    // the file's texture `index`: null when the file has none (cut short or damaged before it: `error` says so, once)
    const Texture* get(std::size_t index, std::string& error);

private:
    void open(std::string& error);  // (finds the textures' places, reading their headers alone)

    std::string path_;
    bool opened_ = false;
    std::vector<std::uint64_t> places_;
    std::unordered_map<std::size_t, std::unique_ptr<const Texture>> held_;
};

}  // namespace rac2::formats
