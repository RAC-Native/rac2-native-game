// See mrp_textures.h.
#include <formats/mrp_textures.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>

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

namespace {
struct Close {
    void operator()(std::FILE* f) const { std::fclose(f); }
};
using File = std::unique_ptr<std::FILE, Close>;
bool texture_head(std::FILE* f, Texture& t, int& mips) {
    std::uint8_t h[8];
    if (std::fread(h, 1, 8, f) != 8) return false;
    t.width = static_cast<std::uint16_t>(h[0] | h[1] << 8);
    t.height = static_cast<std::uint16_t>(h[2] | h[3] << 8);
    mips = h[4];
    return true;
}
std::size_t mip_bytes(const Texture& t, int m) { return static_cast<std::size_t>(t.width >> m) * static_cast<std::size_t>(t.height >> m); }
}  // namespace

void TextureFile::open(std::string& error) {
    opened_ = true;
    const File f(std::fopen(path_.c_str(), "rb"));
    if (f == nullptr) {
        error = "cannot read " + path_;
        return;
    }
    std::fseek(f.get(), 0, SEEK_END);
    const long end = std::ftell(f.get());
    std::rewind(f.get());
    char magic[4];
    std::uint32_t head[2];
    if (std::fread(magic, 1, 4, f.get()) != 4 || std::memcmp(magic, "MRPT", 4) != 0 || std::fread(head, 1, sizeof head, f.get()) != sizeof head ||
        head[0] != kVersion) {
        error = path_ + ": not an MRPT file of this version";
        return;
    }
    std::uint64_t at = 12;
    for (std::uint32_t i = 0; i < head[1]; ++i) {
        Texture t;
        int mips = 0;
        if (std::fseek(f.get(), static_cast<long>(at), SEEK_SET) != 0 || !texture_head(f.get(), t, mips)) {
            error = path_ + ": cut short";
            return;
        }
        if (t.width > 4096 || t.height > 4096) {  // (a damaged file: not a 4 GB picture)
            error = path_ + ": damaged (a texture of " + std::to_string(t.width) + "x" + std::to_string(t.height) + ")";
            return;
        }
        std::uint64_t next = at + 8 + 1024;
        for (int m = 0; m < mips && m < 32; ++m) next += mip_bytes(t, m);
        if (end < 0 || next > static_cast<std::uint64_t>(end)) {
            error = path_ + ": cut short";
            return;
        }
        places_.push_back(at);
        at = next;
    }
}

const Texture* TextureFile::get(std::size_t index, std::string& error) {
    if (!opened_) open(error);
    if (index >= places_.size()) return nullptr;
    auto& held = held_[index];
    if (held != nullptr) return held.get();
    auto t = std::make_unique<Texture>();
    const File f(std::fopen(path_.c_str(), "rb"));
    int mips = 0;
    bool ok = f != nullptr && std::fseek(f.get(), static_cast<long>(places_[index]), SEEK_SET) == 0 && texture_head(f.get(), *t, mips) &&
              std::fread(t->palette.data(), 1, 1024, f.get()) == 1024;
    for (int m = 0; ok && m < mips && m < 32; ++m) {
        std::vector<std::uint8_t> px(mip_bytes(*t, m));
        ok = std::fread(px.data(), 1, px.size(), f.get()) == px.size();
        t->mips.push_back(std::move(px));
    }
    if (!ok) {  // (the file changed since: no texture, asked again)
        held_.erase(index);
        return nullptr;
    }
    held = std::move(t);
    return held.get();
}

}  // namespace rac2::formats
