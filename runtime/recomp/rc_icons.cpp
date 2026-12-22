#include "rc_icons.h"
#include "playstation_data.h"
#include <algorithm>
#include <array>
#include <atomic>

namespace rac2::rc {
namespace {
std::atomic<bool> enabled{true};
constexpr int density = Icon::scale;
constexpr auto icons = [] {
    std::array<Icon, Horizontal + 1> result{};
    // Preserve each symbol's visible centre inside its original 24x16 quad.
    // Leave the oe ligature at (192,96) intact.
    auto data = buttons;
    auto put = [&](Button id, int x, int y, int width = 16) {
        result[id] = {x, y, width, data};
        data += width * 16 * density * density;
    };
    put(Dpad, 208, 48);
    put(Cross, 2, 96);
    put(Circle, 74, 96);
    put(Triangle, 50, 96);
    put(Square, 26, 96);
    put(L1, 96, 96, 24);
    put(R1, 144, 96, 24);
    put(L2, 120, 96, 24);
    put(R2, 168, 96, 24);
    put(StickL, 208, 96);
    put(StickR, 232, 96);
    put(L3, 208, 32);
    put(R3, 232, 32);
    put(Start, 208, 0, 44);
    put(Select, 208, 16, 44);
    put(Vertical, 224, 48);
    put(Horizontal, 240, 48);
    return result;
}();
static_assert(icons.back().pixels + 16 * 16 * density * density == buttons + std::size(buttons));
} // namespace

void set_hd_icons(bool on) { enabled.store(on, std::memory_order_relaxed); }
bool hd_icons() { return enabled.load(std::memory_order_relaxed); }

Button binding_icon(std::string_view name) {
    constexpr std::string_view names[] = {"D-pad", "Cross", "Circle", "Triangle", "Square", "L1", "R1", "L2", "R2",
                                          "Left Stick", "Right Stick", "L3", "R3", "Start", "Select"};
    for (size_t i = 0; i < std::size(names); ++i)
        if (names[i] == name) return Button(Dpad + i);
    return NoButton;
}

const Icon& button_icon(uint8_t id) { return icons[id]; }

// Area filter at the actual display density. Intersect source and target
// footprints in integer units, including at non-divisor scales like 1080p.
// Weight RGB by coverage so transparent neighbours cannot darken the rim.
void draw_icon(const Icon& icon, uint32_t* dest, int stride, int scale) {
    auto overlap = [scale](int pos, int i) {
        return std::min(pos + density, (i + 1) * scale) - std::max(pos, i * scale);
    };
    for (int y = 0; y < 16 * scale; ++y) {
        const int top = y * density;
        for (int x = 0; x < icon.width * scale; ++x) {
            const int left = x * density;
            unsigned r = 0, g = 0, b = 0, a = 0;
            for (int j = top / scale; j * scale < top + density; ++j) {
                for (int i = left / scale; i * scale < left + density; ++i) {
                    const auto p = icon.pixels[j * icon.width * density + i];
                    const auto weight = (p >> 24) * overlap(top, j) * overlap(left, i);
                    a += weight;
                    r += (p & 255) * weight;
                    g += (p >> 8 & 255) * weight;
                    b += (p >> 16 & 255) * weight;
                }
            }
            constexpr int n = density * density;
            dest[x] = a ? (r / a) | (g / a << 8) | (b / a << 16) | ((a + n / 2) / n << 24) : 0;
        }
        dest += stride;
    }
}

void draw_icons(std::vector<uint32_t>& pixels, int scale) {
    const int stride = 256 * scale;
    for (const Icon& icon : icons)
        if (icon.pixels) draw_icon(icon, pixels.data() + (icon.v * stride + icon.u) * scale, stride, scale);
}
} // namespace rac2::rc
