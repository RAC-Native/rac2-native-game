#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

namespace rac2::rc {
void set_hd_icons(bool on);
bool hd_icons();

// IDs 16..25 match the game's text encoding. The others are internal to
// MenuPainter and occupy unused cells at the right of the letter rows.
enum Button : uint8_t {
    NoButton = 0, Dpad = 15, Cross, Circle, Triangle, Square, L1, R1, L2, R2,
    StickL, StickR, L3, R3, Start, Select, Vertical, Horizontal
};
Button binding_icon(std::string_view name);

struct Icon {
    int u, v, width;
    const uint32_t* pixels;
    static constexpr int scale = 8;
};
const Icon& button_icon(uint8_t id);
void draw_icon(const Icon& icon, uint32_t* dest, int stride, int scale);
void draw_icons(std::vector<uint32_t>& pixels, int scale);
} // namespace rac2::rc
