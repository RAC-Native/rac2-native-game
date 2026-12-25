// The title menu's Options > Mods (docs/mods.md): a row for each mod in mods/, on or off from the next start. The words, the states and
// the choices file are the engine's (rac::mods, its docs/mods-menu.md), the same as in the other games; the page is this game's menu's
// (runtime/recomp/rc_menu.h, menu_set_title_page). A mod with code of its own asks for a second press.
#pragma once

#include <runtime/recomp/rc_menu.h>

namespace rac::mods {
class Library;
}

namespace rac2::host {

// The page over `library`, one for the program's life (the menu keeps it)
const rc::MenuPage* mods_menu_page(rac::mods::Library& library);
// The page in the menu when there are mods; without any, nothing: the menus are what they were. After mods_install, before the game runs.
void mods_menu_attach();

}  // namespace rac2::host
