// See level_core.h.
#include <formats/level_core.h>
#include <formats/wad_lz.h>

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
    if (is_wad_lz(data.data() + off, n)) {
        if (!wad_lz_decompress(data.data() + off, n, out)) {
            error = "a range of the level's data does not decompress";
            return false;
        }
    } else {
        out.assign(data.begin() + off, data.begin() + off + n);
    }
    return true;
}

}  // namespace

const char* texture_kind_name(TextureKind k) {
    static const char* const names[] = {"tfrag", "moby", "tie", "shrub", "particle", "effect"};
    return names[static_cast<int>(k)];
}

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
    const auto& ix = out.index;
    if (ix.size() < 0x90) {
        error = name + ": its index is too short";
        return false;
    }
    if (u32(ix, 0x8c) != out.data.size()) {
        error = name + ": core_data is not the size its index says";
        return false;
    }
    {
        const std::uint32_t n = u32(ix, 0), at = u32(ix, 4);
        for (std::uint32_t i = 0; i < n && at + 16 * (i + 1) <= ix.size(); ++i) {
            GsRamEntry e;
            e.psm = u32(ix, at + 16 * i);
            const std::uint32_t wh = u32(ix, at + 16 * i + 4);
            e.width = static_cast<std::uint16_t>(wh);
            e.height = static_cast<std::uint16_t>(wh >> 16);
            e.offset = u32(ix, at + 16 * i + 8);
            e.dest = u32(ix, at + 16 * i + 12);
            out.gs_ram_table.push_back(e);
        }
    }
    out.tfrags = u32(ix, 0x08);
    out.occlusion = u32(ix, 0x0c);
    out.sky = u32(ix, 0x10);
    out.collision = u32(ix, 0x14);
    auto classes = [&](std::size_t field, std::uint32_t size, std::vector<ClassRecord>& v) {
        const std::uint32_t n = u32(ix, field), at = u32(ix, field + 4);
        for (std::uint32_t i = 0; i < n && at + std::size_t{size} * (i + 1) <= ix.size(); ++i) {  // (in size_t: no wrap)
            ClassRecord c;
            c.offset = u32(ix, at + size * i);
            c.id = u32(ix, at + size * i + 4);
            std::memcpy(c.textures.data(), ix.data() + at + size * i + 16, 16);
            v.push_back(c);
        }
    };
    classes(0x18, 32, out.moby_classes);
    classes(0x20, 32, out.tie_classes);
    classes(0x28, 48, out.shrub_classes);
    for (int k = 0; k < static_cast<int>(TextureKind::Count); ++k) {
        const std::size_t field = 0x30 + 8 * static_cast<std::size_t>(k);
        const std::uint32_t n = u32(ix, field), at = u32(ix, field + 4);
        for (std::uint32_t i = 0; i < n && at + 16 * (i + 1) <= ix.size(); ++i) {
            TextureRecord t;
            t.texels = u32(ix, at + 16 * i);
            const std::uint32_t wh = u32(ix, at + 16 * i + 4), p = u32(ix, at + 16 * i + 8), m = u32(ix, at + 16 * i + 12);
            t.width = static_cast<std::uint16_t>(wh);
            t.height = static_cast<std::uint16_t>(wh >> 16);
            t.levels = static_cast<std::uint16_t>(p);
            t.palette = static_cast<std::uint16_t>(p >> 16);
            t.mips = static_cast<std::uint16_t>(m);
            t.unknown2 = static_cast<std::uint16_t>(m >> 16);
            out.textures[static_cast<std::size_t>(k)].push_back(t);
        }
    }
    out.texel_base = u32(ix, 0x60);
    out.particle_bank = u32(ix, 0x64);
    out.effect_bank = u32(ix, 0x68);
    return true;
}

