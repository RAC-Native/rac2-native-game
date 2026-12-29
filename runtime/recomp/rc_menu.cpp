// Options > Graphics: see rc_menu.h.
#include <runtime/recomp/rc_menu.h>
#include <runtime/kernel/corrected_texts.h>
#include <runtime/recomp/rc_menu_pointer.h>
#include <runtime/recomp/rc_runtime.h>

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include "rc_pause_text.h"
#include "rc_menu_screen.h"

namespace rac2::rc {

namespace {

// the EE RAM block (rc_menu.h): our pages, then our strings
constexpr int kMaxPages = 6;
constexpr int kTitlePage = kMaxPages;  // (the title's own page, menu_set_title_page: after the six)
constexpr uint32_t kPage = 0x000f0000u;  // (page p at kPage + p * kPageSize)
// (a page is more than its 0x100 bytes of boxes: the level's pages lie 0x138 .. 0x308 apart, and the menu reads past
// 0x100 -- a second copy 0x100 after the first had the first's menu jump to nowhere. The Camera page's 0x200 copied)
constexpr uint32_t kPageSize = 0x200;
constexpr uint32_t kStrings = kPage + kMaxPages * kPageSize;
constexpr uint32_t kStringSize = 0x40;
constexpr uint32_t kTitlePageAt = 0x000f2000u;  // (past the strings and the title's list, which stay where they were)
uint32_t page_at(int p) { return p == kTitlePage ? kTitlePageAt : kPage + static_cast<uint32_t>(p) * kPageSize; }
enum Slot : uint32_t { kSlotEntry, kSlotHelp, kSlotName, kSlotValue, kSlotPage, kSlots,
                       kSlotItem = (kTitlePageAt + kPageSize - kStrings) / kStringSize };  // (past the title's page, for the same reason)

// our texts' ids (after every id of the game's table, which end at 0x32c8): page p's entry and help
constexpr uint32_t kTextEntry = 0x7e00, kTextHelp = 0x7e01;
uint32_t text_entry(int p) { return kTextEntry + 2 * static_cast<uint32_t>(p); }
uint32_t text_help(int p) { return kTextHelp + 2 * static_cast<uint32_t>(p); }

constexpr uint32_t kOne = 0x3f800000u;  // 1.0f, an entry's alpha
constexpr uint32_t kEntrySize = 0x14;
// the Options list's entries' texts, in order (rc_menu.h); Camera's is the 6th
constexpr uint32_t kOptionIds[8] = {0x2d93, 0x2d94, 0x2d95, 0x2d61, 0x2d97, 0x2d98, 0x2d99, 0x2d9b};
constexpr int kCamera = 5;
constexpr int kShown = 8;                 // the list's rows (its frame's bars)
constexpr int kEntriesMax = kShown + kMaxPages;  // with our pages, after Camera
constexpr uint32_t kOptionsList = 1;      // the list widget's lists: the Options list is the second (+0x2fc)
constexpr uint32_t kTableSize = 0x20;     // the help and icon tables: one per list
// the Camera widget's rows' texts (its draw looks each up, then its value)
constexpr uint32_t kCameraRows[4] = {0x2de2, 0x2de1, 0x2f18, 0x31e4};
constexpr int kPageRows = 4;
constexpr int kWideRow = 3;  // the Camera page's last row: the game's own 16:9 (rc_menu.h), not shown
// the game's display list (rc_menu.h): 16:9, Progressive Scan, Vibration, Subtitles
constexpr uint32_t kDisplayIds[4] = {0x31e4, 0x31e5, 0x2d9a, 0x2d99};
constexpr int kDisplayDropped = 2;
// the pad's new presses (the menu's word)
constexpr uint32_t kUp = 0x1000, kRight = 0x2000, kDown = 0x4000, kLeft = 0x8000, kCross = 0x40;

const MenuPage* g_pages[kMaxPages + 1] = {};
int g_count = 0;   // our pages (the title's own not counted)
bool title_page() { return g_pages[kTitlePage] != nullptr; }
int g_cur = 0;     // the one shown (ours)
int g_open = -1;   // the one open since the Options list was last shown
const MenuPage* g_page = nullptr;  // g_pages[g_cur]

// the Options list's window over its entries (the level's tables, rewritten in place)
struct Window {
    uint32_t items = 0, help = 0, icons = 0;  // the list's entries, the help texts' ids, the icons' indices
    uint32_t entry[kEntriesMax][5] = {};
    uint32_t entry_help[kEntriesMax] = {}, entry_icon[kEntriesMax] = {};
    uint32_t camera = 0; // keep the template even when Camera is a child of Controls
    int top = 0, count = 0;
} g_list;

int entries() { return g_list.count; }

// the title menu's Options page (rc_menu.h): a list of 4 rows, the window over our pages' entries then the game's own
constexpr int kTitleShown = 4;
constexpr uint32_t kTitleItems = kStrings + kSlots * kStringSize;                 // the rows' entries and the end
constexpr uint32_t kTitleIcons = kTitleItems + (kTitleShown + 1) * kEntrySize;  // the rows' icons
struct Title {
    uint32_t entry[kMaxPages + 5][5] = {};
    uint32_t icon[kMaxPages + 5] = {};
    uint32_t icons[4] = {};  // the game's table's
    int count = 0, top = 0;
} g_title;
bool g_sections = false;
bool g_title_pages = false;  // our pages were made last for the title's (their parent)

// our pages: the selected row and the first shown; the widget's hooks running the original
int g_sels[kMaxPages + 1] = {}, g_tops[kMaxPages + 1] = {};
bool g_in_update = false, g_in_draw = false;
int g_draw_row = -1;  // (the draw) the row whose name was looked up last: the next lookup is its value

uint32_t r32(uint32_t a) { return rd<uint32_t>(a); }
void w32(uint32_t a, uint32_t v) { wr<uint32_t>(a, v); }
uint32_t arg(const Ctx& c, int r) { return c.r32(r); }

// Latin-1 letters in the game's one-byte font, indexed by the second UTF-8 byte.
std::string glyphs(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned char ch = text[i];
        if (ch == 0xc2 && i + 1 < text.size()) {
            const auto code = static_cast<unsigned char>(text[++i]);
            ch = code == 0xbf ? 0xaf : code == 0xa1 ? 0xae : '?';
        } else if (ch == 0xc5 && i + 1 < text.size() && static_cast<unsigned char>(text[i + 1]) == 0x93) {
            ++i;
            ch = 0xb0; // oe ligature
        } else if (ch == 0xc3 && i + 1 < text.size()) {
            ch = static_cast<unsigned char>(text[++i]);
            bool capital = ch >= 0x80 && ch <= 0x9c;  // (a capital: its small letter's code, then the font's four before it)
            if (capital) ch = static_cast<unsigned char>(ch + 0x20);
            if (ch >= 0xa0 && ch <= 0xbc) {
                constexpr unsigned char accents[] = {
                    0x85, 0x84, 0x86, 'a', 0x87, 'a', 'a', 0xab,
                    0x8d, 0x8c, 0x8e, 0x8f, 0x95, 0x94, 0x96, 0x97,
                    'd', 0xa9, 0x9d, 0x9c, 0x9e, 'o', 0x9f, '/',
                    'o', 0xa5, 0xa4, 0xa6, 0xa7};
                ch = accents[ch - 0xa0];
                // the font: a vowel's capitals (acute, grave, circumflex, diaeresis) then its small ones; N~ and C, one before
                if (capital) ch = static_cast<unsigned char>(ch < 0x80 ? ch - 0x20 : ch >= 0xa8 ? ch - 1 : ch - 4);
            } else ch = ch == 0x9f ? 0xac : '?';
        } else if (ch >= 0x7f) ch = '?';
        out.push_back(static_cast<char>(ch));
    }
    return out;
}

// a string into its slot (the game's font: ASCII and the pad's buttons, 0x10 .. 0x17; no more than the slot holds)
uint32_t put(Slot s, const std::string& input) {
    const auto text = g_sections ? glyphs(input) : input;
    const uint32_t at = kStrings + s * kStringSize;
    uint32_t n = 0;
    for (; n < text.size() && n < kStringSize - 1; ++n) {
        const unsigned char ch = static_cast<unsigned char>(text[n]);
        wr<uint8_t>(at + n, (ch >= 0x20 && ch < (g_sections ? 0xb1 : 0x7f)) || (ch >= 0x10 && ch < 0x18) ? ch : '?');
    }
    wr<uint8_t>(at + n, 0);
    return at;
}

bool is_options(uint32_t list) {
    if (list < 0x100000u || list >= 0x2000000u - kEntriesMax * kEntrySize) return false;
    for (int i = 0; i < 8; ++i)
        if (r32(list + i * kEntrySize) != kOne || r32(list + i * kEntrySize + 4) != kOptionIds[i]) return false;
    return r32(list + 8 * kEntrySize) == 0 && r32(list + kCamera * kEntrySize + 8) == 3;  // (the end; Camera's: a page)
}

// the window's entries written over the list's own
void window_write() {
    for (int i = 0; i < kShown; ++i) {
        const int e = g_list.top + i;
        for (int k = 0; k < 5; ++k) w32(g_list.items + i * kEntrySize + k * 4, g_list.entry[e][k]);
        w32(g_list.help + i * 4, g_list.entry_help[e]);
        w32(g_list.icons + i * 4, g_list.entry_icon[e]);
    }
}
bool window_there() {
    for (int i = 0; i < kShown; ++i)
        if (r32(g_list.items + i * kEntrySize + 4) != g_list.entry[g_list.top + i][1]) return false;
    return true;
}

void title_write() {
    for (int i = 0; i < kTitleShown; ++i) {
        for (uint32_t k = 0; k < 5; ++k) w32(kTitleItems + i * kEntrySize + k * 4, g_title.entry[g_title.top + i][k]);
        w32(kTitleIcons + i * 4, g_title.icon[g_title.top + i]);
    }
    for (uint32_t k = 0; k < kEntrySize; k += 4) w32(kTitleItems + kTitleShown * kEntrySize + k, 0);
}

// our pages: the Camera page's copies (its frame, its handlers: its widget), with its parent or `parent`
void pages_make(uint32_t camera, uint32_t parent) {
    for (int p = 0; p <= kTitlePage; ++p) {
        if (p == kTitlePage ? !title_page() || parent == 0 : p >= g_count) continue;
        const uint32_t page = page_at(p);
        for (uint32_t i = 0; i < kPageSize; i += 4) w32(page + i, r32(camera + i));
        if (parent != 0) w32(page + 0xe0, parent);
    }
    g_title_pages = parent != 0;
}

// the current page is ours (the menu's state at `state`): g_cur and g_page made it
bool ours(uint32_t state) {
    if (g_count == 0 || (g_list.items == 0 && !g_title_pages)) return false;
    const uint32_t at = r32(state + 0x14);
    for (int p = 0; p <= kTitlePage; ++p)
        if (g_pages[p] != nullptr && at == page_at(p)) {
            g_cur = p;
            g_page = g_pages[p];
            return true;
        }
    return false;
}
// a page's rows now (its count may change as it is stepped)
int rows(const MenuPage* page) { return page->count != nullptr ? page->count(page->user) : page->rows; }
// the rows the selection moves over (the notes after them)
int selectable(const MenuPage* page) { return std::max(rows(page) - page->notes, 1); }

void sound(Ctx& c, uint32_t snd, uint32_t which) {
    c.set32(4, static_cast<int32_t>(which));
    c.set32(5, 0);
    c.set32(6, 0);
    call(c, snd);
}

// The complete host menu installed by GraphicsMenu::attach, in the pause menu and the title's. Standalone pages keep the
// stock widget's four rows.
enum Page { Display, Graphics, Controls, Language, Gameplay, Exit, PageCount };
constexpr int kVisible = 8;
constexpr uint32_t kL1 = 4, kR1 = 8;

static_assert(PageCount == kTitlePage);

bool redesigned() { return g_sections; }
// a page's name and its entry's help, in the game's language (UTF-8)
std::string page_text(int p, MenuPage::Text what) {
    if (p == kTitlePage) return g_pages[p]->text(g_pages[p]->user, what, language());
    return what == MenuPage::Text::Help ? page_help(p) : tr(g_pages[p]->entry);
}

uint32_t jal(uint32_t pc);
using Setting = GameSetting;
constexpr uint32_t kRumble = 0x1a7bb2;
constexpr uint32_t kMusic = 0x1a7b9c, kEffects = 0x1a7ba0;

struct Pause {
    Section section = Section::Count; // the Controls index
    int parent = 0;
    bool armed = false;
    bool child() const { return g_cur == Controls && section != Section::Count; }
    void close() {
        armed = false;
        if (!child()) return;
        section = Section::Count;
        g_sels[Controls] = parent;
        g_tops[Controls] = 0;
    }
    std::vector<PauseRow> lines;
    uint32_t draw = 0, measure = 0;
    int start = 0, pitch = 0;  // (the rows as last drawn: the mouse's)
    bool tabs() const { return g_cur == Controls && section == Section::Style; }
    bool volume_dirty = false;
    void change(Ctx& c, const PauseRow& line, int dir) {
        auto flip = [&](uint32_t at) { wr<uint8_t>(at, dir > 0); };
        switch (line.setting) {
        case Setting::Music:
        case Setting::Effects: {
            const auto at = line.setting == Setting::Music ? kMusic : kEffects;
            w32(at, std::clamp(int(r32(at)) + dir * 30, 0, 1024));
            volume_dirty = true;
            break;
        }
        case Setting::Stereo:
            if (r32(0x1a7b98) != unsigned(dir > 0)) {
                w32(0x1a7b98, dir > 0);
                c.set32(4, dir < 0);
                call(c, 0x132938); // original Mono / Stereo action, shared core
            }
            break;
        case Setting::Vertical: w32(0x1a7ba4, dir < 0); break;
        case Setting::Horizontal: w32(0x1a7ba8, dir < 0); break;
        case Setting::Speed: w32(0x1a7bac, std::clamp(int(r32(0x1a7bac)) + dir, 0, 2)); break;
        case Setting::QuickPause: flip(0x1a7bb3); break;
        case Setting::TextHelp: flip(0x1a7b95); break;
        case Setting::VoiceHelp: flip(0x1a7b94); break;
        case Setting::Subtitles: flip(0x1a7b96); break;
        case Setting::Rumble:
            wr<uint8_t>(kRumble, line.source->step_vibration(line.source->user, line.index, dir, rd<uint8_t>(kRumble) != 0));
            break;
        case Setting::None: line.source->step(line.source->user, line.index, dir); break;
        }
    }
    void refresh() {
        lines.clear();
        auto append = [&](int p) {
            const MenuPage* page = g_pages[p];
            const int count = selectable(page);
            for (int i = 0; i < count; ++i) {
                PauseRow line{page, i, {}, {}, {}};
                page->row(page->user, i, line.name, line.value);
                line.enabled = !page->enabled || page->enabled(page->user, i);
                if (p == Display) {
                    const int target = i == page->vibration_row ? Controls : i == page->game_speed_row ? Gameplay : Display;
                    if (target != g_cur) continue;
                    if (target == Controls) {
                        line.setting = Setting::Rumble;
                        if (!rd<uint8_t>(kRumble)) line.value = "Off";
                    }
                }
                if (p == Exit && menu_hd()) {
                    if (line.value != "No") line.value = "Yes";
                    line.action = Action::Confirm;
                } else if (p == Exit && line.value != "No") line.action = Action::Confirm;
                lines.push_back(std::move(line));
            }
        };
        auto native = [&](Setting key, const char* name, const std::string& value, const char* hint = nullptr) {
            lines.push_back({nullptr, 0, tr(name), tr(value), tr(hint ? hint : name)});
            lines.back().setting = key;
        };
        auto toggle = [&](Setting key, uint32_t at, const char* name, const char* hint) {
            native(key, name, rd<uint8_t>(at) ? "On" : "Off", hint);
        };
        if (g_cur == kTitlePage) {
            g_page->section(*g_page, Section::Count, language(), lines);
        } else if (g_cur == Controls) {
            if (section == Section::Camera) {
                native(Setting::Vertical, "Vertical axis", r32(0x1a7ba4) ? "Normal" : "Inverted", "Axes and rotation speed");
                native(Setting::Horizontal, "Horizontal axis", r32(0x1a7ba8) ? "Normal" : "Inverted", "Axes and rotation speed");
                constexpr const char* speed[] = {"Slow", "Medium", "Fast"};
                native(Setting::Speed, "Rotation speed", speed[std::min(2u, r32(0x1a7bac))], "Axes and rotation speed");
            } else if (child()) {
                if (section == Section::Feedback) append(Display);
                g_page->section(*g_page, section, language(), lines);
            } else {
                for (int i = 0; i < static_cast<int>(Section::Count); ++i) {
                    lines.push_back({nullptr, i, section_name(static_cast<Section>(i)), {}, {}});
                    lines.back().action = Action::Open;
                }
            }
        } else {
            if (g_cur == Language) {
                auto volume = [&](Setting key, uint32_t at, const char* name) {
                    native(key, name, std::to_string((r32(at) * 100 + 512) / 1024) + " / 100");
                    lines.back().action = Action::Volume;
                };
                volume(Setting::Music, kMusic, "Music volume");
                volume(Setting::Effects, kEffects, "Effects volume");
                native(Setting::Stereo, "Sound", r32(0x1a7b98) ? "Stereo" : "Mono", "Output mode");
            }
            append(g_cur);
            if (g_cur == Language) toggle(Setting::Subtitles, 0x1a7b96, "Subtitles", "Subtitles in the movies");
            if (g_cur == Gameplay) {
                toggle(Setting::QuickPause, 0x1a7bb3, "Quick Select pause", "Pause while choosing a weapon.");
                toggle(Setting::TextHelp, 0x1a7b95, "Help text", "Show gameplay tips.");
                toggle(Setting::VoiceHelp, 0x1a7b94, "Spoken help", "Play spoken tips.");
                append(Display);
            }
        }
        for (auto& line : lines) {
            if (g_cur == kTitlePage) break;  // (its words are whole: a mod's name is not one of ours to translate)
            if (line.action == Action::Bind) line.button = binding_icon(line.name);
            localize(line);
        }
        int& sel = g_sels[g_cur];
        const int first = tabs() && lines.size() > 1 ? 1 : 0;
        sel = std::clamp(sel, first, static_cast<int>(lines.size()) - 1);
        if (lines[sel].action != Action::Reset) armed = false;
        if (armed) {
            lines[sel].value = tr("Confirm reset?");
            lines[sel].help = tr("Cross again to reset. Triangle cancels.");
        }
        int& top = g_tops[g_cur];
        top = std::clamp(top, std::max(0, sel - kVisible + 1), std::min(sel, std::max(0, static_cast<int>(lines.size()) - kVisible)));
    }
    void update(Ctx& c, uint32_t pad, uint32_t snd) {
        if (!(pad & (kUp | kDown | kLeft | kRight | kCross | kL1 | kR1))) return;
        refresh();
        int& sel = g_sels[g_cur];
        int n = static_cast<int>(lines.size());
        const int first = tabs() && n > 1 ? 1 : 0;
        if (pad & (kUp | kDown)) {
            if (g_page->moved != nullptr) g_page->moved(g_page->user);
            if (n - first < 2) return;
            armed = false;
            sel += (pad & kUp) ? -1 : 1;
            if (sel < first) sel = n - 1;
            if (sel >= n) sel = first;
            sound(c, snd, 3);
            return;
        }
        const bool shoulder = (pad & (kL1 | kR1)) != 0;
        if (shoulder && !tabs()) return;
        const auto& line = lines[shoulder ? 0 : sel];
        const int dir = (pad & (kLeft | kL1)) ? -1 : (pad & (kRight | kR1)) ? 1 : 0;
        if (shoulder) {
            line.source->step(line.source->user, line.index, dir);
            sel = g_tops[g_cur] = 0;
        } else if (dir) {
            if (line.action != Action::Change && line.action != Action::Volume && line.action != Action::Detect && line.action != Action::Confirm) return;
            change(c, line, dir);
        } else if (pad & kCross) {
            if (line.action == Action::Open) {
                parent = sel;
                section = static_cast<Section>(line.index);
                sel = g_tops[g_cur] = 0;
            } else if (line.action == Action::Reset && !armed) {
                armed = true;
            } else {
                if (line.action == Action::Tab || (line.action == Action::Change && g_cur != kTitlePage) || line.action == Action::Volume) return;
                armed = false;
                line.source->step(line.source->user, line.index, 0);
            }
        } else
            return;
        sound(c, snd, 4);
    }
} g_pause;

// Camera's second centred label and its width function, from this overlay's own calls.
// Same offsets in all 27 levels. Do not patch the code or the shared glyph data.
uint32_t jal(uint32_t pc) {
    const auto word = r32(pc);
    return word >> 26 == 3 ? (word & 0x03ffffffu) << 2 : 0;
}

void draw_pause(const Ctx& source) {
    const int sel = g_sels[g_cur], top = g_tops[g_cur], n = static_cast<int>(g_pause.lines.size());
    const uint32_t bright = arg(source, 20), normal = 0x789f9f9f, ice = 0x80d4bc80;
    auto width = [&](const std::string& str) {
        Ctx c = source;
        c.set32(4, put(kSlotPage, str));
        c.set32(5, -1);
        call(c, g_pause.measure);
        return static_cast<int>(arg(c, 2));
    };
    auto label = [&](int x, int y, uint32_t color, const std::string& str) {
        Ctx c = source;
        c.set32(4, x);
        c.set32(5, y);
        c.set32(6, static_cast<int32_t>(color));
        c.set32(7, put(kSlotPage, str));
        c.set32(8, -1);
        call(c, g_pause.draw);
    };
    auto fit = [&](std::string str, int space) {
        if (width(str) <= space) return str;
        while (!str.empty() && width(str + "..") > space) {
            while (str.size() > 1 && (static_cast<unsigned char>(str.back()) & 0xc0) == 0x80) str.pop_back();  // (a letter's bytes together)
            str.pop_back();
        }
        return str + "..";
    };
    // Two hint lines normally fit. Give long engine descriptions a third line by
    // tightening just that list, never changing which item is selected.
    std::vector<std::string> help;
    std::string rest = g_pause.lines[sel].help;
    while (width(rest) > 354 && help.size() < 2) {
        size_t split = rest.find(' '), best = 0;
        while (split != std::string::npos && width(rest.substr(0, split)) <= 354) {
            best = split;
            split = rest.find(' ', split + 1);
        }
        if (!best) break;
        help.push_back(rest.substr(0, best));
        rest.erase(0, best + 1);
    }
    help.push_back(fit(rest, 354));
    const bool tight = help.size() == 3;
    const int pitch = n <= 5 ? 23 : n <= 7 ? 18 : tight ? 15 : 16;
    const int start = (tight ? 100 : 102) + ((tight ? 105 : 112) - (std::min(n, kVisible) - 1) * pitch) / 2;
    g_pause.start = start;
    g_pause.pitch = pitch;
    for (int i = top; i < std::min(top + kVisible, n); ++i) {
        const auto& line = g_pause.lines[i];
        const int y = start + (i - top) * pitch;
        const auto color = i == sel ? bright : normal;
        if (i == sel) label(76, y, bright, ">");
        if (g_pause.tabs() && i == 0) {
            label(105, y, color, "L1");
            const int span = 278 / std::max(1, int(line.tabs.size()));
            for (int j = 0; j < int(line.tabs.size()); ++j) {
                const int x = 120 + span * j;
                if (line.active_tab == j) label(x + 4, y, ice, ">");
                label(x + span / 2 + 5, y, line.active_tab == j ? bright : normal, fit(line.tabs[j], span - 15));
            }
            label(416, y, color, "R1");
            continue;
        }
        auto name = fit(line.name, 226);
        auto value = fit(line.action == Action::Open ? ">" : line.value, 332 - width(name));
        label(90 + width(name) / 2, y, color, name);
        label(429 - width(value) / 2, y, i == sel ? bright : ice, value);
    }
    int y = tight ? 220 : help.size() == 2 ? 232 : 240;
    for (const auto& text : help) {
        label(256, y, ice, text);
        y += tight ? 15 : 16;
    }
}

}  // namespace

