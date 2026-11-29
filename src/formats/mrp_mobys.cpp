// See mrp_mobys.h.
#include <formats/mrp_mobys.h>

#include <cstdio>
#include <cstring>

namespace rac2::formats {

namespace {
constexpr std::uint32_t kVersion = 1;
}

bool write_mobys(const std::string& path, const std::vector<MobyClass>& mobys, std::string& error) {
    std::vector<std::uint8_t> b;
    auto put = [&](const void* p, std::size_t n) {
        const auto* c = static_cast<const std::uint8_t*>(p);
        b.insert(b.end(), c, c + n);
    };
    auto u32 = [&](std::uint32_t v) { put(&v, 4); };
    put("MRPM", 4);
    u32(kVersion);
    u32(static_cast<std::uint32_t>(mobys.size()));
    for (const MobyClass& m : mobys) {
        u32(m.id);
        const std::uint8_t h[8] = {static_cast<std::uint8_t>(m.decoded ? 1 : 0), m.joint_count, m.high_count, m.low_count, m.metal_count, 0, 0, 0};
        put(h, 8);
        put(&m.scale, 4);
        put(m.bsphere.data(), 16);
        put(m.textures.data(), 16);
        u32(static_cast<std::uint32_t>(m.packets.size()));
        for (const MobyPacket& p : m.packets) {
            const std::uint8_t ph[4] = {p.lod, p.transfer_count, static_cast<std::uint8_t>(p.tex_unpack), static_cast<std::uint8_t>(p.tex_unpack >> 8)};
            put(ph, 4);
            u32(static_cast<std::uint32_t>(p.vif.size()));
            put(p.vif.data(), p.vif.size());
            u32(static_cast<std::uint32_t>(p.vdata.size()));
            put(p.vdata.data(), p.vdata.size());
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

bool read_mobys(const std::string& path, std::vector<MobyClass>& mobys, std::string& error) {
    mobys.clear();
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
    if (std::memcmp(magic, "MRPM", 4) != 0 || u32() != kVersion) {
        error = path + ": not an MRPM file of this version";
        return false;
    }
    const std::uint32_t n = u32();
    for (std::uint32_t i = 0; i < n && ok; ++i) {
        MobyClass m;
        m.id = u32();
        std::uint8_t h[8];
        get(h, 8);
        m.decoded = h[0] != 0;
        m.joint_count = h[1];
        m.high_count = h[2];
        m.low_count = h[3];
        m.metal_count = h[4];
        get(&m.scale, 4);
        get(m.bsphere.data(), 16);
        get(m.textures.data(), 16);
        const std::uint32_t np = u32();
        for (std::uint32_t k = 0; k < np && ok; ++k) {
            MobyPacket p;
            std::uint8_t ph[4];
            get(ph, 4);
            p.lod = ph[0];
            p.transfer_count = ph[1];
            p.tex_unpack = static_cast<std::uint16_t>(ph[2] | ph[3] << 8);
            const std::uint32_t nv = u32();
            if (!ok || nv > (1u << 20)) {
                ok = false;
                break;
            }
            p.vif.resize(nv);
            get(p.vif.data(), nv);
            const std::uint32_t nd = u32();
            if (!ok || nd > (1u << 20)) {
                ok = false;
                break;
            }
            p.vdata.resize(nd);
            get(p.vdata.data(), nd);
            m.packets.push_back(std::move(p));
        }
        mobys.push_back(std::move(m));
    }
    if (!ok) {
        error = path + ": cut short";
        return false;
    }
    return true;
}

}  // namespace rac2::formats
