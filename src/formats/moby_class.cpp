// See moby_class.h.
#include <formats/moby_class.h>
#include <formats/wad_lz.h>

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

namespace {

// the packets of the table at `o + table` (high, low, metal counts)
bool decode_packets(const std::vector<std::uint8_t>& b, std::size_t o, std::size_t table, MobyClass& out, std::string& error) {
    const std::uint32_t n = static_cast<std::uint32_t>(out.high_count) + out.low_count + out.metal_count;
    for (std::uint32_t k = 0; k < n; ++k) {
        // an entry (16 bytes): the VIF list (offset, quadwords, the textures' UNPACK offset), the vertex data (offset,
        // quadwords), ..., the vertices sent to VU1
        const std::size_t e = o + table + 16 * k;
        const std::uint32_t vo = rd<std::uint32_t>(b, e), vq = rd<std::uint16_t>(b, e + 4), dq = e + 12 < b.size() ? b[e + 12] : 0;
        const std::uint32_t d = rd<std::uint32_t>(b, e + 8);
        if (e + 16 > b.size() || o + vo + 16u * vq > b.size() || o + d + 16u * dq > b.size()) {
            error = "a moby packet past its data";
            return false;
        }
        MobyPacket p;
        p.lod = k < out.high_count ? 0 : k < out.high_count + out.low_count ? 1 : 2;
        p.vif.assign(b.begin() + static_cast<std::ptrdiff_t>(o + vo), b.begin() + static_cast<std::ptrdiff_t>(o + vo + 16u * vq));
        p.tex_unpack = rd<std::uint16_t>(b, e + 6);
        p.vdata.assign(b.begin() + static_cast<std::ptrdiff_t>(o + d), b.begin() + static_cast<std::ptrdiff_t>(o + d + 16u * dq));
        p.transfer_count = b[e + 15];
        out.packets.push_back(std::move(p));
    }
    return true;
}

}  // namespace

bool decode_moby_class_at(const std::vector<std::uint8_t>& b, std::size_t o, MobyClass& out, std::string& error) {
    if (o + 0x48 > b.size()) {
        error = "a moby class past its data";
        return false;
    }
    // the header: +0 the packet table, +4 high / low / metal counts, +8 the joints, +0x24 the scale, +0x30 the bounding sphere
    const std::int32_t table = rd<std::int32_t>(b, o);
    if (table <= 0) return true;  // (another layout: the hero's, its gadgets')
    out.high_count = b[o + 4];
    out.low_count = b[o + 5];
    out.metal_count = b[o + 6];
    out.joint_count = b[o + 8];
    out.scale = rd<float>(b, o + 0x24);
    for (int k = 0; k < 4; ++k) out.bsphere[static_cast<std::size_t>(k)] = rd<float>(b, o + 0x30 + 4 * static_cast<std::size_t>(k));
    if (!decode_packets(b, o, static_cast<std::size_t>(table), out, error)) return false;
    out.decoded = true;
    return true;
}

bool decode_moby_class(const LevelCore& core, const ClassRecord& c, MobyClass& out, std::string& error) {
    out = MobyClass{};
    out.id = c.id;
    out.textures = c.textures;
    if (c.offset == 0) return true;
    return decode_moby_class_at(core.data, c.offset, out, error);
}

bool decode_armor_mesh(const std::vector<std::uint8_t>& b, MobyClass& out, std::string& error) {
    if (b.size() < 16) {
        error = "an armor mesh too short";
        return false;
    }
    out.high_count = b[0];
    out.low_count = b[1];
    out.metal_count = b[2];
    if (!decode_packets(b, 0, rd<std::uint32_t>(b, 4), out, error)) return false;
    out.decoded = true;
    return true;
}

namespace {

// a list of PIF2 images: u32 count, its offsets, then each: "PIF2", a hash, width, height, PSM (0x13), 0, 0, mips; the
// palette (256 CT32 colours in CSM1's order), the texels
bool read_pifs(const std::vector<std::uint8_t>& b, std::vector<Texture>& out, std::string& error) {
    const std::uint32_t n = rd<std::uint32_t>(b, 0);
    if (n > 64) {
        error = "an armor's texture list is odd";
        return false;
    }
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::size_t o = rd<std::uint32_t>(b, 4 + 4 * static_cast<std::size_t>(i));
        Texture t;
        const std::uint32_t w = rd<std::uint32_t>(b, o + 8), h = rd<std::uint32_t>(b, o + 12), psm = rd<std::uint32_t>(b, o + 16);
        if (o + 0x20 + 1024 > b.size() || std::memcmp(b.data() + o, "2FIP", 4) != 0 || psm != 0x13 || w == 0 || h == 0 || w > 1024 || h > 1024 || o + 0x20 + 1024 + w * h > b.size()) {
            error = "an armor texture is not a T8 PIF2";
            return false;
        }
        t.width = static_cast<std::uint16_t>(w);
        t.height = static_cast<std::uint16_t>(h);
        for (std::uint32_t c = 0; c < 256; ++c) {
            const std::uint32_t j = (c & 0xe7) | ((c & 0x08) << 1) | ((c & 0x10) >> 1);
            std::memcpy(&t.palette[c], b.data() + o + 0x20 + 4 * j, 4);
        }
        t.mips.emplace_back(b.begin() + static_cast<std::ptrdiff_t>(o + 0x20 + 1024), b.begin() + static_cast<std::ptrdiff_t>(o + 0x20 + 1024 + w * h));
        out.push_back(std::move(t));
    }
    return true;
}