void menu_set_page(const MenuPage* page) { menu_set_pages(&page, page != nullptr ? 1 : 0); }

void menu_set_pages(const MenuPage* const* pages, int n) {
    g_count = std::clamp(n, 0, kMaxPages);
    std::fill(std::begin(g_pages), std::end(g_pages), nullptr);
    for (int p = 0; p < g_count; ++p) g_pages[p] = pages[p];
    const char* enable = std::getenv("RAC2_PAUSE_SECTIONS");
    g_sections = (enable == nullptr || std::strcmp(enable, "0") != 0) && n == PageCount && g_pages[Controls]->section;

    g_cur = 0;
    g_page = g_count > 0 ? g_pages[0] : nullptr;
}

void menu_set_title_page(const MenuPage* page) {
    if (g_sections) g_pages[kTitlePage] = page;
}

uint32_t menu_string(const std::string& text) { return put(kSlotPage, text); }

void text_read(Ctx& c, int to) {
    if (const uint32_t corrected = corrected_text(r32(arg(c, 2) + 4)); corrected != 0) c.set32(to, static_cast<int32_t>(corrected));
}

bool menu_text(Ctx& c) {
    const uint32_t id = arg(c, 4);
    if (const uint32_t corrected = corrected_text(id); corrected != 0) {  // (Corrected Texts)
        c.set32(2, static_cast<int32_t>(corrected));
        return true;
    }
    if (id == kTextLaserMines) {
        c.set32(2, static_cast<int32_t>(put(kSlotItem, tr("LaserMines"))));
        return true;
    }
    if (g_count == 0) return false;
    uint32_t at = 0;
    if (g_in_draw && g_pause.draw) {
        // s5 is the local sprintf format. An empty format suppresses all four original lines,
        // including the first one whose draw has no separate hook.
        if (id == kCameraRows[0]) c.set32(21, put(kSlotName, ""));
    } else if (g_in_draw) {
        const uint32_t* row = std::find(std::begin(kCameraRows), std::end(kCameraRows), id);
        std::string name, value;
        if (row != std::end(kCameraRows)) {  // a Camera row's name: our row's
            g_draw_row = g_tops[g_cur] + static_cast<int>(row - kCameraRows);
            g_page->row(g_page->user, g_draw_row, name, value);
            at = put(kSlotName, name);
        } else if (g_draw_row >= 0) {  // the next lookup: its value
            g_page->row(g_page->user, g_draw_row, name, value);
            at = put(kSlotValue, value);
            g_draw_row = -1;
        }
    }
    for (int p = 0; p < g_count; ++p) {
        if (id == text_entry(p)) at = put(kSlotEntry, redesigned() ? tr(g_pages[p]->entry) : g_pages[p]->entry);
        if (id == text_help(p)) at = put(kSlotHelp, redesigned() ? page_help(p) : g_pages[p]->help);
    }
    if (title_page() && (id == text_entry(kTitlePage) || id == text_help(kTitlePage))) {
        const bool help = id == text_help(kTitlePage);
        at = put(help ? kSlotHelp : kSlotEntry, page_text(kTitlePage, help ? MenuPage::Text::Help : MenuPage::Text::Entry));
    }
    if (at == 0) return false;
    c.set32(2, static_cast<int32_t>(at));
    return true;
}

