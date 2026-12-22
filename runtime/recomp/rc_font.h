// Oozla replaces only RAC2's text cells. The game still positions each
// character and supplies colours, animation and timing.
#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace rac::gs {
struct Primitive;
class Gs;
}

namespace rac2::rc {
void set_hd_fonts(bool on);
void font_output_height(int pixels);

struct FontAtlas {
    int scale = 1;
    std::vector<uint8_t> alpha; // GS alpha, 0..128. Cells are 16*scale square.
};
std::shared_ptr<const FontAtlas> font_atlas(int height);

// Called only on the GS thread after the original menu observers.
// A mixed list can also return a pass using the original bitmap.
bool font_packet(rac::gs::Gs& gs, rac::gs::Primitive& packet, std::optional<rac::gs::Primitive>& bitmap);
} // namespace rac2::rc
