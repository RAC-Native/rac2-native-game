// Options > Gameplay > Fireboots: the boots the game was finished without. Their item (0x23), their code, model and flames
// are in every level; only a way to get them is missing.
#ifndef RAC2_GAME_HERO_FIREBOOTS_H
#define RAC2_GAME_HERO_FIREBOOTS_H

namespace rac2::game {

// Off (the default): the boots he has. On: worn over the plain boots and the Charge Boots. Any thread
void fireboots_set(bool on);
// At each read of the pad, in a level, on the game's thread. `runs`: the game went on a frame since the last one; `can_change`: he could
// change what he holds now
void fireboots_frame(bool runs, bool can_change);

}  // namespace rac2::game

#endif  // RAC2_GAME_HERO_FIREBOOTS_H