void menu_lists(Ctx& c, uint32_t help_tables, uint32_t icon_tables) {
    const uint32_t list = arg(c, 6);
    if (g_count == 0 || list == 0) return;
    if (list == g_list.items && window_there()) {  // (the Options page opened again)
        if (g_title_pages) pages_make(g_list.camera, 0);
        return;
    }
    if (!is_options(list)) return;
    Window& w = g_list;
    w = Window{};
    w.items = list;
    w.help = help_tables + kOptionsList * kTableSize;
    w.icons = icon_tables + kOptionsList * kTableSize;
    for (int i = 0, e = 0; i < 8; ++i, ++e) {
        for (int k = 0; k < 5; ++k) w.entry[e][k] = r32(list + i * kEntrySize + k * 4);
        w.entry_help[e] = r32(w.help + i * 4);
        w.entry_icon[e] = r32(w.icons + i * 4);
        if (i != kCamera) continue;
        // our pages, after Camera: Camera's action (open a page) and icon; our page
        for (int p = 0; p < g_count; ++p) {
            ++e;
            w.entry[e][0] = kOne;
            w.entry[e][1] = text_entry(p);
            w.entry[e][2] = w.entry[kCamera][2];
            w.entry[e][3] = page_at(p);
            w.entry[e][4] = 0;
            w.entry_help[e] = text_help(p);
            w.entry_icon[e] = w.entry_icon[kCamera];
        }
    }
    w.camera = w.entry[kCamera][3];
    w.count = kShown + g_count;
    if (g_sections) {
        // Save, Load, the five shared categories, Quit Game, desktop exit.
        // Reuse the game's actions for saving, loading and quitting only.
        constexpr int page = kCamera + 1;
        constexpr int quit = kShown - 1 + PageCount;
        constexpr int order[] = {1, 2, page + Controls, page + Display, page + Graphics, page + Language,
                                 page + Gameplay, quit, page + Exit};
        static_assert(std::size(order) >= kShown && std::size(order) <= kEntriesMax);
        w.entry_icon[page + Controls] = w.entry_icon[3];
        w.entry_icon[page + Language] = w.entry_icon[4];
        w.entry_icon[page + Exit] = w.entry_icon[quit];
        const Window old = w;
        w.count = int(std::size(order));
        for (int i = 0; i < w.count; ++i) {
            std::copy_n(old.entry[order[i]], 5, w.entry[i]);
            w.entry_help[i] = old.entry_help[order[i]];
            w.entry_icon[i] = old.entry_icon[order[i]];
        }
    }
    pages_make(w.camera, 0);
    window_write();
}

