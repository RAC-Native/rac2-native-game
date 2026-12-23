// A coarse filter over the EE's memory: the 1 KB pages a set of address ranges touches. A lookup whose page none of them
// touches is answered at once. The DMA's sink asks the chains' notes (the HUD's, the effects', the world's, the mobys') for
// each VIF1 transfer, by the data's address and by its tag's, and most transfers are none of theirs: the notes' scans were
// about a fifth of the game's thread (level 4, 5120 x 1440).
#pragma once

#include <array>
#include <cstdint>

namespace rac2 {

class EePageFilter {
public:
    void clear() { bits_.fill(0); }
    // (first and end within the 64 MB -- the EE's 32 and the host's above them --, end past first)
    void add(uint32_t first, uint32_t end) {
        first &= 0x03ffffffu;
        end &= 0x03ffffffu;
        if (end <= first) return;
        for (uint32_t p = first >> kShift, last = (end - 1) >> kShift; p <= last; ++p) bits_[p >> 6] |= 1ull << (p & 63);
    }
    // false: no range touches the address's page
    bool maybe(uint32_t a) const {
        const uint32_t p = (a & 0x03ffffffu) >> kShift;
        return (bits_[p >> 6] >> (p & 63)) & 1u;
    }

private:
    static constexpr uint32_t kShift = 10;
    static constexpr uint32_t kPages = 0x04000000u >> kShift;
    std::array<uint64_t, kPages / 64> bits_{};
};

}  // namespace rac2
