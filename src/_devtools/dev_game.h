// The debug tools' tabs on the game's state (openly invented, src/_devtools/README.md): the Player, the Mobys, the
// Levels, the Unlocks. Going Commando's addresses: dev_game.cpp, rc2_addresses.inc (tools/devtools/addresses.py).
#pragma once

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
// (testing, RAC2_DEVTOOLS_SCRIPT's `tab <n>`) the tab the script asked for (its index in the window's list), once; -1: none
int script_tab_take();

}  // namespace rac2::devtools