void menu_list_update(Ctx& c) {
    const uint32_t widget = arg(c, 4), pad = arg(c, 5);
    g_pause.close();
    g_open = -1;  // (the Options list is what is shown: no page of ours)
    if (g_list.items == 0 || r32(widget + 0x2fc) != kOptionsList) return;
    const uint32_t names = widget + 0x228;  // the names' list: its entries at +0x58, the selected at +0x50
    if (r32(names + 0x58) != g_list.items) return;
    // the window moved before the list moves its selection: past the last row (or back up past the first) the window
    // moves and the selection is put one row back, so that the list's own move (and sound) lands on the next entry;
    // round from the last entry to the first (and back), the list's own wrap
    const int kLast = entries() - kShown;
    const int sel = static_cast<int>(r32(names + 0x50));
    int put_sel = -1;
    if ((pad & kUp) != 0 && sel == 0) {
        if (g_list.top > 0) put_sel = 1;
        g_list.top = g_list.top > 0 ? g_list.top - 1 : kLast;
    } else if ((pad & kUp) == 0 && (pad & kDown) != 0 && sel == kShown - 1) {
        if (g_list.top < kLast) put_sel = kShown - 2;
        g_list.top = g_list.top < kLast ? g_list.top + 1 : 0;
    } else {
        return;
    }
    window_write();
    if (put_sel >= 0) {
        w32(names + 0x50, static_cast<uint32_t>(put_sel));
        w32(widget + 0x1b8 + kOptionsList * 4, static_cast<uint32_t>(put_sel));
    }
}

