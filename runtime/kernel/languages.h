// The text and voice languages (Options > Language; rac1-native's Language page, its src/game/enhance/voice_language.cpp).
//
// The game has one language, a byte of the core (0x1a7bb4: 0 US English, 1 UK English, 2 French, 3 German, 4 Spanish,
// 5 Italian), which picks both its texts and its voices. The North American disc carries the five texts in every level
// (the level's text block holds the eight tables; the front end's and each level's loader take the byte's) but only the
// English voices; the European disc (SCES-51607) carries the five voices, the Japanese one (SCPS-15056) the Japanese.
//
// - Text: the byte, written when a load starts (each read of the table of contents RC2.HDR: the boot's, each level's).
//   A level's texts are chosen as it loads: a change shows from the next load.
// - Voice: where the game reads a voice by the language, it reads it from the table of contents' headers (RC2.HDR, read
//   at the boot and kept in the EE at 0x14b540; each level's scene header read as the level loads):
//     - the scenes' (SCENEn.WAD, 15 records of 83 words from word 2) and the ship's flights' (SPACE.WAD, 8 from word 22):
//       a record's voice for the language L at its word 2 L (sectors from the WAD's start; one VAG each);
//     - the dialogue table (AUDIO.WAD, 0x1800 bytes): five blocks of 256 lines from word 256, the block lang < 2 ? 0 : lang - 1;
//     - the sound tables of five languages in a row (AUDIO.WAD's words 2 .. 255, the vendors'; each level's AUDIOn.WAD
//       header, the announcers' and the like): lines matched with the data disc's by their VAGs' names, and the game
//       made to read a line's first place (fixes.py _voice_place).
//   Every language's place is rewritten with the voice language's, as the sectors are read: from the European or the
//   Japanese disc (a data disc, its sectors seen past the game's disc: kPalBase, kJaBase), the English one where the
//   voice language has no line.
// - Movies: the game asks the PSS's track by the byte (0 English, 2 .. 5); see movie_voice().
//
// With English text and Voice "Same as Text" (the default) nothing is written or rewritten: the original.
#pragma once

#include <cstdint>
#include <string>

namespace rac::io {
class IsoImage;
}
namespace rac2::formats {
using Iso = rac::io::IsoImage;  // (formats/iso9660.h)
}

namespace rac2 {

// The languages, by the game's byte; kJa (6) is ours (the Japanese disc's voices)
enum : int { kLangEn = 0, kLangUk = 1, kLangFr = 2, kLangDe = 3, kLangEs = 4, kLangIt = 5, kLangJa = 6 };
inline constexpr int kVoiceSameAsText = -1;

// The data discs' sectors, past the game's disc (an image under 4 GB: 0x200000 sectors)
inline constexpr uint32_t kPalBase = 0x00200000u, kJaBase = 0x00400000u, kDataDiscEnd = 0x00600000u;

// (once, the IOP's start) the game's disc (and its image's path), and the data discs: $RAC2_DATA_DISCS (paths separated by
// ';'), assets/data-discs.txt (the setup's --data-disc, a path a line), the images in assets/iso/ and beside the game's, each
// known by its SYSTEM.CNF (SCES_516.07 the European, SCPS_150.56 the Japanese; the first of each). Says what it found.
void languages_init(const formats::Iso* game_disc, const std::string& game_path);

// The text language (kLangEn .. kLangIt) and the voice's (kVoiceSameAsText or kLangEn .. kLangJa). Any thread; the voice
// is rewritten in the EE's copies at once (the game thread's next frame), the text from the next load.
// $RAC2_TEXT_LANGUAGE / $RAC2_VOICE_LANGUAGE (en fr de es it / same en fr de es it ja) override them.
void languages_set(int text, int voice);
// a voice language can be chosen: English always, French .. Italian with the European disc, Japanese with the Japanese
bool voice_available(int lang);
// the language the voices are read in now
int voice_language();
int text_language();
// the text language the last load started with (the texts shown now)
int text_language_loaded();
// the text byte put back to the last load's when a loaded save brought its own (each frame, and after each memory card call)
void languages_keep_text();
// the game's disc, or the European data disc (nullptr: not there). Kept as they are from languages_init
const formats::Iso* language_disc(bool european);
// "en" .. "ja", "same" (the settings' and the variables' names); -2 for an unknown name
const char* language_code(int lang);
int language_from_code(const std::string& code);

// The disc's readers: a sector of a data disc (kPalBase ..)
bool data_disc_sector(uint32_t lba);
bool data_disc_read(uint32_t lba, uint32_t sectors, void* dst);
// after `bytes` bytes from sector `lba` of the game's disc were read into `dst`: the table of contents' voices rewritten
void languages_after_read(uint32_t lba, uint64_t bytes, uint8_t* dst);
// (the game's own reads: cdvd, fileio, the sound driver's reads for the EE) a read of the table of contents: a load starts,
// the text byte written
void languages_load_starts(uint32_t lba, uint64_t bytes);
// (the game thread, once a frame) a voice changed: the copies in the EE rewritten
void languages_frame();

// A movie (its PSS at sector `lba` of the game's disc): true when its sound is to be taken from a data disc's movie of the
// same cut, in the voice language (`s_lba`, `s_bytes`, its track `s_track`); false: its own (English, the game's track)
bool movie_voice(uint32_t lba, uint32_t& s_lba, uint32_t& s_bytes, int& s_track);

}  // namespace rac2
