#pragma once
// The player's mods (docs/mods.md): their builds put over what the game reads from its disc and from its texture tables. The
// engine's rac::mods finds them, keeps the player's choices and does the lookups (its docs/mods-menu.md). With no mod, or
// RAC2_MODS=0, nothing is looked up and every read is what it was.
#include <string>

namespace rac::mods {
class Library;
}

namespace rac2 {

// The mods' sectors put over the image's in every read of the game's (disc.h, disc_set_sectors_hook). Called once by the host, before
// the first read; the setup's tools do not call it, so they read the player's disc as it is.
void mods_install(const std::string& iso);
// The file to read for `rel`, a path under assets/generated, of the subtree `sub` ("textures", "mrp/.../textures_tfrag.mrpt"): a
// mod's when one has it, else `fallback` (the game's own path).
std::string mods_file(const std::string& sub, const std::string& rel, const std::string& fallback);
// The mods found and the player's choices, for the page to come (the engine's rac/mods/menu.h): the game's thread
rac::mods::Library& mods_library();

}  // namespace rac2
