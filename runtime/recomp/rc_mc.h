// The memory card server of the host IOP (rc_iop.h): the cards are directories of the host (rc_mc.cpp).
#ifndef RAC2_RUNTIME_RECOMP_RC_MC_H
#define RAC2_RUNTIME_RECOMP_RC_MC_H

#include <string>

namespace rac2::rc {

void mc_start();             // the server registered with the SIF RPC layer
void mc_trace(bool on);      // log every call (RAC2_TRACE_MC=1 does it too)
// Where Ratchet & Clank 1's saves are (rac1-native's card folder, or a folder holding one: settings.ini's rc1_saves;
// RAC2_RC1_SAVES wins), for the game's check of an RC1 save (the Megacorp discount). Empty: looked for in rac1-native's
// default places. Call before the game starts.
void mc_set_rc1_saves(const std::string& dir);
void mc_use_player_card();   // the window's run: the player's card (rc_mc.cpp), else (headless) one in memory unless RAC2_SAVE_DIR / RAC2_MEMCARD_DIR
std::string mc_player_card_dir();  // the player's card's folder, with the old default's saves copied in as the window's run does; no game needed

}  // namespace rac2::rc

#endif
