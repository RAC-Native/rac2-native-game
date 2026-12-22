// The ISO 9660 file system of the player's disc image: the engine's reader (rac/io/iso9660.h, ECMA-119), under RAC2's names.
// Host code: no game decision here.
#pragma once

#include <rac/io/iso9660.h>

#include <cstdint>

namespace rac2::formats {

inline constexpr std::uint32_t kSector = rac::io::kIsoSector;
using IsoFile = rac::io::IsoFile;  // (lba, size)
// open(path), find("G/LEVEL1.WAD"), read(lba, bytes, out) (short at the image's end), read_file(name, out), image_size()
using Iso = rac::io::IsoImage;

}  // namespace rac2::formats
