// See languages.h.
#include "languages.h"

#include "ee_memory.h"

#include <formats/iso9660.h>
#include <platform/platform.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rac2 {

namespace {

constexpr uint32_t kSector = 2048;
constexpr uint32_t kHdrLba = 1001;  // RC2.HDR
constexpr uint32_t kTextByte = 0x1a7bb4u;
constexpr uint32_t kScene = 0x137c, kSceneFirst = 2, kSceneRecords = 15;
constexpr uint32_t kSpace = 0xba8, kSpaceFirst = 22, kSpaceRecords = 8;
constexpr uint32_t kAudio = 0x1800, kAudioBlock = 256, kAudioBlocks = 5;
constexpr uint32_t kRecord = 83;
// a level's sound header (AUDIOn.WAD): {sector, bytes} from word 2, the sounds 2000 .. (a line in five languages: five in
// a row, the game's place `id - 2000 + (lang ? lang - 1 : 0)`) and 3000 .. (`id - 3000`)
constexpr uint32_t kLevelAudio = 0x1018;
constexpr uint32_t kAudioLines = 256;  // AUDIO.WAD's words 2 .. 255: sectors, the sounds 1000 .. (the vendors': as the levels')

const formats::Iso* g_game = nullptr;
std::unique_ptr<formats::Iso> g_pal, g_ja;  // the data discs
std::vector<uint8_t> g_toc;                 // the game disc's RC2.HDR as on the disc

// A line of a sound table of the game disc's header and the line in five languages it is on a data disc: its word (the
// sector; in a level's table the bytes follow), the data disc's line's first word
struct Line {
    uint32_t word = 0, src = 0;
};

struct Header {
    uint32_t at = 0;    // its place in RC2.HDR
    uint32_t size = 0;  // kScene, kSpace, kAudio, kLevelAudio
    std::string name;   // its WAD ("G/SCENE3.WAD")
    uint32_t wad_lba = 0;
    std::vector<Line> lines[2];  // (kAudio, kLevelAudio) matched with the European disc's, the Japanese's: once, when needed
    bool matched[2] = {};
};
std::vector<Header> g_headers;

std::mutex g_m;
int g_text = kLangEn, g_voice = kVoiceSameAsText;
int g_text_loaded = kLangEn;  // the text byte the last load started with
std::vector<uint8_t> g_patched;  // RC2.HDR with the voice's places (empty: as on the disc)
std::atomic<bool> g_ee_dirty{false};

uint32_t le32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
void put32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, 4); }

std::string boot_name(const formats::Iso& iso) {
    std::vector<uint8_t> cnf;
    if (!iso.read_file("SYSTEM.CNF", cnf)) return "";
    const std::string t(cnf.begin(), cnf.end());
    const size_t b = t.find("cdrom0:\\");
    if (b == std::string::npos) return "";
    const size_t e = t.find_first_of(";\r\n", b + 8);
    return t.substr(b + 8, e == std::string::npos ? std::string::npos : e - (b + 8));
}

// the WAD's own header (its first sectors) on a data disc: its words, and its first sector
bool wad_header(const formats::Iso* iso, const std::string& name, uint32_t size, std::vector<uint32_t>& w, uint32_t& lba) {
    if (iso == nullptr) return false;
    const formats::IsoFile* f = iso->find(name);
    std::vector<uint8_t> b;
    if (f == nullptr || !iso->read(f->lba, size, b) || b.size() < size || le32(b.data()) != size) return false;
    w.resize(size / 4);
    std::memcpy(w.data(), b.data(), size);
    lba = f->lba;
    return true;
}

// --- The sound tables' lines matched by their names ---
// The level's sounds and AUDIO.WAD's first table hold a line in five languages as five in a row (English, French, German,
// Spanish, Italian; the Japanese disc its Japanese first), but not on every disc alike: the North American disc's level
// 11 has its lines in English alone (a line and an empty place), the Japanese disc's level 3 lacks a line. A line is
// known by its VAG's name ("l2_winner_e", "L2_winner_J"; 16 characters at most, cut): the game disc's lines are matched
// with the data disc's by their names, in order.

