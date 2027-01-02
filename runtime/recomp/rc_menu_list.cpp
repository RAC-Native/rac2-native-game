#include "rc_menu_list.h"
#include "rc_menu_paint.h"

#include <runtime/gs/gs_emu.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace rac2::rc {

ListLayout::ListLayout(const MenuView& v) : bindings(v.lines.back().action == Action::Reset), tabs(v.tabs) {
    const int count = int(v.lines.size());
    if (tabs && !v.style_names.empty()) tab_width = 420.f / v.style_names.size() - 4;
    auto add = [&](int index, float y, float height) { rows[size++] = {index, y, height}; };
    if (v.main) {
        const float pitch = std::min(52.f, 245.f / count);
        for (int i = 0; i < std::min(limit, count); ++i) add(i, 188 + (i - (count - 1) * .5f) * pitch, 39);
    } else if (bindings && count > 2) {
        // Device and Reset are ordinary selectable rows, anchored outside
        // the moving range. Up/Down still wrap in the game's own order.
        add(0, 76, 25);
        int n = std::min(count - 2, limit - 2);
        int first = std::clamp(v.selected - n / 2, 1, count - 1 - n);
        for (int i = 0; i < n; ++i) add(first + i, 101 + i * 19.5f, 19.5f);
        add(count - 1, 296, 22);
    } else {
        const int start = int(tabs);
        const int visible = std::min(count - start, limit);
        if (!visible) return;
        const int first = std::clamp(v.selected - visible / 2, start, count - visible);
        const float top = tabs ? 96 : 63;
        const float step = std::min(34.f, (307 - top) / visible);
        for (int i = 0; i < visible; ++i) add(first + i, (307 + top) * .5f + (i - (visible - 1) * .5f) * step, step);
    }
}

namespace {
using rac::gs::Primitive;
using rac::gs::Vertex;
// A single immutable page from the game thread. The GS can be one or
// more frames behind. Never follow pointers back to live game memory.
// (a lock, not std::atomic<std::shared_ptr>: libc++, on Windows and macOS, has none)
std::mutex offered_lock;
std::shared_ptr<const MenuView> offered;
std::shared_ptr<const MenuView> offered_page() {
    std::lock_guard lock(offered_lock);
    return offered;
}
struct Frame {
    std::shared_ptr<const MenuView> page;
    Primitive shapes;
    bool drawn = false;
};
Frame pending;

struct Painter final : MenuPainter {
    Painter(const MenuView& view, std::vector<Vertex>& shapes, std::vector<Vertex>& letters)
        : MenuPainter(view), layout(view), panel(shapes), type(letters) {}
    using MenuPainter::header;
    using MenuPainter::prompts;
    const ListLayout layout;
    std::vector<Vertex>& panel;
    std::vector<Vertex>& type;
    const float squeeze = std::max(1.f, gs::hud_squeeze());

    float screen(float x) const { return 256 + (x - 256) / squeeze; }
    Vertex at(Point p, Colour c) const { return {screen(p.x), p.y, 0, uint8_t(c >> 24), uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)}; }
    void tri(Point a, Point b, Point c, Colour colour) override { panel.insert(panel.end(), {at(a, colour), at(b, colour), at(c, colour)}); }
    // The title has three independent pointed bars. Repeat the first mesh
    // for the extra desktop action, extending the straight middle only.
    void main_menu(const std::vector<Vertex>& original) {
        for (int i = 0; i < layout.size; ++i) {
            const auto [index, y, h] = layout.rows[i];
            const auto& row = page.lines[index];
            const bool active = index == page.selected;
            const size_t start = panel.size();
            for (size_t j = 0; j + 2 < original.size(); j += 3) {
                if (original[j].y < 118 || original[j].y > 161) continue;
                for (int k = 0; k < 3; ++k) {
                    const auto& src = original[j + k];
                    const float x = 256 + (src.x - 256) * squeeze - 250;
                    const bool inside = !src.r && src.g == 0x2d;
                    const Colour c = inside ? (active ? 0x0e608477 : fill) : (active ? 0xb4eaff80 : rim);
                    panel.push_back(at({256 + x + (x < 0 ? -31 : 31), src.y - 139 + y}, c));
                }
            }
            if (start == panel.size()) bar(124, 388, y, h, 17, fill, active ? white : rim);
            if (active) arrow(148, y, 5, 0, white);
            if (row.action == Action::Confirm) {
                label(167, y, row.name, 111, 1.14f, white);
                arrow(287, y, -4, 0, white);
                label(321, y, row.value, 52, 1.14f, white, .5f);
                arrow(355, y, 4, 0, white);
            } else {
                label(256, y, row.name, 192, 1.23f, active ? white : text, .5f);
            }
        }
        bar(38, 474, 327, 40, 8, fill, rim, 2);
        bar(38, 474, 379, 40, 7, fill, rim, 3);
        bar(43, 469, 379, 30, 4, 0, rim, 1.25f);
    }

