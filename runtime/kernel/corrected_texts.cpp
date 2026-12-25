// See corrected_texts.h.
#include "corrected_texts.h"

#include "ee_memory.h"
#include "languages.h"

#include <formats/iso9660.h>
#include <rac/formats/wad_lz.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2 {

namespace {

// The strings' block: in the PS2 kernel's first megabyte, past the Options pages' (rc_menu.cpp: 0xf0000 .. 0xf1000)
constexpr uint32_t kBlock = 0x000f4000u, kBlockEnd = 0x00100000u;
constexpr int kLanguages = 8;

// ---- what is taken ----
enum : uint8_t { E = 1, F = 2, G = 4, S = 8, I = 16, All = F | G | S | I };
struct Take {
    int32_t first, last;  // American ids
    uint8_t languages;
};
// Only plain corrections: a wrong planet, number, name or weapon, a text in another language or cut short, a button spelt out
// where the others show it. Not the rest of what the European disc changes: shorter wording and line breaks, the game's European
// title and its memory card's messages, what it calls the console's parts, and its own new mistakes.
constexpr Take kTaken[] = {
    {4596, 4596, All}, {4606, 4611, All},                                        // the places' names in coordinates
    {2855, 2855, All}, {4570, 4570, All}, {4572, 4572, All}, {4574, 4574, All},  // numbers
    {10204, 10204, All}, {10205, 10205, F | G | I}, {10206, 10207, All}, {11848, 11849, All}, {12142, 12142, All},
    {12014, 12014, All},                                                         // the wrong villain
    {2781, 2781, E | All}, {4630, 4630, All}, {4670, 4670, All}, {4691, 4691, All}, {4713, 4713, All},  // a weapon's old name
    {2694, 2694, F}, {2754, 2754, F}, {4798, 4798, F}, {4813, 4813, F}, {4829, 4829, F}, {7143, 7143, F}, {7186, 7186, F}, {7202, 7202, F},
    {12593, 12593, G | S | I}, {12265, 12265, G | S | I},                        // a placeholder; another thing's description
    {12734, 12734, All},                                                         // the last sentence missing
    {12066, 12070, All}, {12164, 12178, All},                                    // ordinals with a sign the font does not have
    {2475, 2475, E | I}, {2478, 2478, E | I}, {2482, 2482, E | I}, {2613, 2613, E | F | G | I}, {2627, 2627, E | F}, {2639, 2639, E},
    // Italian: texts in Spanish, placeholders and buttons in words, cut or wrong ones, names, agreement
    {12015, 12015, I}, {12968, 12968, S | I}, {13000, 13000, S | I},
    {2537, 2537, I}, {10183, 10184, I}, {11651, 11651, I}, {11653, 11654, G | I}, {11656, 11656, I}, {11657, 11657, G | I},
    {11730, 11730, G | I}, {12429, 12429, I}, {12433, 12433, I}, {12447, 12447, I},
    {12089, 12089, I}, {12374, 12374, I}, {12707, 12707, I}, {2727, 2727, I},
    {2909, 2909, I}, {4634, 4634, I}, {4676, 4676, I}, {4679, 4679, I}, {4816, 4816, I}, {4831, 4831, I}, {7054, 7055, I},
    // Spanish: thirty texts each in another's place, cut ones, misspellings
    {12510, 12539, S}, {2492, 2492, S}, {2503, 2503, S}, {12382, 12382, S}, {12383, 12383, G | S}, {12390, 12390, G | S},
    {12413, 12413, S}, {11649, 11649, S}, {12100, 12100, S},
    // German: cut texts, buttons in words
    {11731, 11733, G}, {11738, 11738, G}, {12723, 12723, G},
    {2504, 2504, G}, {2515, 2515, G}, {2559, 2559, G}, {2603, 2603, G}, {2624, 2625, G}, {2633, 2633, G}, {4395, 4395, G}, {4405, 4405, G},
    {4431, 4431, G}, {10142, 10142, G}, {11613, 11613, G}, {11637, 11637, G}, {11652, 11652, G}, {11655, 11655, G}, {11658, 11659, G},
    {11716, 11716, G}, {11729, 11729, G}, {11736, 11736, G}, {11989, 11990, G}, {11997, 11997, G}, {12010, 12010, G}, {12103, 12103, G},
    // French
    {11810, 11810, F}, {11881, 11881, F}, {12401, 12401, F},
};
// The memory card's messages that ask for 350 KB where the game needs 475: the American string with its number corrected (the European
// ones name that game's title too)
constexpr Take kCardSize[] = {{11753, 11754, F | G | I}, {11756, 11759, F | G | I}};

// ---- the European disc's numbers ----
// It numbers part of its texts again: American ids `first` .. `last`, and what to add. A text alone (first) before the run it is in.
struct Shift {
    int32_t first, last, by;
};
constexpr Shift kShifts[] = {
    {2473, 2788, 0}, {2832, 2910, 0}, {4388, 4836, 0}, {6214, 6217, 0}, {7052, 7057, 4}, {7085, 7111, -57}, {7135, 7150, -214},
    {7179, 7193, -117}, {7194, 7207, -116}, {7209, 7209, -154}, {7210, 7210, -133}, {9965, 9969, -3028}, {9982, 9991, -2890},
    {9999, 10002, -3057}, {10003, 10006, -2901}, {10010, 10012, -3064}, {10014, 10015, -2908}, {10017, 10018, -2909},
    {10131, 10239, -5294}, {10240, 10243, -3130}, {10245, 10245, -3131}, {11622, 11622, -4490}, {11598, 11784, -8687},
    {11785, 11785, -6735}, {11786, 12003, -8688}, {12063, 12063, -7006}, {12004, 12231, -8411}, {12232, 12232, -7174},
    {12233, 12470, -8412}, {12471, 12471, -7412}, {12472, 12487, -8413}, {12488, 12502, -7428}, {12663, 12663, -6444},
    {12503, 12739, -8428}, {12740, 12773, -8424}, {12778, 12778, -6064}, {12774, 12779, -7698}, {12780, 12780, -5831},
    {12781, 12817, -8430}, {12822, 12822, -6106}, {12826, 12826, -6109}, {12832, 12832, -6114}, {12842, 12842, -6123},
    {12818, 12887, -7735}, {12888, 12950, -5938}, {12959, 12968, -5946}, {12972, 12975, -5949}, {13000, 13000, -5973},
};

uint8_t language_bit(int lang) {
    switch (lang) {
    case kLangEn: return E;
    case kLangFr: return F;
    case kLangDe: return G;
    case kLangEs: return S;
    case kLangIt: return I;
    default: return 0;
    }
}

uint32_t le32(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    if (at <= b.size() && b.size() - at >= 4) std::memcpy(&v, b.data() + at, 4);
    return v;
}

// ---- in the game ----
std::atomic<bool> g_on{false};
bool g_read = false;  // (the game's thread) the discs read, once
std::vector<TextTable> g_us, g_pal;
int g_lang = -1;      // the language the block is laid out for
TextTable g_strings;  // its corrections
std::map<int32_t, uint32_t> g_where;  // American id -> its string's address in the block

// -1: the row decides
int env_choice() {
    static const int v = [] {
        const char* e = std::getenv("RAC2_CORRECTED_TEXTS");
        return e == nullptr || (e[0] != '0' && e[0] != '1') ? -1 : e[0] - '0';
    }();
    return v;
}

void lay_out(int lang) {
    if (!g_read) {
        g_read = true;
        g_us = disc_texts(*language_disc(false));
        g_pal = disc_texts(*language_disc(true));
        if (g_us.empty() || g_pal.empty()) std::fprintf(stderr, "[lang] corrected texts: a disc's texts not found, none corrected\n");
    }
    g_lang = lang;
    g_strings.clear();
    g_where.clear();
    if (g_us.empty() || g_pal.empty()) return;
    uint32_t at = kBlock;
    for (auto& [id, s] : corrections(lang, g_us[static_cast<size_t>(lang)], g_pal[static_cast<size_t>(lang)])) {
        if (at + s.size() + 1 > kBlockEnd) break;
        g_where[id] = at;
        at += static_cast<uint32_t>(s.size()) + 1;
        g_strings[id] = s;
    }
    std::fprintf(stderr, "[lang] corrected texts: %zu in %s from the European disc, %u bytes\n", g_where.size(), language_code(lang), at - kBlock);
}

}  // namespace

