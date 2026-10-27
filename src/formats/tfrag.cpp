// See tfrag.h.
#include <formats/tfrag.h>

#include <algorithm>
#include <cstring>

namespace rac2::formats {

namespace {

template <typename T>
T rd(const std::vector<std::uint8_t>& b, std::size_t at) {
    T v{};
    if (at + sizeof(T) <= b.size()) std::memcpy(&v, b.data() + at, sizeof(T));
    return v;
}

}  // namespace

bool decode_tfrags(const LevelCore& core, std::vector<TfragEntry>& out, std::string& error) {
    out.clear();
    const auto& b = core.data;
    const std::size_t block = core.tfrags;
    // the block: +0 the table (from the block), +4 its entries
    const std::size_t table = block + rd<std::uint32_t>(b, block), count = rd<std::uint32_t>(b, block + 4);
    for (std::uint32_t i = 0; i < count; ++i) {
        TfragEntry t;
        t.index = i;
        const std::size_t e = table + 0x40 * static_cast<std::size_t>(i);
        if (e + 0x40 > b.size()) {
            error = "the tfrag table is past core_data";
            return false;
        }
        std::memcpy(t.header.data(), b.data() + e, 0x40);
        auto h16 = [&](std::size_t o) { return rd<std::uint16_t>(b, e + o); };
        const std::size_t data = table + rd<std::uint32_t>(b, e + 0x10);
        const std::uint16_t lod2 = h16(0x14), shared = h16(0x16), lod0 = h16(0x1a), tex = h16(0x1c), rgba = h16(0x1e);
        const std::uint8_t csize = b[e + 0x20], l2size = b[e + 0x21], l1size = b[e + 0x22], l0size = b[e + 0x23];
        const std::uint8_t ntex = b[e + 0x28], rgba_loc = b[e + 0x2a];
        const std::uint8_t rc[3] = {b[e + 0x24], b[e + 0x25], b[e + 0x26]};
        const std::size_t end = std::max<std::size_t>(
            {static_cast<std::size_t>(lod2) + 16u * l2size, static_cast<std::size_t>(shared) + 16u * l1size, static_cast<std::size_t>(shared) + 16u * csize,
             static_cast<std::size_t>(lod0) + 16u * l0size, static_cast<std::size_t>(rgba) + 16u * ((std::max({rc[0], rc[1], rc[2]}) * 4u + 15u) / 16u),
             static_cast<std::size_t>(tex) + 0x50u * ntex});
        if (data + end > b.size()) {
            error = "a tfrag's data is past core_data";
            return false;
        }
        t.data.assign(b.begin() + static_cast<std::ptrdiff_t>(data), b.begin() + static_cast<std::ptrdiff_t>(data + end));
        for (std::uint32_t k = 0; k < ntex; ++k) t.textures.push_back(rd<std::uint32_t>(t.data, tex + 0x50 * static_cast<std::size_t>(k)));
        // the three images: far (the lod 2 list), mid (the shared list up to lod 1's end), near (the shared list's common
        // part, then the lod 0 list); then the colours
        const std::uint16_t refs[3][2][2] = {{{lod2, l2size}, {0, 0}}, {{shared, l1size}, {0, 0}}, {{shared, csize}, {lod0, l0size}}};
        for (int l = 0; l < 3; ++l) {
            TfragLod& lod = t.lods[static_cast<std::size_t>(l)];
            for (int r = 0; r < 2; ++r)
                lod.refs[static_cast<std::size_t>(r)] = {static_cast<std::uint16_t>(refs[l][r][0] / 16), refs[l][r][1]};
            lod.colour_addr = rgba_loc;
            lod.colour_count = rc[l];
        }
        out.push_back(std::move(t));
    }
    return true;
}

}  // namespace rac2::formats
