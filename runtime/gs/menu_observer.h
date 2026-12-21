// Return true to consume a menu packet before the HUD transform and renderer.
#pragma once
namespace rac::gs {
struct Primitive;
}
namespace rac2::gs {
class Gs;
using MenuObserver = bool (*)(const Gs&, const rac::gs::Primitive&);
void set_menu_observer(MenuObserver observer);
}
