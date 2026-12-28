// Bug fix 6, "Silent Lines" (docs/bug-fixes.md): a few lines of the levels' sounds were never made into the sound driver's format
// (the American disc: two of the arena's announcer on Joba, a developer's in the Insomniac Museum). Their places in AUDIO<n>.WAD hold the AIFF
// files they were to be made from, which the driver (the PS2's too) does not play. With the fix on, a read of such a place gives the
// line as the driver wants it, made from the player's own disc.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rac2 {

// An AIFF file (one channel, 16 bits, not compressed) as a VAG: the 0x30-byte header and the SPU2's ADPCM. Empty: not such a file
std::vector<uint8_t> aiff_to_vag(const uint8_t* file, size_t size);

// Whether the fix is on (null: never), asked at each read, on the reader's thread; and what reads the image's sectors. Set before the
// first read
using AiffLineRead = bool (*)(uint32_t lba, uint32_t sectors, void* dst);
void aiff_line_set(bool (*wanted)(), AiffLineRead read);

// (disc_read's last step, any thread) the `bytes` read from sector `lba`: an AIFF file that starts at one of their sectors is a line,
// known from then on (a stream reads its header first), and every read of its place gives the VAG
void aiff_line_after_read(uint32_t lba, uint64_t bytes, uint8_t* dst);

}  // namespace rac2
