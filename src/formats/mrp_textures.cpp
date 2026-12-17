// See mrp_textures.h.
#include <formats/mrp_textures.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace rac2::formats {

namespace {
constexpr std::uint32_t kVersion = 1;
}

bool write_textures(const std::string& path, const std::vector<Texture>& textures, std::string& error) {
    std::vector<std::uint8_t> b;
    auto put = [&](const void* p, std::size_t n) {
        const auto* c = static_cast<const std::uint8_t*>(p);
        b.insert(b.end(), c, c + n);
    };
    put("MRPT", 4);
    const std::uint32_t head[2] = {kVersion, static_cast<std::uint32_t>(textures.size())};
    put(head, sizeof head);
    for (const Texture& t : textures) {
        const std::uint8_t h[8] = {static_cast<std::uint8_t>(t.width), static_cast<std::uint8_t>(t.width >> 8),
                                   static_cast<std::uint8_t>(t.height), static_cast<std::uint8_t>(t.height >> 8),
                                   static_cast<std::uint8_t>(t.mips.size()), 0, 0, 0};
        put(h, sizeof h);
        put(palette_reordered(t.palette).data(), 1024);
        for (const auto& m : t.mips) put(m.data(), m.size());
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

bool read_textures_by_index(const std::string& path, std::vector<Texture>& textures, std::string& error) {
    textures.clear();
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
    auto get = [&](void* p, std::size_t n) {
        if (at + n > b.size()) return false;
        std::memcpy(p, b.data() + at, n);
        at += n;
        return true;
    };
    char magic[4];
    std::uint32_t head[2];
    if (!get(magic, 4) || std::memcmp(magic, "MRPT", 4) != 0 || !get(head, sizeof head) || head[0] != kVersion) {
        error = path + ": not an MRPT file of this version";
        return false;
    }
    for (std::uint32_t i = 0; i < head[1]; ++i) {
        std::uint8_t h[8];
        Texture t;
        if (!get(h, 8) || !get(t.palette.data(), 1024)) {
            error = path + ": cut short";
            return false;
        }
        t.width = static_cast<std::uint16_t>(h[0] | h[1] << 8);
        t.height = static_cast<std::uint16_t>(h[2] | h[3] << 8);
        if (t.width > 4096 || t.height > 4096) {  // (a damaged file: not a 4 GB picture)
            error = path + ": damaged (a texture of " + std::to_string(t.width) + "x" + std::to_string(t.height) + ")";
            return false;
        }
        for (int m = 0; m < h[4]; ++m) {
            std::vector<std::uint8_t> px(static_cast<std::size_t>(t.width >> m) * static_cast<std::size_t>(t.height >> m));
            if (!get(px.data(), px.size())) {
                error = path + ": cut short";
                return false;
            }
            t.mips.push_back(std::move(px));
        }
        textures.push_back(std::move(t));
    }
    return true;
}

bool read_textures(const std::string& path, std::vector<Texture>& textures, std::string& error) {
    const bool ok = read_textures_by_index(path, textures, error);
    for (Texture& t : textures) t.palette = palette_reordered(t.palette);
    return ok;
}

}  // namespace rac2::formats