std::vector<std::uint8_t> sectors(const Iso& iso, const IsoFile& f, std::uint32_t s, std::uint32_t n) {
    std::vector<std::uint8_t> b;
    const std::uint64_t bytes = static_cast<std::uint64_t>(n) * kSector;  // (in 64 bits: no wrap)
    if (static_cast<std::uint64_t>(s) + n > (static_cast<std::uint64_t>(f.size) + kSector - 1) / kSector || !iso.read(f.lba + s, bytes, b) ||
        b.size() != bytes)
        b.clear();
    return b;
}

}  // namespace

bool read_armors(const Iso& iso, std::vector<Armor>& out, std::string& error) {
    out.clear();
    const IsoFile* f = iso.find("G/ARMOR.WAD");
    if (f == nullptr) {
        error = "G/ARMOR.WAD is not on the disc";
        return false;
    }
    std::vector<std::uint8_t> head;
    if (!iso.read(f->lba, kSector, head)) {
        error = "G/ARMOR.WAD could not be read";
        return false;
    }
    // the header: its size (0xf8), its sector, then per armor (mesh sectors, textures sectors), each (first, count)
    const std::uint32_t n = (rd<std::uint32_t>(head, 0) - 8) / 16;
    for (std::uint32_t k = 0; k < n; ++k) {
        const std::size_t e = 8 + 16 * static_cast<std::size_t>(k);
        Armor a;
        const auto mesh = sectors(iso, *f, rd<std::uint32_t>(head, e), rd<std::uint32_t>(head, e + 4));
        const auto tex = sectors(iso, *f, rd<std::uint32_t>(head, e + 8), rd<std::uint32_t>(head, e + 12));
        if (mesh.empty() || tex.empty() || !decode_armor_mesh(mesh, a.mesh, error) || !read_pifs(tex, a.textures, error)) {
            if (error.empty()) error = "an armor past ARMOR.WAD";
            error = "armor " + std::to_string(k) + ": " + error;
            return false;
        }
        out.push_back(std::move(a));
    }
    return true;
}

bool read_gadgets(const Iso& iso, std::vector<MobyClass>& out, std::string& error) {
    out.clear();
    const IsoFile* f = iso.find("G/GADGET.WAD");
    if (f == nullptr) {
        error = "G/GADGET.WAD is not on the disc";
        return false;
    }
    std::vector<std::uint8_t> head;
    if (!iso.read(f->lba, kSector, head)) {
        error = "G/GADGET.WAD could not be read";
        return false;
    }
    // the header: its size (0x3c8), its sector, then per gadget (its class id, mesh sectors, other sectors: its animations)
    const std::uint32_t words = rd<std::uint32_t>(head, 0) / 4;
    for (std::uint32_t k = 0; 2 + 5 * k + 5 <= words; ++k) {
        const std::size_t e = 8 + 20 * static_cast<std::size_t>(k);
        const std::uint32_t id = rd<std::uint32_t>(head, e), ms = rd<std::uint32_t>(head, e + 4), mn = rd<std::uint32_t>(head, e + 8);
        if (ms == 0 || mn == 0) continue;
        // the mesh: 16 bytes, then a WAD LZ stream: the class, the level's layout
        const auto mesh = sectors(iso, *f, ms, mn);
        std::vector<std::uint8_t> cls;
        if (mesh.size() < 16 || !is_wad_lz(mesh.data() + 16, mesh.size() - 16) || !wad_lz_decompress(mesh.data() + 16, mesh.size() - 16, cls)) {
            error = "gadget class " + std::to_string(id) + ": its mesh does not decompress";
            return false;
        }
        MobyClass m;
        m.id = id;
        if (!decode_moby_class_at(cls, 0, m, error)) {
            error = "gadget class " + std::to_string(id) + ": " + error;
            return false;
        }
        out.push_back(std::move(m));
    }
    return true;
}

}  // namespace rac2::formats
