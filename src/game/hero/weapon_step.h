// The PC's next / previous weapon (the mouse wheel, X): the quick select's eight places walked without opening its ring.
// Not the game's: rac1-native's item_cycle, on this game's data.
#ifndef RAC2_GAME_HERO_WEAPON_STEP_H
#define RAC2_GAME_HERO_WEAPON_STEP_H

namespace rac2::game {

void weapon_step_register();
// Options > Gameplay > Tap Triangle (rac1-native's; rac/control/quick_tap.h): a short press of Triangle takes the item used before,
// among the last `slots`, 2 or 3; 0 Off, the game's own. A longer press, or a place chosen, is the quick select's as always. Any thread
void quick_tap_set(int slots);

}  // namespace rac2::game

#endif
