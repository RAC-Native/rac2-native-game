// Bug fix 6, "Joba Announcer" (docs/bug-fixes.md): one line of the American disc's arena announcer on Joba was never made into the
// sound driver's format. Its place in AUDIO11.WAD holds the AIFF file it was to be made from, which the driver (the PS2's too) does not
// play. With the fix on, a read of that place gives the line as the driver wants it, made from the player's own disc.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rac2 {

// The line's place on the American disc (SCUS-97268 v1.01): place 77 of AUDIO11.WAD. The next line starts 180 sectors after it
inline constexpr uint32_t kAiffLineLba = 0x0017cfd1u, kAiffLineSectors = 180;

// An AIFF file (one channel, 16 bits, not compressed) as a VAG: the 0x30-byte header and the SPU2's ADPCM. Empty: not such a file
std::vector<uint8_t> aiff_to_vag(const uint8_t* file, size_t size);

// Whether the fix is on (null: never), asked at each read of the place, on the reader's thread; and what reads the image's sectors.
// Set before the first read
using AiffLineRead = bool (*)(uint32_t lba, uint32_t sectors, void* dst);
void aiff_line_set(bool (*wanted)(), AiffLineRead read);

// (disc_read's last step, any thread) the line over the `bytes` read from sector `lba`. A disc, or a mod, with something else than an
// AIFF file there is left as it is
void aiff_line_after_read(uint32_t lba, uint64_t bytes, uint8_t* dst);

}  // namespace rac2