// a sound table's places: its word, sector, bytes (0 in AUDIO.WAD's) and its VAG's name, as compared (lower case, the
// language's letter and the underscores dropped; empty: no sound)
struct Sound {
    uint32_t word = 0, sector = 0, bytes = 0;
    std::string key;
};

std::string sound_key(const uint8_t* vag) {
    if (std::memcmp(vag, "VAGp", 4) != 0) return "";
    std::string n(reinterpret_cast<const char*>(vag + 32), strnlen(reinterpret_cast<const char*>(vag + 32), 16));
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (n.size() >= 2 && n[n.size() - 2] == '_' && std::strchr("efgsij", n.back()) != nullptr) n.resize(n.size() - 2);
    n.erase(std::remove(n.begin(), n.end(), '_'), n.end());
    return n;
}

std::vector<Sound> sounds(const formats::Iso& iso, uint32_t wad_lba, const uint32_t* w, uint32_t size) {
    const bool level = size == kLevelAudio;
    const uint32_t end = level ? size / 4 - 1 : kAudioLines, step = level ? 2 : 1;
    std::vector<Sound> out;
    std::vector<uint8_t> b;
    for (uint32_t i = 2; i < end; i += step) {
        Sound s{i, w[i], level ? w[i + 1] : 0, {}};
        if (s.sector != 0 && (!level || s.bytes != 0) && iso.read(wad_lba + s.sector, 48, b) && b.size() >= 48) s.key = sound_key(b.data());
        out.push_back(std::move(s));
    }
    return out;
}

// the same name, or one letter more, less or other (a name spelt two ways: "v_embarassed", "v_embarrassed_f")
bool near_key(const std::string& a, const std::string& b) {
    if (a == b) return true;
    if (a.size() == b.size()) {
        int d = 0;
        for (size_t i = 0; i < a.size(); ++i) d += a[i] != b[i];
        return d <= 1;
    }
    const std::string& s = a.size() < b.size() ? a : b;
    const std::string& l = a.size() < b.size() ? b : a;
    if (l.size() != s.size() + 1) return false;
    for (size_t i = 0; i < l.size(); ++i)
        if (l.compare(0, i, s, 0, i) == 0 && l.compare(i + 1, std::string::npos, s, i, std::string::npos) == 0) return true;
    return false;
}

// a line in five languages: five places in a row with one name, not the same bytes all (a sound's two channels are)
std::vector<size_t> records(const std::vector<Sound>& s) {
    std::vector<size_t> r;
    for (size_t k = 0; k + 5 <= s.size();) {
        bool line = s[k].key.size() >= 4;
        bool bytes_differ = s[k].bytes == 0;
        for (size_t j = 1; j < 5 && line; ++j) {
            line = !s[k + j].key.empty() && near_key(s[k].key, s[k + j].key);
            bytes_differ |= s[k + j].bytes != s[k].bytes;
        }
        if (line && bytes_differ) {
            r.push_back(k);
            k += 5;
        } else {
            ++k;
        }
    }
    return r;
}

// the game disc's lines (each of a line in five languages, and the lines alone) and the data disc's line each is
std::vector<Line> match_lines(const Header& h, const formats::Iso& ext, const std::vector<uint32_t>& x, uint32_t xlba) {
    std::vector<uint32_t> w(h.size / 4);
    std::memcpy(w.data(), &g_toc[h.at], h.size);
    const std::vector<Sound> mine = sounds(*g_game, h.wad_lba, w.data(), h.size);
    const std::vector<Sound> theirs = sounds(ext, xlba, x.data(), h.size);
    const std::vector<size_t> mr = records(mine), tr = records(theirs);
    std::vector<bool> used(tr.size()), in_line(mine.size());
    for (size_t k : mr)
        for (size_t j = 0; j < 5; ++j) in_line[k + j] = true;
    std::vector<Line> out;
    for (size_t k = 0; k < mine.size(); ++k) {
        const bool first = std::find(mr.begin(), mr.end(), k) != mr.end();
        if (mine[k].key.empty() || (in_line[k] && !first)) continue;
        const size_t n = first ? 5 : 1;
        size_t m = 0;
        for (; m < tr.size(); ++m) {
            if (used[m]) continue;
            bool same = false;
            for (size_t a = 0; a < n && !same; ++a)
                for (size_t b = 0; b < 5 && !same; ++b) same = mine[k + a].key == theirs[tr[m] + b].key;
            if (same) break;
        }
        if (m == tr.size()) continue;  // (not on the data disc: as it is)
        used[m] = true;
        for (size_t a = 0; a < n; ++a) out.push_back({mine[k + a].word, theirs[tr[m]].word});
    }
    return out;
}

