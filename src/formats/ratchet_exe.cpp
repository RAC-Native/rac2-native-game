// A level's code overlay: see ratchet_exe.h.
#include "ratchet_exe.h"

#include <cstring>

namespace rac2::formats {

bool parse_ratchet_exe(const std::uint8_t* b, std::size_t n, RatchetExe& out) {
    out = {};
    std::size_t pos = 0;
    while (pos + 16 <= n) {
        std::uint32_t h[4];
        std::memcpy(h, b + pos, 16);
        if (h[1] == 0 || (h[2] != 1 && h[2] != 8)) break;
        if (pos + 16 + h[1] > n) return false;
        out.entry = h[3];
        out.sections.push_back(ExeSection{h[0], h[2], static_cast<std::uint32_t>(pos + 16), h[1]});
        pos += 16 + h[1];
    }
    return !out.sections.empty();
}

}  // namespace rac2::formats