bool menu_page_update(Ctx& c, uint32_t self, uint32_t state, uint32_t snd) {
    if (g_in_update) return false;
    if (!ours(state)) {
        // the Camera page: its selection moves over its first rows only (the game's own, from where it is put back
        // one row so that its move lands past the hidden one)
        const uint32_t widget = arg(c, 4), pad = arg(c, 5);
        const uint32_t sel = r32(widget + 0x2a8);
        if (sel >= kWideRow || ((pad & kUp) != 0 && sel == 0) || ((pad & kUp) == 0 && (pad & kDown) != 0 && sel == kWideRow - 1))
            w32(widget + 0x2a8, sel >= kWideRow && (pad & (kUp | kDown)) == 0 ? 0 : kWideRow);
        return false;
    }
    const uint32_t pad = arg(c, 5);
    if (g_open != g_cur) {
        g_open = g_cur;
        if (g_page->opened != nullptr) g_page->opened(g_page->user);
    }
    // the widget's own update with no presses (its frame's animation), then ours
    c.set32(5, 0);
    g_in_update = true;
    call(c, self);
    g_in_update = false;
    if (redesigned()) {
        g_pause.update(c, pad, snd);
        if (g_pause.volume_dirty) {
            // The final call of the native sound widget applies both levels.
            // Its offset from Camera is common to the front ends and levels.
            if (const auto apply = jal(self + 0xd04)) call(c, apply);
            g_pause.volume_dirty = false;
        }
        c.set32(2, static_cast<int32_t>((pad >> 6) & 1));
        return true;
    }
    int& g_sel = g_sels[g_cur];
    int& g_top = g_tops[g_cur];
    const int n = selectable(g_page);
    g_sel = std::min(g_sel, n - 1);  // (the rows fewer since)
    g_top = std::clamp(g_top, std::max(g_sel - kPageRows + 1, 0), g_sel);
    if ((pad & (kUp | kDown)) != 0) {
        g_sel = (pad & kUp) != 0 ? (g_sel + n - 1) % n : (g_sel + 1) % n;
        g_top = std::clamp(g_top, g_sel - kPageRows + 1, g_sel);
        sound(c, snd, 3);
    } else if ((pad & (kCross | kLeft | kRight)) != 0) {
        g_page->step(g_page->user, g_sel, (pad & kCross) != 0 ? 0 : (pad & kRight) != 0 ? 1 : -1);
        sound(c, snd, 4);
    }
    c.set32(2, static_cast<int32_t>((pad >> 6) & 1));  // (the widget's: cross pressed)
    return true;
}

