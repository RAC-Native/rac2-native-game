// The mouse in the game's own menus: see rc_menu_pointer.h and docs/menu-mouse.md.
#include <runtime/recomp/rc_menu_pointer.h>
#include "rc_menu_screen.h"
#include "rc_menu_content.h"
#include "rc_menu_list.h"
#include "rc_weapon_menu.h"
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_mc.h>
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
    kGuide = 0x3c108,       // Help > Weapons / Gadgets, scrolling icon strip
    kCentred = 0x3cdb0,     // two centred lines
    kCamera = 0x3d060,      // Camera (and our pages: rc_menu.cpp)
    kCentred2 = 0x3d310,    // two centred lines
    kSound = 0x3d5c0,       // Sound
    kTitle = 0x3e430,       // the main menu's list
    kTitleOptions = 0x3e1d8,
    kTitleList = 0x3edb8,
};
constexpr uint32_t kParts[] = {kPause, kWeapons, kGadgets, kItems, kQuickSelect, kOptions, kGuide, kCentred, kCamera, kCentred2, kSound, kTitle, kTitleOptions, kTitleList};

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
    bool cancel_exit = false, card_busy = false;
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
    const bool native = weapon_targets(s.at, s.focused, [](uint32_t owner, int i, Rect box) { add(owner, i, box); });
    if (!native) for (const Grid& g : kGrids) {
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

// The guide keeps its selection in the middle of the visible icons.
// The widget computes the available rows above and below it as it scrolls.
constexpr uint32_t kGuideIcons = 0x298;
void add_guide(const Shown& s) {
    const auto strip = s.at + kGuideIcons, place = r32(strip);
    const int count = s32(strip + 16), current = s32(strip + 20);
    const float pitch = f32(strip + 12);
    if (!there(place) || !(pitch > 0 && pitch < 80) || count <= 0 || count > 25 || current < 0 || current >= count) return;
    const float x = f32(place), y = f32(place + 4) + s32(strip + 144);
    // The widget also prepares off-screen rows for its animation.
    const int first = std::clamp(s32(strip + 32), -std::min(3, current), 0);
    const int last = std::clamp(s32(strip + 36), 0, std::min(3, count - current - 1));
    for (int i = first; i <= last; ++i)
        add(s.focused, current + i, {x - 18, y + (i - .5f) * pitch, 36, pitch});
}

// Moves uses a scrolling text widget (level 1: 0x348210). Its draw is
// different from the fixed lists. Use the same row pitch and scroll offset.
bool add_moves(const Shown& s) {
    const auto list = r32(s.focused + 0x34);
    if ((r32(list) & 0xffff) != 0xa6b || (r32(list + 12) & 0xffff) != 0xa65) return false;
    constexpr float pitch = 14 + 8; // label height and trailing space
    const float y = s32(s.focused + 0x1c), bottom = y + s32(s.focused + 0x24) - 4;
    const float top = y + 5 - s32(s.focused + 0x44);
    for (int i = 0; i < 16; ++i) {
        const auto row = r32(list + 12 * i);
        if (!(row & 0xffff)) break;
        const float a = std::max(y + 4, top + i * pitch), b = std::min(bottom, top + (i + 1) * pitch);
        if ((row >> 16) && b > a) add(s.focused, i, {12, a, 215, b - a});
    }
    return true;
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
    if (s.kind == kList && add_moves(s)) return;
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
        case kGuide: return add_guide(s);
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
    else if (s.grid != nullptr) c.index = weapon_focus(s.at, cell(s.grid->zone != 0 ? s32(s.at + s.grid->zone) : 0, s32(s.at + s.grid->row), s32(s.at + s.grid->column)));
    else if (s.part == kGuide) c.index = s32(s.at + kGuideIcons + 20);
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
        v.lines.push_back({name, value, Action::Select});
    }
    // The slot updates set the pending flag and the localized message
    // together (level 1: 0x34c390 / 0x34c820). Overwrite has its own phase.
    if (!question && r32(s.state + 0x138)) {
        v.help = menu_label(r32(s.state + 0x13c));
        v.lines[v.selected].action = Action::Busy;
    } else if (question) {
        // The confirmation widget (0x34b448) also has a busy phase.
        const bool busy = r32(s.state + 0xe4) == 3;
        v.help = menu_label(busy ? 0x2dfc : 0x2df9);
        v.lines[v.selected].action = busy ? Action::Busy : Action::Overwrite;
    }
}

// The extra row is host-only. Keep the game's cursor on a valid entry
// while it has focus, including when a pointer clicks it directly.
struct DesktopRow {
    int index = -1;
    bool focused = false, asking = false;

