#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace rac2::rc {

// One optional item over each of the game's eight-place rings. A zero in
// the file means automatic placement. An explicit place can cover an item.
struct Placements {
    std::array<unsigned, 3> place{};

    template<class Item> unsigned visible(unsigned ring, Item item) const {
        if (place[ring]) return place[ring] - 1;
        for (unsigned i = 0; i < 8; ++i)
            if (!item(i)) return i;
        return 8;
    }

    void load(const std::filesystem::path& path);
    void store(const std::filesystem::path& path) const;
};

void recovered_delete(const std::string& save);
uint32_t recovered_item();
uint32_t recovered_ammo();
bool quick_assign(uint32_t slot, uint32_t item);

}  // namespace rac2::rc