    // Work on the actual triangles after the HUD transform. Move the
    // title up without deforming its mesh. This keeps
    // the cut corners, double outline and the central dovetail.
    void frame(const std::vector<Vertex>& original) {
        const bool options = page.option_window >= 0;
        const float titleTop = options ? 17.f : 42.f;
        // Title and index widgets have different title meshes. Build their
        // plate from the same bevels as the list, without copying any logo.
        const bool plate = !page.front && !page.reference && (options || page.lines.front().action != Action::Open || !page.path.empty());
        for (size_t i = 0; plate && i + 2 < original.size(); i += 3) {
            auto a = original[i], b = original[i + 1], c = original[i + 2];
            if (std::min({a.y, b.y, c.y}) < titleTop - 2 || std::max({a.y, b.y, c.y}) > titleTop + 43) continue;
            for (Vertex v : {a, b, c}) {
                v.y += 8 - titleTop;
                panel.push_back(v);
            }
        }
        panel_frame(panel.empty());
    }

    void glyph(unsigned char ch, float x, float y, float kx, float ky, Colour colour) override {
        const auto m = page.font->metrics[ch];
        const auto* art = icon(ch);
        const float width = art ? art->width : ch < 32 ? 24 : 16;
        auto get = [&](float dx, float dy) {
            // Sample only this cell under linear filtering, including on ultrawide.
            dx = std::clamp(dx, .5f, width - .5f);
            dy = std::clamp(dy, .5f, 15.5f);
            auto v = at({x + dx * kx, y + dy * ky}, colour);
            v.u = (art ? art->u : m.x) + dx;
            v.v = (art ? art->v : m.y) + dy;
            v.z = 0xfffff0;
            return v;
        };
        auto a = get(0, 0), b = get(width, 0), c = get(0, 16), d = get(width, 16);
        type.insert(type.end(), {a, b, c, b, c, d});
    }
    // The left column names the PS2 control. The right column remains
    // the actual user binding, including keyboard, mouse and other pads.
    void binding(float x, float y, const MenuLine& row, float width, float scale, Colour colour) {
        if (remastered && row.button) {
            const bool wide = row.button == Start || row.button == Select;
            key(x + (wide ? 19 : 11), y, row.button, .94f);
            if (wide || (row.button >= L1 && row.button <= R2) || row.button == L3 || row.button == R3) return;
            x += 28;
            width -= 28;
        }
        label(x, y, row.name, width, scale, colour);
    }
    void tabs() {
        if (!page.tabs) return;
        const int n = int(page.style_names.size());
        for (int i = 0; i < n; ++i) {
            const bool active = page.style == i;
            float l = layout.tab_left + i * (layout.tab_width + 4);
            float r = l + layout.tab_width;
            const float y = layout.tab_y + layout.tab_height * .5f;
            bar(l, r, y, 27, 7, active ? 0x13648975 : fill, active ? ice : rim, active ? 2.3f : 1.6f);
            if (active) rect(l + 9, y + 10, r - 9, y + 11, ice);
            const float a = l + (i == 0 ? 31 : 7), b = r - (i == n - 1 ? 31 : 7);
            if (!i) key(l + 17, y, 20, 1.07f);
            if (i == n - 1) key(r - 17, y, 21, 1.07f);
            label((a + b) * .5f, y, page.style_names[i], b - a, 1.12f, active ? white : accent, .5f);
        }
    }
    void rows();
    using MenuPainter::help;
};