// The voice language actually read: the asked one, else English (no disc for it)
int effective_voice(int text, int voice) {
    const int v = voice == kVoiceSameAsText ? text : voice;
    return voice_available(v) ? v : kLangEn;
}

// RC2.HDR with every language's voice place holding the voice language's (g_m held)
void build_patch() {
    g_patched.clear();
    const int v = effective_voice(g_text, g_voice);
    if (g_toc.empty() || (v == kLangEn && g_text == kLangEn)) return;  // (the original)
    g_patched = g_toc;
    const formats::Iso* ext = v == kLangJa ? g_ja.get() : v >= kLangFr && v <= kLangIt ? g_pal.get() : nullptr;
    const uint32_t base = v == kLangJa ? kJaBase : kPalBase;
    for (Header& h : g_headers) {
        uint8_t* p = g_patched.data() + h.at;
        std::vector<uint32_t> x;
        uint32_t xlba = 0;
        const bool have = ext != nullptr && wad_header(ext, h.name, h.size, x, xlba);
        // a sector of the data disc's WAD, as a sector from the game disc's WAD
        const auto there = [&](uint32_t rel) { return base + xlba + rel - h.wad_lba; };
        if (have && (h.size == kAudio || h.size == kLevelAudio)) {
            // the sound tables' lines: each the voice language's (its place in the data disc's line: the game's for the
            // language, the Japanese first); the game reads every line's first place (fixes.py _voice_place)
            const int d = v == kLangJa ? 1 : 0;
            if (!h.matched[d]) {
                h.lines[d] = match_lines(h, *ext, x, xlba);
                h.matched[d] = true;
                std::fprintf(stderr, "[lang] %s: %zu sounds from the %s disc's\n", h.name.c_str(), h.lines[d].size(), d != 0 ? "Japanese" : "European");
            }
            const uint32_t step = h.size == kLevelAudio ? 2 : 1, at = step * (v == kLangJa ? 0u : static_cast<uint32_t>(v - 1));
            for (const Line& l : h.lines[d]) {
                const uint32_t s = x[l.src + at];
                if (s == 0) continue;
                put32(p + 4 * l.word, there(s));
                if (step == 2) put32(p + 4 * (l.word + 1), x[l.src + at + 1]);
            }
        }
        if (h.size == kLevelAudio) continue;
        if (h.size == kAudio) {
            for (uint32_t i = 0; i < kAudioBlock; ++i) {
                const uint32_t en = le32(p + 4 * (kAudioBlock + i));
                uint32_t to = en;
                if (have && en != 0) {
                    const uint32_t blk = v == kLangJa ? 0 : static_cast<uint32_t>(v - 1);
                    const uint32_t s = x[kAudioBlock * (1 + blk) + i];
                    if (s != 0) to = there(s);
                }
                for (uint32_t b = 0; b < kAudioBlocks; ++b) put32(p + 4 * (kAudioBlock * (1 + b) + i), to);
            }
            continue;
        }
        const uint32_t first = h.size == kScene ? kSceneFirst : kSpaceFirst, n = h.size == kScene ? kSceneRecords : kSpaceRecords;
        for (uint32_t r = 0; r < n; ++r) {
            const uint32_t w = first + kRecord * r;
            const uint32_t en = le32(p + 4 * w);
            if (en == 0) continue;  // (no voice there)
            uint32_t to = en;
            if (have) {
                const uint32_t s = x[w + (v == kLangJa ? 0u : 2u * static_cast<uint32_t>(v))];
                if (s != 0) to = there(s);
            }
            for (uint32_t l = 0; l < 6; ++l) put32(p + 4 * (w + 2 * l), to);
        }
    }
}