bool menu_page_draw(Ctx& c, uint32_t self, uint32_t state) {
    if (g_in_draw || !ours(state)) return false;
    if (menu_hd() && !menu_is_native()) return true; // MenuView owns the entire settings page.
    const uint32_t widget = arg(c, 4);
    // the widget's draw with our title, our selection among the rows shown, our rows' texts (menu_text)
    const uint32_t sel = r32(widget + 0x2a8), title = r32(widget + 0x1e0), prompt = r32(widget + 0x270);
    if (redesigned()) {
        g_pause.refresh();
        g_pause.draw = jal(self + 0x180);
        g_pause.measure = g_pause.draw ? jal(g_pause.draw + 0x34) : 0;
        if (!g_pause.measure) g_pause.draw = 0;
        w32(widget + 0x2a8, 0);
    } else {
        const int n = selectable(g_page);
        int& g_sel = g_sels[g_cur];
        int& g_top = g_tops[g_cur];
        g_sel = std::min(g_sel, n - 1);
        g_top = std::clamp(g_top, std::max(g_sel - kPageRows + 1, 0), g_sel);
        w32(widget + 0x2a8, static_cast<uint32_t>(g_sel - g_top));
    }
    std::string heading = g_page->entry;
    if (redesigned()) {
        heading = g_pause.child() ? tr(section_name(g_pause.section)) : page_text(g_cur, MenuPage::Text::Entry);
        const auto action = g_pause.lines[g_sels[g_cur]].action;
        if (action == Action::Change || action == Action::Volume || action == Action::Tab) {
            w32(widget + 0x270, put(kSlotValue, action == Action::Tab ? "L1 / R1" : "<  /  >"));
        }
        if (g_pause.lines.size() > kVisible) {
            const int top = g_tops[g_cur], count = static_cast<int>(g_pause.lines.size());
            heading += "  ";
            if (top) heading += "< ";
            heading += std::to_string(g_sels[g_cur] + 1) + "/" + std::to_string(count);
            if (top + kVisible < count) heading += " >";
        }
    }
    w32(widget + 0x1e0, put(kSlotEntry, heading));
    g_in_draw = true;
    g_draw_row = -1;
    call(c, self);
    g_in_draw = false;
    g_pause.draw = 0;
    w32(widget + 0x2a8, sel);
    w32(widget + 0x1e0, title);
    w32(widget + 0x270, prompt);
    return true;
}

void menu_wide_row(Ctx& c) {
    // (the Camera page's: its text emptied; ours: our row's, unless past the page's rows)
    if (!g_in_draw || g_tops[g_cur] + kWideRow >= rows(g_page)) wr<uint8_t>(arg(c, 7), 0);
}

void menu_row(Ctx& c, int k) {
    if (g_in_draw && g_pause.draw) {
        if (k == 1) draw_pause(c);
        return;
    }
    if (g_in_draw && g_tops[g_cur] + k >= rows(g_page)) wr<uint8_t>(arg(c, 7), 0);  // (our row past the page's: empty)
}

void menu_display_list(Ctx& c, uint32_t state, uint32_t enter, uint32_t camera) {
    // (before the setting's call: its delay slot `addu a0,a0,s0` makes the page's widget)
    const uint32_t list = arg(c, 5), widget = arg(c, 4) + arg(c, 16);
    if (list < 0x100000u || list >= 0x2000000u - 5 * kEntrySize) return;
    // our pages first, when the page that lists them is known: the one whose handlers hold `enter`, the function this call is in
    uint32_t page = 0;
    for (const uint32_t at : {state != 0 ? r32(state + 0x14) : 0u, state != 0 ? r32(state + 0x18) : 0u}) {
        const uint32_t record = at >= 0x100000u && at < 0x1fffe00u ? r32(at + 0xe8) : 0;
        if (page != 0 || record < 0x100000u || record >= 0x1ffff00u) continue;
        for (uint32_t i = 0; i < 0x20 && page == 0; i += 4)
            if (r32(record + i) == enter) page = at;
    }
    if (g_count > 0 && camera != 0 && page != 0 && r32(widget + 0x17c) == 4 && r32(list + kDisplayDropped * kEntrySize + 4) == kDisplayIds[kDisplayDropped]) {
        Title& t = g_title;
        if (r32(widget + 0x178) != kTitleIcons)
            for (uint32_t i = 0; i < 4; ++i) t.icons[i] = r32(r32(widget + 0x178) + i * 4);
        t.count = 0;
        const auto ours_entry = [&](int p) {
            const uint32_t e[5] = {kOne, text_entry(p), r32(list + 8), page_at(p), 0};
            std::copy(std::begin(e), std::end(e), t.entry[t.count]);
            t.icon[t.count++] = t.icons[0];
        };
        // (the sections in the pause menu's order; Exit to Desktop the last, after the game's own)
        constexpr int order[] = {Controls, Display, Graphics, Language, Gameplay};
        if (g_sections) std::for_each(std::begin(order), std::end(order), ours_entry);
        else for (int p = 0; p < g_count; ++p) ours_entry(p);
        for (int i = kDisplayDropped; !g_sections && i < 4; ++i, ++t.count) {
            for (uint32_t k = 0; k < 5; ++k) t.entry[t.count][k] = r32(list + static_cast<uint32_t>(i) * kEntrySize + k * 4);
            t.icon[t.count] = t.icons[i];
        }
        if (title_page()) ours_entry(kTitlePage);
        if (g_sections) ours_entry(Exit);
        t.top = std::clamp(t.top, 0, std::max(t.count - kTitleShown, 0));
        if (t.count >= kTitleShown) {
            title_write();
            w32(widget + 0x178, kTitleIcons);
            pages_make(camera, page);
            c.set32(5, static_cast<int32_t>(kTitleItems));
            return;
        }
    }
    // the page's icons (the widget's +0x178 a table of the rows' icons, +0x17c their count) from the same row on
    if (r32(widget + 0x17c) == 4) {
        w32(widget + 0x178, r32(widget + 0x178) + kDisplayDropped * 4);
        w32(widget + 0x17c, 4 - kDisplayDropped);
    }
    for (int i = 0; i < 4; ++i)
        if (r32(list + i * kEntrySize + 4) != kDisplayIds[i]) return;  // (already done: its first is Vibration)
    for (int i = 0; i + kDisplayDropped <= 4; ++i)  // the later entries and the end moved up
        for (uint32_t k = 0; k < kEntrySize; k += 4) w32(list + i * kEntrySize + k, r32(list + (i + kDisplayDropped) * kEntrySize + k));
}

