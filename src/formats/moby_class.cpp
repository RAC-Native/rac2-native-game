// See moby_class.h.
#include <formats/moby_class.h>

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

bool decode_moby_class(const LevelCore& core, const ClassRecord& c, MobyClass& out, std::string& error) {
    out = MobyClass{};
    out.id = c.id;
    out.textures = c.textures;
    if (c.offset == 0) return true;
    const auto& b = core.data;
    const std::size_t o = c.offset;
    if (o + 0x48 > b.size()) {
        error = "a moby class past core_data";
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
    const std::uint32_t n = static_cast<std::uint32_t>(out.high_count) + out.low_count + out.metal_count;
    for (std::uint32_t k = 0; k < n; ++k) {
        // an entry (16 bytes): the VIF list (offset, quadwords, the textures' UNPACK offset), the vertex data (offset,
        // quadwords), ..., the vertices sent to VU1
        const std::size_t e = o + static_cast<std::size_t>(table) + 16 * k;
        const std::uint32_t vo = rd<std::uint32_t>(b, e), vq = rd<std::uint16_t>(b, e + 4), dq = b[e + 12];
        const std::uint32_t d = rd<std::uint32_t>(b, e + 8);
        if (e + 16 > b.size() || o + vo + 16u * vq > b.size() || o + d + 16u * dq > b.size()) {
            error = "a moby packet past core_data";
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
    out.decoded = true;
    return true;
}

}  // namespace rac2::formats
