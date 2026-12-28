// Corrected texts (Options > Audio and Language > Corrected Texts, off by default; rac1-native has the same row): the American
// disc's French, German, Spanish and Italian texts, and a few English ones, as the European disc (SCES-51607) corrects them.
// The strings are read from the player's own European disc (a data disc: languages.h); nothing of them is in this repository, which
// only knows the numbers of the texts to take (corrected_texts.cpp's lists; docs/languages.md says what they correct).
//
// The game's text lookup asks the host first (rc_menu.cpp menu_text), and for a corrected text the answer is a string in a block of
// the EE's memory that nothing uses; the hints in play, which read the table themselves, ask too (text_read). With the row off, or without the disc,
// nothing is read, written or answered.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace rac::io {
class IsoImage;
}

namespace rac2 {

// (the game's thread) the corrected string of the game's text `id` in the loaded language: its EE address, 0 for the game's own
uint32_t corrected_text(uint32_t id);
// the row's choice (any thread; at once). $RAC2_CORRECTED_TEXTS=0 / 1 wins
void corrected_texts_set(bool on);
// the European disc is there: the row is shown
bool corrected_texts_available();

// --- the parts, apart for their test and tools/test/corrected_texts_check.cpp ---
using TextTable = std::map<int32_t, std::string>;  // id -> string
// a disc's front end's texts by the game's language number (all the texts are there; a level has most of them). Empty: not found
std::vector<TextTable> disc_texts(const rac::io::IsoImage& iso);
// the same from the decompressed block of texts at `at` in `b`: eight offsets from the block's start (US English, UK English,
// French, German, Spanish, Italian, Japanese, Korean), each a table {count, size, count x {string's offset, id, -1, 0}, strings}
std::vector<TextTable> text_tables(const std::vector<uint8_t>& b, size_t at);
// the European disc's number for the American text `id`; -1 when it has none known
int32_t european_text(int32_t id);
// the corrections of language `lang`, from the two discs' tables: American id -> string
TextTable corrections(int lang, const TextTable& us, const TextTable& pal);

}  // namespace rac2
