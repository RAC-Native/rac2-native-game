// Inventory pages. Only the game thread touches these widgets. See the
// per-overlay bindings in tools/recomp/fixes.py, _weapon_pages.
#include <runtime/recomp/rc_weapon_menu.h>
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_menu_screen.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/recomp/rc_recovered.h>
#include <runtime/recomp/rc_runtime.h>

#include <rac/ui/sections.h>
#include <bit>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rac2::rc {
namespace {
using rac::ui::Cell;
using rac::ui::Cursor;
using rac::ui::Section;
using rac::ui::Rect;
using U = uint32_t;

constexpr U kOwned = 0x1a7af8, kVersions = 0x139568, kAmmo = 0x139688, kExperience = 0x139868;
constexpr U kRow = 0xe0, kCount = 0x38, kEntry = 10;
// Only base IDs index ownership. Upgraded, Mega and Ultra versions
// index the larger item table (see kVariantCount in the dev tools).
constexpr U kVariantCount = 0x80;
constexpr int kWeapons = 0, kGadgets = 1, kRecovered = 2;

U word(U p) { return rd<U>(p); }
void put(U p, U v) { wr<U>(p, v); }
float real(U p) { return std::bit_cast<float>(word(p)); }
void point(U p, float x, float y) {
    put(p, std::bit_cast<U>(x));
    put(p + 4, std::bit_cast<U>(y));
}
U version(U id) { return quick_rows() + kRow * rd<uint8_t>(kVersions + id); }
int index(Cursor at) { return at.section << 8 | at.row << 4 | at.column; }

}  // namespace

bool WeaponBindings::valid() const {
    auto list = [](U p, U n) {
        if (p < 0x100000 || p > 0x1fff000 || rd<uint16_t>(p + kEntry * n + 6) != 0xffff) return false;
        for (U i = 0; i < n; ++i) {
            U id = rd<uint16_t>(p + i * kEntry + 6);
            if (id >= kCount || rd<uint8_t>(kVersions + id) >= kVariantCount) return false;
        }
        return true;
    };
    return quick_rows() && list(weapons, 24) && list(gadgets, 8);
}

namespace {
struct Page {
    WeaponBindings game{};
    U widget = 0;
    bool quick = false;
    U extra = 0;
    std::vector<Section> sections;
    Cursor extension{};
    int previous = 0;

    U origin() const { return word(widget + (quick ? 0x80c : 0x498)); }
    U column() const { return widget + (quick ? 0x814 : 0x4fc); }
    Cursor focus() const {
        if (extension.section) return extension;
        return {quick ? int(word(widget + 0x81c)) : 0, int(word(column() + 4)), int(word(column()))};
    }

    const Section* section(int id) const {
        for (auto& s : sections) if (s.id == id) return &s;
        return nullptr;
    }
    const Cell* selected() const {
        auto at = focus();
        auto s = section(at.section);
        return s ? s->find(at) : nullptr;
    }
    bool select(Cursor at) {
        const auto* s = section(at.section);
        const auto* cell = s ? s->find(at) : nullptr;
        if (!cell || !cell->focusable) return false;
        // Never put an extension index in the game's fixed lists.
        if (at.section >= kRecovered) {
            if (!extension.section) previous = int(word(column()));
            extension = at;
        } else {
            extension = {};
            put(column(), at.column);
            put(column() + 4, at.row);
            if (quick) put(widget + 0x81c, at.section);
        }
        if (quick) put(widget + 0x820, cell->item);
        return true;
    }

    void build() {
        sections.clear();
        const float scale = extra ? .78f : 1.f;
        const float middle = (quick ? -194.f : -200.f) + 1.5f * 53.5f;
        const float top = quick ? -112.f : -130.f;
        const float pitch = quick ? 48.f : 47.f;
        auto list = [&](Section s, U source, U count) {
            for (U i = 0; i < count; ++i) {
                const U item = rd<uint16_t>(source + i * kEntry + 6);
                s.cells.push_back({item, item != 0, item && rd<uint8_t>(kOwned + item) != 0});
            }
            sections.push_back(std::move(s));
        };
        list({kWeapons, {}, 4, middle - 1.5f * 53.5f * scale, top - .5f * pitch * (1 - scale),
              53.5f * scale, pitch * scale, scale, {}}, game.weapons, 24);
        if (quick) list({kGadgets, {}, 3, 34, 78, 54, 46, 1, {}}, game.gadgets, 6);
        if (extra) {
            Section s{kRecovered, "Recovered", 3, middle - 45, quick ? 131.f : 106.f, 45, 37, .78f, {}};
            s.cells.push_back({extra, true, true});
            s.cells.resize(3);
            sections.push_back(std::move(s));
        }
    }

