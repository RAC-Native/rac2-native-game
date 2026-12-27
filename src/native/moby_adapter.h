// The game's mobys handed to the sun's maps (rac/level/gc_casters.h), on the game's thread: which ones there are, which of them it drew this frame and the
// poses it drew them with. Called by level_adapter.cpp, only while the sun's shadows are drawn; the game's memory is only read.
#ifndef RAC2_NATIVE_MOBY_ADAPTER_H
#define RAC2_NATIVE_MOBY_ADAPTER_H

#include "native/world_cast.h"

#include <cstdint>
#include <filesystem>
#include <span>

namespace rac2::native {

// Another level's classes, from its assets (`dir`): the poses kept are no more
void moby_cast_load(const std::filesystem::path& dir);
// Before the frame's mobys: those drawn from here on are noted
void moby_cast_begin();
// After them: the others, and the drawn ones not wholly in `v`, into `out`. `list`: the address of the game's list of them
void moby_cast_put(std::span<const uint8_t> memory, uint32_t list, const rac::scene::View& v, rac::level::CastFrame& out);

}  // namespace rac2::native

#endif
