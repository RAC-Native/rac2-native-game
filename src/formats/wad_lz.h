// Insomniac's "WAD" LZ77 stream: "WAD", the stream's size (u32, header included), 9 more header bytes,
// then packets. The algorithm of ReRAC's wad.rs (ISC, © 2026 ReRAC contributors; the licence in THIRD_PARTY_NOTICES.md). Spec: docs/formats/disc.md.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rac2::formats {

bool is_wad_lz(const std::uint8_t* b, std::size_t n);
// Decompresses the stream at `b` into `out`. False on a malformed stream.
bool wad_lz_decompress(const std::uint8_t* b, std::size_t n, std::vector<std::uint8_t>& out);

}  // namespace rac2::formats
