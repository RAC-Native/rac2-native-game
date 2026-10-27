// See shrub_class.h.
#include <formats/shrub_class.h>

#include <cstring>
#include <map>

namespace rac2::formats {

namespace {

template <typename T>
T rd(const std::vector<std::uint8_t>& b, std::size_t at) {
    T v{};
    if (at + sizeof(T) <= b.size()) std::memcpy(&v, b.data() + at, sizeof(T));
    return v;
}
std::uint32_t f32(float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

bool decode_packet(const std::vector<std::uint8_t>& b, std::size_t pk, TieClassPacket& out, std::vector<std::uint64_t>& tex0, std::string& error) {
    // the header: texture prims, GIF tags, vertices, the vertices' quadword
    const std::int32_t ntex = rd<std::int32_t>(b, pk), ntags = rd<std::int32_t>(b, pk + 4), n = rd<std::int32_t>(b, pk + 8),
                       vq = rd<std::int32_t>(b, pk + 12);
    if (ntex < 0 || ntags < 0 || n <= 0 || ntex > 16 || ntags > 256 || n > 512) {
        error = "a shrub packet's header is odd";
        return false;
    }
    // the vertices: a VIF code pair (STMOD, UNPACK V4-16), array A (s16 x y z slot), the next pair, array B (s16 s t q, the
    // colour's index)
    const std::size_t a = pk + static_cast<std::size_t>(vq) * 16 + 8, bb = a + static_cast<std::size_t>(n) * 8 + 8;
    if (bb + static_cast<std::size_t>(n) * 8 > b.size()) {
        error = "a shrub packet past the data";
        return false;
    }
    std::map<std::int32_t, std::uint16_t> at;
    for (std::int32_t j = 0; j < n; ++j) {
        TieClassVertex x;
        for (int k = 0; k < 4; ++k) x.pos[k] = f32(static_cast<float>(rd<std::int16_t>(b, a + 8 * static_cast<std::size_t>(j) + 2 * static_cast<std::size_t>(k))));
        for (int k = 0; k < 3; ++k)
            x.stq[k] = f32(static_cast<float>(rd<std::int16_t>(b, bb + 8 * static_cast<std::size_t>(j) + 2 * static_cast<std::size_t>(k))) * (1.0f / 4096.0f));
        x.stq[3] = static_cast<std::uint32_t>(static_cast<std::int32_t>(rd<std::int16_t>(b, bb + 8 * static_cast<std::size_t>(j) + 6)));
        at[rd<std::int16_t>(b, a + 8 * static_cast<std::size_t>(j) + 6)] = static_cast<std::uint16_t>(j);  // (the last writer's)
        out.verts.push_back(x);
    }
    out.count[0] = static_cast<std::uint32_t>(n);
    // the texture prims (0x40 bytes each, after the tags): +0x0c the GS packet quadword they go to, +0x30 TEX0
    const std::size_t tp = pk + 0x10 + 16 * static_cast<std::size_t>(ntags);
    std::vector<std::int32_t> tex_at;
    for (std::int32_t k = 0; k < ntex; ++k) {
        tex_at.push_back(rd<std::int32_t>(b, tp + 0x40 * static_cast<std::size_t>(k) + 0x0c));
        tex0.push_back(rd<std::uint64_t>(b, tp + 0x40 * static_cast<std::size_t>(k) + 0x30));
    }
    // the strips: a GIF tag (12 bytes, then the GS packet quadword it goes to); vertex i at slot tag + 1 + 3i
    for (std::int32_t k = 0; k < ntags; ++k) {
        const std::size_t t = pk + 0x10 + 16 * static_cast<std::size_t>(k);
        const std::uint32_t nloop = rd<std::uint32_t>(b, t) & 0x7fff;
        TieClassStrip s;
        const std::int32_t ofs = rd<std::int32_t>(b, t + 12);
        s.tag = static_cast<std::uint16_t>(ofs);
        std::uint8_t tex = 0;
        for (std::size_t i = 0; i < tex_at.size(); ++i)
            if (tex_at[i] < ofs) tex = static_cast<std::uint8_t>(i);
        s.texture = tex;
        for (std::uint32_t i = 0; i < nloop; ++i) {
            auto it = at.find(static_cast<std::int32_t>(ofs + 1 + 3 * static_cast<std::int32_t>(i)));
            if (it == at.end()) {
                error = "a shrub strip's vertex has no vertex";
                return false;
            }
            s.vidx.push_back(it->second);
        }
        out.strips.push_back(std::move(s));
    }
    return true;
}

}  // namespace

bool decode_shrub_class(const LevelCore& core, const ClassRecord& c, ShrubClass& out, std::string& error) {
    out = ShrubClass{};
    out.id = c.id;
    out.textures = c.textures;
    if (c.offset == 0) return true;
    const auto& b = core.data;
    const std::size_t o = c.offset;
    if (o + 0x40 > b.size()) {
        error = "a shrub class past core_data";
        return false;
    }
    for (int k = 0; k < 4; ++k) out.bsphere[static_cast<std::size_t>(k)] = rd<float>(b, o + 4 * static_cast<std::size_t>(k));
    out.mip_distance = rd<float>(b, o + 0x10);
    out.scale = rd<float>(b, o + 0x20);
    const std::int16_t np = rd<std::int16_t>(b, o + 0x28);
    for (std::int16_t k = 0; k < np; ++k) {
        const std::int32_t po = rd<std::int32_t>(b, o + 0x40 + 8 * static_cast<std::size_t>(k));
        TieClassPacket p;
        std::vector<std::uint64_t> t0;
        if (!decode_packet(b, o + 0x10 + static_cast<std::size_t>(po), p, t0, error)) return false;
        out.packets.push_back(std::move(p));
        out.tex0.push_back(std::move(t0));
    }
    return true;
}

}  // namespace rac2::formats