    bool open(WeaponBindings bindings, U at, bool editor) {
        if (!menu_hd() || !bindings.valid()) {
            widget = 0;
            return false;
        }
        if (widget != at || game.page != bindings.page || extra != recovered_item()) {
            if (std::getenv("RAC2_WEAPON_TRACE"))
                std::fprintf(stderr, "[weapon] native %s widget %x, page %x, recovered %u\n",
                             editor ? "quick" : "weapons", at, bindings.page, recovered_item());
            game = bindings;
            widget = at;
            extra = recovered_item();
            extension = {};
            quick = editor;
            build();
        }
        if (!selected()) {
            widget = 0;
            return false;
        }
        return true;
    }

    Cursor move(U keys) const {
        auto at = focus();
        const auto& grid = *section(at.section);
        int dy = keys & kPadUp ? -1 : keys & kPadDown ? 1 : 0;
        int dx = dy ? 0 : keys & kPadLeft ? -1 : keys & kPadRight ? 1 : 0;
        if (dy && at.section != kGadgets && (at.row + dy < 0 || at.row + dy == grid.rows())) {
            // The left column wraps through its visible sections.
            auto i = &grid - sections.data();
            do {
                i = (i + dy + int(sections.size())) % int(sections.size());
            } while (sections[i].id == kGadgets);
            const auto& next = sections[i];
            int col = at.section >= kRecovered ? previous : at.column;
            return next.enter(dy < 0 ? next.rows() - 1 : 0, col, at);
        }
        if (dx && quick && at.section < kRecovered) {
            // The right-hand grid joins the bottom two rows. The first
            // gadget of row two is a structural hole in the original.
            int col = at.column + dx;
            const auto& other = *section(at.section == kWeapons ? kGadgets : kWeapons);
            int r = at.row + (at.section == kWeapons ? -4 : 4);
            auto cell = grid.find({at.section, at.row, col});
            if (!cell || !cell->focusable) return other.enter(r, dx < 0 ? other.columns - 1 : 0, grid.step(at, dx, 0));
        }
        return grid.step(at, dx, dy);
    }
};
Page editor, inventory;

Page* current(U w) {
    if (!w || !menu_hd()) return nullptr;
    for (auto* p : {&editor, &inventory})
        if (p->widget == w && p->extra == recovered_item()) return p;
    return nullptr;
}

void sound(const Ctx& c, const Page& p, int id) {
    Ctx k = c;
    k.set32(4, id);
    k.set32(5, 0);
    k.set32(6, 0);
    call(k, p.game.sound);
}

bool extended() { return current(inventory.widget) && inventory.extension.section; }
}  // namespace

uint32_t weapon_destination(U w, U button) {
    // The animation stores the previous slot. With recovered items enabled
    // the clicked button is the actual destination of the next assignment.
    return current(w) == &editor && editor.extra ? (button + 7) % 8 : button;
}

void weapon_leave() {
    editor.widget = inventory.widget = 0;
}

bool weapon_targets(U widget, U owner, WeaponTarget add) {
    auto* p = current(widget);
    if (!p) return false;
    U pos = p->origin();
    for (const auto& s : p->sections)
        s.each([&](Cursor at, const Cell& cell, Rect box) {
            if (!cell.focusable) return;
            box.x += real(pos);
            box.y += real(pos + 4);
            add(owner, index(at), box);
        });
    return true;
}
int weapon_focus(U widget, int classic) {
    auto* p = current(widget);
    return p ? index(p->focus()) : classic;
}
bool weapon_choose(U widget, int i) {
    auto* p = current(widget);
    return p && p->select({i >> 8, i >> 4 & 15, i & 15});
}

bool quick_input(Ctx& c, WeaponBindings game) {
    const U w = c.r32(4), keys = c.r32(5);
    if (!editor.open(game, w, true)) return false;
    if (keys & 0xf000) {
        editor.select(editor.move(keys));
        sound(c, editor, 3);
    } else if (keys & kPadCross) {
        const U slot = (word(w + 0x7cc) + 1) % 8;
        const bool ok = quick_assign(slot, editor.selected()->item);
        sound(c, editor, ok ? 4 : 5);
        put(w + 0x7cc, slot);
    }
    put(w + 0x820, editor.selected()->item);
    return true;
}