    void show(MenuView& v, const MenuPage& page) {
        index = int(v.lines.size());
        MenuLine row{menu_translate(page.entry), {}};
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

// Settings, Help, Special and the front-end all use the same list.
// Never intercept a game grid, movie, map or other specialised widget.
bool present_list(Shown& s) {
    if (!s.rows && !s.list) return false;
    MenuView v;
    const auto list = s.list ? r32(s.list + 0x58) : 0;
    // Help's original index carries its own pictograms and a separate
    // description panel. Leave its illustrated children to the game too.
    if (s.part == kOptions && r32(list + 4) == 0x31c6) return false;
    v.owner = s.state;
    v.selected = chosen(s).index;
    if (!menu_options_view(s.state, list, v.selected, v)) {
        if (s.rows || !list || on_map(s)) return false;
        v.main = s.part == kTitle;
        v.front = v.main || s.part == kTitleList || s.part == kTitleOptions;
        v.title = v.front ? menu_translate("Main menu") : menu_string_at(r32(s.at + 0x210));
        if (v.title.empty()) return false;
        if (s.part == kOptions) v.help = menu_list_help(r32(s.at + 0x2fc), v.selected);
        if (v.help.empty()) v.help = menu_translate("Select a category.");
        for (int i = 0; i < std::clamp(s32(s.list + 0xb0), 0, 8); ++i) {
            auto name = menu_label(r32(list + 0x14 * i + 4));
            if (name.empty()) return false;
            v.lines.push_back({name, {}, Action::Open, r32(s.list + 0x5c + 4 * i) != 0});
        }
        if (v.main && !v.lines.empty()) {
            if (const auto* page = menu_desktop_exit()) desktop.show(v, *page);
        }
        v.count = int(v.lines.size());
    }
    if (v.selected < 0 || v.selected >= int(v.lines.size()) || !menu_prepare(v)) return false;
    const auto& selected = v.lines[v.selected];
    s.cancel_exit = !v.main && selected.action == Action::Confirm && selected.value == menu_translate("No");
    const ListLayout l(v);
    const auto owner = s.rows ? s.page : s.focused;
    s.option_window = v.option_window;
    g_menu.clear();
    if (v.tabs)
        for (int i = 0; i < int(v.style_names.size()); ++i)
            add(owner, i, {l.tab_left + i * (l.tab_width + 4), l.tab_y, l.tab_width, l.tab_height}, kStyleTab, Item::Kind::kButton);
    for (int i = 0; i < l.size; ++i) {
        const auto [index, y, h] = l.rows[i];
        if (!v.lines[index].enabled) continue;
        const float top = y - h * .5f;
        const auto action = v.lines[index].action;
        if (action == Action::Volume) {
            add(owner, index, {43, top, 426, h}, 0, Item::Kind::kSlider, {l.volume_x, top, l.volume_width, h});
            continue;
        }
        if (v.main) add(owner, index, {124, top, 264, h});
        else add(owner, index, {43, top, 426, h});
        if (action == Action::Change || action == Action::Detect || action == Action::Confirm) {
            const float edge = v.main ? 275 : 292, mid = v.main ? 321 : 376, right = v.main ? 365 : 469;
            add(owner, index, {edge, top, mid - edge, h}, kLeft);
            add(owner, index, {mid, top, right - mid, h}, kRight);
        }
    }
    menu_native(&v);
    return true;
}

bool present_card(Shown& s) {
    if (s.kind != kSave && s.kind != kLoad && s.kind != kNew && s.kind != kYesNo) return false;
    MenuView v;
    v.owner = s.state;
    v.selected = s32(kSlot);
    if (v.selected < 0 || v.selected >= kSlots) return false;
    slot_list(s, v);
    v.count = int(v.lines.size());
    if (!menu_prepare(v)) return false;
    g_menu.clear();
    s.card_busy = v.lines[v.selected].action == Action::Busy;
    if (s.card_busy) {
        g_over.store(false, std::memory_order_relaxed);
    } else if (s.kind == kYesNo) {
        if (const auto pos = v.help.find("Ratchet & Clank"); pos != std::string::npos)
            v.help.replace(pos + 8, 1, v.conjunction());
        v.affirmative = kCircle;
        if (auto q = menu_question(); q && !q->dialog && q->owner == v.owner) v.yes = q->yes;
    } else {
        const float x = CardLayout::offset(menu_aspect()) + CardLayout::left;
        for (int i = 0; i < v.count; ++i)
            add(s.focused, i, {x, CardLayout::top + CardLayout::pitch * i, CardLayout::right - CardLayout::left, CardLayout::pitch});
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
        if (weapon_choose(s.at, i.index)) return true;
        if (s.grid->zone != 0) w32(s.at + s.grid->zone, v >> 8);
        w32(s.at + s.grid->row, v >> 4 & 15);
        w32(s.at + s.grid->column, v & 15);
    } else if (s.part == kGuide) {
        const auto strip = s.at + kGuideIcons;
        if (r32(strip + 24) || v >= r32(strip + 16)) return false;
        w32(strip + 20, v);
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
    void append(std::string label, std::string note, std::string value = {}) {
        if (label.empty()) return;
        view.lines.push_back({std::move(label), std::move(value), Action::Tab});
        help.push_back(std::move(note));
    }
    void open(const Shown& s, uint32_t id, uint32_t child) {
        *this = {};
        view.title = menu_label(id);
        view.path = menu_label(0x2d55) + " >";
        view.owner = s.state;
        view.reference = true;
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
                append(menu_label(pair & 65535), message);
            }
        } else if (id == 0x2d61) {
            for (const auto& binding : menu_bindings()) {
                if (binding.action != Action::Bind) continue;
                append(menu_translate(binding.name), menu_translate(binding.help), menu_translate(binding.value));
                view.lines.back().button = binding_icon(binding.name);
            }
        } else if (id == 0x2d52) {
            // The game's gadget guide only covers the five hand tools.
            // Until the first one, it would draw an empty picture and cursor.
            for (const int tool : {13, 36, 39, 46, 55})
                if (rd<uint8_t>(0x1a7af8 + tool)) return;
            append(menu_translate("No gadgets yet."), {});
        } else
            return;
        if (view.lines.empty()) append(menu_translate("Empty"), view.title);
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
        const ListLayout layout(view);
        g_menu.clear();
        for (int i = 0; i < layout.size; ++i) {
            const auto [row, y, pitch] = layout.rows[i];
            add(parent, row, {43, y - pitch * .5f, 426, pitch});
        }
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
        view.help = help[index];
        menu_native(&view);
        return true;
    }
} reference;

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
        m.canvas_w = CardLayout::width(menu_aspect());
        m.canvas_h = 416;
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
        m.canvas_w = CardLayout::width(w / h);
        m.canvas_h = 416;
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
    // A native parent may stop updating while the prompt owns input.
    // Switch the pointer to the prompt's canvas as soon as it appears.
    g_full = true;
    consumed |= buttons;
    const float x = CardLayout::offset(menu_aspect()) + 256;
    const float span = CardLayout::answer_width;
    choices.clear();
    for (int i = 0; i < 2; ++i) {
        Item it{};
        it.owner = question->owner;
        it.index = i;
        it.box = {x + (i - 1) * span, CardLayout::answer_y - 17, span, 34};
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
        weapon_leave();
        if (phase < 1 || phase > 4) return;
    }
    mc_menu_shown(overlay_name());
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
    const bool ready = phase == 4 && s.focused && r32(state + kEntered) && !r32(state + kPageNext);
    if (!ready || s.page != g_page) {
        if (s.page != g_page) weapon_leave();
        desktop = {};
        g_page = s.page;
        g_planet_to = -1;
        g_menu.cancel();
        g_menu.clear();
        g_over.store(false, std::memory_order_relaxed);
        if (!menu_hd()) return;
        if (!ready) {
            // Take over from the first transition tick, before any widget has
            // focus. Between two pages keep what is up: a list, or a full
            // picture, stays until the page after it is ready.
            if (menu_is_native()) menu_keep();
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
    if (reference.step(s, p, c, snd)) return;
    if (!menu_hd()) add_items(s);
    else if (!menu_capture()) {
        // Obtain the dimmed scene once, even if a card is the first page.
        g_menu.clear();
        return;
    } else if (!present_card(s) && !present_list(s)) {
        add_items(s);
        std::string trace;
        if (log_on()) {
            const int row = chosen(s).index;
            if (s.part == kOptions && s.list && row >= 0 && row < 8)
                trace = " / " + menu_string_at(r32(s.at + 0x210)) + " #" + std::to_string(row) + " " + menu_label(r32(r32(s.list + 0x58) + 20 * row + 4));
            else if (s.part == kPause && row >= 0 && row < 8)
                trace = " / " + menu_translate("Pause") + " #" + std::to_string(row) + " " + menu_string_at(r32(s.at + 0x218 + 0x48 * row + 0x40));
            else
                trace = " / widget-" + std::to_string(s.page) + " #" + std::to_string(row) + " ";
        }
        menu_native(nullptr, trace);
    }
    g_full = menu_hd() && !menu_is_native();
    if (desktop.index < 0) desktop = {};
    log_items(s);
    if (menu_hd() && (s.kind == kYesNo || s.card_busy)) return;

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
        else if ((step.item.action & kRing) != 0) w32(s.at + kRingPlace, weapon_destination(s.at, step.item.action & 7));
        else bits |= step.item.action != 0 ? step.item.action : kCross;
    }
    press(bits | map_moves(s));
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