void menu_title_update(Ctx& c) {
    const uint32_t widget = arg(c, 4), pad = arg(c, 5), names = widget + 0x188;  // (the list: its entries at +0x58, the selected at +0x50)
    if (g_title.count < kTitleShown || r32(names + 0x58) != kTitleItems) return;
    g_pause.close();
    g_open = -1;
    // (as menu_list_update's window)
    const int last = g_title.count - kTitleShown, sel = static_cast<int>(r32(names + 0x50));
    int put_sel = -1;
    if ((pad & kUp) != 0 && sel == 0) {
        if (g_title.top > 0) put_sel = 1;
        g_title.top = g_title.top > 0 ? g_title.top - 1 : last;
    } else if ((pad & kUp) == 0 && (pad & kDown) != 0 && sel == kTitleShown - 1) {
        if (g_title.top < last) put_sel = kTitleShown - 2;
        g_title.top = g_title.top < last ? g_title.top + 1 : 0;
    } else {
        return;
    }
    title_write();
    if (put_sel >= 0) w32(names + 0x50, static_cast<uint32_t>(put_sel));
}

void menu_display_icon(Ctx& c) {
    // (the icon loop: s1 the page's widget, s0 the row, s3 the last row's model, v0 this row's)
    const uint32_t widget = arg(c, 17), n = r32(widget + 0x17c);
    if (n < 4 && arg(c, 16) + 1 == n) c.set32(2, static_cast<int32_t>(arg(c, 19)));
    // (the title's: the 4th row's model has the icons in an order of its own, right for Subtitles alone; another entry scrolled
    // there takes the other rows' model, 8 past it)
    if (r32(widget + 0x178) == kTitleIcons && arg(c, 16) == kTitleShown - 1 && r32(kTitleIcons + 4 * (kTitleShown - 1)) != g_title.icons[3])
        c.set32(2, static_cast<int32_t>(arg(c, 19) + 8));
    // (and Subtitles in another row, Exit to Desktop after it: the 4th row's model, the only one with its icon)
    else if (r32(widget + 0x178) == kTitleIcons && arg(c, 16) < kTitleShown - 1 && r32(kTitleIcons + 4 * arg(c, 16)) == g_title.icons[3])
        c.set32(2, static_cast<int32_t>(arg(c, 19)));
}

std::string menu_encode(const std::string& s) {
    return glyphs(s);
}
std::string menu_translate(const std::string& s) {
    return glyphs(tr(s));
}

std::string menu_string_at(uint32_t address) {
    std::string s;
    if (address < 0xf0000 || address >= 0x2000000 - 512) return s;
    for (unsigned i = 0; i < 512; ++i) {
        const auto ch = rd<uint8_t>(address + i);
        if (!ch) break;
        if (ch == '\n')
            s += ' ';
        else if (ch >= 16 && ch <= 0xb0)
            s += static_cast<char>(ch);
    }
    return s;
}

std::string menu_label(uint32_t id) {
    if (id >= kTextEntry && id <= text_help(kTitlePage)) {
        int p = int(id - kTextEntry) / 2;
        if (g_pages[p] == nullptr) return {};
        return glyphs(page_text(p, id & 1 ? MenuPage::Text::Help : MenuPage::Text::Entry));
    }
    if (const uint32_t corrected = corrected_text(id); corrected != 0) return menu_string_at(corrected);
    // Same 16-byte entries as the game's text lookup. The first
    // string follows the table and bounds the scan in every image.
    const auto table = r32(menu_tables.strings);
    if (!id || table < 0x100000 || table >= 0x2000000 - 16) return {};
    const auto end = std::min({r32(table), table + 0x20000, 0x2000000u});
    for (auto at = table; at + 16 <= end; at += 16)
        if (r32(at + 4) == id) return menu_string_at(r32(at));
    return {};
}

std::string menu_list_help(uint32_t list, int index) {
    if (!g_list.help || list > 2 || index < 0 || index >= kShown) return {};
    return menu_label(r32(g_list.help - kOptionsList * kTableSize + list * kTableSize + 4 * index));
}

std::vector<PauseRow> menu_bindings() {
    std::vector<PauseRow> rows;
    if (g_sections) g_pages[Controls]->section(*g_pages[Controls], Section::Buttons, language(), rows);
    return rows;
}

const MenuPage* menu_desktop_exit() { return redesigned() ? g_pages[Exit] : nullptr; }
std::string menu_desktop_warning() { return glyphs(page_help(Exit)); }

