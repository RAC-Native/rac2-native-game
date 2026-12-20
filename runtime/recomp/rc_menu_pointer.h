#pragma once
// The mouse in the game's own menus: the bridge between the engine's rac::ui (engine docs/menu-pointer.md) and the menus of
// the recompiled game (the main menu, the pause menu and its pages, our Options pages, the save slots, the Vendor);
// docs/menu-mouse.md. Enhancement: not a port.
//
// The game's thread: one host call at the start of the menu's frame (tools/recomp/fixes.py _menu_pointer) works out where the
// items of the page shown are, from its widgets' own state, and turns what the pointer did into the widget's selection and
// into the pad's new presses: the widget's update does the rest. Nothing is written while the mouse is not touched.
#include <cstdint>
#include <rac/ui/pointer.h>
#include <vector>

namespace rac2::rc {

// --- the host's thread ---
rac::ui::Pointer& menu_pointer_state();
bool menu_pointer_open();  // a menu of the game's has run lately
bool menu_pointer_over();  // the pointer is over an item (the cursor's look)
// Where the menus are in a window `w` x `h` (in the units the cursor's position comes in): the picture's box of
// `picture_aspect` about its middle, the game's view of `view_aspect` in it, the 2D narrowed to its 4:3.
rac::ui::Mapping menu_pointer_mapping(float w, float h, float picture_aspect, float view_aspect);

// --- our Options pages (rc_menu.cpp), for the bridge ---
struct MenuRowBox {
    int index;          // the row, menu_rows_select's
    rac::ui::Rect box;  // on the 512 x 416 screen
    uint32_t action;    // the pad's presses instead of cross; 0: cross
};
bool menu_rows(uint32_t state, std::vector<MenuRowBox>& out, int& selected);  // false: the page shown is not ours
void menu_rows_select(int index);
int menu_option_select(bool front, int index);
void menu_select_style(int index);
void menu_volume_drag(int index, uint32_t value);
bool menu_back(uint32_t state);
// --- the Vendor, a screen of its own: each frame before it reads the pad, its state (rc_vendor.cpp, vendor_keys_in) ---
void vendor_pointer(uint32_t st);

}  // namespace rac2::rc
