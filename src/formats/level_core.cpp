// See level_core.h.
#include <formats/level_core.h>
#include <rac/formats/wad_lz.h>

#include <cstring>

namespace rac2::formats {

namespace {

std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t at) {
    std::uint32_t v = 0;
    if (at + 4 <= b.size()) std::memcpy(&v, b.data() + at, 4);
    return v;
}

// a range of the data WAD's header (offset, size) as a blob, WAD LZ decompressed when it is
bool range(const std::vector<std::uint8_t>& data, int field, std::vector<std::uint8_t>& out, std::string& error) {
    const std::uint32_t off = u32(data, static_cast<std::size_t>(field) * 8), n = u32(data, static_cast<std::size_t>(field) * 8 + 4);
    if (static_cast<std::uint64_t>(off) + n > data.size()) {
        error = "a range of the level's data is past its end";
        return false;
    }
    if (rac::formats::is_wad_lz(data.data() + off, n)) {
        if (!rac::formats::wad_lz_decompress(data.data() + off, n, out)) {
            error = "a range of the level's data does not decompress";
            return false;
        }
    } else {
        out.assign(data.begin() + off, data.begin() + off + n);
    }
    return true;
}

}  // namespace

bool read_level_core(const Iso& iso, int level, LevelCore& out, std::string& error) {
    out = LevelCore{};
    out.level = level;
    const std::string name = "G/LEVEL" + std::to_string(level) + ".WAD";
    const IsoFile* f = iso.find(name);
    if (f == nullptr) {
        error = name + " is not on the disc";
        return false;
    }
    // the level WAD's header (0x60): the data's sector range at +0x10
    std::vector<std::uint8_t> head;
    if (!iso.read(f->lba, kSector, head) || u32(head, 0) != 0x60) {
        error = name + ": not a level WAD";
        return false;
    }
    const std::uint32_t dsec = u32(head, 0x10), dn = u32(head, 0x14);
    if (static_cast<std::uint64_t>(dsec) + dn > (static_cast<std::uint64_t>(f->size) + kSector - 1) / kSector) {
        error = name + ": its data is past the WAD";
        return false;
    }
    std::vector<std::uint8_t> data;
    if (!iso.read(f->lba + dsec, static_cast<std::uint64_t>(dn) * kSector, data)) {
        error = name + ": its data could not be read";
        return false;
    }
    // the data WAD's ranges: overlay, core_index, gs_ram, the HUD's, core_data (docs/formats/disc.md)
    if (!range(data, 1, out.index, error) || !range(data, 2, out.gs_ram, error) || !range(data, 9, out.data, error)) return false;
    return rac::formats::parse_level_core(out, u32(data, 9 * 8 + 4), error);
}

}  // namespace rac2::formats