void Painter::rows() {
    if (page.reference && page.count == 1 && page.help.empty() && page.lines.front().value.empty()) {
        label(256, 186, page.lines.front().name, 390, 1.17f, white, .5f);
        return;
    }
    const bool scroll = layout.size < int(page.lines.size()) - int(page.tabs);
    const float right = scroll ? 452 : 469;
    if (layout.tabs && !layout.size) {
        for (int i = 0; i < int(page.guide.size()); ++i) {
            float y = 119 + 25 * i;
            binding(65, y, page.guide[i], 208, 1.08f, text);
            label(448, y, page.guide[i].value, 157, 1.08f, ice, 1);
        }
    }
    for (int i = 0; i < layout.size; ++i) {
        const auto [index, y, pitch] = layout.rows[i];
        const auto& row = page.lines[index];
        const bool active = page.selected == index;
        const bool pin = layout.bindings && (i == 0 || i == layout.size - 1);
        const bool link = row.action == Action::Open;
        const bool change = row.action == Action::Change || row.action == Action::Detect || row.action == Action::Confirm;
        const float end = pin ? 469 : right;
        const float scale = link ? 1.17f : pin ? 1.08f : 1.04f;
        const float h = std::min(pitch - (link ? 3.f : .8f), 28.f);
        if (link || pin || active) {
            bar(43, end, y, h, h * .45f, active ? 0x0e608477 : 0x00233845, active ? 0xabeaff80 : rim, active ? 2 : 1.5f);
        }
        if (active) arrow(58, y, 5, 0, white);
        if (active && page.listening) {
            label(256, y, row.name, 350, scale, white, .5f);
            continue;
        }
        if (row.action == Action::Reset) {
            label(256, y, page.confirm ? row.value : row.name, 362, 1.06f, active ? white : ice, .5f);
            continue;
        }
        if (!row.enabled) {
            label(68, y, row.name, row.value.empty() ? end - 102 : 222, scale, 0x6593a880);
            if (!row.value.empty()) label(310, y, row.value, end - 325, scale, 0x6593a880);
            continue;
        }
        if (link && row.value.empty()) {
            label(256, y, row.name, end - 122, 1.23f, active ? white : text, .5f);
            arrow(end - 21, y, 5, 0, active ? white : ice);
            continue;
        }
        if (row.action == Action::Volume) {
            label(68, y, row.name, 208, scale, active ? white : text);
            const float a = layout.volume_x, b = a + layout.volume_width;
            const float x = a + (b - a) * std::clamp(std::atoi(row.value.c_str()), 0, 100) / 100.f;
            arrow(a - 10, y, -4, 0, ice);
            arrow(end - 16, y, 4, 0, ice);
            bar(a - 2, b + 2, y, 10, 4, fill, rim, 1);
            rect(a, y - 2, x, y + 2, ice);
            rect(x - 1.5f, y - 6, x + 1.5f, y + 6, white);
            label(b + 6, y, row.value, end - b - 31, scale, white);
            continue;
        }
        const float mid = link ? 253.f : 301.f;
        binding(68, y, row, mid - 78, scale, active ? white : text);
        if (link) {
            // The original Options list ends each bar in a small socket.
            // One direction arrow replaces repeated Camera thumbnails.
            const float m = end - 24;
            bar(m - 14, m + 14, y, h, 5, 0, active ? white : rim);
            arrow(m + 1, y, 5, 0, active ? white : ice);
            label(mid, y, row.value, m - mid - 20, .96f, active ? white : accent);
        } else {
            if (change) {
                arrow(mid + 3, y, -4.75f, 0, active ? white : accent);
                arrow(end - 18, y, 4.75f, 0, active ? white : accent);
            }
            const float a = mid + 14, b = end - 29;
            label((a + b) * .5f, y, row.value, b - a, scale, active ? white : ice, .5f);
        }
    }
    if (scroll) {
        const float t = layout.bindings ? 94 : 67, b = layout.bindings ? 281 : 302;
        const int pinned = layout.bindings ? 2 : 0;
        const int first = layout.bindings ? layout.rows[1].index - 1 : layout.rows[0].index - int(page.tabs);
        const int count = int(page.lines.size()) - pinned - int(page.tabs);
        const float step = (b - t - 18) / count;
        arrow(462, t + 3, 0, -5, ice);
        arrow(462, b - 3, 0, 5, ice);
        rect(461, t + 9, 463, b - 9, rim);
        const float at = t + 9 + first * step;
        bar(459, 465, at + step * (layout.size - pinned) * .5f, step * (layout.size - pinned), 2, ice, 0, 0);
    }
}

} // namespace

