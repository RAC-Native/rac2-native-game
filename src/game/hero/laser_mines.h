// Options > Gameplay > LaserMines: the weapon the game was finished without. Its item (0x22), its code, the mine and the weapon's
// model are on the disc; its name, its icon, its ammo and a way to get it are missing.
#ifndef RAC2_GAME_HERO_LASER_MINES_H
#define RAC2_GAME_HERO_LASER_MINES_H

namespace rac2::game {

// Off (the default): the game's weapons. On: the LaserMines at the quick select's first empty place, and in the next / previous
// weapon's round. Any thread
void laser_mines_set(bool on);
// At each read of the pad, in a level, on the game's thread. `runs`: the game went on a frame since the last one; `can_change`: he
// could change what he holds now
void laser_mines_frame(bool runs, bool can_change);
bool laser_mines_here();  // to be had in this level now
constexpr unsigned kLaserMines = 0x22;  // their item

}  // namespace rac2::game

#endif  // RAC2_GAME_HERO_LASER_MINES_H
