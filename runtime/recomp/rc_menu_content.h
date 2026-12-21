// The GS stage owns this pass. It never dereferences game-thread pointers.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace rac::gs {
struct Primitive;
struct TexImage;
} // namespace rac::gs
namespace rac2::gs {
class Gs;
}
namespace rac2::rc {

struct MenuGlyph {
    float x, y, scale;
    int u, v, width;
    uint32_t colour;
    bool operator==(const MenuGlyph&) const = default;
};

struct MenuContent {
    std::vector<MenuGlyph> glyphs;
    uint32_t page = 0;
    int width = 512, height = 416;
    std::vector<uint32_t> pixels;
};

extern std::atomic<uint32_t> menu_content_page, menu_scene_request, menu_map_page;
extern std::atomic<bool> menu_active;
uint32_t menu_scene_take();
void menu_scene_publish(uint32_t generation, rac::gs::TexImage image);
void menu_scene_clear();
std::shared_ptr<const MenuContent> menu_scene_get(uint32_t generation);
bool menu_content_draw(const rac2::gs::Gs& gs, const rac::gs::Primitive& p);
void menu_content_end();
void menu_content_stop();
std::shared_ptr<const MenuContent> menu_content_get(uint32_t page);

} // namespace rac2::rc
