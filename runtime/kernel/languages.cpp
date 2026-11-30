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

const formats::Iso* g_game = nullptr;
std::unique_ptr<formats::Iso> g_pal, g_ja;  // the data discs
std::vector<uint8_t> g_toc;                 // the game disc's RC2.HDR as on the disc

struct Header {
    uint32_t at = 0;    // its place in RC2.HDR
    uint32_t size = 0;  // kScene, kSpace, kAudio
    std::string name;   // its WAD ("G/SCENE3.WAD")
    uint32_t wad_lba = 0;
};
std::vector<Header> g_headers;

std::mutex g_m;
int g_text = kLangEn, g_voice = kVoiceSameAsText;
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
    for (const Header& h : g_headers) {
        uint8_t* p = g_patched.data() + h.at;
        std::vector<uint32_t> x;
        uint32_t xlba = 0;
        const bool have = ext != nullptr && wad_header(ext, h.name, h.size, x, xlba);
        // a sector of the data disc's WAD, as a sector from the game disc's WAD
        const auto there = [&](uint32_t rel) { return base + xlba + rel - h.wad_lba; };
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
        if (scene || (size == kSpace && n == "G/SPACE.WAD") || (size == kAudio && n == "G/AUDIO.WAD")) g_headers.push_back({at, size, n, lba});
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
}

void languages_load_starts(uint32_t lba, uint64_t bytes) {
    if (g_toc.empty() || bytes == 0) return;
    const uint64_t start = static_cast<uint64_t>(lba) * kSector, toc0 = static_cast<uint64_t>(kHdrLba) * kSector;
    if (start + bytes <= toc0 || start >= toc0 + g_toc.size()) return;
    // (always, English too: a save carries the byte -- one made in Italian, loaded with English text and no European
    // disc, would have the scenes ask for their empty Italian places)
    std::lock_guard<std::mutex> l(g_m);
    ee_write<uint8_t>(kTextByte, static_cast<uint8_t>(g_text));
}

void languages_frame() {
    if (!g_ee_dirty.exchange(false) || ee_detail::g_ram == nullptr) return;
    std::lock_guard<std::mutex> l(g_m);
    const std::vector<uint8_t>& src = g_patched.empty() ? g_toc : g_patched;
    // the copies in the EE: each header found by its first words ({size, sector}), its voice places written again
    int found = 0;
    for (const Header& h : g_headers) {
        uint32_t key[2] = {le32(&g_toc[h.at]), le32(&g_toc[h.at + 4])};
        for (uint32_t a = 0x100000; a + h.size <= 0x2000000; a += 16) {
            if (std::memcmp(ee_detail::g_ram + a, key, 8) != 0) continue;
            for (uint32_t o = 8; o < h.size; o += 4) {
                const uint32_t w = o / 4;
                bool place;  // (a voice's place)
                if (h.size == kAudio) place = w >= kAudioBlock;
                else {
                    const uint32_t first = h.size == kScene ? kSceneFirst : kSpaceFirst, n = h.size == kScene ? kSceneRecords : kSpaceRecords;
                    place = w >= first && w < first + kRecord * n && (w - first) % kRecord < 12 && (w - first) % 2 == 0;
                }
                if (place) ee_write<uint32_t>(a + o, le32(&src[h.at + o]));
            }
            ++found;
        }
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
