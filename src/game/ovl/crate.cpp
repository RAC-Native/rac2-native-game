#include "crate_bridge.h"

namespace rac2::game::crate {

// L1 0x391080. Stack motion and the hit test precede the initial state.
void LocalCrate::update(Object m, Calls& calls) const { active(m, calls); }

void LocalCrate::start(Object m, Calls& calls) { initialize(m, calls); }

void Game::Calls::initial_state(Box m) { LocalCrate::start(m, *this); }
void Game::Calls::place(Box, Vars) {}
void Game::Calls::special_companion(Box, Vars) {}
bool Game::Calls::moving(uint32_t) { return false; }
uint32_t Game::Calls::hero(uint32_t off) { return ee_read<uint32_t>(t.g.debug_pos + off); }
bool Game::Calls::hero_touches(Box m) { return touches(m, t.g.debug_pos, 0x270, 0x588); }
uint32_t Game::Calls::hero_substate() { return hero(0x229c); }
bool Game::Calls::breaks(Box m, LocalCrate::Hit h) { return m.kind() != 502 || (h.kind() & 0x20000); }
void Game::Calls::hide(Box) {}
void Game::Calls::prepare_respawn(Box) {}
uint16_t Game::Calls::visible_flags(Box) { return 0x1000; }

} // namespace rac2::game::crate

namespace rac2::game {
void crate_register() { crate::install(); }
} // namespace rac2::game
