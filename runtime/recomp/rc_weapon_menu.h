#pragma once
#include <rac/ui/pointer.h>
#include <cstdint>

namespace rac2::rc {

// The page builds the same canvas rectangles it draws. False leaves the
// classic grid in charge. The wheel's buttons remain separate.
using WeaponTarget = void (*)(uint32_t owner, int index, rac::ui::Rect);
bool weapon_targets(uint32_t widget, uint32_t owner, WeaponTarget add);
int weapon_focus(uint32_t widget, int classic);
bool weapon_choose(uint32_t widget, int index);
uint32_t weapon_destination(uint32_t widget, uint32_t button);
void weapon_leave();

}  // namespace rac2::rc
