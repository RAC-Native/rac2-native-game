// Options > Advanced > Quick Select Rings (docs/graphics.md): two more rings of eight places. Ring 1 is the game's own eight
// words, which stay ring 1's whatever ring is shown (so a save is the game's own); what the quick select and the pause menu's
// page show and choose from is the table the game fills from them, and here that table is filled with the ring shown. The hooks
// are tools/recomp/fixes.py's `_rings`. Rings 2 and 3 are kept beside each save (rings_load / rings_store, rc_mc.cpp).
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_recovered.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_mc.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/recomp/rc_runtime.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

namespace rac2::rc {

namespace {
constexpr uint32_t kRings = 3, kPlaces = 8;
constexpr uint32_t kMostItems = 0x38;
// the same in every level
constexpr uint32_t kItems = 0x001a73b8;  // ring 1, 8 words, 0 an empty place
constexpr uint32_t kPadHeld = 0x00138340;
// the table's rows: the icon, .., the item
constexpr uint32_t kRow = 0x1c, kRowItem = 0x18;
// the items' table: a row for each item's present version
constexpr uint32_t kItemRow = 0xe0, kItemIcon = 0x3c;
// the quick select's element
constexpr uint32_t kShownFor = 0x71, kPlace = 0x74;
// the places' widgets in the HUD's
constexpr uint32_t kPlaceWidgets = 0x358, kPlaceWidget = 0x4c, kPlain = 0x60442d00;
// the pause menu's page: its title's text
constexpr uint32_t kPageTitle = 0x828 + 0x40;

std::atomic<bool> g_on{false};
// (the game's thread)
std::array<std::array<uint32_t, kPlaces>, kRings - 1> g_more{};
uint32_t g_ring = 0;        // the one the quick select last showed
uint32_t g_table_ring = 0;  // the one the table holds
uint32_t g_table = 0, g_versions = 0, g_rows = 0;
uint64_t g_open = 0;        // the vsync the quick select was last open at
uint32_t g_chosen = 0;      // its place chosen then, past the last one when none is
bool g_was_open = false;
bool g_let_go = false;      // (rings_let_go)
uint16_t g_kept = 0, g_before = 0;  // the shoulder buttons kept from the game until let go; the pad a vsync before
int g_step = 0;             // asked for by them

bool trace() {
    static const bool on = std::getenv("RAC2_RINGS_TRACE") != nullptr;
    return on;
}
uint32_t shown() { return g_on.load(std::memory_order_relaxed) ? g_ring : 0; }
uint32_t g_extra = 0;       // (set_quick_extra)
uint32_t own_item(uint32_t ring, uint32_t place) { return ring == 0 ? rd<uint32_t>(kItems + place * 4) : g_more[ring - 1][place]; }
Placements g_places;
uint32_t (*g_ammo)() = nullptr;
void (*g_save_copy)(uint32_t, uint32_t, uint32_t) = nullptr;

uint32_t item(uint32_t ring, uint32_t place) {
    if (g_extra && g_places.visible(ring, [ring](unsigned i) { return own_item(ring, i); }) == place) return g_extra;
    return own_item(ring, place);
}
void set_item(uint32_t ring, uint32_t place, uint32_t w) {
    if (g_extra && w == g_extra) return;
    if (ring == 0) wr<uint32_t>(kItems + place * 4, w);
    else g_more[ring - 1][place] = w < kMostItems ? w : 0;
}
void fill() {
    g_table_ring = shown();
    if (g_table == 0) return;
    for (uint32_t i = 0; i < kPlaces; ++i) {
        const uint32_t w = item(g_table_ring, i), row = g_table + i * kRow;
        wr<uint32_t>(row + kRowItem, w);
        wr<uint32_t>(row, rd<uint16_t>(g_rows + rd<uint8_t>(g_versions + w) * kItemRow + kItemIcon));
    }
}
void commit() {
    if (g_table == 0) return;
    for (uint32_t i = 0; i < kPlaces; ++i) {
        const auto w = rd<uint32_t>(g_table + i * kRow + kRowItem);
        if (g_extra && w == g_extra) {  // what is underneath stays, unless it was put elsewhere on this ring
            for (uint32_t k = 0; k < kPlaces; ++k)
                if (const uint32_t under = own_item(g_table_ring, i); under && rd<uint32_t>(g_table + k * kRow + kRowItem) == under)
                    set_item(g_table_ring, i, 0);
            continue;
        }
        if (g_extra && g_places.place[g_table_ring] == i + 1) g_places.place[g_table_ring] = 0;
        set_item(g_table_ring, i, w);
    }
}
void turn(int step) {
    g_ring = (g_ring + kRings + static_cast<uint32_t>(step + static_cast<int>(kRings))) % kRings;
    fill();
    if (trace()) {
        std::fprintf(stderr, "[rings] ring %u shown:", g_ring + 1);
        for (uint32_t i = 0; i < kPlaces; ++i) std::fprintf(stderr, " %u", item(g_ring, i));
        std::fprintf(stderr, "\n");
    }
}
void sound(const Ctx& c, uint32_t fn) {
    Ctx k = c;
    k.set32(29, static_cast<int32_t>(c.r32(29) - 0x40));
    k.set32(4, 3);
    k.set32(5, 0);
    k.set32(6, 0);
    call(k, fn);
}
// a text centred at x, y by the game's own function, from below the caller's frame
void text(const Ctx& c, uint32_t fn, int32_t x, int32_t y, uint32_t alpha, const std::string& s) {
    Ctx k = c;
    const uint32_t at = c.r32(29) - 0x40;
    for (uint32_t i = 0; i <= s.size(); ++i) wr<uint8_t>(at + i, i < s.size() ? static_cast<uint8_t>(s[i]) : 0);
    k.set32(29, static_cast<int32_t>(at - 0x40));
    k.set32(4, x);
    k.set32(5, y);
    k.set32(6, static_cast<int32_t>((alpha << 24) | 0x00f0f0f0u));
    k.set32(7, static_cast<int32_t>(at));
    k.set32(8, -1);
    call(k, fn);
}
std::string number() { return std::to_string(g_ring + 1) + "/" + std::to_string(kRings); }

// beside the card's folders (the game lists what is in them): <saves>/<folder>-<save>.rings
std::filesystem::path beside(const std::filesystem::path& save) {
    const std::filesystem::path folder = save.parent_path();
    return folder.parent_path().parent_path() / (folder.filename().string() + "-" + save.stem().string() + ".rings");
}
}  // namespace

void set_quick_rings(bool on) { g_on.store(on, std::memory_order_relaxed); }

uint32_t quick_rows() { return g_rows; }
uint32_t recovered_item() { return g_extra; }
uint32_t recovered_ammo() { return g_ammo ? g_ammo() : 0; }

void set_quick_extra(uint32_t w, uint32_t (*ammo)(), void (*save_copy)(uint32_t, uint32_t, uint32_t)) {
    g_ammo = ammo;
    g_save_copy = save_copy;
    if (w == g_extra) return;
    g_extra = w;
    // The HUD table can be stale during play. Never commit it on an option
    // change or after switching levels.
    fill();
}

// After each save field has been copied, before the game's checksum. s0 is
// the field descriptor and s1 is the copy. Never touch the live inventory.
void rings_save_copy(Ctx& c) {
    if (g_save_copy) g_save_copy(rd<uint32_t>(W(c, 16)), W(c, 17), rd<uint32_t>(W(c, 16) + 4));
}

bool quick_assign(uint32_t slot, uint32_t w) {
    if (!g_table || slot >= kPlaces || !w || w >= kMostItems) return false;
    const auto row = g_rows + kItemRow * rd<uint8_t>(g_versions + w);
    if (w == g_extra) {
        commit();
        g_places.place[g_table_ring] = slot + 1;
        fill();
    } else {
        if (!rd<uint8_t>(0x1a7af8 + w) || rd<uint16_t>(row + kItemIcon) == 60030) return false;
        // Edit the temporary table, just as on the classic page. A duplicate
        // underneath the extra must also disappear on an ordinary assignment.
        for (uint32_t i = 0; i < kPlaces; ++i) {
            const auto at = g_table + i * kRow;
            const auto current = rd<uint32_t>(at + kRowItem);
            if (g_extra && current == g_extra && own_item(g_table_ring, i) == w)
                set_item(g_table_ring, i, 0);
            if (current != w) continue;
            wr<uint32_t>(at + kRowItem, 0);
            wr<uint32_t>(at, rd<uint16_t>(g_rows + kItemRow * rd<uint8_t>(g_versions) + kItemIcon));
            break;
        }
        const auto at = g_table + slot * kRow;
        wr<uint32_t>(at + kRowItem, w);
        wr<uint32_t>(at, rd<uint16_t>(row + kItemIcon));
    }
    wr<uint32_t>(g_table + slot * kRow + 4, 0);
    if (trace()) std::fprintf(stderr, "[rings] ring %u, slot %u, item %u\n", g_table_ring + 1, slot, w);
    return true;
}

uint32_t quick_item(uint32_t place) { return item(shown(), place % kPlaces); }

bool quick_open(bool& chosen) {
    chosen = g_chosen < kPlaces;
    return g_open != 0 && kernel_vsyncs() - g_open <= 4;  // (a slow frame's vsyncs)
}

// the game's wait before it opens the quick select, Triangle let go meanwhile: the press is dropped
void rings_let_go() { g_let_go = true; }
bool quick_let_go() { return std::exchange(g_let_go, false); }

// the table filled from ring 1 (t1 the items' versions, t2 their table, a1 past the table's last row)
void rings_fill_out(Ctx& c) {
    g_table = W(c, 5) - kPlaces * kRow;
    g_versions = W(c, 9);
    g_rows = W(c, 10);
    if (shown() != 0 || g_extra) fill();
    else g_table_ring = 0;
}

// the pause menu's page left: the table goes to the ring it holds. False: to ring 1, as the game does
bool rings_commit_in(Ctx&) {
    if (g_table_ring == 0 && !g_extra) return false;
    commit();
    return true;
}

// the quick select's update (a0 its element)
void rings_update_in(Ctx& c, uint32_t sound_fn) {
    g_open = kernel_vsyncs();
    g_chosen = rd<uint32_t>(W(c, 4) + kPlace);
    if (!g_on.load(std::memory_order_relaxed)) return;
    g_was_open = (rd<uint32_t>(kPadHeld) & kPadTriangle) != 0;
    const int step = g_step;
    g_step = 0;
    if (step == 0 || !g_was_open) return;
    turn(step);
    const uint32_t el = W(c, 4), place = rd<uint32_t>(el + kPlace);
    if (place < kPlaces && quick_item(place) == 0) wr<uint32_t>(el + kPlace, ~0u);
    wr<uint8_t>(el + kShownFor, 0);  // (the name fades in)
    sound(c, sound_fn);
}

// the quick select's drawing, its place known (sp + 0x50, 0x54) and its fade (s4, 0 .. 128)
void rings_draw_in(Ctx& c, uint32_t text_fn) {
    if (!g_on.load(std::memory_order_relaxed)) return;
    const uint32_t sp = W(c, 29), alpha = std::min<uint32_t>(W(c, 20), 0x80);
    const auto x = static_cast<int32_t>(rd<uint32_t>(sp + 0x50)), y = static_cast<int32_t>(rd<uint32_t>(sp + 0x54));
    if (alpha != 0) text(c, text_fn, x + 0x69, y - 0x12, alpha, "\x14 " + number() + " \x15");
}

// the item chosen, whose name and ammo the game takes from ring 1 (s5 the element)
uint32_t rings_item(Ctx& c, uint32_t w) {
    const uint32_t place = rd<uint32_t>(W(c, 21) + kPlace);
    return (g_table_ring != 0 || g_extra != 0) && place < kPlaces ? item(g_table_ring, place) : w;
}

// the place (s0) coloured: red without ammo, and the game leaves an empty place as it is, since its own ring's never empty while
// shown. Ours do as the ring turns: the plain colour first (s5 the HUD's widgets)
void rings_place_in(Ctx& c) {
    if (!g_on.load(std::memory_order_relaxed)) return;
    const uint32_t colour = rd<uint32_t>(W(c, 21) + kPlaceWidgets + W(c, 16) * kPlaceWidget + 0xc);
    wr<uint32_t>(colour, kPlain);
}

// a new item (s0) on its way to ring 1's first empty place: with none there, to the first of the next rings
void rings_add_in(Ctx& c) {
    const uint32_t w = W(c, 16);
    if (!g_on.load(std::memory_order_relaxed) || w == 0 || w >= kMostItems) return;
    for (uint32_t i = 0; i < kPlaces; ++i)
        if (const uint32_t have = own_item(0, i); have == 0 || have == w) return;
    for (uint32_t r = 1; r < kRings; ++r)
        for (uint32_t i = 0; i < kPlaces; ++i)
            if (own_item(r, i) == w) return;
    for (uint32_t r = 1; r < kRings; ++r)
        for (uint32_t i = 0; i < kPlaces; ++i) {
            if (own_item(r, i) != 0) continue;
            set_item(r, i, w);
            if (g_table_ring == r) fill();
            if (trace()) std::fprintf(stderr, "[rings] item %u to ring %u, place %u\n", w, r + 1, i);
            return;
        }
}

void rings_new_game() {
    mc_new_game();
    g_places = {};
    g_more = {};
    g_ring = 0;
    if (trace()) std::fprintf(stderr, "[rings] a new game's\n");
}

// the pause menu's page, every frame (a1 its buttons): L2 / R2 turn the ring edited
void rings_page_in(Ctx& c, uint32_t sound_fn) {
    if (g_table_ring != shown()) {  // (the option changed with the menu open)
        commit();
        fill();
    }
    if (!g_on.load(std::memory_order_relaxed)) return;
    const uint32_t keys = W(c, 5);
    const bool left = (keys & kPadL2) != 0, right = (keys & kPadR2) != 0;
    if (left != right) {
        commit();
        turn(right ? 1 : -1);
        sound(c, sound_fn);
    }
    // in its title's place, which is no wider: the ring edited and the buttons that turn it
    const uint32_t title = W(c, 4) + kPageTitle;
    const uint32_t ours = menu_string("\x16 Ring " + number() + " \x17");
    wr<uint32_t>(title, ours);
}

PadState rings_pad(const PadState& in) {
    PadState out = in;
    constexpr uint16_t kShoulders = kPadL1 | kPadL2 | kPadR1 | kPadR2;
    const uint16_t held = in.buttons & kShoulders;
    const bool open = g_on.load(std::memory_order_relaxed) && g_was_open && (in.buttons & kPadTriangle) != 0 &&
                      kernel_vsyncs() - g_open <= 4;
    g_kept &= held;
    if (open) {
        const uint16_t fresh = held & ~g_before;
        g_kept |= fresh;
        const bool left = (fresh & (kPadL1 | kPadL2)) != 0, right = (fresh & (kPadR1 | kPadR2)) != 0;
        if (left != right) g_step = right ? 1 : -1;
    } else {
        g_step = 0;
    }
    g_before = held;
    out.buttons &= static_cast<uint16_t>(~g_kept);
    return out;
}

void recovered_delete(const std::string& save) {
    Placements{}.store(beside(save).replace_extension(".recovered"));
}

void rings_load(const std::string& save) {
    g_places.load(beside(save).replace_extension(".recovered"));
    g_more = {};
    g_ring = 0;
    std::ifstream f(beside(save));
    std::string word;
    if (!(f >> word) || word != "rings") return;
    uint32_t v = 0;
    if (f >> v) g_ring = v < kRings ? v : 0;
    for (uint32_t r = 1; r < kRings; ++r)
        for (uint32_t i = 0; i < kPlaces; ++i) set_item(r, i, f >> v ? v : 0);
    if (trace()) std::fprintf(stderr, "[rings] loaded, ring %u shown\n", g_ring + 1);
}

void rings_store(const std::string& save) {
    g_places.store(beside(save).replace_extension(".recovered"));
    const std::filesystem::path p = beside(save);
    std::error_code ec;
    if (g_more == decltype(g_more){} && g_ring == 0) {
        std::filesystem::remove(p, ec);
        return;
    }
    std::filesystem::path part = p;
    part += ".part";
    {
        std::ofstream f(part, std::ios::trunc);
        f << "rings " << g_ring << "\n";
        for (const auto& r : g_more)
            for (uint32_t i = 0; i < kPlaces; ++i) f << r[i] << (i + 1 < kPlaces ? " " : "\n");
        f.flush();
        if (!f) {
            std::fprintf(stderr, "[rings] %s not written\n", p.string().c_str());
            return;
        }
    }
    std::filesystem::rename(part, p, ec);
    if (ec) std::fprintf(stderr, "[rings] %s: %s\n", p.string().c_str(), ec.message().c_str());
    else if (trace()) std::fprintf(stderr, "[rings] stored\n");
}

}  // namespace rac2::rc