void MenuPainter::help() {
    const auto& s = page.help;
    float longest = units(s);
    size_t split = std::string::npos;
    if (longest > 411) {
        for (size_t i = 1; i < s.size(); ++i)
            if (s[i] == ' ') {
                const float span = std::max(units(s.substr(0, i)), units(s.substr(i + 1)));
                if (span < longest) longest = span, split = i;
            }
    }
    const bool two = split != std::string::npos;
    label(256, two ? 320 : 327, s.substr(0, split), 418, two ? .97f : 1.05f, white, .5f);
    if (two) label(256, 335, s.substr(split + 1), 418, .97f, white, .5f);
}

void MenuPainter::prompts() {
    const auto& row = page.lines[page.selected];
    if (page.listening) {
        label(256, 379, row.value, 397, 1.24f, white, .5f);
        return;
    }
    const auto action = row.action;
    enum Key { Move, Change, Cross, Style, Back, Resume };
    struct Prompt {
        Key key;
        std::string name;
        float cap;
    };
    std::vector<Prompt> prompts;
    float used = 0, letters = 0;
    auto add = [&](Key key, const char* en, const char* fr, const char* de, const char* es, const char* it) {
        const char* labels[] = {en, fr, de, es, it};
        auto word = menu_encode(labels[page.language]);
        float cap = key == Style ? 42 : key == Resume ? 41 : key == Move || key == Change ? 17 : 21;
        used += cap + 4;
        letters += units(word);
        prompts.push_back({key, std::move(word), cap});
    };
    if (page.count > 1 + int(page.tabs)) add(Move, "Choose", "Choisir", "Wählen", "Elegir", "Scegli");
    if (action == Action::Change || action == Action::Volume || action == Action::Confirm || action == Action::Detect)
        add(Change, "Change", "Modifier", "Ändern", "Cambiar", "Cambia");
    if (action == Action::Select) add(Cross, "Select", "Valider", "Auswählen", "Seleccionar", "Seleziona");
    if (action == Action::Open) add(Cross, "Open", "Ouvrir", "Öffnen", "Abrir", "Apri");
    if (action == Action::Detect) add(Cross, "Detect", "Détecter", "Erkennen", "Detectar", "Rileva");
    if (action == Action::Bind) add(Cross, "Assign", "Affecter", "Belegen", "Asignar", "Assegna");
    if (action == Action::Reset && !page.confirm) add(Cross, "Reset", "Rétablir", "Zurücksetzen", "Restablecer", "Ripristina");
    if (page.confirm || action == Action::Confirm) add(Cross, "Confirm", "Confirmer", "Bestätigen", "Confirmar", "Conferma");
    if (page.tabs) add(Style, "Style", "Style", "Stil", "Estilo", "Stile");
    if (page.confirm || action == Action::Confirm) add(Back, "Cancel", "Annuler", "Abbrechen", "Cancelar", "Annulla");
    else if (!page.main) add(Back, "Back", "Retour", "Zurück", "Volver", "Indietro");
    if (!page.front) add(Resume, "Resume", "Reprendre", "Weiter", "Reanudar", "Riprendi");
    if (prompts.empty()) return;
    float factor = std::min(.89f, (405 - used - 6 * prompts.size()) / letters);
    float gap = (410 - used - factor * letters) / prompts.size();
    float x = 51 + gap * .5f;
    const float y = 379;
    for (const auto& k : prompts) {
        const float u = x + k.cap * .5f;
        switch (k.key) {
        case Move:
            if (remastered) { key(u, y, Vertical, 1.13f); break; }
            arrow(u, y - 2, 0, -4, ice);
            arrow(u, y + 2, 0, 4, ice);
            break;
        case Change:
            if (remastered) { key(u, y, Horizontal, 1.13f); break; }
            arrow(u - 3, y, -4, 0, ice);
            arrow(u + 3, y, 4, 0, ice);
            break;
        case Style:
            key(u - 10.5f, y, 20, remastered ? .93f : 1.f);
            key(u + 10.5f, y, 21, remastered ? .93f : 1.f);
            break;
        case Cross:
            key(u, y, 16, 1.1f);
            break;
        case Back:
            key(u, y, 18, 1.1f);
            break;
        case Resume:
            if (remastered) { key(u, y, Start); break; }
            bar(x, x + k.cap, y, 15, 4, fill, rim, 1);
            label(u, y, "START", 35, .81f, ice, .5f);
            break;
        }
        const float width = units(k.name) * factor;
        label(x + k.cap + 4, y, k.name, width, 1, white);
        x += k.cap + 4 + width + gap;
    }
}
std::atomic<bool> list_active{false};