bool menu_options_view(uint32_t state, uint32_t list, int selected, MenuView& v) {
    if (!redesigned()) return false;
    if (ours(state)) {
        g_pause.refresh();
        v.front = g_title_pages;
        v.path = menu_label(0x2d92) + " >";
        v.title = glyphs(page_text(g_cur, MenuPage::Text::Entry));
        if (g_pause.child()) {
            v.path += " " + v.title + " >";
            v.title = menu_translate(section_name(g_pause.section));
        }
        v.selected = g_sels[g_cur];
        v.tabs = g_pause.tabs();
        if (v.tabs) {
            v.style = g_pause.lines.front().active_tab;
            for (const auto& name : g_pause.lines.front().tabs) v.style_names.push_back(glyphs(name));
        }
        v.confirm = g_pause.armed;
        v.listening = g_pause.lines[v.selected].listening;
        v.help = glyphs(g_pause.lines[v.selected].help);
        if (v.tabs && g_pause.lines.size() == 1) {
            // Third Person has no sliders. Show the player's own bindings as a reference.
            std::vector<PauseRow> bindings;
            g_page->section(*g_page, Section::Buttons, language(), bindings);
            for (const auto& b : bindings) {
                if (b.name == "Device" || b.name == "Left Stick" || b.name == "Right Stick" || b.name == "Cross" || b.name == "Circle" ||
                    b.name == "Square" || b.name == "Triangle")
                    v.guide.push_back({menu_translate(b.name), menu_translate(b.value), b.action, true, binding_icon(b.name)});
            }
            v.help = menu_translate("Use L1 and R1 to switch control styles.");
        }
        for (auto& l : g_pause.lines) {
            std::string value = l.value;
            if (l.action == Action::Open) {
                constexpr const char* notes[] = {"Gamepad", "Style and aim", "Axes and rotation speed", "Device", "Mouse settings", "Rumble strength"};
                value = tr(notes[l.index]);
            }
            v.lines.push_back({glyphs(l.name), glyphs(value), l.action, l.enabled, l.button});
        }
        v.count = int(v.lines.size());
        return true;
    }
    if (!list || (list != g_list.items && list != kTitleItems)) return false;
    v.front = list == kTitleItems;
    v.title = menu_label(0x2d92);
    v.path = menu_translate(v.front ? "Main menu" : "Pause") + " >";
    if (selected < 0 || selected >= (v.front ? kTitleShown : kShown)) return false;
    v.option_window = v.front ? g_title.top : g_list.top;
    v.selected = selected + v.option_window;
    v.count = v.front ? g_title.count : entries();
    constexpr const char* notes[] = {"Window and resolution", "Quality and detail", "Pad, aim and buttons",
                                     "Sound and subtitles", "Game options", "Exit to desktop"};
    for (int i = 0; i < v.count; ++i) {
        const auto id = v.front ? g_title.entry[i][1] : g_list.entry[i][1];
        const auto name = menu_label(id);
        if (name.empty()) return false;
        if (id == text_entry(kTitlePage)) {
            v.lines.push_back({name, glyphs(page_text(kTitlePage, MenuPage::Text::Note))});
        } else if (id >= kTextEntry && id < kTextEntry + 2 * PageCount) {
            const int p = int(id - kTextEntry) / 2;
            v.lines.push_back({name, menu_translate(notes[p])});
        } else if (id == 0x2d94)
            v.lines.push_back({name, menu_translate("Save progress")});
        else if (id == 0x2d95)
            v.lines.push_back({name, menu_translate("Open a save")});
        else
            v.lines.push_back({name, menu_translate("Return to title")});
        if (v.selected == i) v.help = menu_label(v.front ? id + 1 : g_list.entry_help[i]);
    }
    return true;
}

// The HD list fits every link. A mouse click can land outside the
// current classic window. Move the window before the game's Cross action.
int menu_option_select(bool front, int index) {
    auto& top = front ? g_title.top : g_list.top;
    const int shown = front ? kTitleShown : kShown;
    const int count = front ? g_title.count : entries();
    if (index < 0 || index >= count || count < shown) return 0;
    top = std::clamp(top, std::max(0, index - shown + 1), std::min(index, count - shown));
    if (front) title_write();
    else window_write();
    return index - top;
}

// --- the mouse (rc_menu_pointer.h) ---

bool menu_rows(uint32_t state, std::vector<MenuRowBox>& out, int& selected) {
    if (!ours(state)) return false;
    const int top = g_tops[g_cur];
    selected = g_sels[g_cur];
    if (menu_hd()) return true; // ListLayout supplies the extended targets.
    if (!redesigned()) {
        constexpr float ys[kPageRows] = {120.0f, 155.0f, 190.0f, 225.0f};
        for (int i = 0; i < std::min(kPageRows, selectable(g_page) - top); ++i) out.push_back({top + i, {76.0f, ys[i] - 8.0f, 360.0f, 32.0f}, 0});
        return true;
    }
    const int n = static_cast<int>(g_pause.lines.size());
    if (g_pause.pitch == 0) return true;  // (not drawn yet)
    const float pitch = static_cast<float>(g_pause.pitch);
    for (int i = top; i < std::min(top + kVisible, n); ++i) {
        const float y = static_cast<float>(g_pause.start + (i - top) * g_pause.pitch) + 7.0f - pitch * 0.5f;
        if (g_pause.tabs() && i == 0) {  // (the two tabs: each its shoulder button)
            out.push_back({i, {80.0f, y, 188.0f, pitch}, kL1});
            out.push_back({i, {268.0f, y, 168.0f, pitch}, kR1});
        } else {
            out.push_back({i, {72.0f, y, 368.0f, pitch}, 0});
            const auto action = g_pause.lines[i].action;
            if (action == Action::Change || action == Action::Volume || action == Action::Detect || action == Action::Confirm) {
                out.push_back({i, {312.0f, y, 64.0f, pitch}, kLeft});
                out.push_back({i, {376.0f, y, 64.0f, pitch}, kRight});
            }
        }
    }
    return true;
}
void menu_select_style(int index) {
    if (!g_pause.tabs() || g_pause.lines.empty()) return;
    const auto& row = g_pause.lines.front();
    if (index < 0 || index >= int(row.tabs.size())) return;
    for (int i = row.active_tab; i != index;) {
        const int dir = i < index ? 1 : -1;
        row.source->step(row.source->user, row.index, dir);
        i += dir;
    }
    g_sels[Controls] = g_tops[Controls] = 0;
}

void menu_volume_drag(int index, uint32_t value) {
    if (!redesigned() || g_cur != Language || (index != 0 && index != 1)) return;
    w32(index == 0 ? kMusic : kEffects, std::min(value, 1024u));
    g_pause.volume_dirty = true;
}

void menu_rows_select(int index) {
    if (g_sels[g_cur] != index) {
        g_pause.armed = false;
        if (g_page->moved != nullptr) g_page->moved(g_page->user);
    }
    g_sels[g_cur] = index;
}

bool menu_back(uint32_t state) {
    if (!redesigned() || !ours(state) || !g_pause.child()) return false;
    if (g_pause.armed)
        g_pause.armed = false;
    else
        g_pause.close();
    return true;
}

}  // namespace rac2::rc
