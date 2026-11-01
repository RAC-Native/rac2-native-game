// See sky.h.
#include <formats/sky.h>

#include <cstdio>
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

bool decode_sky(const LevelCore& core, Sky& out, std::string& error) {
    out = Sky{};
    const auto& b = core.data;
    const std::size_t s = core.sky;
    if (s == 0 || s + 0x40 > b.size()) {
        error = "the level has no sky";
        return false;
    }
    // the header: the colour, clear screen, shells, sprites (2), textures, effects, then the texture table, the texels' base,
    // the effects, the sprites, the shells (8)
    std::memcpy(out.colour.data(), b.data() + s, 4);
    out.clear_screen = rd<std::int16_t>(b, s + 4);
    const std::int16_t nshells = rd<std::int16_t>(b, s + 6), ntex = rd<std::int16_t>(b, s + 0xc);
    const std::size_t defs = s + rd<std::uint32_t>(b, s + 0x10), data = s + rd<std::uint32_t>(b, s + 0x14);
    if (nshells < 0 || nshells > 8 || ntex < 0 || ntex > 64) {
        error = "the sky's header is odd";
        return false;
    }
    // the textures: (palette, texels: from the texels' base), width, height; T8, the palette CT32 in CSM1's order
    for (std::int16_t k = 0; k < ntex; ++k) {
        const std::size_t e = defs + 16 * static_cast<std::size_t>(k);
        const std::size_t pal = data + rd<std::uint32_t>(b, e), tx = data + rd<std::uint32_t>(b, e + 4);
        const std::uint32_t w = rd<std::uint32_t>(b, e + 8), h = rd<std::uint32_t>(b, e + 12);
        if (w == 0 || h == 0 || w > 1024 || h > 1024 || pal + 1024 > b.size() || tx + w * h > b.size()) {
            error = "a sky texture past the data";
            return false;
        }
        Texture t;
        t.width = static_cast<std::uint16_t>(w);
        t.height = static_cast<std::uint16_t>(h);
        for (std::uint32_t i = 0; i < 256; ++i) {
            const std::uint32_t j = (i & 0xe7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1);
            std::memcpy(&t.palette[i], b.data() + pal + 4 * j, 4);
        }
        t.mips.emplace_back(b.begin() + static_cast<std::ptrdiff_t>(tx), b.begin() + static_cast<std::ptrdiff_t>(tx + w * h));
        out.textures.push_back(std::move(t));
    }
    // the shells: a 16-byte header (the clusters, flags), then the clusters (0x20 each): the bounding sphere, the data (from
    // the sky), the vertices, the triangles, then the vertices', s t's and triangles' offsets (in the data)
    for (std::int16_t k = 0; k < nshells; ++k) {
        const std::size_t so = s + rd<std::uint32_t>(b, s + 0x20 + 4 * static_cast<std::size_t>(k));
        SkyShell sh;
        const std::int32_t nc = rd<std::int32_t>(b, so);
        sh.flags = rd<std::uint32_t>(b, so + 4);
        if (nc < 0 || nc > 4096 || so + 0x10 + 0x20 * static_cast<std::size_t>(nc) > b.size()) {
            error = "a sky shell is odd";
            return false;
        }
        for (std::int32_t c = 0; c < nc; ++c) {
            const std::size_t ch = so + 0x10 + 0x20 * static_cast<std::size_t>(c);
            SkyCluster cl;
            for (int i = 0; i < 4; ++i) cl.bsphere[static_cast<std::size_t>(i)] = rd<float>(b, ch + 4 * static_cast<std::size_t>(i));
            const std::size_t d = s + rd<std::uint32_t>(b, ch + 0x10);
            const std::int16_t nv = rd<std::int16_t>(b, ch + 0x14), nt = rd<std::int16_t>(b, ch + 0x16);
            const std::size_t vo = rd<std::uint16_t>(b, ch + 0x18), sto = rd<std::uint16_t>(b, ch + 0x1a), to = rd<std::uint16_t>(b, ch + 0x1c);
            if (nv < 0 || nt < 0 || d + to + 4u * static_cast<std::size_t>(nt) > b.size() || d + sto + 4u * static_cast<std::size_t>(nv) > b.size() ||
                d + vo + 8u * static_cast<std::size_t>(nv) > b.size()) {
                error = "a sky cluster past the data";
                return false;
            }
            for (std::int16_t v = 0; v < nv; ++v) {
                std::array<std::int16_t, 4> x;
                std::memcpy(x.data(), b.data() + d + vo + 8 * static_cast<std::size_t>(v), 8);
                cl.verts.push_back(x);
                std::array<std::int16_t, 2> t;
                std::memcpy(t.data(), b.data() + d + sto + 4 * static_cast<std::size_t>(v), 4);
                cl.st.push_back(t);
            }
            for (std::int16_t t = 0; t < nt; ++t) {
                std::array<std::uint8_t, 4> f;
                std::memcpy(f.data(), b.data() + d + to + 4 * static_cast<std::size_t>(t), 4);
                if (f[0] >= nv || f[1] >= nv || f[2] >= nv) {
                    error = "a sky triangle's index past its vertices";
                    return false;
                }
                cl.tris.push_back(f);
            }
            sh.clusters.push_back(std::move(cl));
        }
        out.shells.push_back(std::move(sh));
    }
    return true;
}

