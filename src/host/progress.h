// The player's progress for the launcher (rac-native-launcher): progress.json in the data folder, rewritten when the
// game goes to another level and once a minute in a level. The launcher shows the current planet, the planets
// reached and the time played from it; the game never reads it back except for those two lists.
//
//   {"planet": "oozla", "planet_name": "Oozla", "level": 1, "visited": ["aranos", "oozla"], "percent": 10,
//    "playtime_s": 1234, "updated": "2026-10-25T10:00:00Z"}
//
// The planet comes from the level overlay in memory (rc::overlay_name). The visited planets and the time played are
// counted here, not read from the memory card: they follow the last game played, and start again when a new game
// starts (the front end loading level 0, Aranos: a saved game loads its own planet).
#pragma once

#include <string>

namespace rac2::host {

// Turns the progress on, kept in `path` (the game alone: the testing tools never write it).
void progress_enable(const std::string& path);
// Each vsync on the game's thread (nothing when not enabled).
void progress_vsync();
// The time played since the last write, now (as at the program's end): the game held or over.
void progress_save();

}  // namespace rac2::host