void list_publish(const MenuView* page) {
    // The game publishes only when the contents or selection change.
    static std::shared_ptr<const MenuView> last;
    if (!page && !last) return;
    if (page && last && *last == *page) return;
    if (page && std::getenv("RAC2_POINTER_LOG")) {
        const auto& row = page->lines[page->selected];
        std::fprintf(stderr, "[menu] %s / %s #%d %s %s\n", page->path.c_str(), page->title.c_str(), page->selected, row.name.c_str(),
                     row.value.c_str());
        std::fprintf(stderr, "[list] %zu entries, %d visible, tab %d, help %s\n", page->lines.size(), ListLayout(*page).size, page->style,
                     page->help.c_str());
    }
    last = page ? std::make_shared<const MenuView>(*page) : nullptr;
    {
        std::lock_guard lock(offered_lock);
        offered = last;
    }
    list_active.store(page != nullptr, std::memory_order_relaxed);
}

void list_end_frame() {
    if (!pending.page) return;
    pending.page.reset();
    pending.shapes.v.clear();
    pending.shapes.tex.reset();
    pending.drawn = false;
}

ListPacket list_packet(Primitive& p, Primitive& frame) {
    // Match only the 2D plate, its labels and the Options pictograms.
    // The full-size copy, dimming pass and all VU geometry pass through.
    if (p.st.prim != 0x5c && p.st.prim != 0x15c && p.st.prim != 0x154) return ListPacket::Pass;
    const bool plate = p.st.prim == 0x5c;
    const bool font = p.tex && p.tex->w == 256 && p.tex->h == 128;
    const bool icon = p.tex && p.tex->w == 32 && p.tex->h == 32;
    if (plate ? (p.st.tex0 & 0x3fff) != 0x3ffb : !font && !icon) return ListPacket::Pass;
    auto& run = pending;
    if (!run.page) {
        if (!plate || !(run.page = offered_page())) return ListPacket::Pass;
    }
    if (run.drawn) return ListPacket::Consume;
    if (plate) {
        auto& dst = run.shapes;
        if (dst.v.empty())
            dst = p;
        else
            dst.v.insert(dst.v.end(), p.v.begin(), p.v.end());
        return ListPacket::Consume;
    }
    if (!font) return ListPacket::Consume;
    run.drawn = true;
    frame = std::move(run.shapes);
    auto source = std::move(frame.v);
    frame.v.clear();
    // RAC2 sets REGION_CLAMP to each successive character. The replacement
    // run uses the whole live sheet, so clamp to its edges on both axes.
    p.st.clamp = 0x5;
    p.v.clear();
    const auto& page = *run.page;
    // The first 256x128 packet can be the shaded title face. Its lowercase
    // letters sit at different heights. Always pair the label metrics with
    // their own sheet, including after a change of level.
    static std::shared_ptr<const MenuFont> last_font;
    static std::shared_ptr<const rac::gs::TexImage> sheet;
    if (last_font != page.font) {
        auto image = std::make_shared<rac::gs::TexImage>();
        image->id = gs::gs_global().new_tex_id();
        image->w = 256;
        image->h = 128;
        image->px.assign(page.font->pixels.begin(), page.font->pixels.end());
        sheet = std::move(image);
        last_font = page.font;
    }
    p.tex = sheet;
    Painter painter{page, frame.v, p.v};
    if (page.main) painter.main_menu(source);
    else {
        painter.frame(source);
        painter.header();
        painter.tabs();
        painter.rows();
    }
    painter.help();
    painter.prompts();
    return ListPacket::Draw;
}
} // namespace rac2::rc