std::vector<TextTable> text_tables(const std::vector<uint8_t>& b, size_t at) {
    std::vector<TextTable> out(kLanguages);
    if (at >= b.size() || b.size() - at < 4 * kLanguages) return {};
    for (size_t l = 0; l < kLanguages; ++l) {
        const uint32_t offset = le32(b, at + 4 * l);
        if (offset == 0 || offset > b.size() - at || b.size() - at - offset < 8) continue;
        const size_t table = at + offset;
        const uint32_t count = le32(b, table);
        if (count > (b.size() - table - 8) / 16) return {};  // (not a block of texts)
        for (uint32_t i = 0; i < count; ++i) {
            const size_t record = table + 8 + 16 * static_cast<size_t>(i);
            const uint32_t string = le32(b, record);
            if (string >= b.size() - table) return {};
            const auto from = b.begin() + static_cast<std::ptrdiff_t>(table + string), to = std::find(from, b.end(), uint8_t{0});
            if (to == b.end()) return {};
            out[l][static_cast<int32_t>(le32(b, record + 4))] = std::string(from, to);
        }
    }
    return out;
}

std::vector<TextTable> disc_texts(const rac::io::IsoImage& iso) {
    // G/MISC.WAD: from +8 {sector, sectors} pairs, the fifth the front end's data (WAD LZ): {offset, size} pairs, the texts' at +0x48
    constexpr uint32_t kSector = 2048;
    const formats::IsoFile* f = iso.find("G/MISC.WAD");
    std::vector<uint8_t> head, packed, b;
    if (f == nullptr || !iso.read(f->lba, kSector, head) || head.size() < kSector) return {};
    const uint32_t sector = le32(head, 8 + 4 * 8), sectors = le32(head, 8 + 4 * 8 + 4);
    if (sector == 0 || sectors == 0 || sectors > 0x4000) return {};
    if (!iso.read(f->lba + sector, static_cast<uint64_t>(sectors) * kSector, packed)) return {};
    if (!rac::formats::is_wad_lz(packed.data(), packed.size()) || !rac::formats::wad_lz_decompress(packed.data(), packed.size(), b)) return {};
    const uint32_t texts = le32(b, 0x48);
    std::vector<TextTable> t = texts == 0 ? std::vector<TextTable>{} : text_tables(b, texts);
    if (!t.empty() && t[kLangEn].empty()) t.clear();
    return t;
}