std::string env_or(const char* name) {
    const char* e = std::getenv(name);
    return e != nullptr ? e : "";
}

}  // namespace

const formats::Iso* language_disc(bool european) { return european ? g_pal.get() : g_game; }

const char* language_code(int lang) {
    switch (lang) {
    case kVoiceSameAsText: return "same";
    case kLangEn: return "en";
    case kLangUk: return "uk";
    case kLangFr: return "fr";
    case kLangDe: return "de";
    case kLangEs: return "es";
    case kLangIt: return "it";
    case kLangJa: return "ja";
    default: return "?";
    }
}

int language_from_code(const std::string& c) {
    for (int l = kVoiceSameAsText; l <= kLangJa; ++l)
        if (c == language_code(l)) return l;
    return -2;
}

bool voice_available(int lang) {
    if (lang == kLangEn) return true;
    if (lang >= kLangFr && lang <= kLangIt) return g_pal != nullptr;
    if (lang == kLangJa) return g_ja != nullptr;
    return false;
}

int voice_language() {
    std::lock_guard<std::mutex> l(g_m);
    return effective_voice(g_text, g_voice);
}
int text_language_loaded() {
    std::lock_guard<std::mutex> l(g_m);
    return g_text_loaded;
}

int text_language() {
    std::lock_guard<std::mutex> l(g_m);
    return g_text;
}

void languages_init(const formats::Iso* game_disc, const std::string& game_path) {
    g_game = game_disc;
    if (g_game == nullptr || !g_game->read_file("RC2.HDR", g_toc)) {
        g_toc.clear();
        return;
    }
    // the data discs
    std::vector<std::string> paths;
    for (std::string s = env_or("RAC2_DATA_DISCS"); !s.empty();) {
        const size_t e = s.find(';');
        if (e != 0) paths.push_back(s.substr(0, e));
        s = e == std::string::npos ? "" : s.substr(e + 1);
    }
    if (std::FILE* f = platform::open_file("assets/data-discs.txt", "rb")) {  // (the setup's --data-disc)
        char line[4096];
        while (std::fgets(line, sizeof line, f) != nullptr) {
            std::string p = line;
            while (!p.empty() && (p.back() == '\r' || p.back() == '\n')) p.pop_back();
            if (!p.empty()) paths.push_back(p);
        }
        std::fclose(f);
    }
    // the images beside the game's and in assets/iso
    std::vector<std::filesystem::path> dirs = {"assets/iso"};
    if (!game_path.empty()) dirs.push_back(std::filesystem::path(game_path).parent_path());
    for (const auto& dir : dirs) {
        std::error_code ec;
        for (const auto& d : std::filesystem::directory_iterator(dir.empty() ? std::filesystem::path(".") : dir, ec)) {
            std::string ext = d.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (ext == ".iso") paths.push_back(d.path().string());
        }
    }
    for (const std::string& p : paths) {
        auto iso = std::make_unique<formats::Iso>();
        if (!iso->open(p)) continue;
        const std::string b = boot_name(*iso);
        std::unique_ptr<formats::Iso>& slot = b == "SCES_516.07" ? g_pal : b == "SCPS_150.56" ? g_ja : g_pal;
        if ((b != "SCES_516.07" && b != "SCPS_150.56") || slot != nullptr) continue;
        if (iso->image_size() / kSector > kPalBase) continue;  // (not past its place)
        std::fprintf(stderr, "[lang] data disc %s (%s): %s voices\n", p.c_str(), b.c_str(), b == "SCPS_150.56" ? "Japanese" : "French, German, Spanish, Italian");
        slot = std::move(iso);
    }
    // the headers in RC2.HDR: the globals in a row ({size, sector, ...}), then the levels' each at a sector
    std::map<uint32_t, std::string> by_lba;
    for (const auto& [name, f] : g_game->files()) by_lba[f.lba] = name;
    const auto note = [&](uint32_t at) {
        if (at + 8 > g_toc.size()) return;
        const uint32_t size = le32(&g_toc[at]), lba = le32(&g_toc[at + 4]);
        const auto it = by_lba.find(lba);
        if (it == by_lba.end() || at + size > g_toc.size()) return;
        const std::string& n = it->second;
        const bool scene = size == kScene && n.rfind("G/SCENE", 0) == 0 && n != "G/SCENE.WAD";
        const bool level_audio = size == kLevelAudio && n.rfind("G/AUDIO", 0) == 0 && n != "G/AUDIO.WAD";
        if (scene || level_audio || (size == kSpace && n == "G/SPACE.WAD") || (size == kAudio && n == "G/AUDIO.WAD")) {
            Header h;
            h.at = at;
            h.size = size;
            h.name = n;
            h.wad_lba = lba;
            g_headers.push_back(std::move(h));
        }
    };
    for (uint32_t at = 0; at + 8 <= g_toc.size();) {
        const uint32_t size = le32(&g_toc[at]);
        if (size == 0 || size % 4 != 0 || size > 0x10000 || by_lba.count(le32(&g_toc[at + 4])) == 0) break;
        note(at);
        at += size;
    }
    for (uint32_t at = 0; at + 8 <= g_toc.size(); at += kSector) note(at);
    std::sort(g_headers.begin(), g_headers.end(), [](const Header& a, const Header& b) { return a.at < b.at; });
    g_headers.erase(std::unique(g_headers.begin(), g_headers.end(), [](const Header& a, const Header& b) { return a.at == b.at; }), g_headers.end());
    // the variables
    const int t = language_from_code(env_or("RAC2_TEXT_LANGUAGE")), v = language_from_code(env_or("RAC2_VOICE_LANGUAGE"));
    std::lock_guard<std::mutex> l(g_m);
    if (t == kLangEn || (t >= kLangFr && t <= kLangIt)) g_text = t;
    if (v >= kVoiceSameAsText && v != kLangUk) g_voice = v;
    build_patch();
}

