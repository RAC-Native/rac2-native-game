// The ISO 9660 file system: see iso9660.h.
#include "iso9660.h"

#include <platform/platform.h>

#include <cstring>

namespace rac2::formats {

namespace {
std::uint32_t le32(const std::uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<std::uint32_t>(p[3]) << 24); }
}  // namespace

Iso::~Iso() {
    if (f_ != nullptr) std::fclose(f_);
}

bool Iso::open(const std::string& path) {
    f_ = platform::open_file(path, "rb");
    if (f_ == nullptr) {
        error_ = "cannot open " + path;
        return false;
    }
    std::fseek(f_, 0, SEEK_END);
    size_ = static_cast<std::uint64_t>(std::ftell(f_));
    std::vector<std::uint8_t> pvd;
    if (!read(16, kSector, pvd) || pvd.size() < kSector || std::memcmp(&pvd[1], "CD001", 5) != 0) {
        error_ = "not an ISO 9660 image";
        return false;
    }
    const std::uint8_t* root = &pvd[156];
    if (!walk(le32(root + 2), le32(root + 10), "", 0)) {
        error_ = "bad directory tree";
        return false;
    }
    return true;
}

bool Iso::walk(std::uint32_t lba, std::uint32_t size, const std::string& prefix, int depth) {
    if (depth > 8) return false;
    std::vector<std::uint8_t> d;
    if (!read(lba, size, d)) return false;
    std::size_t off = 0;
    while (off < d.size()) {
        const std::uint8_t n = d[off];
        if (n == 0) {  // (records do not cross sectors: the rest of this one is padding)
            off = (off / kSector + 1) * kSector;
            continue;
        }
        if (off + n > d.size() || n < 34) return false;
        const std::uint8_t* r = &d[off];
        off += n;
        const std::uint8_t flags = r[25];
        const std::uint8_t name_len = r[32];
        if (33u + name_len > n) return false;  // (a damaged record: its name past its end)
        if (name_len == 1 && (r[33] == 0 || r[33] == 1)) continue;  // . and ..
        std::string name(reinterpret_cast<const char*>(r + 33), name_len);
        if (auto semi = name.find(';'); semi != std::string::npos) name.resize(semi);
        if ((flags & 2) != 0) {
            if (!walk(le32(r + 2), le32(r + 10), prefix + name + "/", depth + 1)) return false;
        } else {
            files_[prefix + name] = IsoFile{le32(r + 2), le32(r + 10)};
        }
    }
    return true;
}

const IsoFile* Iso::find(const std::string& name) const {
    auto it = files_.find(name);
    return it == files_.end() ? nullptr : &it->second;
}

bool Iso::read(std::uint32_t lba, std::uint64_t bytes, std::vector<std::uint8_t>& out) const {
    out.resize(bytes);
    const std::int64_t got = platform::read_at(f_, static_cast<std::uint64_t>(lba) * kSector, out.data(), bytes);
    if (got < 0) return false;
    out.resize(static_cast<std::size_t>(got));
    return true;
}

bool Iso::read_file(const std::string& name, std::vector<std::uint8_t>& out) const {
    const IsoFile* f = find(name);
    if (f == nullptr) return false;
    return read(f->lba, f->size, out) && out.size() == f->size;
}

}  // namespace rac2::formats