int32_t european_text(int32_t id) {
    for (const Shift& s : kShifts)
        if (id >= s.first && id <= s.last) return id + s.by;
    return -1;
}

TextTable corrections(int lang, const TextTable& us, const TextTable& pal) {
    TextTable out;
    const uint8_t bit = language_bit(lang);
    for (const Take& t : kTaken) {
        if ((t.languages & bit) == 0) continue;
        for (int32_t id = t.first; id <= t.last; ++id) {
            const auto s = pal.find(european_text(id));
            if (s != pal.end() && !s->second.empty() && us.count(id) != 0) out[id] = s->second;
        }
    }
    for (const Take& t : kCardSize) {
        if ((t.languages & bit) == 0) continue;
        for (int32_t id = t.first; id <= t.last; ++id) {
            const auto s = us.find(id);
            if (s == us.end()) continue;
            const size_t n = s->second.find("350");
            if (n == std::string::npos || s->second.find("350", n + 3) != std::string::npos) continue;
            out[id] = std::string(s->second).replace(n, 3, "475");
        }
    }
    return out;
}

bool corrected_texts_available() { return language_disc(false) != nullptr && language_disc(true) != nullptr; }

void corrected_texts_set(bool on) { g_on.store(on, std::memory_order_relaxed); }

uint32_t corrected_text(uint32_t id) {
    const int env = env_choice();
    if (env >= 0 ? env == 0 : !g_on.load(std::memory_order_relaxed)) return 0;
    if (ee_detail::g_ram == nullptr || !corrected_texts_available()) return 0;
    if (const int lang = text_language_loaded(); lang != g_lang) lay_out(lang);
    const auto at = g_where.find(static_cast<int32_t>(id));
    if (at == g_where.end()) return 0;
    // (written as it is asked for: whatever a load does to the block, the string is there)
    const std::string& s = g_strings[at->first];
    std::memcpy(ee_detail::g_ram + at->second, s.c_str(), s.size() + 1);
    return at->second;
}

}  // namespace rac2