void languages_set(int text, int voice) {
    static const bool text_env = language_from_code(env_or("RAC2_TEXT_LANGUAGE")) >= kLangEn;
    static const bool voice_env = language_from_code(env_or("RAC2_VOICE_LANGUAGE")) >= kVoiceSameAsText;
    std::lock_guard<std::mutex> l(g_m);
    const int t = text_env ? g_text : text, v = voice_env ? g_voice : voice;
    if (t == g_text && v == g_voice) return;
    const int was = effective_voice(g_text, g_voice);
    g_text = t;
    g_voice = v;
    build_patch();
    if (effective_voice(g_text, g_voice) != was) g_ee_dirty = true;
}

bool data_disc_sector(uint32_t lba) { return lba >= kPalBase && lba < kDataDiscEnd; }

bool data_disc_read(uint32_t lba, uint32_t sectors, void* dst) {
    const formats::Iso* iso = lba >= kJaBase ? g_ja.get() : g_pal.get();
    if (iso == nullptr) return false;
    std::vector<uint8_t> b;
    const uint32_t at = lba - (lba >= kJaBase ? kJaBase : kPalBase);
    const uint64_t n = static_cast<uint64_t>(sectors) * kSector;
    if (!iso->read(at, n, b)) return false;
    b.resize(n);  // (past the image's end: zeros)
    std::memcpy(dst, b.data(), n);
    return true;
}

