// The extended lists use the same coordinates as the pause widgets.
#pragma once
#include "rc_menu_screen.h"
#include <atomic>

namespace rac::gs {
struct Primitive;
}
namespace rac2::rc {

struct ListLayout {
    static constexpr int limit = 12;
    struct Row {
        int index;
        float y, height;
    };
    std::array<Row, limit> rows{};
    int size = 0;
    bool bindings, tabs;
    static constexpr float volume_x = 295, volume_width = 88;
    float tab_left = 48, tab_width = 206, tab_y = 63, tab_height = 29;
    explicit ListLayout(const MenuView& view);
};

extern std::atomic<bool> list_active;
void list_publish(const MenuView* page);
void list_end_frame();
// On the GS thread, consume the game's list packets. On the first label,
// return both the resized frame and the new text run in drawing order.
enum class ListPacket { Pass, Consume, Draw };
ListPacket list_packet(rac::gs::Primitive& packet, rac::gs::Primitive& frame);
} // namespace rac2::rc
