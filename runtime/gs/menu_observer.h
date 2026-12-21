// Return true to consume a menu packet before the HUD transform and renderer.
#pragma once
namespace rac::gs {
class Gs;
struct Primitive;
}
namespace rac2::gs {
using MenuObserver = bool (*)(const rac::gs::Gs&, const rac::gs::Primitive&);
void set_menu_observer(MenuObserver observer);
}
