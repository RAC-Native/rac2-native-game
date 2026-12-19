// The GS stage owns this pass. It never dereferences game-thread pointers.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace rac::gs {
struct Primitive;
class Gs;
} // namespace rac::gs
namespace rac2::rc {

struct MenuGlyph {
    float x, y;
    int u, v, width;
    bool operator==(const MenuGlyph&) const = default;
};

struct MenuContent {
    std::vector<MenuGlyph> glyphs;
    uint32_t page = 0;
    int height = 416;
    std::vector<uint32_t> pixels;
};

extern std::atomic<uint32_t> menu_content_page, menu_scene_request;
void menu_scene_capture(const rac::gs::Gs& gs, const rac::gs::Primitive& p);
std::shared_ptr<const MenuContent> menu_scene_get(uint32_t generation);
void menu_content_draw(const rac::gs::Primitive& p);
void menu_content_end();
void menu_content_stop();
std::shared_ptr<const MenuContent> menu_content_get(uint32_t page);

} // namespace rac2::rc