void languages_after_read(uint32_t lba, uint64_t bytes, uint8_t* dst) {
    if (g_toc.empty() || bytes == 0) return;
    const uint64_t start = static_cast<uint64_t>(lba) * kSector, end = start + bytes;
    const uint64_t toc0 = static_cast<uint64_t>(kHdrLba) * kSector, toc1 = toc0 + g_toc.size();
    if (end <= toc0 || start >= toc1) return;
    std::lock_guard<std::mutex> l(g_m);
    if (g_patched.empty()) return;
    const uint64_t from = std::max(start, toc0), to = std::min(end, toc1);
    std::memcpy(dst + (from - start), g_patched.data() + (from - toc0), to - from);
    // (testing, RAC2_DISC_LOG) a level's sound table read: its lines' first one as given
    static const bool log = std::getenv("RAC2_DISC_LOG") != nullptr;
    if (log)
        for (const Header& h : g_headers)
            if (h.size == kLevelAudio && toc0 + h.at >= from && toc0 + h.at + h.size <= to)
                for (int d = 0; d < 2; ++d)
                    if (h.matched[d] && !h.lines[d].empty()) {
                        const uint32_t w = h.lines[d][0].word;
                        std::fprintf(stderr, "[lang] %s's table read: its first line (word %u) at sector 0x%x, 0x%x bytes (on the disc 0x%x)\n",
                                     h.name.c_str(), w, le32(&g_patched[h.at + 4 * w]) + h.wad_lba, le32(&g_patched[h.at + 4 * w + 4]),
                                     le32(&g_toc[h.at + 4 * w]) + h.wad_lba);
                    }
}

void languages_load_starts(uint32_t lba, uint64_t bytes) {
    if (g_toc.empty() || bytes == 0) return;
    const uint64_t start = static_cast<uint64_t>(lba) * kSector, toc0 = static_cast<uint64_t>(kHdrLba) * kSector;
    if (start + bytes <= toc0 || start >= toc0 + g_toc.size()) return;
    // (always, English too: a save carries the byte -- one made in Italian, loaded with English text and no European
    // disc, would have the scenes ask for their empty Italian places)
    std::lock_guard<std::mutex> l(g_m);
    ee_write<uint8_t>(kTextByte, static_cast<uint8_t>(g_text));
    g_text_loaded = g_text;
}

void languages_keep_text() {
    // A loaded save brings back the byte it was made with (its copy of the core): the memory card's screens, then the
    // menus until the next load, were in the save's language. The byte stays the last load's (the texts shown now).
    if (ee_detail::g_ram == nullptr || g_toc.empty() || ee_read<uint8_t>(kTextByte) == g_text_loaded) return;
    std::lock_guard<std::mutex> l(g_m);
    const uint8_t was = ee_read<uint8_t>(kTextByte);
    if (was == g_text_loaded) return;
    ee_write<uint8_t>(kTextByte, static_cast<uint8_t>(g_text_loaded));
    std::fprintf(stderr, "[lang] the text byte %u (a save's) put back to %s\n", was, language_code(g_text_loaded));
}

void languages_frame() {
    if (ee_detail::g_ram == nullptr) return;
    languages_keep_text();
    if (!g_ee_dirty.exchange(false)) return;
    std::lock_guard<std::mutex> l(g_m);
    const std::vector<uint8_t>& src = g_patched.empty() ? g_toc : g_patched;
    // the copies in the EE: each header found by its first words ({size, sector}), its voice places written again
    // (one pass: the headers by their first words)
    std::map<std::pair<uint32_t, uint32_t>, const Header*> by_key;
    for (const Header& h : g_headers) by_key[{le32(&g_toc[h.at]), le32(&g_toc[h.at + 4])}] = &h;
    int found = 0;
    for (uint32_t a = 0x100000; a + 8 <= 0x2000000; a += 4) {  // (the level's tables' copies are 8 apart)
        const uint32_t size = le32(ee_detail::g_ram + a);
        if (size != kScene && size != kSpace && size != kAudio && size != kLevelAudio) continue;
        const auto it = by_key.find({size, le32(ee_detail::g_ram + a + 4)});
        if (it == by_key.end() || a + size > 0x2000000) continue;
        const Header& h = *it->second;
        for (uint32_t o = 8; o < h.size; o += 4) {
            const uint32_t w = o / 4;
            bool place;  // (a voice's place)
            if (h.size == kAudio || h.size == kLevelAudio) place = true;  // (its tables, the lines' and the blocks')
            else {
                const uint32_t first = h.size == kScene ? kSceneFirst : kSpaceFirst, n = h.size == kScene ? kSceneRecords : kSpaceRecords;
                place = w >= first && w < first + kRecord * n && (w - first) % kRecord < 12 && (w - first) % 2 == 0;
            }
            if (place) ee_write<uint32_t>(a + o, le32(&src[h.at + o]));
        }
        ++found;
    }
    std::fprintf(stderr, "[lang] voice %s: %d copies in the EE rewritten\n", language_code(effective_voice(g_text, g_voice)), found);
}