// The original update still owns the pulse, equipped item, streaming and
// formatted text. Its old index is live in v0/v1 for the change animation.
void weapons_input(Ctx& c, WeaponBindings game) {
    if (!inventory.open(game, c.r32(18), false)) return;
    const U keys = c.r32(23);
    if (keys & 0xf000) {
        const bool from = extended();
        inventory.select(inventory.move(keys));
        sound(c, inventory, 3);
        if (from != extended()) c.set32(3, -1);
        c.set32(4, 0);
        c.set32(23, keys & ~0xf000u);
    }
}
void weapons_selected(Ctx& c) {
    if (extended()) c.set32(21, inventory.selected()->item);
}
void weapons_owned(Ctx& c, bool owned) {
    // Suppress auto-grant, then allow inspection without an ownership bit.
    if (extended()) c.set32(3, owned ? 1 : 0);
}
void weapons_ammo(Ctx& c) {
    if (extended()) c.set32(19, recovered_ammo());
}

namespace {
// Private scratch below the game's current frame. The game's widgets
// consume all temporary data synchronously.
struct Painter {
    const Page& p;
    Ctx cpu;
    U scratch;
    float x, y;
    Painter(const Page& page, const Ctx& c)
        : p(page), cpu(c), scratch(c.r32(29) - 0x300), x(real(p.origin())), y(real(p.origin() + 4)) {
        cpu.set32(29, scratch - 0x40);
    }

