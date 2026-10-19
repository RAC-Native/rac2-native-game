// A level's code overlay ("ratchet executable"): {dest, size, type, entry} headers (16 bytes), each followed
// by `size` bytes (type 1: bytes to copy; type 8: zeroes, stored too), up to an empty header. On Going
// Commando every overlay has seven: .lit (0x1a7c80), .bss, .data, lvl.vtbl, lvl.camvtbl, lvl.sndvtbl, .text.
// Spec: docs/formats/disc.md.
#pragma once

#include <cstdint>
#include <vector>

namespace rac2::formats {

struct ExeSection {
    std::uint32_t dest = 0;
    std::uint32_t type = 0;  // 1 bytes, 8 zeroes
    std::uint32_t offset = 0;  // of the bytes in the overlay
    std::uint32_t size = 0;
};

struct RatchetExe {
    std::uint32_t entry = 0;
    std::vector<ExeSection> sections;
};

bool parse_ratchet_exe(const std::uint8_t* b, std::size_t n, RatchetExe& out);

}  // namespace rac2::formats
