// Watch the original menu geometry before the HUD aspect transform.
#pragma once
namespace rac::gs { struct Primitive; }
namespace rac2::gs {
using MenuObserver = void (*)(const rac::gs::Primitive&);
void set_menu_observer(MenuObserver observer);
}