    U invoke(U fn, U a, U b = 0, U d = 0, U e = 0) {
        cpu.set32(4, a);
        cpu.set32(5, b);
        cpu.set32(6, d);
        cpu.set32(7, e);
        call(cpu, fn);
        return cpu.r32(2);
    }
    void draw(U fn, U offset) { invoke(p.game.fn(fn), p.widget + offset); }
    void title(const Section& s) {
        if (s.title.empty()) return;
        auto name = menu_translate(std::string(s.title));
        if (name.size() >= 64) return;
        for (U i = 0; i <= name.size(); ++i) wr<uint8_t>(scratch + 0x240 + i, static_cast<uint8_t>(name[i]));
        cpu.set32(8, -1);
        invoke(p.game.text, int(x + s.x + (s.columns - 1) * s.dx * .5f), int(y + s.y - (p.quick ? 39 : 35)),
               0x80e0d9c6, scratch + 0x240);
    }
};

// Widget scales are shared with other pages and must be restored exactly.
struct Scale {
    U at = 0;
    float x{}, y{};
    void apply(U widget, float factor) {
        if (factor == 1) return;
        at = word(widget + 4);
        x = real(at);
        y = real(at + 4);
        point(at, x * factor, y * factor);
    }
    void reset() {
        if (at) point(at, x, y);
        at = 0;
    }
    ~Scale() { reset(); }
};
// A bar's full width is an integer of the widget, its scale only the part of it filled.
struct BarWidth {
    U at = 0, was = 0;
    BarWidth(U widget, float factor) {
        if (factor == 1) return;
        at = widget + 0x3c;
        was = word(at);
        put(at, static_cast<U>(std::lround(static_cast<float>(was) * factor)));
    }
    ~BarWidth() {
        if (at) put(at, was);
    }
};
// The bar's place under an icon is a constant of the grid's painter, shared too.
struct BarPlace {
    U at = 0, x = 0, y = 0;
    BarPlace(U place, float factor) {
        if (factor == 1 || place == 0) return;
        const auto scaled = [factor](U v) { return static_cast<U>(static_cast<int32_t>(std::lround(static_cast<int32_t>(v) * factor))); };
        at = place;
        x = word(at);
        y = word(at + 4);
        put(at, scaled(x));
        put(at + 4, scaled(y));
    }
    ~BarPlace() {
        if (at == 0) return;
        put(at, x);
        put(at + 4, y);
    }
};
Scale cursor_scale;
const Section* painting_extension = nullptr;

// The generic game grid widget takes a list, dimensions, positions,
// focus, and the widgets for a cell. It also draws the selected label.
void paint_grid(Painter& paint, const Section& s) {
    const Page& p = paint.p;
    const auto at = p.focus();
    const U w = p.widget, g = paint.scratch;
    const bool gadget = s.id == kGadgets;
    const U list = g + 0x100;
    for (U i = 0; i < s.cells.size(); ++i) {
        const U entry = list + i * kEntry;
        if (s.id == kWeapons || gadget) {
            U src = (gadget ? p.game.gadgets : p.game.weapons) + i * kEntry;
            for (U j = 0; j < kEntry; j += 2) wr<uint16_t>(entry + j, rd<uint16_t>(src + j));
        } else {
            for (U j = 0; j < kEntry; j += 2) wr<uint16_t>(entry + j, 0);
        }
        wr<uint16_t>(entry + 6, static_cast<uint16_t>(s.cells[i].item));
    }
    point(g + 0x60, s.dx, s.dy);
    point(g + 0x70, s.x - 15 * s.scale, s.y - 18 * s.scale);
    point(g + 0x80, s.x, s.y);
    point(g + 0x90, 5, 168);
    U holes = 0;
    if (gadget) {
        for (U i = 0; i < s.cells.size(); ++i)
            if (!s.cells[i].focusable) put(g + 0xa0 + 4 * holes++, i);
        put(g + 0xa0 + 4 * holes, ~0u);
    }
    put(g, list);
    put(g + 4, s.columns);
    put(g + 8, s.rows());
    put(g + 12, at.column);
    put(g + 16, at.row);
    put(g + 0x14, g + 0x60);
    put(g + 0x18, g + 0x70);
    put(g + 0x1c, g + 0x60);
    put(g + 0x20, g + 0x80);
    put(g + 0x24, g + 0x90);
    put(g + 0x28, w + 0x17c);
    put(g + 0x2c, gadget ? 0 : w + 0x98);
    put(g + 0x30, w + 0x214);
    put(g + 0x34, gadget ? 0 : w + 0x260);
    put(g + 0x38, gadget);
    put(g + 0x3c, w + 0x7d0);
    put(g + 0x40, w + 0xa18);
    put(g + 0x44, w + 0x870);
    put(g + 0x48, p.origin());
    put(g + 0x4c, word(w + 0x820));
    put(g + 0x50, holes ? g + 0xa0 : 0);
    put(g + 0x54, at.section == s.id);
    put(g + 0x58, 0);

    paint.invoke(p.game.fn(0x42ecc0), w + 0x17c, word(p.game.objects) + 0x8710, gadget ? 0x5d : 0x23);
    Scale frame, back, icon, bar;
    frame.apply(w + 0x17c, s.scale);
    back.apply(w + 0x98, s.scale);
    icon.apply(w + 0x7d0, s.scale);
    bar.apply(w + 0x260, s.scale);
    const BarWidth full(w + 0x260, s.scale);
    const BarPlace under(p.game.bar, s.scale);
    painting_extension = s.id >= kRecovered ? &s : nullptr;
    paint.invoke(p.game.fn(0x42fb40), g);
    painting_extension = nullptr;
    paint.title(s);
}

void position(U widget, float x, float y) {
    U pos = word(widget);
    point(pos, x, y);
    point(pos + 8, 0, 0);
}
void visible(U widget, bool show) { put(word(widget + 0x10), show ? 0x3f800000 : 0); }
void colour(U widget, U rgba) { put(word(widget + 12), rgba); }

// The Weapons grid uses separate background, frame, progress and icon
// widgets. Keep the original integer pitch of its progress bars.
void weapon_cells(Painter& paint, const Section& s) {
    const Page& p = paint.p;
    const U w = p.widget, frame = w + 0x98, icon = w + 0x378, back = w + 0x3b4, bar = w + 0x1c8;
    const U colours = paint.scratch;
    Scale f, b, i, progress;
    f.apply(frame, s.scale);
    b.apply(back, s.scale);
    i.apply(icon, s.scale);
    progress.apply(bar, s.scale);
    const BarWidth full(bar, s.scale);
    s.each([&](Cursor at, const Cell& cell, Rect box) {
        const float x = box.x + box.w * .5f, y = box.y + box.h * .5f;
        position(back, paint.x + x, paint.y + y);
        colour(back, 0x60241700);
        colour(frame, 0x30f0c070);
        visible(bar, false);
        visible(icon, false);
        const U id = cell.item;
        if (cell.available) {
            const U row = version(id);
            const U texture = rd<uint16_t>(row + 0x3c);
            paint.invoke(p.game.fn(0x42f250), icon, texture);
            position(icon, paint.x + (x - 16 * s.scale), paint.y + (y - 18 * s.scale));
            if (texture == 60030 || s.id >= kRecovered) {
                colour(icon, 0x80808080);
            } else {
                const U goal = word(row + 0x6c);
                paint.invoke(p.game.fn(0x42f4c0), bar, goal ? goal : 100);
                paint.invoke(p.game.fn(0x42f4c8), bar, goal ? word(kExperience + 4 * id) >> 5 : 100);
                position(bar, paint.x + x - (15 + .5f * at.column) * s.scale, paint.y + y + 15 * s.scale);
                visible(bar, true);
                put(colours, 0);
                put(colours + 4, 0);
                put(colours + 8, 0);
                paint.invoke(p.game.fn(0x42f850), id, colours, colours + 4, colours + 8);
                colour(bar, word(colours));
                put(word(bar + 12) + 4, word(colours + 4));
                colour(icon, word(colours + 8));
            }
            const U ammo = s.id >= kRecovered ? recovered_ammo() : word(kAmmo + 4 * id);
            if (!ammo && rd<uint16_t>(row + 0x88)) colour(back, 0x60202080);
            visible(icon, true);
            // The held-item accessor is outside the menu module.
            if (paint.invoke(p.game.base_item, word(p.game.held)) == id) colour(frame, 0x80ffde8d);
        }
        // The frame widget uses the horizontal page origin on both axes.
        position(frame, paint.x + x, paint.x + (y - 43));
        paint.draw(0x42ec50, 0x3b4);
        paint.draw(0x42f158, 0x378);
        paint.draw(0x42ee78, 0x1c8);
        paint.draw(0x42ec50, 0x98);
    });
    paint.title(s);
}
}  // namespace