namespace {
// a PSS's sound length (its first track's SShd / SSbd: ADPCM, 28 samples in 16 bytes a channel), 0 when not found
double pss_seconds(const formats::Iso& iso, uint32_t lba) {
    std::vector<uint8_t> d;
    if (!iso.read(lba, 512 * 1024, d)) return 0;
    const auto find = [&](const char* tag) {
        for (size_t i = 0; i + 24 <= d.size(); ++i)
            if (std::memcmp(&d[i], tag, 4) == 0) return i;
        return d.size();
    };
    const size_t h = find("SShd"), b = find("SSbd");
    if (h >= d.size() || b >= d.size()) return 0;
    const uint32_t rate = le32(&d[h + 12]), ch = le32(&d[h + 16]), size = le32(&d[b + 4]);
    return rate == 0 || ch == 0 ? 0 : static_cast<double>(size) / ch / 16.0 * 28.0 / rate;
}
// MPEG.WAD's movies: {sector from the WAD, bytes} from word 4, four words each
std::vector<std::pair<uint32_t, uint32_t>> movies(const uint8_t* h, uint32_t size) {
    std::vector<std::pair<uint32_t, uint32_t>> r;
    for (uint32_t w = 4; 4 * (w + 2) <= size; w += 4)
        if (le32(h + 4 * (w + 1)) != 0) r.push_back({le32(h + 4 * w), le32(h + 4 * (w + 1))});
    return r;
}
}  // namespace

bool movie_voice(uint32_t lba, uint32_t& s_lba, uint32_t& s_bytes, int& s_track) {
    int v;
    {
        std::lock_guard<std::mutex> l(g_m);
        v = effective_voice(g_text, g_voice);
    }
    const formats::Iso* ext = v == kLangJa ? g_ja.get() : v >= kLangFr && v <= kLangIt ? g_pal.get() : nullptr;
    if (ext == nullptr || g_toc.size() < 0x328 || le32(&g_toc[0]) != 0x328) return false;
    const uint32_t mpeg = le32(&g_toc[4]);
    const auto ours = movies(g_toc.data(), 0x328);
    std::vector<uint32_t> w;
    uint32_t xlba = 0;
    if (!wad_header(ext, "G/MPEG.WAD", 0x328, w, xlba)) return false;
    const auto theirs = movies(reinterpret_cast<const uint8_t*>(w.data()), 0x328);
    for (size_t j = 0; j < ours.size(); ++j) {
        if (mpeg + ours[j].first != lba) continue;
        // the same cut: a movie of the data disc at its place or one off (the North American disc has one more), its sound
        // as long within a second
        const double len = pss_seconds(*g_game, lba);
        for (const size_t k : {j, j - 1, j + 1}) {
            if (k >= theirs.size()) continue;
            const double t = pss_seconds(*ext, xlba + theirs[k].first);
            if (len <= 0 || t <= 0 || std::abs(t - len) > 1.0) continue;
            s_lba = (v == kLangJa ? kJaBase : kPalBase) + xlba + theirs[k].first;
            s_bytes = theirs[k].second;
            s_track = v == kLangJa ? 0 : v;
            std::fprintf(stderr, "[lang] movie %zu: the %s voices' movie %zu (%.2f s against %.2f s)\n", j, language_code(v), k, t, len);
            return true;
        }
        std::fprintf(stderr, "[lang] movie %zu: no %s movie of the same cut: its own sound\n", j, language_code(v));
        return false;
    }
    return false;
}

}  // namespace rac2