bool decode_texture(const LevelCore& core, const TextureRecord& t, Texture& out, std::string& error) {
    out = Texture{};
    out.width = t.width;
    out.height = t.height;
    const std::size_t w = t.width, h = t.height;
    if (w == 0 || h == 0 || w > 1024 || h > 1024) {
        error = "a texture of an odd size";
        return false;
    }
    // the palette: CT32 in CSM1's order
    const std::size_t pal = static_cast<std::size_t>(t.palette) * 256;
    if (pal + 1024 > core.gs_ram.size()) {
        error = "a texture's palette is past gs_ram";
        return false;
    }
    for (std::uint32_t i = 0; i < 256; ++i) {
        const std::uint32_t j = (i & 0xe7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1);
        std::memcpy(&out.palette[i], core.gs_ram.data() + pal + 4 * j, 4);
    }
    if (t.levels == 0) return true;  // (its texels elsewhere)
    if (t.levels > 3) {
        error = "a texture with more than three mips";
        return false;
    }
    // mips 0 and 1: core_data
    const std::size_t at = static_cast<std::size_t>(core.texel_base) + t.texels;
    const std::size_t n0 = w * h, n1 = t.levels >= 2 ? (w / 2) * (h / 2) : 0;
    if (at + n0 + n1 > core.data.size()) {
        error = "a texture's texels are past core_data";
        return false;
    }
    out.mips.emplace_back(core.data.begin() + static_cast<std::ptrdiff_t>(at), core.data.begin() + static_cast<std::ptrdiff_t>(at + n0));
    if (n1 != 0) out.mips.emplace_back(core.data.begin() + static_cast<std::ptrdiff_t>(at + n0), core.data.begin() + static_cast<std::ptrdiff_t>(at + n0 + n1));
    // mip 2: the gs_ram entry at the mips' page (T8, a quarter of the size)
    if (t.levels >= 3) {
        const std::size_t off = static_cast<std::size_t>(t.mips) * 256, mw = w / 4, mh = h / 4;
        bool found = false;
        for (const GsRamEntry& e : core.gs_ram_table) {
            if (e.offset != off || e.psm != 0x13 || e.width != mw || e.height != mh || off + mw * mh > core.gs_ram.size()) continue;
            out.mips.emplace_back(core.gs_ram.begin() + static_cast<std::ptrdiff_t>(off), core.gs_ram.begin() + static_cast<std::ptrdiff_t>(off + mw * mh));
            found = true;
            break;
        }
        (void)found;  // (none of a quarter size there -- level 11's moby texture 118, 64x64, has an 8x8 one --: mips 0 and 1 only)
    }
    return true;
}

bool decode_bank_texture(const LevelCore& core, TextureKind kind, std::size_t index, Texture& out, std::string& error) {
    out = Texture{};
    const bool particle = kind == TextureKind::Particle;
    const std::size_t field = particle ? 0x50 : 0x58;
    const std::uint32_t n = u32(core.index, field), at = u32(core.index, field + 4);
    if (index >= n) {
        error = "no such texture";
        return false;
    }
    const std::size_t e = at + 16 * index;
    const std::size_t bank = particle ? core.particle_bank : core.effect_bank;
    const std::size_t pal = bank + u32(core.index, e), tx = bank + u32(core.index, e + (particle ? 8 : 4));
    const std::int32_t w = static_cast<std::int32_t>(u32(core.index, e + (particle ? 12 : 8)));
    const std::int32_t h = particle ? w : static_cast<std::int32_t>(u32(core.index, e + 12));
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024 || pal + 1024 > core.data.size() || tx + static_cast<std::size_t>(w * h) > core.data.size()) {
        error = "a particle's or effect's texture is odd";
        return false;
    }
    out.width = static_cast<std::uint16_t>(w);
    out.height = static_cast<std::uint16_t>(h);
    for (std::uint32_t i = 0; i < 256; ++i) {
        const std::uint32_t j = (i & 0xe7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1);
        std::memcpy(&out.palette[i], core.data.data() + pal + 4 * j, 4);
    }
    out.mips.emplace_back(core.data.begin() + static_cast<std::ptrdiff_t>(tx), core.data.begin() + static_cast<std::ptrdiff_t>(tx + static_cast<std::size_t>(w * h)));
    return true;
}

}  // namespace rac2::formats
