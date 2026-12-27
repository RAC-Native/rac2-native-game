// The debug tools' tabs on the game's state (openly invented, src/_devtools/README.md): the Player, the Mobys, the
// Levels, the Unlocks. Going Commando's addresses: dev_game.cpp, rc2_addresses.inc (tools/devtools/addresses.py).
#pragma once

#include "fly_move.h"

namespace rac2::host {
class GameThread;
}

namespace rac2::devtools {

// The hook on the game's thread (rc::pad_set_game_hook): what these tabs write to the game is written there, between two
// of its frames (or at once while the game is held).
void game_tools_install();

void tab_player(host::GameThread* game);
void tab_mobys(host::GameThread* game);
void tab_levels(host::GameThread* game);
void tab_unlocks(host::GameThread* game);
// Moving Ratchet by hand (rac1-native's F2 / L3): held in the air where he is put, through walls, with no fall; off, he falls.
// (the host's thread) turned on or off
void fly_toggle();
// (the host's thread, each frame) what the pad and the keyboard ask for
void fly_ask(const fly::Ask& a);
// Whether he is moved by hand now: the game then gets no pad (outside gameplay it has it back: a scene, a menu)
bool fly_has_pad();
// (testing, RAC2_DEVTOOLS_SCRIPT's `tab <n>`) the tab the script asked for (its index in the window's list), once; -1: none
int script_tab_take();

}  // namespace rac2::devtools
