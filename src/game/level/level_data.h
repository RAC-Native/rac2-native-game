#ifndef RAC2_GAME_LEVEL_LEVEL_DATA_H
#define RAC2_GAME_LEVEL_LEVEL_DATA_H
// The level-data facade, by rac1-native's names (its src/game/level/level_data.h and level_read.h at dad0add0, namespace
// lvd; docs/native.md stage C): typed accessors over the engine's level-data objects. An accessor is listed when a port
// uses it. Each reads the EE words the original reads, with its widths, from the overlay loaded now (the images' table,
// image_table.h: rac1's `OV()`); nothing is cached (the level's tables change at a load). rac1's native registry
// (RAC1_LD_READ=native) has no counterpart here yet: the reads are the EE's.
//
// The objects (level01's addresses; every image's in the images' table):
//   cameras    the level cameras, 0x20 each (the table's pointer L1 0x1b1f04, rac1 0x15ef50); +0x1c the camera's data block
//   rails      the grind rails, 0x20 each (the table's pointer L1 0x1b1d90 = gp+0x2da0, rac1 0x15f70c)
#include "game/image_table.h"

#include <runtime/recomp/rc_runtime.h>

#include <cstdint>

namespace rac2::game::lvd {

// ---- level cameras

// orig: (host) the number of level cameras (L1 0x1b1f08; rac1 0x15ef54)
inline int32_t camera_count() { return rc::rd<int32_t>(image_row("lvd").g.level_camera_count); }
// orig: (host) a level camera entry's halfword at EE address `a` (rac1's read API: the EE halfword here)
inline uint16_t camera_u16(uint32_t a) { return rc::rd<uint16_t>(a); }
// orig: (host) the EE address of level camera `i`'s 0x20-byte entry (*0x1b1f04; rac1 *0x15ef50)
inline uint32_t camera(int32_t i) { return rc::rd<uint32_t>(image_row("lvd").g.level_cameras) + static_cast<uint32_t>(i) * 0x20; }
// orig: (host) the EE address of the data block of the level camera whose entry is at `c` (its +0x1c)
inline uint32_t camera_data_of(uint32_t c) { return rc::rd<uint32_t>(c + 0x1c); }
// orig: (host) the EE address of level camera `i`'s data block
inline uint32_t camera_data(int32_t i) { return camera_data_of(camera(i)); }

// ---- grind rails

// orig: (host) the EE address of rail `i`'s 0x20-byte record (*(gp+0x2da0), L1 0x1b1d90; rac1 *0x15f70c)
inline uint32_t rail(int32_t i) { return rc::rd<uint32_t>(image_row("lvd").g.level_rails) + static_cast<uint32_t>(i) * 0x20; }
// orig: (host) a rail record's signed word at EE address `a` (rac1's read API: the EE word here)
inline int32_t rail_s32(uint32_t a) { return rc::rd<int32_t>(a); }

}  // namespace rac2::game::lvd

#endif  // RAC2_GAME_LEVEL_LEVEL_DATA_H
