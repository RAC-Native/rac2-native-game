// The ISO 9660 file system of the player's disc image: the file table (name -> first sector, size).
// Spec: ECMA-119. Our own reader. Host code: no game decision here.
#pragma once

#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace rac2::formats {

inline constexpr std::uint32_t kSector = 2048;

struct IsoFile {
    std::uint32_t lba = 0;
    std::uint32_t size = 0;
};

class Iso {
public:
    ~Iso();
    // Opens the image and reads its directory tree. False (and error() says why) when it is not ISO 9660.
    bool open(const std::string& path);
    const std::string& error() const { return error_; }
    // Files by path, upper case, '/' separated, without the ";1" version ("G/LEVEL1.WAD").
    const std::map<std::string, IsoFile>& files() const { return files_; }
    const IsoFile* find(const std::string& name) const;
    // `bytes` bytes from sector `lba` (short at the end of the image).
    bool read(std::uint32_t lba, std::uint64_t bytes, std::vector<std::uint8_t>& out) const;
    bool read_file(const std::string& name, std::vector<std::uint8_t>& out) const;
    std::uint64_t image_size() const { return size_; }

private:
    bool walk(std::uint32_t lba, std::uint32_t size, const std::string& prefix, int depth);
    std::FILE* f_ = nullptr;
    std::uint64_t size_ = 0;
    std::map<std::string, IsoFile> files_;
    std::string error_;
};

}  // namespace rac2::formats