// "MRPS", u32 version (1); the colour, i16 clear screen, 2 zero bytes; u32 textures, each u16 width, u16 height, the palette,
// the texels; u32 shells, each u32 flags, u32 clusters, each bsphere[4], u32 vertices, the vertices (8 bytes) and s t (4
// bytes), u32 triangles (4 bytes each)
bool write_sky(const std::string& path, const Sky& sky, std::string& error) {
    std::vector<std::uint8_t> b;
    auto put = [&](const void* p, std::size_t n) {
        const auto* c = static_cast<const std::uint8_t*>(p);
        b.insert(b.end(), c, c + n);
    };
    auto u32 = [&](std::uint32_t v) { put(&v, 4); };
    put("MRPS", 4);
    u32(1);
    put(sky.colour.data(), 4);
    put(&sky.clear_screen, 2);
    put("\0\0", 2);
    u32(static_cast<std::uint32_t>(sky.textures.size()));
    for (const Texture& t : sky.textures) {
        put(&t.width, 2);
        put(&t.height, 2);
        put(t.palette.data(), 1024);
        put(t.mips[0].data(), t.mips[0].size());
    }
    u32(static_cast<std::uint32_t>(sky.shells.size()));
    for (const SkyShell& sh : sky.shells) {
        u32(sh.flags);
        u32(static_cast<std::uint32_t>(sh.clusters.size()));
        for (const SkyCluster& c : sh.clusters) {
            put(c.bsphere.data(), 16);
            u32(static_cast<std::uint32_t>(c.verts.size()));
            for (std::size_t v = 0; v < c.verts.size(); ++v) {
                put(c.verts[v].data(), 8);
                put(c.st[v].data(), 4);
            }
            u32(static_cast<std::uint32_t>(c.tris.size()));
            for (const auto& f : c.tris) put(f.data(), 4);
        }
    }
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) {
        error = "cannot write " + path;
        return false;
    }
    const bool ok = std::fwrite(b.data(), 1, b.size(), f) == b.size();
    std::fclose(f);
    if (!ok) error = "cannot write " + path;
    return ok;
}

bool read_sky(const std::string& path, Sky& sky, std::string& error) {
    sky = Sky{};
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) {
        error = "cannot read " + path;
        return false;
    }
    std::vector<std::uint8_t> b;
    std::uint8_t buf[65536];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) b.insert(b.end(), buf, buf + n);
    std::fclose(f);
    std::size_t at = 0;
    bool ok = true;
    auto get = [&](void* p, std::size_t n) {
        if (at + n > b.size()) {
            ok = false;
            std::memset(p, 0, n);
            return;
        }
        std::memcpy(p, b.data() + at, n);
        at += n;
    };
    auto u32 = [&]() {
        std::uint32_t v;
        get(&v, 4);
        return v;
    };
    char magic[4];
    get(magic, 4);
    if (std::memcmp(magic, "MRPS", 4) != 0 || u32() != 1) {
        error = path + ": not an MRPS file of this version";
        return false;
    }
    get(sky.colour.data(), 4);
    get(&sky.clear_screen, 2);
    at += 2;
    const std::uint32_t nt = u32();
    for (std::uint32_t k = 0; k < nt && ok && k < 64; ++k) {
        Texture t;
        get(&t.width, 2);
        get(&t.height, 2);
        get(t.palette.data(), 1024);
        std::vector<std::uint8_t> px(static_cast<std::size_t>(t.width) * t.height);
        get(px.data(), px.size());
        t.mips.push_back(std::move(px));
        sky.textures.push_back(std::move(t));
    }
    const std::uint32_t ns = u32();
    for (std::uint32_t k = 0; k < ns && ok && k < 8; ++k) {
        SkyShell sh;
        sh.flags = u32();
        const std::uint32_t nc = u32();
        for (std::uint32_t c = 0; c < nc && ok && c < 4096; ++c) {
            SkyCluster cl;
            get(cl.bsphere.data(), 16);
            const std::uint32_t nv = u32();
            for (std::uint32_t v = 0; v < nv && ok && v < 65536; ++v) {
                std::array<std::int16_t, 4> x;
                std::array<std::int16_t, 2> t;
                get(x.data(), 8);
                get(t.data(), 4);
                cl.verts.push_back(x);
                cl.st.push_back(t);
            }
            const std::uint32_t ntr = u32();
            for (std::uint32_t t = 0; t < ntr && ok && t < 65536; ++t) {
                std::array<std::uint8_t, 4> fc;
                get(fc.data(), 4);
                cl.tris.push_back(fc);
            }
            sh.clusters.push_back(std::move(cl));
        }
        sky.shells.push_back(std::move(sh));
    }
    if (!ok) {
        error = path + ": cut short";
        return false;
    }
    return true;
}

}  // namespace rac2::formats
