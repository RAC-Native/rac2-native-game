#include "native/tie_mesh.h"

#include <algorithm>
#include <cstring>

namespace rac2::native {

using rac::scene::Mesh;
using rac::scene::Surface;
using rac::scene::Vertex;

namespace {

struct Bytes {
    std::span<const uint8_t> b;
    bool good = true;
    template <class T>
    T at(size_t a) {
        T v{};
        if (a > b.size() || sizeof v > b.size() - a) good = false;
        else std::memcpy(&v, b.data() + a, sizeof v);
        return v;
    }
};
float f_of(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
size_t padded(size_t n) { return (n + 3) & ~size_t{3}; }

}  // namespace

// A detail's recipes are at the class' +0x34 plus its halfword at +0x2a: 32 bytes of block sizes in quadwords (0 ends them), then the
// blocks. A block starts with halfwords: the bytes of its six lists -- copies, (a+b)/2, (a+3b)/4, (2a+b+c)/4, (a+b+c+d)/4, zeros -- and the
// quadwords it writes; then the lists (the offsets in them in bytes of 4-byte colours)
bool read_tie_colours(std::span<const uint8_t> data, size_t cls, size_t base, const formats::TieClass& c, TieColours& out) {
    Bytes in{data};
    out = {};
    out.count = in.at<uint16_t>(cls + 0x38);
    if (out.count > kSpecialColour + 1u) return false;
    std::map<TieMix, uint32_t> index;
    for (size_t lod = 0; lod < 3; ++lod) {
        size_t want = 0;
        for (const auto& p : c.lods[lod]) want += padded(p.verts.size());
        if (want == 0) continue;
        std::vector<uint32_t>& words = out.words[lod];
        constexpr uint32_t kUnset = ~0u;
        const size_t table = base + in.at<uint32_t>(cls + 0x34) + in.at<uint16_t>(cls + 0x2a + 2 * lod);
        size_t block = table + 32;
        for (size_t s = 0; s < 32; ++s) {
            const uint32_t size = in.at<uint8_t>(table + s);
            if (size == 0) break;
            std::array<uint16_t, 7> h;
            for (size_t i = 0; i < h.size(); ++i) h[i] = in.at<uint16_t>(block + 2 * i);
            size_t at = block + 16;
            block += static_cast<size_t>(size) * 16;
            const size_t from = words.size();
            words.resize(from + static_cast<size_t>(h[6]) * 4, kUnset);
            bool good = true;
            const auto put = [&](std::array<uint32_t, 4> of, size_t word) {
                TieMix m;
                for (size_t i = 0; i < 4; ++i) {
                    good = good && (of[i] < out.count || of[i] == kSpecialColour || of[i] == kNoColour);
                    m.of[i] = static_cast<uint16_t>(of[i]);
                }
                std::sort(m.of.begin(), m.of.end());
                const auto [it, fresh] = index.insert({m, static_cast<uint32_t>(out.mixes.size())});
                if (fresh) out.mixes.push_back(m);
                if (from + word < words.size()) words[from + word] = it->second;
                else good = false;
            };
            for (size_t end = at + h[0]; at < end; at += 4) {
                const uint32_t a = in.at<uint16_t>(at) / 4u;
                put({a, a, a, a}, in.at<uint16_t>(at + 2) / 4u);
            }
            for (size_t end = at + h[1]; at < end; at += 4) {
                const uint32_t w = in.at<uint32_t>(at), a = w >> 23, b = w >> 14 & 511;
                put({a, a, b, b}, (w & 0x3ffc) / 4);
            }
            for (size_t end = at + h[2]; at < end; at += 4) {
                const uint32_t w = in.at<uint32_t>(at), a = w >> 14 & 511, b = w >> 23;
                put({a, a, a, b}, (w & 0x3ffc) / 4);
            }
            for (size_t end = at + h[3]; at < end; at += 8) {
                const uint32_t a = in.at<uint16_t>(at) / 4u;
                put({a, a, in.at<uint16_t>(at + 2) / 4u, in.at<uint16_t>(at + 4) / 4u}, in.at<uint16_t>(at + 6) / 4u);
            }
            for (size_t end = at + h[4]; at < end; at += 8) {
                const uint32_t w = in.at<uint32_t>(at);
                put({w >> 2 & 511, w >> 11 & 511, w >> 20 & 511, in.at<uint16_t>(at + 4) / 4u}, in.at<uint16_t>(at + 6) / 4u);
            }
            for (size_t end = at + h[5]; at < end; at += 2) put({kNoColour, kNoColour, kNoColour, kNoColour}, in.at<uint16_t>(at) / 4u);
            if (!good || at > block) return false;
        }
        if (words.size() != want || std::find(words.begin(), words.end(), kUnset) != words.end()) return false;
    }
    return in.good;
}

uint32_t mixed(const TieMix& m, std::span<const uint32_t> own, const uint32_t* special) {
    uint32_t even = 0, odd = 0;  // (two channels each, sixteen bits apart)
    for (const uint16_t i : m.of) {
        const uint32_t c = i == kSpecialColour && special != nullptr ? *special : i < own.size() ? own[i] : 0;
        even += c & 0x00ff00ff;
        odd += c >> 8 & 0x00ff00ff;
    }
    return (even >> 2 & 0x00ff00ff) | (odd >> 2 & 0x00ff00ff) << 8;
}

void MeshBuilder::set_textures(const std::vector<formats::Texture>& all) {
    std::map<std::pair<uint32_t, uint32_t>, int> by_size;
    layers.assign(all.size(), {});
    for (size_t i = 0; i < all.size(); ++i) {
        const formats::Texture& t = all[i];
        if (t.width == 0 || t.height == 0 || t.mips.empty() || t.mips[0].size() < static_cast<size_t>(t.width) * t.height) continue;
        const auto [it, fresh] = by_size.insert({{t.width, t.height}, static_cast<int>(arrays.size())});
        if (fresh) arrays.push_back({t.width, t.height, {}});
        Array& a = arrays[static_cast<size_t>(it->second)];
        // (an alpha of 0x78 is over the alpha test whatever the sampling mixes; the palette is in the indices' order)
        const bool opaque = std::all_of(t.mips[0].begin(), t.mips[0].end(), [&](uint8_t q) { return t.palette[q] >> 24 >= 0x78; });
        layers[i] = {it->second, static_cast<uint32_t>(a.textures.size()), opaque};
        a.textures.push_back(static_cast<uint32_t>(i));
    }
}

Mesh::Span MeshBuilder::end_part() {
    Mesh::Span s{static_cast<uint32_t>(ranges.size()), 0};
    for (const auto& [key, v] : part_) {
        const auto [array, clamp, opaque] = key;
        const auto [it, fresh] = texture_of_.insert({{array, clamp}, static_cast<uint16_t>(textures.size())});
        if (fresh) textures.push_back({array, clamp});
        ranges.push_back({static_cast<uint32_t>(indices.size()), static_cast<uint32_t>(v.size()), 0, it->second, opaque ? Surface::Opaque : Surface::Cutout, true});
        indices.insert(indices.end(), v.begin(), v.end());
        ++s.count;
    }
    part_.clear();
    return s;
}

bool MeshBuilder::add_tie(const formats::TieClass& c, const TieColours& colours, const std::array<uint8_t, 16>& clamp, Mesh& out) {
    out = {};
    for (size_t lod = 0; lod < 3; ++lod) {
        size_t word = 0;
        for (const formats::TieClassPacket& p : c.lods[lod]) {
            if (word + p.verts.size() > colours.words[lod].size()) return false;
            std::map<std::pair<uint16_t, uint32_t>, uint32_t> made;  // (the packet's vertex, the layer)
            for (const formats::TieClassStrip& s : p.strips) {
                const uint8_t texture = s.texture < c.textures.size() ? c.textures[s.texture] : uint8_t{0xff};
                const Layer l = texture < layers.size() ? layers[texture] : Layer{};
                if (l.array < 0) continue;
                const auto vertex = [&](uint16_t i) {
                    const auto [it, fresh] = made.insert({{i, l.layer}, static_cast<uint32_t>(vertices.size())});
                    if (!fresh) return it->second;
                    const formats::TieClassVertex& k = p.verts[i];
                    // (the packet's are in 1024ths of the class's scale: what its placement places)
                    const float unit = c.scale / 1024.0f;
                    const auto of = [&](const auto& p3) { return rac::scene::Vec3{f_of(p3[0]) * unit, f_of(p3[1]) * unit, f_of(p3[2]) * unit}; };
                    const rac::scene::Vec3 pos = of(k.pos);
                    Vertex v;
                    v.pos = pos;
                    if (k.morph != 0) {  // (the program's: pos * how far it has gone + delta)
                        v.pos = of(k.delta);
                        v.morph = pos;
                    }
                    float q = f_of(k.stq[2]);
                    if (q == 0.0f) q = 1.0f;
                    v.u = f_of(k.stq[0]) / q;
                    v.v = f_of(k.stq[1]) / q;
                    v.colours = rac::scene::vertex_colour(colours.words[lod][word + i]);
                    v.layer = l.layer;
                    vertices.push_back(v);
                    return it->second;
                };
                std::vector<uint32_t>& to = part_[{l.array, s.texture < clamp.size() ? clamp[s.texture] : 0, l.opaque}];
                for (size_t i = 2; i < s.vidx.size(); ++i) {
                    const uint16_t a = s.vidx[i - 2], b = s.vidx[i - 1], d = s.vidx[i];
                    if (a == b || b == d || a == d) continue;
                    if (a >= p.verts.size() || b >= p.verts.size() || d >= p.verts.size()) return false;
                    to.insert(to.end(), {vertex(a), vertex(b), vertex(d)});
                }
            }
            word += padded(p.verts.size());
        }
        out.part[lod] = end_part();
    }
    return true;
}

}  // namespace rac2::native
