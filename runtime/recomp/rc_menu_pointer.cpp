// The mouse in the game's own menus: see rc_menu_pointer.h and docs/menu-mouse.md.
#include <runtime/recomp/rc_menu_pointer.h>
#include "rc_menu_screen.h"
#include "rc_menu_content.h"
#include "rc_menu_list.h"
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_runtime.h>

#include <rac/ui/menu.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::rc {
namespace {

using rac::ui::Choice;
using rac::ui::Item;
using rac::ui::Rect;

// the 2D's own screen: 416 lines at 60 Hz, 448 at 50 (the picture has 448 and 512)
constexpr float kWidth = 512.0f;
constexpr uint32_t kPal = 0x001a7b90;  // (core data: 0 at 60 Hz)

// the pad's words (core data, the same in every image): what is newly pressed, and the same with the repeats
constexpr uint32_t kPressed = 0x00138344, kRepeated = 0x00138334;
constexpr uint32_t kUp = 0x1000, kRight = 0x2000, kDown = 0x4000, kLeft = 0x8000, kCross = 0x40, kCircle = 0x20, kTriangle = 0x10, kL1 = 4, kR1 = 8;

// the menu's state: its phase (4: a page runs), whether the page has been entered, the page, the next one
constexpr uint32_t kPhase = 0x00, kEntered = 0x04, kPageNow = 0x14, kPageNext = 0x18;
// a page: the widget with the focus, its 14 widgets, the widget the focus goes to
constexpr uint32_t kFocus = 0xe8, kWidgets = 0xec, kFocusNext = 0x128;
constexpr int kWidgetCount = 14;

// the save slots' selection (core data; the widgets copy it into their own at each update)
constexpr uint32_t kSlot = 0x001a7c08;
constexpr int kSlots = 4;
// the volumes, 0 .. 0x400: the Sound page's first two rows (core data)
constexpr uint32_t kVolumes[2] = {0x001a7ba0, 0x001a7b9c};
constexpr float kVolumeMax = 1024.0f;

// the widgets whose code is the page's own, by their update (fixes.py gives each image's)
enum Update { kList, kListMain, kSave, kLoad, kNew, kYesNo, kShip, kMissions, kListDraw, kUpdates };

// the widgets that are parts of the menu object, by their place in it
enum Part : uint32_t {
    kPause = 0x39140,       // the pause menu's entries
    kWeapons = 0x39590,     // the weapons' grid
    kGadgets = 0x39a98,     // the gadgets and the rest of what is worn
    kItems = 0x39f38,       // the items
    kQuickSelect = 0x3a388, // the quick select's ring and what goes in it
    kOptions = 0x3be08,     // Options' list, HelpDesk's
    kCentred = 0x3cdb0,     // two centred lines
    kCamera = 0x3d060,      // Camera (and our pages: rc_menu.cpp)
    kCentred2 = 0x3d310,    // two centred lines
    kSound = 0x3d5c0,       // Sound
    kTitle = 0x3e430,       // the main menu's list
    kTitleOptions = 0x3e1d8,
    kTitleList = 0x3edb8,
};
constexpr uint32_t kParts[] = {kPause, kWeapons, kGadgets, kItems, kQuickSelect, kOptions, kCentred, kCamera, kCentred2, kSound, kTitle, kTitleOptions, kTitleList};

// a grid of cells in a part: its zone's number, its columns and rows, the cells' size, its first cell's middle from the
// part's own place (the places are the code's constants)
struct Grid {
    uint32_t part;
    int zone, columns, rows;
    float pitch_x, pitch_y, x, y;
};
constexpr Grid kGrids[] = {
    {kWeapons, 0, 4, 6, 53.5f, 47.0f, -200.0f, -130.0f},
    {kGadgets, 0, 3, 2, 54.0f, 46.0f, -158.0f, -95.0f},
    {kGadgets, 3, 2, 1, 54.0f, 46.0f, -105.0f, 40.0f},
    {kGadgets, 1, 3, 1, 54.0f, 46.0f, -158.0f, 130.0f},
    {kItems, 0, 2, 1, 54.0f, 46.0f, -207.0f, -127.0f},
    {kItems, 1, 1, 1, 54.0f, 46.0f, -45.0f, -127.0f},
    {kItems, 2, 4, 2, 54.0f, 46.0f, -207.0f, -75.0f},
    {kItems, 3, 2, 2, 54.0f, 46.0f, 30.0f, 72.0f},
    {kQuickSelect, 0, 4, 6, 53.5f, 48.0f, -194.0f, -112.0f},
    {kQuickSelect, 1, 3, 2, 54.0f, 46.0f, 34.0f, 78.0f},
};
// where a part with grids keeps its place (a pointer to x, y), the column, the row and the zone (0: one zone)
struct GridPart {
    uint32_t part, place, column, row, zone;
};
constexpr GridPart kGridParts[] = {
    {kWeapons, 0x498, 0x4fc, 0x500, 0},
    {kGadgets, 0x400, 0x48c, 0x490, 0x498},
    {kItems, 0x430, 0x43c, 0x440, 0x448},
    {kQuickSelect, 0x80c, 0x814, 0x818, 0x81c},
};
constexpr uint32_t kRingPlace = 0x7cc, kRingObjects = 0x5ec, kRingObjectSize = 0x3c;  // (the quick select's 8 places)

// the parts of the menu object that show the list class: where the list is in them
struct ListPart {
    uint32_t part, list;
};
constexpr ListPart kListParts[] = {{kOptions, 0x228}, {kTitle, 0x10}, {kTitleOptions, 0x188}, {kTitleList, 0x2b0}};

// the Vendor's state (rc_vendor.cpp): what it sells, the entry under the cursor, the step (0: the list), how far the strip
// still has to slide, the entries. On its screen a strip of cells, the cursor always on the same one
constexpr uint32_t kVendorKind = 0x50, kVendorCursor = 0x80, kVendorStep = 0x84, kVendorSlide = 0x6c, kVendorCount = 0x740;
constexpr float kVendorCell = 56.0f;
constexpr uint32_t kListOfShip = 0x20;  // (an old list's flag: the ship's map follows it)
constexpr int kVendorAsks = 2;  // the step that asks how many, or yes or no
struct VendorStrip {
    float x, y;         // the cursor's cell
    float left, right;  // the panel
};
constexpr VendorStrip kVendorStrip = {229.0f, 325.0f, 58.0f, 456.0f}, kVendorStrip3 = {101.0f, 123.0f, 48.0f, 298.0f};  // (the kind 3: its own screen)

// an action that is not the pad's: a place of the quick select's ring
constexpr uint32_t kStyleTab = 0x40000000u;
constexpr uint32_t kRing = 0x80000000u;

rac::ui::Pointer g_pointer;
std::atomic<int64_t> g_seen{-1000000};  // when a menu last ran (ms)
std::atomic<bool> g_over{false}, g_full{false};

std::atomic<float> g_height{416.0f};
rac::ui::Menu g_menu;
uint32_t g_page = 0;
int32_t g_vendor_to = -1;  // the entry the Vendor's strip is being taken to
int32_t g_planet_to = -1;  // the entry the ship's map is being taken to
struct {                   // the ship's map's list as last drawn: its widget, its entries' tops and bottoms in it
    uint32_t widget = 0;
    int count = 0;
    struct { float top, bottom; } row[32];
} g_planets;

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
bool log_on() {
    static const bool on = std::getenv("RAC2_POINTER_LOG") != nullptr;
    return on;
}

bool there(uint32_t a) { return a >= 0x000f0000u && a < 0x01fff000u && (a & 3) == 0; }
uint32_t r32(uint32_t a) { return there(a) ? rd<uint32_t>(a) : 0u; }
int32_t s32(uint32_t a) { return static_cast<int32_t>(r32(a)); }
float f32(uint32_t a) {
    const uint32_t v = r32(a);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
void w32(uint32_t a, uint32_t v) {
    if (there(a)) wr<uint32_t>(a, v);
}

// The part of the menu object a widget's update works on: the first of its calls to one of the object's thunks (`lw v0,<the
// object>; a0 = v0 + <offset>; jal <method>`) whose offset is a part known here.
uint32_t part_of(uint32_t update) {
    for (uint32_t a = update; a < update + 0x480; a += 4) {
        const uint32_t w = r32(a);
        if (w == 0x03e00008u) break;  // jr ra
        if (w >> 26 != 3) continue;
        const uint32_t t = (w & 0x03ffffffu) << 2;
        if (r32(t) != 0x27bdfff0u) continue;
        uint32_t part = 0;
        for (uint32_t b = t + 4; b < t + 0x40 && part == 0; b += 4) {  // (lui a0; ori a0, a0: one word between them at most)
            if (r32(b) >> 16 != 0x3c04u) continue;
            for (const uint32_t o : {4u, 8u})
                if (r32(b + o) >> 16 == 0x3484u && part == 0) part = (r32(b) & 0xffffu) << 16 | (r32(b + o) & 0xffffu);
        }
        if (std::find(std::begin(kParts), std::end(kParts), part) != std::end(kParts)) return part;
    }
    return 0;
}
// the update reads Up (else its selection moves with Left and Right)
bool reads_up(uint32_t update) {
    bool left = false;
    for (uint32_t a = update; a < update + 0x480; a += 4) {
        const uint32_t w = r32(a);
        if (w == 0x03e00008u) break;
        if (w >> 26 != 0x0c) continue;  // andi
        if ((w & 0xffffu) == kUp) return true;
        left = left || (w & 0xffffu) == kLeft;
    }
    return !left;
}

// The page's frame: its focused widget, what it is, where its selection is.
struct Shown {
    const uint32_t* update = nullptr;  // (the image's: Update)
    uint32_t state = 0, page = 0, focused = 0, object = 0;
    int kind = -1;          // an Update, or -1
    uint32_t part = 0;      // a Part, or 0
    uint32_t at = 0;        // the part, in memory
    uint32_t list = 0;      // its list
    const GridPart* grid = nullptr;
    bool cancel_exit = false;
    int option_window = -1;
    bool rows = false;      // a page of ours
    int row = 0;
};

int kind_of(const Shown& s, uint32_t widget) {
    const uint32_t f = r32(widget);
    for (int k = 0; k < kListDraw; ++k)
        if (f == s.update[k]) return k;
    return -1;
}

void add(uint32_t owner, int32_t index, const Rect& box, uint32_t action = 0, Item::Kind kind = Item::Kind::kChoice, const Rect& track = {}) {
    Item i;
    i.kind = kind;
    i.owner = owner;
    i.index = index;
    i.box = box;
    i.action = action;
    i.track = track;
    g_menu.add(i);
}

// the old lists (entries of 12 bytes ended by a 0: text, enabled, ...): every one on the page, the focus goes to any the pad
// could reach
void add_lists(const Shown& s) {
    for (int n = 0; n < kWidgetCount; ++n) {
        const uint32_t w = r32(s.page + kWidgets + 4 * static_cast<uint32_t>(n));
        if (w == 0 || (r32(w + 0x10) & 4) != 0 || r32(w + 4) != s.update[kListDraw]) continue;
        const int k = kind_of(s, w);
        if (k != kList && k != kListMain) continue;
        const uint32_t entries = r32(w + 0x34), flags = r32(w + 0x30);
        int count = 0;
        while (count < 32 && (r32(entries + static_cast<uint32_t>(count) * 12) & 0xffffu) != 0) ++count;
        if (count == 0) continue;
        const float x = static_cast<float>(s32(w + 0x18)), y = static_cast<float>(s32(w + 0x1c));
        const float bw = static_cast<float>(s32(w + 0x20)), bh = static_cast<float>(s32(w + 0x24));
        const float pitch = (flags & 0x10) != 0 ? ((flags & 4) != 0 ? 17.0f : (flags & 8) != 0 ? 13.0f : 15.0f) : bh / static_cast<float>(count + 1);
        for (int i = 0; i < count; ++i) {
            if (r32(entries + static_cast<uint32_t>(i) * 12) >> 16 == 0) continue;  // (cannot be chosen)
            add(w, i, {x, y + pitch * (static_cast<float>(i) + 0.5f), bw, pitch});
        }
    }
}

void add_list_class(const Shown& s) {
    const uint32_t l = s.list, place = r32(l + 0x4c);
    const float x = f32(place), y = f32(place + 4) + static_cast<float>(s32(l + 0xa8)), pitch = static_cast<float>(s32(l + 0xac));
    const int count = std::clamp(s32(l + 0xb0), 0, 16);
    if (pitch <= 0.0f) return;
    const float wide = s.part == kOptions || s.part == kTitleOptions ? 236.0f : 208.0f;  // (Options' rows: their arrows too)
    for (int i = 0; i < count; ++i)
        if (r32(l + 0x5c + 4 * static_cast<uint32_t>(i)) != 0)
            add(s.focused, i, {x - 104.0f, y + pitch * static_cast<float>(i) + 8.0f - pitch * 0.5f, wide, pitch});
}

void add_pause(const Shown& s) {
    int count = std::clamp(s32(s.at + 0x444), 0, 7);
    if (s32(s.at + 0x444) == 8 && r32(s.at + 0x448) != 0) count = 8;
    const uint32_t text = s.at + 0x218;
    float pitch = 26.0f;
    if (count > 1) pitch = std::max(f32(r32(text + 0x48) + 4) - f32(r32(text) + 4), 8.0f);
    for (int i = 0; i < count; ++i) {
        if (r32(s.at + 0x418 + 4 * static_cast<uint32_t>(i)) == 0) continue;
        const uint32_t place = r32(text + 0x48 * static_cast<uint32_t>(i));
        add(s.focused, i, {f32(place) - 90.0f, f32(place + 4) + 8.0f - pitch * 0.5f, 180.0f, pitch});
    }
}

int32_t cell(int zone, int row, int column) { return zone << 8 | row << 4 | column; }
void add_grids(const Shown& s) {
    const uint32_t place = r32(s.at + s.grid->place);
    const float x = f32(place), y = f32(place + 4);
    for (const Grid& g : kGrids) {
        if (g.part != s.part) continue;
        for (int r = 0; r < g.rows; ++r)
            for (int c = 0; c < g.columns; ++c)
                add(s.focused, cell(g.zone, r, c),
                    {x + g.x + g.pitch_x * (static_cast<float>(c) - 0.5f), y + g.y + g.pitch_y * (static_cast<float>(r) - 0.5f), g.pitch_x, g.pitch_y});
    }
    if (s.part != kQuickSelect) return;
    for (uint32_t i = 0; i < 8; ++i) {
        const uint32_t at = r32(s.at + kRingObjects + i * kRingObjectSize);
        if (there(at)) add(s.focused, 0, {f32(at) - 10.0f, f32(at + 4) - 6.0f, 48.0f, 42.0f}, kRing | i, Item::Kind::kButton);
    }
}

void add_lines(const Shown& s, std::initializer_list<float> ys) {
    int i = 0;
    for (const float y : ys) add(s.focused, i++, {96.0f, y - 8.0f, 320.0f, 32.0f});
}

void add_sound(const Shown& s) {
    for (uint32_t i = 0; i < 2; ++i) {  // the bars: their place, their height, their width
        const uint32_t bar = s.at + (i == 0 ? 0x2acu : 0x2f4u), place = r32(bar);
        const float x = f32(place), y = f32(place + 4), w = static_cast<float>(s32(bar + 0x3c)), h = std::max(f32(r32(bar + 4) + 4), 8.0f);
        const Rect track{x, y - 4.0f, w, h + 8.0f};
        add(s.focused, static_cast<int32_t>(i), {72.0f, i == 0 ? 137.0f : 182.0f, 352.0f, std::max(y + h + 4.0f - (i == 0 ? 137.0f : 182.0f), 24.0f)}, 0,
            Item::Kind::kSlider, track);
    }
    add(s.focused, 2, {96.0f, 219.0f, 320.0f, 32.0f});
}

void add_slots(const Shown& s) {
    const float y = static_cast<float>(s32(s.focused + 0x1c)) - 18.0f;
    for (int i = 0; i < kSlots; ++i) add(s.focused, i, {12.0f, y + 90.0f * static_cast<float>(i), 152.0f, 88.0f});
}

// The ship's map: its list scrolls under the pointer as the map goes from planet to planet: a planet clicked is gone to, the one
// the map is on is the one chosen
bool on_map(const Shown& s) { return s.kind == kList && (r32(s.focused + 0x30) & kListOfShip) != 0 && g_planets.widget == s.focused; }
void add_map(const Shown& s) {
    const uint32_t w = s.focused;
    const float x = static_cast<float>(s32(w + 0x18)), y = static_cast<float>(s32(w + 0x1c));
    const float bw = static_cast<float>(s32(w + 0x20)), bh = static_cast<float>(s32(w + 0x24));
    add(w, 0, {x + 14.0f, y + bh + 32.0f, 94.0f, 21.0f}, kCross, Item::Kind::kButton);
    add(w, 1, {x + 14.0f, y + bh + 54.0f, 94.0f, 21.0f}, kTriangle, Item::Kind::kButton);
    for (int i = 0; i < g_planets.count; ++i) {
        if (r32(r32(w + 0x34) + static_cast<uint32_t>(i) * 12) >> 16 == 0) continue;  // (cannot be chosen)
        const float top = std::max(g_planets.row[i].top - 4.0f, 0.0f), bottom = std::min(g_planets.row[i].bottom - 4.0f, bh);
        if (bottom - top > 6.0f) add(w, i, {x, y + top, bw, bottom - top}, 0, Item::Kind::kButton);
    }
}
uint32_t map_moves(const Shown& s) {
    const int32_t at = s32(s.focused + 0x40);
    if (!on_map(s) || g_planet_to < 0 || g_planet_to >= g_planets.count || at == g_planet_to) {
        g_planet_to = -1;
        return 0;
    }
    return kernel_vsyncs() % 4 != 0 ? 0u : at < g_planet_to ? kDown : kUp;
}

// a planet's missions: what the page can do is written at its lower left (a part of the menu object: its three texts' places)
constexpr uint32_t kMissionsPart = 0x3b7c0;
void add_missions(const Shown& s) {
    constexpr struct { uint32_t text, action; } kDoes[] = {{0x2e8, kTriangle}, {0x330, kCircle}, {0x378, kCross}};  // (exit, its movie, blast off)
    int i = 0;
    for (const auto& d : kDoes) {
        const uint32_t place = r32(s.object + kMissionsPart + d.text);
        add(s.focused, i++, {f32(place) - 6.0f, f32(place + 4) - 4.0f, 140.0f, 23.0f}, d.action, Item::Kind::kButton);
    }
}

// the question before a save is written over: its text stands around the widget's middle, the answers are its last line
void add_question(const Shown& s) {
    const float y = static_cast<float>(s32(s.focused + 0x24)) * 0.5f + 47.0f;
    add(s.focused, 0, {176.0f, y, 140.0f, 44.0f}, kCircle, Item::Kind::kButton);
    add(s.focused, 1, {334.0f, y, 140.0f, 44.0f}, kTriangle, Item::Kind::kButton);
}

void add_items(Shown& s) {
    g_menu.clear();
    std::vector<MenuRowBox> rows;
    if (menu_rows(s.state, rows, s.row)) {
        s.rows = true;
        for (const MenuRowBox& r : rows) add(s.page, r.index, r.box, r.action, (r.action == kL1 || r.action == kR1) ? Item::Kind::kButton : Item::Kind::kChoice);
        return;
    }
    if (on_map(s)) return add_map(s);
    switch (s.kind) {
        case kList:
        case kListMain: return add_lists(s);
        case kSave:
        case kLoad:
        case kNew: return add_slots(s);
        case kYesNo: return add_question(s);
        case kMissions: return add_missions(s);
        default: break;
    }
    if (s.list != 0) return add_list_class(s);
    if (s.grid != nullptr) return add_grids(s);
    switch (s.part) {
        case kPause: return add_pause(s);
        case kCamera: return add_lines(s, {120.0f, 155.0f, 190.0f});  // (the 4th, the game's 16:9, is hidden: rc_menu.cpp)
        case kCentred:
        case kCentred2: return add_lines(s, {150.0f, 190.0f});
        case kSound: return add_sound(s);
        default: break;
    }
}

Choice chosen(const Shown& s) {
    if (s.rows) return {s.page, s.row};
    Choice c{s.focused, -1};
    if (s.kind == kList || s.kind == kListMain) c.index = s32(s.focused + 0x40);
    else if (s.kind == kSave || s.kind == kLoad || s.kind == kNew) c.index = s32(kSlot);
    else if (s.list != 0) c.index = s32(s.list + 0x50);
    else if (s.grid != nullptr) c.index = cell(s.grid->zone != 0 ? s32(s.at + s.grid->zone) : 0, s32(s.at + s.grid->row), s32(s.at + s.grid->column));
    else if (s.part == kPause) c.index = s32(s.at + 0x43c);
    else if (s.part != 0) c.index = s32(s.at + 0x2a8);
    return c;
}

// The game's preview widget streams one planet at a time. Copy the
// decoded PIF2 only when ready, keeping visited previews for the other
// cards. Never give the display thread a pointer into game memory.
std::shared_ptr<const MenuThumbnail> slot_preview(const Shown& s, int level) {
    static std::array<std::shared_ptr<const MenuThumbnail>, 27> planets;
    auto& result = planets[level];
    if (result) return result;
    for (int i = 0; i < kWidgetCount; ++i) {
        const auto widget = r32(s.page + kWidgets + i * 4);
        if (widget < 0x100000 || widget >= 0x2000000 - 0x60 || !(r32(widget + 0x34) & 0x100) ||
            r32(widget + 0x44) != 2 || s32(widget + 0x50) != level) continue;
        const auto at = r32(widget + 0x48);
        if (at < 0x100000 || at > 0x2000000 - 0x8420 || r32(at) != 0x50494632 || r32(at + 8) != 256 ||
            r32(at + 12) != 128 || r32(at + 16) != 0x13) continue;
        auto pixels = std::make_shared<MenuThumbnail>();
        for (unsigned j = 0; j < pixels->size(); ++j) {
            const auto n = rd<uint8_t>(at + 0x420 + j);
            const auto index = (n & 0xe7) | ((n & 8) << 1) | ((n & 16) >> 1);
            (*pixels)[j] = r32(at + 0x20 + index * 4) | 0xff000000;
        }
        result = pixels;
        break;
    }
    return result;
}

// Save, Load and New Game share the four 28-byte card summaries.
// Read the same records as the slot widget (level 1, 0x34d248). The game
// still checks the card, owns the selection and handles every confirmation.
void slot_list(const Shown& s, MenuView& v) {
    const bool load = s.kind == kLoad;
    const bool question = s.kind == kYesNo;
    if (question) v.selected = std::clamp(s32(kSlot), 0, kSlots - 1);
    v.front = s.state == 0x1f2840 || s.state == 0x1ee840; // boot and return-to-title images
    const bool new_game = s.kind == kNew || (question && v.front);
    v.title = menu_label(load ? 0x2d9d : new_game ? 0x2d9f : 0x2d9e);
    v.path = (v.front ? menu_translate("Main menu") : menu_label(0x2d92)) + " >";
    v.help = menu_translate(load ? "Choose a game to load." : "Choose a slot to save.");
    for (int i = 0; i < kSlots; ++i) {
        const auto record = 0x139410u + 28 * i;
        const int level = s32(record);
        auto& card = v.slots.emplace_back();
        std::string name = menu_label(0x2f14), value;
        if (name.empty()) name = menu_translate("Empty");
        if (level >= 0 && level <= 26) {
            const auto planet = menu_label(0xb45 + level);
            name = planet.empty() ? menu_translate("Slot") + " " + std::to_string(i + 1) : planet;
            // The original card shows the completed rounds only after the first playthrough.
            if (const auto rounds = r32(record + 8)) name += "  x" + std::to_string(std::min(rounds, 99u));
            card.preview = slot_preview(s, level);
            card.bolts = menu_translate("Bolts") + " " + std::to_string(r32(record + 4));
            const auto minutes = r32(record + 12) / 3600;
            char info[48];
            std::snprintf(info, sizeof info, "%02u:%02u    %02x/%02x/%02x", minutes / 60, minutes % 60,
                          rd<uint8_t>(record + 0x16), rd<uint8_t>(record + 0x15), rd<uint8_t>(record + 0x17));
            value = info;
            if (i == v.selected) {
                const auto place = level ? menu_label(0xb2b + level) : std::string{};
                if (!place.empty()) v.help = place + "    " + v.help;
            }
        }
        v.lines.push_back({name, value, load ? Icon::Load : Icon::Save, Action::Select});
    }
    if (question) {
        // The confirmation widget (0x34b448) also has a busy phase.
        const bool busy = r32(s.state + 0xe4) == 3;
        v.help = menu_label(busy ? 0x2dfc : 0x2df9);
        v.lines[v.selected].action = busy ? Action::Busy : Action::Overwrite;
    }
}

// Look up an item's indexed sprite in the active level. The icon bank
// belongs to this image, unlike the pause font and the save thumbnails.
std::shared_ptr<const ItemImage> item_image(uint32_t id) {
    if (!id) return {};
    const auto t = menu_tables.strings;
    auto a = r32(t + 0x4c);
    for (int i = 0; i < 1024 && there(a); ++i, a += 8) {
        const auto key = r32(a);
        if ((key & 65535) == 65535) break;
        if ((key & 65535) != id) continue;
        const auto pair = r32(r32(t + 0x50) + 4 * (r32(a + 4) & 65535));
        const auto descriptor = r32(t + 0x54) + 8 * (pair >> 16);
        const auto data = r32(descriptor), palette = r32(r32(t + 0x58) + 8 * (pair & 65535));
        if (!there(data) || !there(palette) || (r32(descriptor + 4) >> 16) != 0x505) break;
        struct Cached {
            uint32_t data = 0, palette = 0;
            std::shared_ptr<const ItemImage> image;
        };
        static std::array<Cached, 256> cache;
        auto& entry = cache[id % cache.size()];
        if (entry.image && data == entry.data && palette == entry.palette) return entry.image;
        auto image = std::make_shared<ItemImage>();
        for (unsigned j = 0; j < image->size(); ++j) {
            const auto n = rd<uint8_t>(data + j);
            (*image)[j] = r32(palette + 4 * ((n & 0xe7) | ((n & 8) << 1) | ((n & 16) >> 1)));
        }
        entry = {data, palette, image};
        return image;
    }
    return {};
}

// Order is the inventory order, not the numerical order of item IDs.
// Zero is a gap in the hand tools grid, not a selectable empty slot.
int item_id(uint32_t part, int zone, int n) {
    constexpr int weapons[] = {30, 42, 22, 24, 23, 41, 26, 45, 31, 29, 37, 27, 28, 25, 32, 16, 18, 12, 53, 14, 17, 43, 44, 9};
    constexpr int tools[] = {13, 36, 39, 0, 46, 55}, packs[] = {2, 3}, boots[] = {20, 19, 54};
    constexpr int items[] = {21, 7, 50, 5, 38, 51, 4, 8};
    if (part == kWeapons || (part == kQuickSelect && !zone)) return weapons[n];
    if (part == kQuickSelect || (part == kGadgets && !zone)) return tools[n];
    if (part == kGadgets) return zone == 3 ? packs[n] : boots[n];
    if (zone == 0) return 47 + n;
    if (zone == 1) return 6;
    if (zone == 2) return items[n];
    return -1 - n;
}

void inventory(const Shown& s, MenuView& v) {
    v.path = menu_translate("Pause") + " >";
    v.body = s.part == kWeapons ? MenuBody::Weapons : s.part == kItems ? MenuBody::Items : s.part == kGadgets ? MenuBody::Gadgets : MenuBody::Quick;
    if (s.part == kQuickSelect) {
        const auto caption = menu_string_at(r32(s.at + 0x868));
        if (!caption.empty()) v.title = caption;
        v.socket = r32(s.at + kRingPlace) & 7;
        const auto ring = r32(r32(menu_tables.strings + 0x94));
        for (int i = 0; i < 8; ++i) v.ring[i] = item_image(r32(ring + 28 * i));
    }
    if (s.part == kGadgets) {
        v.groups[0] = menu_label(0x2d57);
        v.groups[1] = menu_label(0x2d5a);
        v.groups[3] = menu_label(0x2d58);
    }
    const auto table = menu_item_rows();
    const int cursor = chosen(s).index;
    v.selected = 0;
    for (const Grid& g : kGrids) {
        if (g.part != s.part) continue;
        for (int n = 0; n < g.rows * g.columns; ++n) {
            const int id = item_id(s.part, g.zone, n);
            if (!id) continue;
            const int key = cell(g.zone, n / g.columns, n % g.columns);
            const bool owned = id > 0 && rd<uint8_t>(0x1a7af8 + id);
            const auto row = owned && there(table) ? table + 0xe0 * rd<uint8_t>(0x139568 + id) : 0;
            const auto sprite = item_image(r32(row + 0x3c) & 65535);
            if (key == cursor) {
                v.selected = int(v.tiles.size());
                if (id < 0) {
                    v.detail = menu_label(0xad3 + id);
                    v.help = menu_label(0x30b1 - id);
                    for (int i = 0; i < 3; ++i) {
                        auto value = menu_string_at(r32(s.at + 0x368 + 0x48 * i));
                        if (!value.empty()) v.groups[i] = menu_label(0x2dbb + i) + " " + value;
                    }
                } else if (owned) {
                    v.detail = menu_label(r32(row + 8));
                    v.help = menu_label(r32(row + 0x40) >> 16);
                    if (s.part == kWeapons) {
                        v.groups[0] = menu_string_at(r32(s.at + 0x298));
                        auto name = menu_string_at(r32(s.at + 0x2e0));
                        if (!name.empty()) v.detail = name;
                    }
                }
            }
            v.tiles.push_back({key, sprite});
            v.lines.push_back({{}, {}, Icon::Bag, owned && (s.part == kQuickSelect || s.part == kGadgets) ? Action::Select : Action::Tab});
        }
    }
    if (v.detail.empty()) v.detail = menu_translate("Empty");
    if (v.help.empty()) v.help = v.detail;
    v.lines[v.selected].name = v.detail;
    if (s.part != kQuickSelect) v.content = s.page;
}

// The extra row is host-only. Keep the game's cursor on a valid entry
// while it has focus, including when a pointer clicks it directly.
struct DesktopRow {
    int index = -1;
    bool focused = false, asking = false;

    void show(MenuView& v, const MenuPage& page) {
        index = int(v.lines.size());
        MenuLine row{menu_translate(page.entry), {}, Icon::Exit};
        if (focused) {
            v.selected = index;
            v.help = menu_desktop_warning();
            if (asking) {
                std::string name, value;
                page.row(page.user, 0, name, value);
                row.name = menu_translate(name);
                row.value = menu_translate(value == "No" ? "No" : "Yes");
                row.action = Action::Confirm;
            }
        }
        v.lines.push_back(std::move(row));
    }

    void input(const Shown& s) {
        if (index < 0) return;
        const auto* page = menu_desktop_exit();
        if (!page) return;
        const auto keys = r32(kPressed) | r32(kRepeated);
        const int cursor = s32(s.list + 0x50);
        if (!focused) {
            if (!((cursor == 0 && (keys & kUp)) || (cursor == index - 1 && (keys & kDown)))) return;
            focused = true;
        } else if (keys & (kUp | kDown)) {
            w32(s.list + 0x50, keys & kUp ? index - 1 : 0);
            focused = asking = false;
        } else if (keys & kTriangle) {
            if (!asking) focused = false;
            asking = false;
        } else if (asking && (r32(kPressed) & (kLeft | kRight))) {
            page->step(page->user, 0, keys & kLeft ? -1 : 1);
        } else if (r32(kPressed) & kCross) {
            if (asking) page->step(page->user, 0, 0);
            else {
                page->opened(page->user);
                asking = true;
            }
        }
        for (auto a : {kPressed, kRepeated}) w32(a, r32(a) & ~(kUp | kDown | kLeft | kRight | kCross | kTriangle));
    }
};
DesktopRow desktop;

// Keep the widget and its ordinary input, but replace its
// panel packets in the GS. Hit boxes stay in the native 512-wide surface.
bool present_list(Shown& s) {
    if (!s.rows && s.part != kOptions) return false;
    MenuView v;
    if (!menu_options_view(s.state, s.list ? r32(s.list + 0x58) : 0, chosen(s).index, v) || v.front || v.lines.empty()) return false;
    if (v.selected < 0 || v.selected >= int(v.lines.size())) return false;
    if (!v.tabs && v.lines.front().action != Action::Open && v.lines.back().action != Action::Reset) return false;
    if (!menu_prepare(v)) return false;

    const ListLayout l(v);
    const auto owner = s.rows ? s.page : s.focused;
    s.option_window = v.option_window;
    g_menu.clear();
    if (v.tabs)
        for (int i = 0; i < int(v.style_names.size()); ++i)
            add(owner, i, {l.tab_left + i * (l.tab_width + 4), l.tab_y, l.tab_width, l.tab_height}, kStyleTab, Item::Kind::kButton);
    for (int i = 0; i < l.size; ++i) {
        const auto [index, y, h] = l.rows[i];
        const float top = y - h * .5f;
        add(owner, index, {43, top, 426, h});
        if (v.lines[index].action == Action::Change) {
            add(owner, index, {292, top, 84, h}, kLeft);
            add(owner, index, {376, top, 93, h}, kRight);
        }
    }
    v.owner = s.state;
    menu_native(&v);
    return true;
}

bool present(Shown& s) {
    static uint32_t category = 0, choice = 0;
    static std::string category_title;
    MenuView v;
    v.owner = s.state;
    v.selected = chosen(s).index;
    if (!menu_options_view(s.state, s.list ? r32(s.list + 0x58) : 0, v.selected, v)) {
        if (s.part == kPause) {
            v.title = menu_translate("Pause");
            constexpr Icon icons[] = {Icon::Weapon, Icon::Bag, Icon::Dpad, Icon::Star, Icon::Help, Icon::Sliders, Icon::Tools, Icon::Missions};
            const int count = std::clamp(s32(s.at + 0x444), 0, r32(s.at + 0x448) ? 8 : 7);
            for (int i = 0; i < count; ++i) {
                auto name = menu_string_at(r32(s.at + 0x218 + 0x48 * i + 0x40));
                if (name.empty()) return false;
                v.lines.push_back({name, {}, icons[i], Action::Open, r32(s.at + 0x418 + 4 * i) != 0});
            }
            v.help = menu_translate("Select a category.");
        } else if (s.part == kCamera || s.part == kSound || s.part == kCentred || s.part == kCentred2) {
            v.path = menu_label(0x2d92) + " >";
            v.title = menu_string_at(r32(s.at + 0x1e0));
            if (s.part == kCamera) {
                v.help = menu_label(0x2dab);
                for (int i = 0; i < 2; ++i)
                    v.lines.push_back({menu_label(0x2de2 - i), menu_label(r32(0x1a7ba4 + 4 * i) ? 0x2de3 : 0x2de4), Icon::Camera, Action::Toggle});
                v.lines.push_back({menu_label(0x2f18), menu_label(0x2f17 - std::min(2u, r32(0x1a7bac))), Icon::Sliders, Action::Toggle});
            } else if (s.part == kSound) {
                v.help = menu_label(0x2daa);
                for (int i = 0; i < 2; ++i) {
                    auto volume = std::to_string((r32(kVolumes[i]) * 100 + 512) / 1024) + " / 100";
                    v.lines.push_back({menu_label(0x2f0f + i), volume, Icon::Speaker, Action::Volume});
                }
                v.lines.push_back({menu_label(0x2f11), menu_label(0x2f12 + (r32(0x1a7b98) != 0)), Icon::Av, Action::Toggle});
            } else {
                const bool pad = s.part == kCentred;
                v.help = menu_label(pad ? 0x2da9 : 0x2da6);
                auto value = [](uint32_t a) { return menu_label(rd<uint8_t>(a) ? 0x2dc6 : 0x2dc7); };
                v.lines.push_back(
                    {menu_label(pad ? 0x2d9a : 0x2ddf), value(pad ? 0x1a7bb2 : 0x1a7b95), pad ? Icon::Pulse : Icon::Help, Action::Toggle});
                v.lines.push_back(
                    {menu_label(pad ? 0x31e3 : 0x2dde), value(pad ? 0x1a7bb3 : 0x1a7b94), pad ? Icon::Dpad : Icon::Speaker, Action::Toggle});
            }
        } else if (s.kind == kSave || s.kind == kLoad || s.kind == kNew || s.kind == kYesNo) {
            slot_list(s, v);
        } else if (s.list && !on_map(s)) {
            v.front = s.part == kTitle || s.part == kTitleList;
            v.title = v.front ? menu_translate("Main menu") : menu_string_at(r32(s.at + 0x210));
            if (v.title.empty()) return false;
            if (s.part == kOptions) v.help = menu_list_help(r32(s.at + 0x2fc), v.selected);
            if (v.help.empty()) v.help = menu_translate("Select a category.");
            const auto list = r32(s.list + 0x58);
            for (int i = 0; i < std::clamp(s32(s.list + 0xb0), 0, 8); ++i) {
                auto id = r32(list + 0x14 * i + 4);
                auto name = menu_label(id);
                if (name.empty()) return false;
                Icon icon = Icon::Play;
                switch (id) {
                case 0x2d92:
                case 0x2d56:
                    icon = Icon::Sliders;
                    break;
                case 0x2d95:
                    icon = Icon::Load;
                    break;
                case 0x31c6:
                    icon = Icon::Bag;
                    break;
                case 0x2d61:
                    icon = Icon::Pad;
                    break;
                case 0x2d51:
                    icon = Icon::Weapon;
                    break;
                case 0x2d52:
                    icon = Icon::Tools;
                    break;
                case 0x2e12:
                    icon = Icon::Key;
                    break;
                case 0x2e10:
                    icon = Icon::Star;
                    break;
                case 0x2e21:
                    icon = Icon::Help;
                    break;
                }
                v.lines.push_back({name, {}, icon, Action::Open, r32(s.list + 0x5c + 4 * i) != 0});
                if (s.part == kOptions && i == v.selected) {
                    category = s.page;
                    category_title = v.title;
                    choice = id;
                }
            }
        } else {
            uint32_t title = 0x2d92;
            if (s.part == kWeapons) title = 0x2d51;
            if (s.part == kGadgets) title = 0x2d52;
            if (s.part == kQuickSelect) title = 0x2d53;
            if (s.part == kItems) title = 0x2d54;
            if (s.kind == kList || s.kind == kListMain) title = 0x2db3;
            if (s.kind == kMissions) title = 0x2dc5;
            if (s.kind == kShip) title = 0x2d65;
            if (on_map(s)) title = 0x2d60;
            v.title = menu_label(title);
            const bool child = category && r32(s.page + 0xe0) == category;
            if (child) {
                v.path = category_title + " >";
                v.title = menu_label(choice);
            }
            if (s.grid)
                inventory(s, v);
            else {
                if (s.kind == kList || s.kind == kListMain) {
                    const auto entries = r32(s.focused + 0x34);
                    for (int i = 0; i < 32; ++i) {
                        const auto entry = r32(entries + 12 * i);
                        if (!(entry & 65535)) break;
                        auto name = menu_label(entry & 65535);
                        if (name.empty()) break;
                        v.lines.push_back({name, {}, Icon::Missions, Action::Open, (entry >> 16) != 0});
                    }
                    v.top = std::clamp(v.selected - 3, 0, std::max(0, int(v.lines.size()) - 8));
                }
                if (v.lines.empty()) {
                    v.body = s.kind == kShip ? MenuBody::Map : s.kind == kMissions ? MenuBody::Missions : MenuBody::Reader;
                    v.content = s.page;
                    v.selected = 0;
                    v.lines.push_back({v.title, {}, Icon::Tools, Action::Tab});
                }
                v.help = v.title;
                if (s.kind == kShip) {
                    const auto map = s.object + 0x3ac00;
                    v.path = menu_string_at(r32(map + 0x558));
                    v.detail = menu_string_at(r32(map + 0x5a0));
                    for (int i = 0; i < 4; ++i) v.groups[i] = menu_string_at(r32(map + 0x3a8 + 0x48 * i));
                    v.help = menu_string_at(r32(map + 0x4c8));
                } else if (s.kind == kMissions) {
                    v.browse = true;
                    v.path = menu_string_at(r32(s.object + 0x3b3f8));
                    // The scrolling description widget follows the mission
                    // selector and contains the complete localized label.
                    for (int n = 0; n < kWidgetCount; ++n) {
                        const auto widget = r32(s.page + kWidgets + 4 * n);
                        if ((r32(widget + 0x30) & 0xffff) == 0x4414) v.help = menu_label(r32(widget + 0x34));
                    }
                }
                if (child && v.body == MenuBody::Reader && (choice == 0x2e12 || choice == 0x2e10)) {
                    v.browse = true;
                    const bool cheats = choice == 0x2e12;
                    v.help = menu_label(cheats ? 0x2e1c : 0x2e1a);
                    if (cheats) v.lines.front().action = Action::Toggle;
                }
            }
        }
        if (s.part == kTitle && !v.lines.empty()) {
            if (const auto* page = menu_desktop_exit()) desktop.show(v, *page);
        }
        v.count = int(v.lines.size());
    }
    if (v.selected < 0 || v.selected >= int(v.lines.size())) return false;

    // Hit testing uses exactly the drawing's layout and its visible rows.
    if (!menu_prepare(v)) return false;
    s.option_window = v.option_window;
    const auto& selected = v.lines[v.selected];
    s.cancel_exit = selected.icon == Icon::Exit && selected.action == Action::Confirm && selected.value == menu_translate("No");
    const MenuLayout l(v, menu_aspect());
    const uint32_t owner = s.rows ? s.page : s.focused;
    const float w = l.right - l.left;
    g_menu.clear();
    if (s.grid) {
        for (const auto& item : v.tiles) {
            auto b = l.tile(v.body, item.cell);
            add(owner, item.cell, {b.x, b.y, b.w, b.h});
        }
        if (s.part == kQuickSelect)
            for (int i = 0; i < 8; ++i) {
                auto b = l.socket(i);
                add(owner, i, {b.x, b.y, b.w, b.h}, kRing | i, Item::Kind::kButton);
            }
        menu_publish(std::move(v));
        return true;
    }
    if (v.body != MenuBody::List) {
        if (v.body == MenuBody::Map) {
            constexpr uint32_t buttons[] = {kCross, kCircle, kL1, kR1};
            for (int i = 0; i < 4; ++i) add(owner, i, {l.left + 20, 164.f + 52 * i, l.split() - l.left - 32, 48}, buttons[i], Item::Kind::kButton);
        }
        menu_publish(std::move(v));
        return true;
    }
    if (s.kind == kYesNo) {
        if (v.lines[v.selected].action == Action::Overwrite) {
            v.affirmative = kCircle;
            if (auto previous = menu_question(); previous && previous->body == v.body && previous->owner == v.owner)
                v.yes = previous->yes;
        }
        menu_publish(std::move(v));
        return true;
    }
    if (v.tabs) {
        const float span = (w - 106) / std::max(1, int(v.style_names.size()));
        for (int i = 0; i < int(v.style_names.size()); ++i)
            add(owner, i, {l.left + 53 + i * span, 102, span, 53}, kStyleTab, Item::Kind::kButton);
        add(owner, 0, {l.left + 7, 102, 46, 53}, kL1, Item::Kind::kButton);
        add(owner, 0, {l.right - 53, 102, 46, 53}, kR1, Item::Kind::kButton);
    }
    const int first = std::max(v.top, int(v.tabs));
    for (int i = first; i < std::min(first + v.capacity(), int(v.lines.size())); ++i) {
        if (!v.lines[i].enabled) continue;
        const float y = l.y + (i - first) * l.pitch;
        const auto action = v.lines[i].action;
        if (action == Action::Volume) {
            add(owner, i, {l.left + 13, y, w - 26, l.pitch}, 0, Item::Kind::kSlider, {l.left + w * .55f, y, w * .45f - 26, l.pitch});
        } else if (action == Action::Change || action == Action::Detect || action == Action::Confirm) {
            const float edge = l.row_end(v), field = l.field(v, v.lines[i]), mid = edge - 10 - field * .5f;
            add(owner, i, {l.left + 13, y, w - 26, l.pitch});
            add(owner, i, {mid - field * .5f, y, field * .5f, l.pitch}, kLeft);
            add(owner, i, {mid, y, edge - mid, l.pitch}, kRight);
        } else if (on_map(s))
            add(owner, i, {l.left + 13, y, w - 26, l.pitch}, 0, Item::Kind::kButton);
        else
            add(owner, i, {l.left + 13, y, w - 26, l.pitch});
    }
    menu_publish(std::move(v));
    return true;
}

// the widgets the pad can go to from `from`: an old list's links above and below
bool reachable(const Shown& s, uint32_t from, uint32_t to) {
    uint32_t seen[kWidgetCount] = {from};
    int n = 1;
    for (int i = 0; i < n; ++i) {
        if (seen[i] == to) return true;
        const int k = kind_of(s, seen[i]);
        if (k != kList && k != kListMain) continue;
        for (const uint32_t o : {0x38u, 0x3cu}) {
            const uint32_t next = r32(seen[i] + o);
            if (next != 0 && n < kWidgetCount && std::find(seen, seen + n, next) == seen + n) seen[n++] = next;
        }
    }
    return false;
}

// true: chosen, the menu's sound is due (the save slots' widgets make their own)
bool choose(const Shown& s, const Item& i) {
    if (desktop.index >= 0) {
        desktop.focused = i.index == desktop.index;
        if (desktop.focused) return true;
        desktop.asking = false;
    }
    const uint32_t v = s.option_window >= 0 ? menu_option_select(s.part == kTitleOptions, i.index) : i.index;
    if (s.rows) {
        menu_rows_select(i.index);
    } else if (s.kind == kList || s.kind == kListMain) {
        if (i.owner != s.focused) {
            if (r32(s.page + kFocusNext) != 0 || !reachable(s, s.focused, i.owner)) return false;
            w32(s.page + kFocusNext, i.owner);  // (the game's own change of focus, at the end of this frame)
        }
        w32(i.owner + 0x40, v);
    } else if (s.kind == kSave || s.kind == kLoad || s.kind == kNew) {
        w32(kSlot, v);
        return false;  // (its own sound)
    } else if (s.list != 0) {
        w32(s.list + 0x50, v);
        if (s.part == kOptions) w32(s.at + 0x1b8 + 4 * (r32(s.at + 0x2fc) & 3), v);
    } else if (s.grid != nullptr) {
        if (s.grid->zone != 0) w32(s.at + s.grid->zone, v >> 8);
        w32(s.at + s.grid->row, v >> 4 & 15);
        w32(s.at + s.grid->column, v & 15);
    } else if (s.part == kPause) {
        w32(s.at + 0x43c, v);
    } else if (s.part != 0) {
        w32(s.at + 0x2a8, v);
    } else {
        return false;
    }
    return true;
}

void consume(uint32_t bits) {
    for (auto a : {kPressed, kRepeated}) w32(a, r32(a) & ~bits);
}

void menu_sound(Ctx& c, uint32_t snd, int effect) {
    Ctx n = c;
    n.set32(4, effect);
    n.set32(5, 0);
    n.set32(6, 0);
    call(n, snd);
}

// These pages have no gameplay side effects. Keep their navigation in
// the port, with the original Help cursor parked at the return point.
struct ReferencePage {
    uint32_t parent = 0;
    MenuView view;
    std::vector<std::string> help;
    void append(std::string label, std::string note, Icon icon, std::string value = {}) {
        if (label.empty()) return;
        view.lines.push_back({std::move(label), std::move(value), icon, Action::Tab});
        help.push_back(std::move(note));
    }
    void open(const Shown& s, uint32_t id, uint32_t child) {
        *this = {};
        view.title = menu_label(id);
        view.path = menu_label(0x2d55) + " >";
        view.owner = s.state;
        view.body = MenuBody::Reference;
        const auto widget = r32(child + kFocus);
        if (id == 0x2e21) {
            // Recover the image-specific pair table from the journal
            // initializer's lui/addiu. Each pair is title and message.
            const auto init = r32(widget + 8);
            uint32_t pairs = 0;
            for (unsigned i = 0; i < 0x50; i += 4) {
                const auto hi = r32(init + i), lo = r32(init + i + 8);
                if ((hi >> 16) == 0x3c03 && (lo >> 16) == 0x246a) pairs = (hi << 16) + int16_t(lo);
            }
            if (r32(pairs) != 0x09a930ed) return;
            for (int i = std::clamp(s32(0x1a7c04), 0, 170) - 1; i >= 0; --i) {
                const auto pair = r32(pairs + 4 * rd<uint8_t>(0x18d0e8 + i));
                auto message = menu_label(pair >> 16);
                // Square brackets are formatting in help strings. The
                // inventory font maps those codes to unrelated symbols.
                std::erase_if(message, [](char ch) { return ch == '[' || ch == ']'; });
                append(menu_label(pair & 65535), message, Icon::Help);
            }
        } else if (id == 0x2d61) {
            for (const auto& binding : menu_bindings()) {
                if (binding.action != Action::Bind) continue;
                append(menu_translate(binding.name), menu_translate(binding.help), Icon::Buttons, menu_translate(binding.value));
            }
        } else if (id == 0x2d62) {
            const auto list = r32(widget + 0x34);
            const auto bindings = menu_bindings();
            const bool lock = std::any_of(bindings.begin(), bindings.end(), [](const auto& b) { return b.name == "Lock-On (L2 + R2)"; });
            for (int i = 0; i < 16; ++i) {
                const auto key = r32(list + i * 12) & 65535;
                if (!key) break;
                if (key == 0x2d7e && !lock) continue;
                append(menu_label(key), menu_label(key == 0x2d7e ? 0x2d91 : key == 0x2d7d ? 0x2d8f : 0x2d7f + i), Icon::Person);
            }
        } else if (id == 0x2d51 || id == 0x2d52) {
            const auto table = menu_item_rows();
            for (auto& grid : kGrids) {
                if (grid.part != (id == 0x2d51 ? kWeapons : kGadgets)) continue;
                for (int i = 0; i < grid.rows * grid.columns; ++i) {
                    const auto item = item_id(grid.part, grid.zone, i);
                    if (!item || !rd<uint8_t>(0x1a7af8 + item)) continue;
                    const auto row = table + 0xe0 * rd<uint8_t>(0x139568 + item);
                    append(menu_label(r32(row + 8)), menu_label(r32(row + 0x40) >> 16), grid.part == kWeapons ? Icon::Weapon : Icon::Bag);
                }
            }
        } else
            return;
        if (view.lines.empty()) append(menu_translate("Empty"), view.title, Icon::Help);
        view.count = int(view.lines.size());
        if (menu_prepare(view)) parent = s.page;
    }

    bool step(const Shown& s, const rac::ui::PointerFrame& p, Ctx& c, uint32_t sound) {
        if (!parent) return false;
        if (s.page != parent || !menu_hd()) {
            parent = 0;
            return false;
        }
        const auto pad = r32(kRepeated) | r32(kPressed);
        if (pad & 0x800) {
            parent = 0;
            return false;
        }
        consume(kTriangle | kUp | kDown | kLeft | kRight | kCross);
        const MenuLayout l(view, menu_aspect());
        g_menu.clear();
        for (int i = view.top; i < std::min(view.top + view.capacity(), view.count); ++i)
            add(parent, i, {l.left + 13, l.y + (i - view.top) * l.pitch, l.row_end(view) - l.left - 13, l.pitch});
        const auto event = g_menu.step(p, {parent, view.selected});
        g_over.store(g_menu.over_item());
        if (event.back || (pad & kTriangle)) {
            parent = 0;
            g_menu.cancel();
            menu_sound(c, sound, 2);
            return true;
        }
        int index = view.selected;
        if (event.choose) index = event.item.index;
        if (event.scroll || (pad & (kUp | kDown))) index = (index + view.count + ((pad & kUp) || event.scroll < 0 ? -1 : 1)) % view.count;
        if (index != view.selected) menu_sound(c, sound, 3);
        view.selected = index;
        view.top = std::clamp(index - 3, 0, std::max(0, view.count - view.capacity()));
        view.detail = help[index];
        view.help = view.lines[index].name;
        menu_prepare(view);
        menu_publish(view);
        return true;
    }
} reference;

// Traverse the visible HD cells. The gameplay callback still handles
// equip, preview streaming and commit. Don't let it move a second time.
void navigate_grid(const Shown& s, Ctx& c, uint32_t sound) {
    const auto pad = (r32(kRepeated) | r32(kPressed)) & (kUp | kDown | kLeft | kRight);
    if (!pad) return;
    const auto current = chosen(s).index;
    const bool vertical = pad & (kUp | kDown);
    const int direction = pad & (kUp | kLeft) ? -1 : 1;
    auto coordinate = [&](const Item& i) {
        auto b = i.box;
        return std::pair{b.x + b.w * .5f, b.y + b.h * .5f};
    };
    for (const auto& from : g_menu.items()) {
        if (from.kind != Item::Kind::kChoice || from.index != current) continue;
        const auto [x, y] = coordinate(from);
        float best = 1e9f;
        const Item* next = nullptr;
        for (const auto& to : g_menu.items()) {
            if (to.kind != Item::Kind::kChoice || to.index == current) continue;
            const auto [tx, ty] = coordinate(to);
            float forward = direction * (vertical ? ty - y : tx - x), side = std::abs(vertical ? tx - x : ty - y);
            if (forward < 1) continue;
            const float score = forward + side * 2;
            if (score < best) {
                best = score;
                next = &to;
            }
        }
        consume(pad);
        if (next && choose(s, *next)) menu_sound(c, sound, 3);
        return;
    }
}

void press(uint32_t bits) {
    if (bits == 0) return;
    if (log_on()) std::fprintf(stderr, "[pointer] press %x\n", bits);
    for (const uint32_t a : {kPressed, kRepeated}) w32(a, r32(a) | bits);
}

void log_boxes() {
    for (const Item& i : g_menu.items())
        std::fprintf(stderr, "[pointer]   item %x #%d kind %d action %x: %.0f %.0f %.0f %.0f\n", i.owner, i.index, static_cast<int>(i.kind), i.action, i.box.x,
                     i.box.y, i.box.w, i.box.h);
}
void log_items(const Shown& s) {
    static uint32_t page = 0, focused = 0;
    static size_t count = 0;
    if (!log_on() || (s.page == page && s.focused == focused && g_menu.items().size() == count)) return;
    page = s.page;
    focused = s.focused;
    count = g_menu.items().size();
    std::fprintf(stderr, "[pointer] vsync %llu page %x (%.0f lines) widget %x update %x kind %d part %x\n", static_cast<unsigned long long>(kernel_vsyncs()), page,
                 static_cast<double>(g_height.load(std::memory_order_relaxed)), focused, r32(focused), s.kind, s.part);
    for (uint32_t n = 0; n < static_cast<uint32_t>(kWidgetCount); ++n)
        if (const uint32_t w = r32(page + kWidgets + 4 * n); w != 0)
            std::fprintf(stderr, "[pointer]   widget %x: update %x draw %x flags %x at %d %d %d %d\n", w, r32(w), r32(w + 4), r32(w + 0x10), s32(w + 0x18),
                         s32(w + 0x1c), s32(w + 0x20), s32(w + 0x24));
    log_boxes();
}

// (testing) RAC2_SIM_POINTER=<v>:<x>,<y>[l|r|u|d|p|o];...: from vsync v on, once, the pointer is at x, y in menu coordinates,
// or with @<k> / #<k> at the middle of the page's k-th item / button; l clicks, r right-clicks, u / d turn the wheel, p
// presses the left button and o lets it go
void simulate() {
    static const char* script = std::getenv("RAC2_SIM_POINTER");
    if (script == nullptr) return;
    static const char* next = script;
    static bool held = false;
    rac::ui::Mapping m;
    m.view = {0.0f, 0.0f, kWidth, g_height.load(std::memory_order_relaxed)};
    m.canvas_w = kWidth, m.canvas_h = g_height.load(std::memory_order_relaxed);
    if (g_full.load()) {
        m.canvas_w = std::max(640.f, 540 * menu_aspect());
        m.canvas_h = 540;
        m.view = {0, 0, m.canvas_w, m.canvas_h};
    }
    g_pointer.set_mapping(m);
    g_pointer.set_active(true);
    unsigned long long at = 0;
    if (next == nullptr || std::sscanf(next, "%llu:", &at) < 1 || kernel_vsyncs() < at) return;
    const char* p = next;
    next = std::strchr(next, ';');
    if (next != nullptr) ++next;
    int used = 0, k = 0;
    float x = 0.0f, y = 0.0f;
    char of[2] = {};
    if (std::sscanf(p, "%llu:%1[@#]%d%n", &at, of, &k, &used) == 3) {
        const Item* to = nullptr;
        for (const Item& i : g_menu.items())
            if ((i.kind == Item::Kind::kButton) == (of[0] == '#') && k-- == 0) to = &i;
        if (to == nullptr) {
            std::fprintf(stderr, "[pointer] vsync %llu: no such item\n", at);
            return;
        }
        x = to->box.x + to->box.w * 0.5f, y = to->box.y + to->box.h * 0.5f;
    } else if (std::sscanf(p, "%llu:%f,%f%n", &at, &x, &y, &used) < 3) {
        return;
    }
    const char what = p[used];
    g_pointer.sample(0.0, 0.0, held, false, true);  // (so that the first place is a movement)
    g_pointer.sample(x, y, held, false, true);
    if (what == 'l' || what == 'p') g_pointer.sample(x, y, held = true, false, true);
    if (what == 'l' || what == 'o') g_pointer.sample(x, y, held = false, false, true);
    if (what == 'r') g_pointer.sample(x, y, false, true, true), g_pointer.sample(x, y, false, false, true);
    if (what == 'u') g_pointer.wheel(1.0);
    if (what == 'd') g_pointer.wheel(-1.0);
    std::fprintf(stderr, "[pointer] vsync %llu: %.0f, %.0f %c\n", static_cast<unsigned long long>(kernel_vsyncs()), x, y, what > ' ' ? what : '.');
}

rac::ui::PointerFrame take_frame() {
    g_seen.store(now_ms(), std::memory_order_relaxed);
    g_height.store(r32(kPal) != 0 ? 448.0f : 416.0f, std::memory_order_relaxed);
    simulate();
    return g_pointer.take();
}

// The Vendor's items. The strip slides under the pointer: its cells are buttons (pointed at, they do not move it; clicked, the
// strip goes to them, and the one under the cursor is bought). What is on sale has its Buy and Exit, lit all along.
void add_vendor(uint32_t st) {
    const bool pal = r32(kPal) != 0;
    const auto line = [pal](float y) { return pal ? y * 1.077f + 4.0f : y; };
    const int step = s32(st + kVendorStep), count = s32(st + kVendorCount), cursor = s32(st + kVendorCursor), kind = s32(st + kVendorKind);
    const VendorStrip& v = kind == 3 ? kVendorStrip3 : kVendorStrip;
    const float y = line(v.y), h = line(v.y + kVendorCell) - y;
    if (step != 0 && step != kVendorAsks) return;
    if (kind == 0 || kind == 1) {
        add(st, 0, {16.0f, line(155.0f), 126.0f, 38.0f}, kCross, Item::Kind::kButton);
        add(st, 1, {374.0f, line(155.0f), 126.0f, 38.0f}, kTriangle, Item::Kind::kButton);
    }
    if (step == kVendorAsks) return add(st, cursor, {v.x, y, kVendorCell, h}, kCross, Item::Kind::kButton);
    const float slide = static_cast<float>(s32(st + kVendorSlide));
    for (int i = std::max(cursor - 5, 0); i < std::min(cursor + 6, count); ++i) {
        const float at = v.x + slide + kVendorCell * static_cast<float>(i - cursor);
        const float x = std::max(at, v.left), right = std::min(at + kVendorCell, v.right);
        if (right - x > 8.0f) add(st, i, {x, y, right - x, h}, 0, Item::Kind::kButton);
    }
}
// the strip's way to the entry clicked, as the pad would take it there: one press each time the game takes one
uint32_t vendor_moves(uint32_t st) {
    const int32_t cursor = s32(st + kVendorCursor), slide = s32(st + kVendorSlide);
    if (s32(st + kVendorStep) != 0 || g_vendor_to < 0 || g_vendor_to >= s32(st + kVendorCount) || cursor == g_vendor_to) {
        g_vendor_to = -1;
        return 0;
    }
    if (cursor < g_vendor_to) return slide < 0x39 ? kRight : 0u;
    return slide > -0x39 ? kLeft : 0u;
}

}  // namespace

rac::ui::Pointer& menu_pointer_state() { return g_pointer; }
bool menu_pointer_open() { return now_ms() - g_seen.load(std::memory_order_relaxed) < 250; }
bool menu_pointer_over() { return g_over.load(std::memory_order_relaxed); }
rac::ui::Mapping menu_pointer_mapping(float w, float h, float picture_aspect, float view_aspect) {
    rac::ui::Mapping m;
    if (g_full.load() && h > 0) {
        m.view = {0, 0, w, h};
        m.canvas_w = std::max(640.f, 540 * w / h);
        m.canvas_h = 540;
        m.xscale = 1;
        return m;
    }
    const bool wide = h > 0.0f && w / h > picture_aspect;
    const float bw = wide ? h * picture_aspect : w, bh = wide ? h : w / picture_aspect;
    m.view = {(w - bw) * 0.5f, (h - bh) * 0.5f, bw, bh};
    m.canvas_w = kWidth, m.canvas_h = g_height.load(std::memory_order_relaxed);
    m.xscale = std::min(4.0f / 3.0f / view_aspect, 1.0f);
    return m;
}

// Once per vsync, including the blocking dialogs that never update their
// parent. Return one native button edge and let the game perform the action.
uint16_t menu_answer_pad(uint16_t buttons) {
    static uint16_t previous = 0, consumed = 0;
    const auto edge = buttons & ~previous;
    previous = buttons;
    consumed &= buttons;
    auto question = menu_active && menu_hd() ? menu_question() : nullptr;
    static rac::ui::Menu choices;
    if (!question) {
        choices.cancel();
        return buttons & ~consumed;
    }
    consumed |= buttons;
    const MenuLayout l(*question, menu_aspect());
    const float span = (l.right - l.left - 18) * .5f;
    choices.clear();
    for (int i = 0; i < 2; ++i) {
        Item it{};
        it.owner = question->owner;
        it.index = i;
        it.box = {l.left + 9 + span * i, 465, span, 42};
        choices.add(it);
    }
    const auto step = choices.step(take_frame(), {question->owner, question->yes ? 0 : 1});
    g_over.store(choices.over_item(), std::memory_order_relaxed);
    bool yes = question->yes;
    if (step.choose || step.confirm) yes = step.item.index == 0;
    if ((edge & (kLeft | kRight | kUp | kDown)) && !(edge & kCross)) yes = !yes;
    if (step.back || (edge & kTriangle)) return kTriangle;
    if (step.confirm || (edge & kCross)) return yes ? question->affirmative : kTriangle;
    if (yes != question->yes) {
        auto updated = *question;
        updated.yes = yes;
        menu_publish(std::move(updated));
    }
    return 0;
}

void menu_pointer(Ctx& c, uint32_t state, uint32_t object, uint32_t snd, const uint32_t* updates, const uint32_t* tables) {
    if (tables) menu_tables = {tables[0], tables[1], tables[2], tables[3]};
    const uint32_t phase = r32(state + kPhase);
    if (phase < 1 || phase > 4 || !menu_hd()) {
        reference.parent = 0;
        g_full = false;
        menu_hide();
        if (phase < 1 || phase > 4) return;
    }
    const rac::ui::PointerFrame p = take_frame();
    Shown s;
    s.update = updates;
    s.state = state;
    s.object = r32(object);
    s.page = r32(state + kPageNow);
    s.focused = r32(s.page + kFocus);
    auto locate = [&] {
        s.kind = kind_of(s, s.focused);
        if (s.kind < 0) s.part = part_of(r32(s.focused));
        if (s.part != 0) {
            s.at = s.object + s.part;
            if (!there(s.at)) s.part = 0;
        }
        for (const ListPart& l : kListParts)
            if (s.part != 0 && l.part == s.part) s.list = s.at + l.list;
        for (const GridPart& g : kGridParts)
            if (s.part != 0 && g.part == s.part) s.grid = &g;
        if (!menu_hd()) return;
        std::vector<MenuRowBox> rows;
        s.rows = menu_rows(s.state, rows, s.row);
    };
    // The pause menu's first page is the game's own, and its lists are drawn
    // in the game's panel (rc_menu_list): their packets reach the GS. Every
    // other page is a full picture, which consumes them.
    static uint32_t pause_state = 0;
    const bool ready = phase == 4 && s.focused && r32(state + kEntered) && !r32(state + kPageNext);
    if (!ready || s.page != g_page) {
        desktop = {};
        g_page = s.page;
        g_planet_to = -1;
        g_menu.cancel();
        g_menu.clear();
        g_over.store(false, std::memory_order_relaxed);
        if (!menu_hd()) return;
        if (!ready) {
            // Take over from the first transition tick, before any widget has
            // focus, so that the page never shows in the presentation it does
            // not have. A list stays until the picture after it is there.
            if (phase == 4 && s.focused) locate();
            if (s.part == kPause) menu_native(nullptr);
            else if (phase == 4 && s.focused && present_list(s)) g_menu.clear();
            else if (menu_is_native() && (list_active || phase != 4 || !s.focused)) menu_keep();
            else if (!menu_shown() && state == pause_state) menu_native(nullptr);
            else menu_begin();
            g_full = !menu_is_native();
            return;
        }
    }
    // Consume a child page's Back before the game's page dispatcher sees it.
    auto back = [&] {
        const auto pressed = r32(kPressed) | r32(kRepeated);
        if ((pressed & kTriangle) && !(pressed & 0x800) && menu_back(state)) {
            consume(kTriangle);
            menu_sound(c, snd, 2);
        }
    };
    if (!p.awake && !log_on() && !menu_hd()) {
        back();
        g_menu.step(p, {});
        g_over.store(false, std::memory_order_relaxed);
        return;
    }
    locate();
    desktop.index = -1;
    g_full = menu_hd();
    if (reference.step(s, p, c, snd)) return;
    if (!menu_hd()) add_items(s);
    else if (s.part == kPause) {
        pause_state = state;
        add_items(s);
        std::string trace;
        if (const int row = chosen(s).index; log_on())
            trace = " / " + menu_translate("Pause") + " #" + std::to_string(row) + " " + menu_string_at(r32(s.at + 0x218 + 0x48 * row + 0x40));
        menu_native(nullptr, trace);
    } else if (!present_list(s) && !present(s)) {
        menu_keep();
        g_full = !menu_is_native();
        desktop = {};
        g_menu.clear();
        g_over.store(false, std::memory_order_relaxed);
        back();
        return;
    }
    if (menu_hd()) g_full = !menu_is_native();
    if (desktop.index < 0) desktop = {};
    log_items(s);
    if (menu_hd() && s.kind == kYesNo) return;

    // a page with nothing to point at (a picture, a text to be left, an option with one answer): a click anywhere is cross
    const bool free = g_menu.items().empty();
    auto focus = chosen(s);
    if (desktop.focused) focus.index = desktop.index;
    if (s.option_window >= 0) focus.index += s.option_window;
    const rac::ui::Step step = g_menu.step(p, focus, free);
    g_over.store(g_menu.over_item(), std::memory_order_relaxed);
    if (step.drag && s.rows) menu_volume_drag(step.item.index, static_cast<uint32_t>(step.level * kVolumeMax + 0.5f));
    if (step.drag && s.part == kSound && step.item.index < 2)
        w32(kVolumes[step.item.index], static_cast<uint32_t>(step.level * kVolumeMax + 0.5f));
    if (step.choose) {
        if (log_on()) std::fprintf(stderr, "[pointer] choose %x #%d\n", step.item.owner, step.item.index);
        if (choose(s, step.item)) menu_sound(c, snd, 3);
    }
    uint32_t bits = step.back ? kTriangle : 0u;
    if (step.scroll != 0) {
        const bool up = step.scroll < 0;
        g_planet_to = -1;
        if (s.kind == kShip || s.part == kQuickSelect) bits |= up ? kL1 : kR1;
        else if (s.kind < 0 && s.part == 0 && !reads_up(r32(s.focused))) bits |= up ? kLeft : kRight;
        else bits |= up ? kUp : kDown;
    }
    if (step.confirm && step.item.kind != Item::Kind::kSlider) {
        if (on_map(s) && step.item.action == 0 && step.item.index != s32(s.focused + 0x40)) g_planet_to = step.item.index;
        else if (step.item.action == kStyleTab) menu_select_style(step.item.index);
        else if ((step.item.action & kRing) != 0) w32(s.at + kRingPlace, step.item.action & 7);
        else bits |= step.item.action != 0 ? step.item.action : kCross;
    }
    press(bits | map_moves(s));
    if (menu_hd() && s.grid) navigate_grid(s, c, snd);
    if (menu_hd() && s.part == kOptions && (r32(kPressed) & kCross)) {
        const auto list = r32(s.list + 0x58);
        const int row = chosen(s).index;
        if (row >= 0 && row < 8 && r32(list + 4) == 0x31c6 && r32(s.list + 0x5c + 4 * row)) {
            reference.open(s, r32(list + 20 * row + 4), r32(list + 20 * row + 12));
            if (reference.parent) {
                consume(kCross);
                g_menu.cancel();
                menu_sound(c, snd, 4);
            }
        }
    }

    if (s.cancel_exit && (r32(kPressed) & kCross)) {
        consume(kCross);
        press(kTriangle);
    }
    desktop.input(s);
    back();
}

// (hooks of the ship's list's draw: s1 the widget, s6 the entry, its text's place at sp + 8)
void menu_row_in(Ctx& c) {
    const uint32_t i = W(c, 22);
    if (i == 0) g_planets.widget = W(c, 17), g_planets.count = 0;
    if (i != static_cast<uint32_t>(g_planets.count) || i >= std::size(g_planets.row)) return;
    const float y = static_cast<float>(rd<int16_t>(W(c, 29) + 10));
    g_planets.row[g_planets.count++] = {y, y};
}
void menu_row_out(Ctx& c) {
    const uint32_t i = W(c, 22), sp = W(c, 29);
    if (i + 1 == static_cast<uint32_t>(g_planets.count)) g_planets.row[i].bottom = static_cast<float>(rd<int16_t>(sp + 10) + rd<int16_t>(sp + 14) + 2);
}

void vendor_pointer(uint32_t st) {
    g_full = false;
    menu_hide();
    const rac::ui::PointerFrame p = take_frame();
    if (st != g_page) {  // (just opened)
        g_page = st;
        g_menu.cancel();
        g_vendor_to = -1;
    }
    g_menu.clear();
    if (!p.awake) g_vendor_to = -1;
    if (p.awake || log_on()) add_vendor(st);
    if (static int logged = -1; log_on() && logged != s32(st + kVendorStep)) {
        logged = s32(st + kVendorStep);
        std::fprintf(stderr, "[pointer] vsync %llu page %x the Vendor, kind %d step %d\n", static_cast<unsigned long long>(kernel_vsyncs()), st,
                     s32(st + kVendorKind), logged);
        log_boxes();
    }
    const rac::ui::Step step = g_menu.step(p, {});
    g_over.store(g_menu.over_item(), std::memory_order_relaxed);
    uint32_t bits = step.back ? kTriangle : 0u;
    if (step.scroll != 0) bits |= step.scroll < 0 ? kLeft : kRight, g_vendor_to = -1;
    if (step.confirm) {
        if (step.item.action != 0) bits |= step.item.action;
        else if (step.item.index == s32(st + kVendorCursor)) bits |= kCross;
        else g_vendor_to = step.item.index;
    }
    press(bits | vendor_moves(st));
}

}  // namespace rac2::rc