bool quick_grid(Ctx& c, bool gadget, WeaponBindings game) {
    if (!editor.open(game, c.r32(4), true)) return false;
    Painter paint(editor, c);
    for (const auto& s : editor.sections)
        if ((s.id == kGadgets) == gadget) paint_grid(paint, s);
    return true;
}
void quick_owned(Ctx& c) {
    if (!painting_extension) return;
    for (const Cell& cell : painting_extension->cells)
        if (cell.available && c.r32(4) == cell.item) {
            c.set32(3, 1);
            return;
        }
}
void quick_cursor(Ctx& c, bool before) {
    if (!before) return cursor_scale.reset();
    if (current(c.r32(20)) == &editor) {
        const auto* s = editor.section(editor.focus().section);
        if (s) cursor_scale.apply(editor.widget + 0x214, s->scale);
    }
}

bool weapons_grid(Ctx& c, WeaponBindings game) {
    const U w = c.r32(4);
    if (!inventory.open(game, w, false)) return false;
    if (!word(w + 0x4f8)) return true;
    Painter paint(inventory, c);
    for (U off : {0, 0x4c, 0x130}) paint.draw(0x42ec50, off);
    for (const auto& s : inventory.sections) weapon_cells(paint, s);
    const auto at = inventory.focus();
    const auto& grid = *inventory.section(at.section);
    {
        Scale cursor;
        cursor.apply(w + 0xe4, grid.scale);
        if (inventory.extra) {
            auto box = grid.box(at.row, at.column);
            position(w + 0xe4, paint.x + box.x + box.w * .5f, paint.y + box.y + box.h * .5f);
        }
        paint.draw(0x42ec50, 0xe4);
    }
    paint.draw(0x42ec50, 0x17c);
    for (U off : {0x210, 0x258, 0x2a0}) paint.draw(0x42f3a8, off);
    if (!extended()) {
        paint.draw(0x43fbf0, 0);
        paint.draw(0x43fda0, 0);
    } else {
        const U icon = w + 0x378;
        Scale preview;
        preview.apply(icon, 2.5f);
        paint.invoke(inventory.game.fn(0x42f250), icon, rd<uint16_t>(version(inventory.selected()->item) + 0x3c));
        position(icon, paint.x + 75, paint.y - 128);
        colour(icon, 0x80808080);
        visible(icon, true);
        paint.draw(0x42f158, 0x378);
    }
    return true;
}

}  // namespace rac2::rc
