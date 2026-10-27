// See tie_class.h.
#include <formats/tie_class.h>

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
// ITOF0 / ITOF12 of an s16 (V4-16 signed unpacked, then converted)
std::uint32_t itof0(std::int16_t v) { return f32(static_cast<float>(v)); }
std::uint32_t itof12(std::int16_t v) { return f32(static_cast<float>(v) * (1.0f / 4096.0f)); }

bool decode_packet(const std::vector<std::uint8_t>& b, std::size_t table, std::size_t entry, TieClassPacket& out, std::string& error) {
    const std::size_t e = table + entry * 16;
    const std::size_t d = table + static_cast<std::size_t>(rd<std::int32_t>(b, e));
    const std::uint32_t vert_ofs = rd<std::uint8_t>(b, e + 8), vert_size = rd<std::uint8_t>(b, e + 9);
    if (d + 0x2c > b.size() || d + (vert_ofs + vert_size) * 16 > b.size()) {
        error = "a tie packet past the data";
        return false;
    }
    // the unpack header (0x20): +3 the strips, +4..7 the lists' end markers (0: no such list)
    const std::uint8_t nstrips = b[d + 0x23];
    if (d + 0x2c + 4u * nstrips > b.size()) {  // (the strips' table: 4 bytes a strip)
        error = "a tie packet's strips past the data";
        return false;
    }
    const std::uint8_t marker[4] = {b[d + 0x24], b[d + 0x25], b[d + 0x26], b[d + 0x27]};
    // the vertices: singles and duals two quadwords (s16 x y z slot, s t q slot2), morphing ones three (x y z slot, the delta,
    // s t q slot2); each list up to the vertex whose slot is its marker, plus those the program's pipelined loop has loaded
    // then (3 singles, 2 duals)
    constexpr std::uint32_t kSize[4] = {16, 16, 24, 24}, kInFlight[4] = {3, 2, 0, 0};
    const std::size_t v0 = d + vert_ofs * 16, v1 = v0 + vert_size * 16;
    std::size_t v = v0;
    for (int l = 0; l < 4; ++l) {
        if (l > 0 && marker[l] == 0) continue;
        std::uint32_t n = 0;
        for (;;) {
            if (v + kSize[l] > v1) {
                error = "a tie packet's vertex list does not end";
                return false;
            }
            const std::int16_t slot = rd<std::int16_t>(b, v + 6);
            v += kSize[l];
            ++n;
            if (slot == marker[l]) break;
        }
        n += kInFlight[l];
        v += kInFlight[l] * kSize[l];
        out.count[static_cast<std::size_t>(l)] = n;
    }
    v = v0;
    for (int l = 0; l < 4; ++l)
        for (std::uint32_t i = 0; i < out.count[static_cast<std::size_t>(l)]; ++i, v += kSize[l]) {
            if (v + kSize[l] > b.size()) {
                error = "a tie packet's vertices past the data";
                return false;
            }
            TieClassVertex x;
            for (int k = 0; k < 4; ++k) x.pos[k] = itof0(rd<std::int16_t>(b, v + 2 * k));
            const std::size_t s = v + (l >= 2 ? 16 : 8);
            if (l >= 2)
                for (int k = 0; k < 4; ++k) x.delta[k] = itof0(rd<std::int16_t>(b, v + 8 + 2 * k));
            for (int k = 0; k < 3; ++k) x.stq[k] = itof12(rd<std::int16_t>(b, s + 2 * k));
            x.stq[3] = itof0(rd<std::int16_t>(b, s + 6));
            x.morph = l >= 2 ? 1 : 0;
            out.verts.push_back(x);
        }
    // the slots: GS packet quadword -> vertex (a dual's second slot too); a slot several vertices write (a small packet's
    // padding repeats one) is the last's, as the program writes them in the lists' order
    std::map<std::int32_t, std::uint16_t> at;
    for (std::size_t i = 0; i < out.verts.size(); ++i) {
        float p, q;
        std::memcpy(&p, &out.verts[i].pos[3], 4);
        std::memcpy(&q, &out.verts[i].stq[3], 4);
        at[static_cast<std::int32_t>(p)] = static_cast<std::uint16_t>(i);
        if (q != 0.0f && q != p) at[static_cast<std::int32_t>(q)] = static_cast<std::uint16_t>(i);
    }
    // the textures: the first ad-gif at the packet's start (+0x10: its source, 0x50 bytes a texture), then one at each
    // destination (+0x00) with the next source
    std::int32_t dest[4], src[4];
    for (int k = 0; k < 4; ++k) {
        dest[k] = rd<std::int32_t>(b, d + 4 * static_cast<std::size_t>(k));
        src[k] = rd<std::int32_t>(b, d + 0x10 + 4 * static_cast<std::size_t>(k));
    }
    for (std::uint32_t k = 0; k < nstrips; ++k) {
        const std::size_t r = d + 0x2c + 4 * k;
        TieClassStrip s;
        const std::uint32_t nv = b[r];
        s.tag = b[r + 2];
        int tex = 0;
        for (int j = 0; j < 3; ++j)
            if (dest[j] != 0 && dest[j] < s.tag) tex = j + 1;
        s.texture = static_cast<std::uint8_t>(src[tex] / 0x50);
        for (std::uint32_t i = 0; i < nv; ++i) {
            auto it = at.find(static_cast<std::int32_t>(s.tag + 1 + 3 * i));
            if (it == at.end()) {
                error = "a tie strip's vertex has no vertex";
                return false;
            }
            s.vidx.push_back(it->second);
        }
        out.strips.push_back(std::move(s));
    }
    return true;
}

}  // namespace

bool decode_tie_class(const LevelCore& core, const ClassRecord& c, TieClass& out, std::string& error) {
    out = TieClass{};
    out.id = c.id;
    out.textures = c.textures;
    if (c.offset == 0) return true;  // (no data in this level)
    const auto& b = core.data;
    const std::size_t o = c.offset;
    if (o + 0x80 > b.size()) {
        error = "a tie class past core_data";
        return false;
    }
    out.near_dist = rd<float>(b, o + 0x10);
    out.mid_dist = rd<float>(b, o + 0x14);
    out.far_dist = rd<float>(b, o + 0x18);
    out.scale = rd<float>(b, o + 0x40);
    for (int k = 0; k < 4; ++k) out.bsphere[static_cast<std::size_t>(k)] = rd<float>(b, o + 0x50 + 4 * static_cast<std::size_t>(k));
    for (int lod = 0; lod < 3; ++lod) {
        const std::int32_t table = rd<std::int32_t>(b, o + 4 * static_cast<std::size_t>(lod));
        const std::uint8_t n = b[o + 0x0c + static_cast<std::size_t>(lod)];
        for (std::uint8_t k = 0; k < n; ++k) {
            TieClassPacket p;
            if (!decode_packet(b, o + static_cast<std::size_t>(table), k, p, error)) return false;
            out.lods[static_cast<std::size_t>(lod)].push_back(std::move(p));
        }
    }
    return true;
}

}  // namespace rac2::formats
