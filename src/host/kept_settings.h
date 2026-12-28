// The settings kept with each saved game, as rac1-native keeps its own (rac-engine docs/kept-settings.md, rac::kept): the control
// style and the gameplay rows of Options > Gameplay, in <data>/BASCUS-97268RATCHET-save<N>.pc beside the card's folder. The save
// is the game's own, unchanged. Everything else (the picture, the sound, the languages, the bindings, vibration) is the machine's.
#pragma once

#include "host/settings.h"

#include <rac/control/style.h>
#include <rac/kept/kept.h>

#include <cstdint>

namespace rac2::host {

constexpr const char* kKeptMagic = "R2PC";
// The ids in the files: rac1-native's for the settings it has too (its docs/saves.md); never reused
enum KeptId : std::uint16_t { kKeptFades = 4, kKeptBuyAll = 5, kKeptSkipCutscenes = 10, kKeptRings = 16, kKeptControl = 0x41 };

// The settings as the file's values, and back: a value missing or not one of the setting's leaves it as it is
rac::kept::Values kept_values(const Settings& s);
void kept_apply(const rac::kept::Values& v, Settings& s);
// The control style's (all of it but the vibration and the adaptive triggers, which are the machine's pad's)
rac::kept::Values kept_values(const rac::control::Settings& c);
void kept_apply(const rac::kept::Values& v, rac::control::Settings& c);

}  // namespace rac2::host
