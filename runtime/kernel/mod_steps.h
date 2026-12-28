#pragma once
// The cook steps this game takes of a mod (docs/mods.md), for the setup that runs them (src/setup/mod_cook.cpp) and the game that
// says whether their builds can be used (mods.cpp).
#include <rac/mods/installed.h>

#include <vector>

namespace rac2 {

inline std::vector<rac::mods::Step> mod_steps() { return {rac::mods::texture_step()}; }

}  // namespace rac2
