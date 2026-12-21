#include "rc_menu_screen.h"
#include "rc_menu_content.h"
#include "rc_gpu.h"
#include "rc_menu_list.h"
#include <runtime/recomp/rc_runtime.h>
#include <runtime/kernel/languages.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace rac2::rc {
MenuTables menu_tables{};
namespace {
std::atomic<bool> enabled{false};
std::atomic<int> hud{0};
std::atomic<float> output_aspect{16.f / 9};
std::shared_ptr<const MenuView> published;
std::mutex view_mutex;
int lifetime = 0;
uint32_t generation = 0;
// The page is the game's own, or a list in its panel (game thread only).
bool native = false;
int linger = 0, capture = 0; // ticks
std::shared_ptr<const MenuView> list_view;
std::string traced;

// The centred label uses slot 2, the 256x128 indexed font and pad sheet.
std::shared_ptr<const MenuFont> font() {
    static std::shared_ptr<const MenuFont> result;
    static uint32_t cached = 0;
    const uint32_t table = menu_tables.metrics;
    if (!table) return {};
    if (result && cached == table) return result;
    const uint32_t base = rd<uint32_t>(menu_tables.bank), slot = menu_tables.textures + 2 * 16;
    const uint32_t image = base + 16 * rd<uint16_t>(slot + 8), palette = base + 16 * rd<uint16_t>(slot + 10);
    if (image < 0x100000 || image > 0x2000000 - 32768 || palette < 0x100000 || palette > 0x2000000 - 1024 || rd<uint16_t>(slot + 12) != 8 ||
        rd<uint16_t>(slot + 14) != 7)
        return {};
    if (table < 0x100000 || table > 0x1fffc00 || rd<uint32_t>(table + 4 * 'A') != 0xc000000) return {};
    auto f = std::make_shared<MenuFont>();
    for (unsigned i = 0; i < 0xe8; ++i) {
        const auto m = table + 4 * i;
        f->metrics[i] = {rd<uint8_t>(m), rd<uint8_t>(m + 1), rd<int8_t>(m + 2), rd<int8_t>(m + 3)};
    }
    for (unsigned i = 0; i < f->pixels.size(); ++i) {
        const auto n = rd<uint8_t>(image + i);
        const auto index = (n & 0xe7) | ((n & 8) << 1) | ((n & 16) >> 1);
        f->pixels[i] = rd<uint32_t>(palette + 4 * index);
    }
    cached = table;
    result = f;
    return result;
}
} // namespace

void menu_presentation(bool on, int span) {
    static const char* sections = std::getenv("RAC2_PAUSE_SECTIONS");
    hud.store(span, std::memory_order_relaxed);
    enabled.store(on && (!sections || std::strcmp(sections, "0")), std::memory_order_relaxed);
}
bool menu_hd() {
    return enabled.load(std::memory_order_relaxed);
}
float menu_aspect() {
    return output_aspect.load(std::memory_order_relaxed);
}

bool menu_prepare(MenuView& v) {
    v.font = font();
    if (!v.font || v.lines.empty()) return false;
    v.hud = hud.load();
    v.language = std::clamp(text_language_loaded() - 1, 0, 4);
    return true;
}

// Own the menu from the first transition tick, before any widget has
// focus. The replica can still display the previous HUD during entry.
void menu_begin() {
    if (!lifetime || native) {
        // Gameplay uses the same GS targets. Finish parsing its queued
        // packets before the menu observer can consume them.
        gpu_drain();
        if (!lifetime) ++generation, capture = 0;
        menu_active.store(true);
        native = false;
        linger = 0;
        list_view.reset();
        list_publish(nullptr);
    }
    lifetime = 4;
}

void menu_native(const MenuView* list, const std::string& trace) {
    if (!lifetime || !native) {
        // The full picture stays up while its last frames leave the queue.
        if (lifetime) gpu_drain();
        else ++generation;
        menu_content_page.store(0, std::memory_order_relaxed);
        menu_active.store(false);
        native = true;
        linger = 4;
    } else if (linger && !--linger) {
        std::lock_guard lock(view_mutex);
        published.reset();
    }
    lifetime = 4;
    if (!list) list_view.reset();
    else if (!list_view || !(*list_view == *list)) list_view = std::make_shared<const MenuView>(*list);
    list_publish(list);
    if (list) traced.clear();
    else if (!trace.empty() && trace != traced) std::fprintf(stderr, "[menu] %s\n", (traced = trace).c_str());
}
bool menu_is_native() { return lifetime && native; }
bool menu_capture() {
    if (native || menu_scene_get(generation)) return true;
    menu_begin();
    if (!capture) menu_scene_request.store(generation);
    return ++capture > 12; // (no upload of the background: go on without it)
}
void menu_keep() {
    if (lifetime) lifetime = 4;
}

void menu_publish(MenuView v) {
    menu_begin();
    menu_map_page.store(v.body == MenuBody::Map ? v.content : 0, std::memory_order_relaxed);
    menu_content_page.store(v.content, std::memory_order_relaxed);
    v.scene = generation;
    lifetime = 4;
    std::lock_guard lock(view_mutex);
    // Arm capture once the first page is ready. Transition ticks can
    // upload the back buffer while the display still shows gameplay.
    // The scene is frozen: one capture serves every page of this pause.
    if (!published && !menu_scene_get(generation)) menu_scene_request.store(generation);
    traced.clear();
    if (published && *published == v) return;
    if (std::getenv("RAC2_POINTER_LOG"))
        std::fprintf(stderr, "[menu] %s / %s #%d %s %s\n", v.path.c_str(), v.title.c_str(), v.selected, v.lines[v.selected].name.c_str(),
                     v.lines[v.selected].value.c_str());
    published = std::make_shared<const MenuView>(std::move(v));
}

void menu_hide() {
    if (!lifetime) return;
    // Let the GS consume the last menu packets before resuming the game.
    gpu_drain();
    menu_content_page.store(0, std::memory_order_relaxed);
    menu_scene_clear();
    menu_active.store(false);
    lifetime = 0;
    native = false;
    linger = 0;
    list_view.reset();
    traced.clear();
    list_publish(nullptr);
    std::lock_guard lock(view_mutex);
    published.reset();
}

// The card and quit prompts run outside the ordinary widget dispatcher.
// Identify only a binary pair on one line. The disc chooses the positive
// button, and a single acknowledgement or a busy message has no pair.
static uint16_t question_action(const MenuFont& font, const MenuContent& content) {
    int count = 0, first = 0, last = 0;
    float y = 0;
    for (const auto& g : content.glyphs) {
        if (g.width != 24) continue;
        for (int c = 16; c <= 19; ++c) {
            const auto& m = font.metrics[c];
            if (!m.advance || m.x != g.u || m.y != g.v) continue;
            if (std::abs(g.y - y) > 6) count = 0;
            if (!count) first = c;
            y = g.y;
            last = c;
            ++count;
            break;
        }
    }
    if (count != 2 || last != 18) return 0;
    return first == 17 ? 0x20 : first == 19 ? 0x80 : first == 16 ? 0x40 : 0;
}

std::shared_ptr<const MenuView> menu_question() {
    std::lock_guard lock(view_mutex);
    return published && published->affirmative ? published : nullptr;
}

bool menu_asking() {
    std::lock_guard lock(view_mutex);
    if (!published) return false;
    const auto& row = published->lines[published->selected];
    return published->affirmative || (row.icon == Icon::Exit && !row.value.empty() &&
           (row.action == Action::Confirm || row.action == Action::Change));
}

void menu_tick() {
    if (!lifetime || --lifetime) return;
    // Blocking questions (memory card, quit) run their own drawing loop.
    // The parent page stops updating until the question returns.
    std::shared_ptr<const MenuView> parent;
    {
        std::lock_guard lock(view_mutex);
        parent = native ? list_view : published;
    }
    lifetime = 1;
    if (parent && parent->owner && rd<uint32_t>(parent->owner) == 4 && menu_hd()) {
        if (!parent->content && !parent->lines.empty()) {
            MenuView dialog = *parent;
            dialog.title = parent->lines[parent->selected].name;
            dialog.path = parent->title + " >";
            dialog.content = parent->owner;
            dialog.body = MenuBody::Dialog;
            menu_publish(std::move(dialog));
            return;
        }
        if (parent->content == parent->owner) {
            if (auto content = menu_content_get(parent->owner)) {
                const auto button = question_action(*parent->font, *content);
                if (button != parent->affirmative) {
                    MenuView dialog = *parent;
                    dialog.affirmative = button;
                    dialog.yes = false;
                    menu_publish(std::move(dialog));
                }
                return;
            }
        }
    }
    menu_hide();
}

MenuLayout::MenuLayout(const MenuView& v, float aspect) {
    // 1280 x 720 logical pixels at 16:9. Three points per four pixels.
    width = std::max(640.f, 540 * aspect);
    constexpr float spans[] = {720, 960, 1280, 100000};
    left = std::max(42.f, (width - .892f * std::min(width, spans[std::clamp(v.hud, 0, 3)])) / 2);
    right = width - left;
    y = v.tabs ? 163 : 102;
    const int count = std::min(v.capacity(), int(v.lines.size()) - int(v.tabs));
    pitch = (382 - y) / (v.slots.empty() ? std::max(v.tabs ? 4 : 5, count) : count);
    y += (382 - y - count * pitch) * .5f;
}

// The pointer and the renderer share the same logical cells. Leave
// room on the right for the selected item or the quick-select wheel.
MenuLayout::Bounds MenuLayout::tile(MenuBody body, int cell) const {
    const int z = cell >> 8, row = (cell >> 4) & 15, col = cell & 15;
    float x = left + 17, top = 102, span = split() - x - 8, step = 47;
    int columns = 4;
    if (body == MenuBody::Gadgets) {
        columns = z == 3 ? 2 : 3;
        top = z == 0 ? 126 : z == 3 ? 246 : 332;
        step = 50;
    } else if (body == MenuBody::Items) {
        if (z == 1) x += span * .75f;
        if (z == 2) top = 157;
        if (z == 3) {
            top = 268;
            columns = 2;
            span *= .55f;
            step = 56;
        }
    } else if (body == MenuBody::Quick && z == 1) {
        columns = 3;
        x = split() + 9;
        step = 38;
        top = 308;
    }
    return {x + col * span / columns, top + row * step, span / columns, step};
}
MenuLayout::Bounds MenuLayout::socket(int i) const {
    const float a = i * .7853981634f;
    return {(split() + right) * .5f - 25 + std::sin(a) * std::min(124.f, (right - split()) * .33f), 183 - std::cos(a) * 76, 44, 41};
}

float MenuLayout::row_end(const MenuView& view) const {
    const auto limit = view.body == MenuBody::Reference && !view.detail.empty() ? split() : right;
    return limit - (view.count > std::min(int(view.lines.size()), view.capacity() + int(view.tabs)) ? 27 : 13);
}

float MenuLayout::field(const MenuView& view, const MenuLine& row) const {
    if (row.value.empty()) return 0;
    float length = -1;
    for (unsigned char ch : row.value)
        length += view.font->metrics[ch].advance + 1;
    const float available = row_end(view) - left - 31 - std::min(57.f, pitch + 10);
    return std::clamp(length * std::min(18.f, (pitch - 2) * .5f) * .084f + 50, available * .32f, available * .52f);
}

namespace {
using Colour = uint32_t;
constexpr Colour ice = 0xaaf4ff, white = 0xecfdff, cyan = 0x62d9f4, steel = 0x398aaa;
constexpr Colour dim = 0x19526d, ink = 0x03121f, dark = 0x08283e;
struct Point {
    float x, y;
};

class Screen : public MenuLayout {
    const MenuView& menu;
    uint32_t* pixels;
    int w, h;
    float sx, sy;
    static uint32_t rgba(Colour c) { return 0xff000000 | ((c & 255) << 16) | (c & 0xff00) | ((c >> 16) & 255); }
    static Colour mix(Colour a, Colour b, float t) {
        const unsigned k = unsigned(std::clamp(t, 0.f, 1.f) * 256);
        auto channel = [&](unsigned mask) { return (((a & mask) * (256 - k) + (b & mask) * k) >> 8) & mask; };
        return channel(0xff00ff) | channel(0xff00);
    }
    int X(float x) const { return std::clamp(int(x * sx + .5f), 0, w); }
    int Y(float y) const { return std::clamp(int(y * sy + .5f), 0, h); }
    void quad(Point a, Point b, Point c, Point d, Colour top, Colour bottom) {
        int start = Y(a.y), end = Y(c.y);
        if (start > end) {
            std::swap(start, end);
            std::swap(a, c);
            std::swap(b, d);
            std::swap(top, bottom);
        }
        for (int j = start; j < end; ++j) {
            const float k = (j - start + .5f) / (end - start);
            const int l = X(a.x + (c.x - a.x) * k), r = X(b.x + (d.x - b.x) * k);
            auto* p = pixels + j * w;
            std::fill(p + std::min(l, r), p + std::max(l, r), rgba(mix(top, bottom, k)));
        }
    }
    void rect(float x, float y, float dx, float dy, Colour c) { quad({x, y}, {x + dx, y}, {x, y + dy}, {x + dx, y + dy}, c, c); }
    void line(Point a, Point b, float weight, Colour c) {
        a.x *= sx;
        a.y *= sy;
        b.x *= sx;
        b.y *= sy;
        float dx = b.x - a.x, dy = b.y - a.y;
        const float k = 1.f / std::max(.01f, dx * dx + dy * dy), radius = .5f * weight * sy + .5f;
        const int x0 = std::max(0, int(std::min(a.x, b.x) - radius)), x1 = std::min(w, int(std::max(a.x, b.x) + radius + 1));
        const int y0 = std::max(0, int(std::min(a.y, b.y) - radius)), y1 = std::min(h, int(std::max(a.y, b.y) + radius + 1));
        for (int j = y0; j < y1; ++j)
            for (int i = x0; i < x1; ++i) {
                float x = i + .5f - a.x, y = j + .5f - a.y;
                const float f = std::clamp((x * dx + y * dy) * k, 0.f, 1.f);
                x -= dx * f;
                y -= dy * f;
                if (x * x + y * y >= radius * radius) continue;
                auto& p = pixels[j * w + i];
                p = 0xff000000 | mix(p, rgba(c), radius - std::sqrt(x * x + y * y));
            }
    }
    void path(std::initializer_list<Point> points, float weight, Colour c) {
        for (auto i = points.begin() + 1; i != points.end(); ++i)
            line(i[-1], *i, weight, c);
    }

    void ring(float x, float y, float radius, float weight, Colour c, int steps = 24) {
        Point last{x + radius, y};
        for (int i = 1; i <= steps; ++i) {
            const float a = i * (6.2831853f / steps);
            Point next{x + std::cos(a) * radius, y + std::sin(a) * radius};
            line(last, next, weight, c);
            last = next;
        }
    }

    void box(float x, float y, float w, float h, float cut, Colour a, Colour b, Colour c) {
        cut = std::min({cut, w * .5f, h * .5f});
        const float r = x + w, end = y + h;
        quad({x + cut, y}, {r - cut, y}, {x, y + cut}, {r, y + cut}, a, b);
        quad({x, y + cut}, {r, y + cut}, {x, end - cut}, {r, end - cut}, b, c);
        quad({x, end - cut}, {r, end - cut}, {x + cut, end}, {r - cut, end}, c, c);
    }

    void frame(float y, float h, Colour top, Colour bottom) {
        const float l = left, w = right - left;
        box(l - 4, y - 4, w + 8, h + 9, 14, ink, ink, ink);
        box(l, y, w, h, 11, white, steel, dim);
        box(l + 2, y + 2, w - 4, h - 4, 10, dark, ink, ink);
        box(l + 4, y + 4, w - 8, h - 8, 9, ice, dim, steel);
        box(l + 5, y + 5, w - 10, h - 10, 8, top, top, bottom);
    }

    void slats(float x, float y, int n, float h, Colour c, float gap = 6) {
        for (int i = 0; i < n; ++i, x += gap)
            line({x, y}, {x + h * .48f, y - h}, gap * .55f, c);
    }

    void sprite(unsigned ch, float x, float y, float kx, float ky, Colour c) {
        const auto& g = menu.font->metrics[ch];
        stamp(g.x, g.y, ch < 32 ? 24 : 16, x, y, kx, ky, c);
    }
    void stamp(int u0, int v0, int dx, float x, float y, float kx, float ky, Colour c) {
        if (u0 + dx > 256 || v0 > 112) return;
        // The text sheet aliases '&' to the first 16 texels of Cross.
        // Button prompts use all 24. Give the narrow glyph its own strokes.
        if (dx == 16 && u0 == 0 && v0 == 96) {
            auto at = [&](float i, float j) { return Point{x + i * kx, y + j * ky}; };
            path({at(13, 13), at(4, 6), at(4, 4), at(6, 3), at(8, 3), at(9, 4), at(9, 5), at(3, 9), at(3, 11), at(5, 13), at(8, 13), at(13, 7)},
                 1.55f * ky, c);
            return;
        }
        const auto* src = menu.font->pixels.data() + v0 * 256 + u0;
        const int x1 = X(x + dx * kx), y1 = Y(y + 16 * ky);
        for (int j = Y(y); j < y1; ++j) {
            float v = std::clamp(((j + .5f) / sy - y) / ky - .5f, 0.f, 14.999f);
            const int row = int(v) * 256;
            v -= int(v);
            for (int i = X(x); i < x1; ++i) {
                float u = std::clamp(((i + .5f) / sx - x) / kx - .5f, 0.f, dx - 1.001f);
                const auto* p = src + row + int(u);
                u -= int(u);
                const float a = ((p[0] >> 24) * (1 - u) + (p[1] >> 24) * u) * (1 - v) + ((p[256] >> 24) * (1 - u) + (p[257] >> 24) * u) * v;
                if (a < .5f) continue;
                auto& dest = pixels[j * w + i];
                const Colour colour = dx == 24 ? mix(mix(p[0], p[1], u), mix(p[256], p[257], u), v) : rgba(c);
                const float opacity = dx == 24 ? a / 128.f : (a - 18.f) / 88.f;
                dest = 0xff000000 | mix(dest, colour, opacity);
            }
        }
    }
    float measure(const std::string& s) const {
        float total = 0;
        for (unsigned char ch : s)
            total += menu.font->metrics[ch].advance + 1;
        return std::max(1.f, total - 1);
    }
    void text(float x, float y, const std::string& s, float height, Colour c, float available, float align = 0) {
        if (s.empty() || available < 1) return;
        const float span = measure(s), ky = height / 10, kx = std::min(.89f * ky, available / span);
        x -= span * kx * align;
        for (unsigned char ch : s) {
            const auto& m = menu.font->metrics[ch];
            if (ch >= 128 && ch < 172) sprite(ch + 64, x, y + (menu.font->metrics[ch + 64].offset - 8) * ky, kx, ky, c);
            if (ch != ' ') sprite(ch, x, y + (m.offset - 8) * ky, kx, ky, c);
            x += (m.advance + 1) * kx;
        }
    }
    void button(float x, float y, unsigned ch, float height) {
        sprite(ch, x - height * .64f, y - height * .5f, height * .058f, height / 16, white);
    }

    void icon(Icon kind, float x, float y, float r, Colour c);
    void rails();
    // Blend only the inside of the panel. Keep type, glyphs and the
    // selected row opaque, even over a bright part of a level.
    void glass(const MenuContent& scene) {
        const int first = X(left + 6), end = X(right - 6);
        const int row = menu.selected - std::max(int(menu.tabs), menu.top);
        const int top = Y(y + row * pitch), bottom = Y(y + (row + 1) * pitch);
        for (int j = Y(97); j < Y(menu.body == MenuBody::Dialog ? 446 : 387); ++j) {
            if (menu.body == MenuBody::List && row >= 0 && j >= top && j < bottom) continue;
            const auto* scan = scene.pixels.data() + (j * scene.height / h) * scene.width;
            for (int i = first; i < end; ++i) {
                auto& p = pixels[j * w + i];
                if ((p & 255) < 20 && ((p >> 8) & 255) < 83) p = 0xff000000 | mix(p, scan[i * scene.width / w], .40f);
            }
        }
    }
    void header();
    void rows();
    void slot(int i, float top, float height, float x, float end);
    void footer();

    void image(const uint32_t* src, int sw, int sh, Bounds b, bool alpha) {
        const int x0 = X(b.x), x1 = X(b.x + b.w), y0 = Y(b.y), y1 = Y(b.y + b.h);
        for (int j = y0; j < y1; ++j) {
            const auto* row = src + sw * ((j - y0) * sh / (y1 - y0));
            for (int i = x0; i < x1; ++i) {
                const auto p = row[(i - x0) * sw / (x1 - x0)];
                auto& dest = pixels[j * w + i];
                dest = 0xff000000 | (alpha ? mix(dest, p, (p >> 24) / 128.f) : p);
            }
        }
    }

    void card(Bounds b, const std::shared_ptr<const ItemImage>& img, bool active, int number) {
        const float x = b.x + 2, t = b.y + 2, dx = b.w - 4, dy = b.h - 4, cx = x + dx / 2, cy = t + dy / 2;
        const float edge = active ? 2.5f : 1;
        box(x, t, dx, dy, 7, active ? white : img ? cyan : steel, active ? cyan : dim, dim);
        box(x + edge, t + edge, dx - 2 * edge, dy - 2 * edge, 6, active ? 0x218ba9 : img ? 0x155470 : 0x0b3249, active ? 0x105578 : ink, dark);
        if (img) {
            const float size = std::min(dx, dy) - 5;
            image(img->data(), 32, 32, {cx - size / 2, cy - size / 2, size, size}, true);
        } else if (number) {
            text(cx, cy, std::to_string(number), 12, active ? white : steel, dx - 8, .5f);
        } else {
            line({cx - 4, cy}, {cx + 4, cy}, 1.6f, active ? white : dim);
            line({cx, cy - 4}, {cx, cy + 4}, 1.6f, active ? white : dim);
        }
        if (active) rect(cx - 11, t + dy - 3, 22, 3, white);
    }

    void preview(const MenuContent* data, float x, float t, float span, float height) {
        box(x, t, span, height, 10, steel, dim, dim);
        box(x + 1, t + 1, span - 2, height - 2, 9, dark, ink, ink);
        const float cx = x + span / 2, cy = t + height / 2;
        ring(cx, cy, height * .36f, 1, dim, 48);
        ring(cx, cy, height * .27f, 1, dim, 48);
        if (data && !data->pixels.empty()) {
            const float size = std::min(span - 14, (height - 12) * 1.33333f);
            image(data->pixels.data(), data->width, data->height, {cx - size / 2, cy - size * .375f, size, size * .75f}, false);
        } else
            icon(menu.body == MenuBody::Weapons ? Icon::Weapon : Icon::Bag, cx, cy, 26, steel);
        for (int side : {-1, 1}) {
            float a = cx + side * (span / 2 - 9);
            for (float j : {t + 12, t + height - 12}) line({a, j}, {a - side * 11, j}, 2, cyan);
        }
    }

    void description() {
        const float span = right - split() - 46;
        std::vector<std::string> lines;
        float size = 16;
        do {
            lines.clear();
            std::string current;
            for (size_t first = 0; first < menu.detail.size();) {
                const auto end = menu.detail.find(' ', first);
                const auto word = menu.detail.substr(first, end - first);
                if (!current.empty() && measure(current + " " + word) * size * .089f > span) {
                    lines.push_back(std::move(current));
                    current.clear();
                }
                if (!current.empty()) current += ' ';
                current += word;
                if (end == std::string::npos) break;
                first = end + 1;
            }
            if (!current.empty()) lines.push_back(current);
            if (lines.size() * size * 1.45f <= 245) break;
            size -= .5f;
        } while (size > 8);
        const auto step = std::min(size * 1.45f, 247.f / std::max(1, int(lines.size())));
        const auto x = split() + 21;
        box(x - 12, 109, span + 24, 265, 9, dark, ink, dark);
        float t = 242 - step * (int(lines.size()) - 1) / 2;
        for (const auto& row : lines) {
            text(x, t, row, std::min(size, step * .76f), white, span);
            t += step;
        }
    }

    void inventory(const MenuContent* data) {
        frame(91, 302, 0x0b3249, 0x061d2f);
        const auto body = menu.body;
        const float x = split() + 9, span = right - 17 - x, cx = x + span / 2;
        line({split(), 110}, {split(), 375}, 1, dim);
        if (body == MenuBody::Gadgets) {
            for (int z : {0, 3, 1}) {
                auto b = tile(body, z << 8);
                text(b.x + 3, b.y - 13, menu.groups[z], 14, ice, span - 12);
                line({b.x, b.y - 3}, {split() - 10, b.y - 3}, 1, steel);
            }
        }
        if (body == MenuBody::Items) {
            for (int i = 0; i < 3; ++i) text(left + 17 + span * .57f, 290 + i * 32, menu.groups[i], 13, ice, span * .42f);
        }
        for (const auto& item : menu.tiles) {
            auto b = tile(body, item.cell);
            const bool special = body == MenuBody::Items && item.cell >> 8 == 3;
            card(b, item.image, item.cell == menu.tiles[menu.selected].cell, 0);
            if (special) {
                constexpr Icon resources[] = {Icon::Bolt, Icon::Crystal, Icon::Moon, Icon::Ore};
                icon(resources[((item.cell >> 4) & 1) * 2 + (item.cell & 1)], b.x + b.w / 2, b.y + b.h / 2, 14, ice);
            }
        }
        if (body == MenuBody::Quick) {
            ring(cx, 203, 75, 1, steel, 64);
            ring(cx, 203, 45, 2, dim, 48);
            text(cx, 201, std::to_string(menu.socket + 1), 26, white, 60, .5f);
            button(x + 20, 124, 20, 19);
            button(right - 37, 124, 21, 19);
            for (int i = 0; i < 8; ++i) card(socket(i), menu.ring[i], menu.socket == i, i + 1);

        } else {
            preview(data, x, 104, span, 205);
            text(cx, body == MenuBody::Weapons ? 331 : 345, menu.detail, 19, white, span - 14, .5f);
            if (body == MenuBody::Weapons) text(cx, 361, menu.groups[0], 14, ice, span - 12, .5f);
        }
    }

    void answers() {
        const float span = (right - left - 18) * .5f;
        const char* yes[] = {"Yes", "Oui", "Ja", "Sí", "Sì"};
        const char* no[] = {"No", "Non", "Nein", "No", "No"};
        for (int i = 0; i < 2; ++i) {
            const bool active = menu.yes == (i == 0);
            const float x = left + 9 + i * span;
            box(x + 2, 469, span - 4, 34, 6, active ? white : steel, active ? ice : dim, cyan);
            box(x + 4, 471, span - 8, 30, 5, active ? 0x218da8 : 0x0e435b, active ? 0x126684 : dark, ink);
            text(x + span * .5f, 486, menu_encode((i ? no : yes)[menu.language]), 16, active ? white : cyan, span - 18, .5f);
        }
    }
    // Identify translated text runs and lay them out in the available column.
    void reader(const MenuContent* data) {
        const bool dialog = menu.body == MenuBody::Dialog;
        frame(91, dialog ? 361 : 302, 0x0b3249, 0x061d2f);
        if (menu.body == MenuBody::Map) {
            const float span = split() - left - 32;
            text(left + 20 + span / 2, 132, menu.detail, 18, white, span - 18, .5f);
            for (int i = 0; i < 4; ++i) {
                const auto t = 164.f + 52 * i;
                box(left + 20, t, span, 48, 7, 0x114960, dark, steel);
                text(left + 36, t + 24, menu.groups[i], 16, ice, span - 32);
            }
            preview(data, split() + 9, 109, right - split() - 26, 266);
            return;
        }
        if (!data) return;
        struct Run {
            float y, x;
            std::string value;
            bool active = false;
            std::string field;
        };
        std::vector<Run> runs;
        for (size_t i = 0; i < data->glyphs.size(); ++i) {
            const auto& g = data->glyphs[i];
            if (menu.body == MenuBody::Missions && (g.y < 60 || g.y > 290)) continue;
            int ch = g.width == 24 ? 16 : 33, end = g.width == 24 ? 32 : 128;
            for (; ch < end; ++ch) {
                const auto& m = menu.font->metrics[ch];
                // Empty metrics share the UV of A but have no advance.
                if (m.advance && m.x == g.u && m.y == g.v) break;
            }
            if (ch == end) ch = -1;
            // Accented letters arrive as a mark followed by a base.
            if (g.width == 16 && i + 1 < data->glyphs.size()) {
                const auto& next = data->glyphs[i + 1];
                for (int letter = 128; letter < 172; ++letter) {
                    const auto& mark = menu.font->metrics[letter + 64];
                    const auto& base = menu.font->metrics[letter];
                    if (mark.x == g.u && mark.y == g.v && base.x == next.u && base.y == next.v && std::abs(next.x - g.x) < 3) {
                        ch = letter;
                        ++i;
                        break;
                    }
                }
            }
            if (ch < 0) continue;
            const float baseline = g.y - menu.font->metrics[ch].offset;
            if (runs.empty() || std::abs(runs.back().y - baseline) > 5 || g.x < runs.back().x - 6 || g.x > runs.back().x + 25)
                runs.push_back({baseline, g.x, {}, false, {}});
            auto& line = runs.back();
            // The GS rounds both edges of scaled glyphs. Leave room
            // for that error before inferring a word break.
            if (g.x - line.x >= 3.2f * g.scale) line.value += ' ';
            line.value += char(ch);
            line.x = g.x + (menu.font->metrics[ch].advance + .35f) * g.scale;
            const auto rgb = g.colour & 0xffffff;
            line.active |= rgb == 0xffa129 || rgb == 0xffff20 || rgb == 0xffc149 || (g.colour >> 24) == 0x70;
        }
        std::erase_if(runs, [&](const auto& r) {
            if (dialog) return false;
            if (r.value.empty() || r.value.front() == 18) return true;
            if (r.value.front() == 16 && menu.lines[menu.selected].action == Action::Toggle) return true;
            if (r.value == menu.title) return true;
            if (!menu.browse) return false;
            auto compact = [](std::string value) {
                std::erase(value, ' ');
                return value;
            };
            return compact(r.value) == compact(menu.title);
        });
        std::stable_sort(runs.begin(), runs.end(), [](const auto& a, const auto& b) { return a.y < b.y; });
        std::vector<Run> rows;
        for (auto& run : runs) {
            if (!rows.empty() && std::abs(rows.back().y - run.y) < 5 && rows.back().field.empty()) {
                auto& row = rows.back();
                if (row.x > run.x) std::swap(row.value, run.value);
                row.field = std::move(run.value);
                row.active |= run.active;
            } else
                rows.push_back(std::move(run));
        }
        if (dialog && !rows.empty()) {
            // Keep modal actions separate from the message.
            auto prompt = [](const std::string& value) { return !value.empty() && value.front() >= 16 && value.front() <= 19; };
            const auto& last = rows.back();
            if (prompt(last.value) && (last.field.empty() || prompt(last.field))) {
                frame(465, 42, 0x0e3c56, 0x061e31);
                if (menu.affirmative) answers();
                else {
                    const auto span = (right - left) / (last.field.empty() ? 1 : 2);
                    text(left + span * .5f, 486, last.value, 14, white, span - 20, .5f);
                    if (!last.field.empty()) text(left + span * 1.5f, 486, last.field, 14, white, span - 20, .5f);
                }
                rows.pop_back();
            }
        }
        if (menu.body == MenuBody::Missions) {
            std::vector<Run> objectives;
            for (auto& row : rows) {
                if (!objectives.empty() && row.y - objectives.back().y <= 18 && row.active == objectives.back().active) {
                    objectives.back().value += " " + row.value;
                    objectives.back().y = row.y;
                } else
                    objectives.push_back(std::move(row));
            }
            rows = std::move(objectives);
        }
        const bool art = !data->pixels.empty() && !dialog;
        if (art) preview(data, split() + 9, 113, right - split() - 26, 256);
        const float span = (art ? split() : right) - left - 46;
        const float step = std::min(40.f, 273.f / std::max(1, int(rows.size())));
        float t = (dialog ? 271 : 242) - step * (int(rows.size()) - 1) / 2;
        for (const auto& run : rows) {
            const float size = std::min(17.f, step * .63f);
            if (run.active) {
                box(left + 19, t - step * .47f, span + 8, step * .94f, 6, 0x2084a4, 0x104261, steel);
                rect(left + 23, t - step * .29f, 3, step * .58f, ice);
            }
            if (run.field.empty())
                text(left + 23 + span / 2, t, run.value, size, run.active ? ice : white, span - 16, .5f);
            else {
                if (!run.active) box(left + 19, t - step * .47f, span + 8, step * .94f, 6, dark, ink, dim);
                text(left + 38, t, run.value, size, white, span * .52f - 20);
                text(left + span + 9, t, run.field, size, ice, span * .48f - 20, 1);
            }
            t += step;
        }
    }

  public:
    Screen(const MenuView& view, uint32_t* dst, int ww, int hh)
        : MenuLayout(view, float(ww) / hh), menu(view), pixels(dst), w(ww), h(hh), sx(w / width), sy(h / 540.f) {}
    void draw(const MenuContent& scene, const MenuContent* data) {
        header();
        if (!menu.tiles.empty())
            inventory(data);
        else if (menu.body == MenuBody::List || menu.body == MenuBody::Reference) {
            rows();
            if (menu.body == MenuBody::Reference && !menu.detail.empty()) description();
        } else
            reader(data);
        glass(scene);
        if (menu.body != MenuBody::Dialog) footer();
    }
};

inline void Screen::icon(Icon kind, float x, float y, float r, Colour c) {
    const float k = r / 15;
    auto stroke = [&](std::initializer_list<Point> ps) {
        auto at = [&](Point p) { return Point{x + p.x * k, y + p.y * k}; };
        for (auto i = ps.begin() + 1; i != ps.end(); ++i)
            line(at(i[-1]), at(*i), 2.35f * k, c);
    };
    switch (kind) {
    case Icon::Save:
        stroke({{-12, -12}, {8, -12}, {13, -7}, {13, 12}, {-12, 12}, {-12, -12}});
        stroke({{-7, -12}, {-7, -3}, {6, -3}, {6, -12}});
        stroke({{-7, 12}, {-7, 3}, {7, 3}, {7, 12}});
        stroke({{2, -9}, {2, -6}});
        break;
    case Icon::Load:
        stroke({{-11, 0}, {-9, -6}, {-4, -10}, {4, -11}, {10, -6}, {12, 1}, {9, 8}, {3, 11}, {-4, 10}, {-8, 7}});
        stroke({{-16, -5}, {-11, 1}, {-5, -5}});
        stroke({{1, -6}, {1, 1}, {6, 4}});
        break;
    case Icon::Pad:
        stroke({{-14, 8}, {-11, -7}, {-7, -10}, {7, -10}, {11, -7}, {14, 8}, {12, 11}, {9, 11}, {4, 5}, {-4, 5}, {-9, 11}, {-12, 11}, {-14, 8}});
        stroke({{-10, -3}, {-4, -3}});
        stroke({{-7, -6}, {-7, 0}});
        stroke({{4, -2}, {6, -2}});
        stroke({{7, -5}, {9, -5}});
        break;
    case Icon::Av:
        stroke({{-13, -9}, {13, -9}, {13, 6}, {6, 6}});
        stroke({{-13, -5}, {13, -5}});
        stroke({{-13, 0}, {-6, 0}});
        stroke({{-3, 12}, {-3, 0}, {9, 7}, {3, 8}, {1, 13}});
        break;
    case Icon::Display:
        stroke({{-13, -10}, {13, -10}, {13, 7}, {-13, 7}, {-13, -10}});
        stroke({{0, 7}, {0, 12}});
        stroke({{-8, 12}, {8, 12}});
        stroke({{-9, -6}, {4, -6}});
        break;
    case Icon::Cube:
        stroke({{0, -14}, {13, -7}, {13, 7}, {0, 14}, {-13, 7}, {-13, -7}, {0, -14}});
        stroke({{-13, -7}, {0, 0}, {13, -7}});
        stroke({{0, 0}, {0, 14}});
        stroke({{-7, -10}, {6, -4}, {6, 3}});
        break;
    case Icon::Speaker:
        stroke({{-13, -5}, {-7, -5}, {1, -12}, {1, 12}, {-7, 5}, {-13, 5}, {-13, -5}});
        stroke({{6, -6}, {9, 0}, {6, 6}});
        stroke({{10, -10}, {14, -4}, {14, 4}, {10, 10}});
        break;
    case Icon::Globe:
        ring(x, y, r * .88f, 2 * k, c);
        stroke({{-13, 0}, {13, 0}});
        stroke({{0, -13}, {-6, 0}, {0, 13}, {6, 0}, {0, -13}});
        stroke({{-10, -8}, {10, -8}});
        stroke({{-10, 8}, {10, 8}});
        break;
    case Icon::Sliders:
        for (float j : {-8, 0, 8})
            stroke({{-13, j}, {13, j}});
        stroke({{-6, -11}, {-6, -5}});
        stroke({{6, -3}, {6, 3}});
        stroke({{-3, 5}, {-3, 11}});
        break;
    case Icon::Exit:
        stroke({{2, -12}, {-11, -12}, {-11, 12}, {2, 12}});
        stroke({{-3, 0}, {14, 0}});
        stroke({{8, -6}, {14, 0}, {8, 6}});
        break;
    case Icon::Aim:
        ring(x, y, 11 * k, 2 * k, c);
        stroke({{-15, 0}, {-6, 0}});
        stroke({{6, 0}, {15, 0}});
        stroke({{0, -15}, {0, -6}});
        stroke({{0, 6}, {0, 15}});
        stroke({{-1, 0}, {1, 0}});
        break;
    case Icon::Camera:
        stroke({{-13, -9}, {5, -9}, {5, 9}, {-13, 9}, {-13, -9}});
        stroke({{5, -4}, {13, -9}, {13, 9}, {5, 4}});
        break;
    case Icon::Buttons:
        for (Point p : {Point{-9, 0}, {9, 0}, {0, -9}, {0, 9}})
            stroke({{p.x, p.y - 5}, {p.x + 5, p.y}, {p.x, p.y + 5}, {p.x - 5, p.y}, {p.x, p.y - 5}});
        break;
    case Icon::Mouse:
        stroke({{-9, -4}, {-7, -10}, {-3, -13}, {3, -13}, {7, -10}, {9, -4}, {9, 5}, {6, 11}, {0, 13}, {-6, 11}, {-9, 5}, {-9, -4}});
        stroke({{0, -13}, {0, -2}});
        stroke({{-9, -2}, {9, -2}});
        break;
    case Icon::Pulse:
        stroke({{-15, 0}, {-10, 0}, {-7, -8}, {-3, 11}, {2, -12}, {6, 7}, {9, 0}, {15, 0}});
        break;
    case Icon::Eye:
        stroke({{-16, 0}, {-8, -7}, {0, -9}, {8, -7}, {16, 0}, {8, 7}, {0, 9}, {-8, 7}, {-16, 0}});
        ring(x, y, k * 3, 5 * k, c);
        break;
    case Icon::Person:
        ring(x, y - 4 * k, k * 4, 2.6f * k, c);
        stroke({{-10, 10}, {-6, 4}, {0, 2}, {6, 4}, {10, 10}, {-10, 10}});
        break;
    case Icon::Strafe:
        icon(Icon::Aim, x, y, r * .8f, c);
        stroke({{-13, -5}, {-18, 0}, {-13, 5}});
        stroke({{13, -5}, {18, 0}, {13, 5}});
        break;
    case Icon::Modern:
        icon(Icon::Person, x - 6 * k, y + 3 * k, r * .85f, c);
        icon(Icon::Aim, x + 7 * k, y - 3 * k, r * .65f, c);
        break;
    case Icon::Expand:
        for (float a : {-1.f, 1.f})
            for (float b : {-1.f, 1.f}) {
                stroke({{a * 4, b * 11}, {a * 12, b * 11}, {a * 12, b * 3}});
                stroke({{a * 12, b * 11}, {a * 3, b * 2}});
            }
        break;
    case Icon::Dpad:
        stroke({{-4, -13}, {4, -13}, {4, -4}, {13, -4}, {13, 4}, {4, 4}, {4, 13}, {-4, 13}, {-4, 4}, {-13, 4}, {-13, -4}, {-4, -4}, {-4, -13}});
        break;
    case Icon::Stick:
        ring(x, y - 6 * k, 6 * k, 2.4f * k, c);
        stroke({{0, 0}, {0, 8}});
        stroke({{-5, 4}, {-11, 6}, {-11, 10}, {0, 13}, {11, 10}, {11, 6}, {5, 4}});
        break;
    case Icon::Play:
        stroke({{-9, -11}, {12, 0}, {-9, 11}, {-9, -11}});
        break;
    case Icon::Next:
    case Icon::Previous:
        for (float d : {-6.f, 6.f}) {
            float a = kind == Icon::Next ? 5 : -5;
            stroke({{d - a, -9}, {d + a, 0}, {d - a, 9}});
        }
        break;
    case Icon::Missions:
        stroke({{-12, 13}, {-12, -12}, {-3, -12}, {3, -8}, {13, -8}, {13, 4}, {3, 4}, {-3, 0}, {-12, 0}});
        break;
    case Icon::Weapon:
        stroke({{-12, -9}, {3, -9}, {6, -6}, {14, -6}, {14, 0}, {4, 0}, {1, 4}, {-5, 4}, {-7, 12}, {-14, 12}, {-10, 0}, {-12, -2}, {-12, -9}});
        stroke({{-6, 4}, {-4, -2}, {2, -2}});
        break;
    case Icon::Bag:
        stroke({{-12, 12}, {-12, -5}, {-8, -9}, {8, -9}, {12, -5}, {12, 12}, {-12, 12}});
        stroke({{-5, -9}, {-5, -13}, {5, -13}, {5, -9}});
        stroke({{-7, 11}, {-7, 2}, {7, 2}, {7, 11}});
        stroke({{-6, -4}, {6, -4}});
        break;
    case Icon::Tools:
        stroke({{12, -7}, {11, -1}, {6, 3}, {3, 3}, {-7, 13}, {-13, 7}, {-3, -3}, {-3, -7}, {1, -11}, {7, -12}, {2, -7}, {7, -2}, {12, -7}});
        break;
    case Icon::Help:
        ring(x, y, r * .92f, k * 2, c);
        stroke({{-5, -4}, {-3, -7}, {3, -7}, {5, -4}, {5, -2}, {0, 2}, {0, 4}});
        stroke({{0, 6}, {0, 9}});
        break;
    case Icon::Bolt:
        stroke({{-12, -10}, {-6, -14}, {6, -14}, {12, -10}, {12, -4}, {7, -1}, {7, 11}, {-5, 14}, {-7, 11}, {-7, -1}, {-12, -4}, {-12, -10}});
        stroke({{-12, -9}, {-6, -6}, {6, -6}, {12, -9}});
        for (float t : {3.f, 8.f}) stroke({{-8, t}, {8, t - 4}});
        break;
    case Icon::Crystal:
        stroke({{-14, -5}, {-8, -12}, {8, -12}, {14, -5}, {0, 13}, {-14, -5}, {14, -5}});
        stroke({{-2, -12}, {-6, -5}, {0, 12}, {6, -5}, {2, -12}});
        break;
    case Icon::Moon:
        stroke({{-12, 6}, {-10, -5}, {-2, -13}, {8, -10}, {13, 1}, {5, 12}, {-5, 13}, {-12, 6}});
        ring(x - 4 * k, y - 2 * k, 3 * k, 1.8f * k, c);
        ring(x + 4 * k, y + 4 * k, 2 * k, 1.8f * k, c);
        break;
    case Icon::Ore:
        stroke({{-14, -4}, {-8, -8}, {-4, -3}, {0, -14}, {6, -10}, {7, -3}, {13, -7}, {11, 8}, {1, 13}, {-10, 9}, {-14, -4}});
        stroke({{-4, -3}, {0, 12}, {7, -3}});
        break;
    case Icon::Star:
        stroke({{0, -14}, {4, -5}, {14, -4}, {7, 3}, {9, 13}, {0, 8}, {-9, 13}, {-7, 3}, {-14, -4}, {-4, -5}, {0, -14}});
        break;
    case Icon::Key:
        stroke({{-12, -9}, {12, -9}, {12, 9}, {-12, 9}, {-12, -9}});
        stroke({{-7, -4}, {-7, 3}, {7, 3}, {7, -4}});
        break;
    }
}

inline void Screen::rails() {
    for (int side : {-1, 1}) {
        auto X = [&](float x) { return side == -1 ? x : width - x; };
        auto Y = [](float y, int flip) { return flip ? 540 - y : y; };
        box(X(0) - (side == 1 ? 39 : 0), 64, 39, 412, 11, ice, steel, steel);
        box(X(1) - (side == 1 ? 36 : 0), 66, 36, 408, 10, 0x19506c, 0x133851, dark);
        path(
            {{X(1), 81}, {X(19), 81}, {X(27), 89}, {X(27), 182}, {X(17), 192}, {X(17), 348}, {X(27), 358}, {X(27), 451}, {X(19), 459}, {X(1), 459}},
            1, cyan);
        rect(X(8), 100, 2, 340, dim);
        for (int i = 0; i < 8; ++i)
            rect(X(10) - (side == 1 ? 9 : 0), 206 + 17 * i, 9, 10, i % 4 ? dim : ice);
        for (int flip : {0, 1}) {
            float end = width * .5f - 145;
            auto at = [&](float x, float y) { return Point{X(x), Y(y, flip)}; };
            quad(at(0, 0), at(width / 2, 0), at(0, 15), at(width / 2, 15), ink, dark);
            line(at(0, 10), at(width / 2, 10), 3, steel);
            line(at(0, 13), at(width / 2, 13), 1, ice);
            quad(at(0, 2), at(end, 2), at(0, 24), at(end - 20, 24), 0x368bae, 0x09354e);
            quad(at(0, 24), at(66, 24), at(0, 38), at(52, 38), 0x09354e, steel);
            path({at(0, 3), at(end, 3), at(end - 20, 24), at(66, 24), at(52, 38), at(0, 38)}, 1.25f, cyan);
            path({at(0, 9), at(55, 9), at(65, 18), at(end - 26, 18)}, 1, ice);
            for (int i = 0; i < 15; ++i)
                line(at(74 + i * 6, 16), at(78 + i * 6, 8), 3.7f, dark);
            box(X(22) - 7, Y(20, flip) - 7, 14, 14, 4, dark, dark, ink);
            line(at(18, 23), at(26, 17), 2, cyan);
        }
    }
}

inline void Screen::header() {
    frame(29, 52, 0x135477, 0x061927);
    const float mid = width * .5f, w = right - left;
    const auto& title = menu.title;
    const float tab = std::min(w * .34f, std::max(measure(title) * 1.55f + 44, 154.f));
    box(mid - tab / 2, 24, tab, 62, 13, ice, steel, steel);
    box(mid - tab / 2 + 2, 26, tab - 4, 58, 12, 0x267d98, 0x0d435b, ink);
    text(mid, 55, title, 23, white, tab - 30, .5f);
    const float wing = (w - tab) * .5f;
    for (int i : {0, 1}) {
        float a = i ? right : left, sign = i ? -1 : 1;
        auto at = [&](float x, float y) { return Point{a + x * sign, y}; };
        path({at(13, 43), at(wing - 20, 43), at(wing - 10, 55), at(wing - 20, 67), at(13, 67)}, .9f, steel);
        slats(i ? right - 48 : left + 21, 62, 4, 14, ice);
    }
    std::string pathText = menu.path;
    text(left + 54, 55, pathText, 13, white, wing - 74);
    if (menu.body == MenuBody::Dialog || menu.body == MenuBody::Reader || menu.body == MenuBody::Map || menu.body == MenuBody::Missions) return;
    if (menu.tabs && menu.lines.size() == 1) {
        button(right - 98, 55, 20, 19);
        button(right - 68, 55, 21, 19);
        return;
    }
    const int skip = menu.tabs && menu.lines.size() > 1;
    char pos[32];
    std::snprintf(pos, sizeof pos, "%02d / %02d", menu.selected + 1 - skip, menu.count - skip);
    text(right - 55, 55, pos, 15, white, wing - 78, 1);
}

void Screen::slot(int i, float top, float height, float x, float end) {
    const auto& card = menu.slots[i];
    const auto& row = menu.lines[i];
    const bool active = menu.selected == i;
    const auto fg = active ? white : ice;
    const float cy = top + height * .5f;
    text(x + 25, cy, "0" + std::to_string(i + 1), 17, fg, 36, .5f);
    const float a = x + 49, preview = std::min((end - x) * .30f, 182.f), b = a + preview + 18;
    box(a - 2, top + 5, preview + 4, height - 10, 5, active ? ice : steel, ink, dark);
    if (card.preview) {
        const int l = X(a), r = X(a + preview), t = Y(top + 7), bottom = Y(top + height - 7);
        for (int j = t; j < bottom; ++j) {
            const auto* src = card.preview->data() + (j - t) * 128 / (bottom - t) * 256;
            for (int k = l; k < r; ++k) pixels[j * w + k] = src[(k - l) * 256 / (r - l)];
        }
    } else {
        icon(row.icon, a + preview * .5f, cy, 15, active ? cyan : steel);
    }
    const float span = end - b - 20;
    text(b, row.value.empty() ? cy : cy - 12, row.name, 18, fg, span);
    if (!row.value.empty()) {
        text(b, cy + 13, row.value, 14, white, span * .60f);
        text(end - 18, cy + 13, card.bolts, 14, fg, span * .37f, 1);
    }
}

void Screen::rows() {
    frame(91, 302, 0x0b3249, 0x061d2f);
    if (menu.tabs) {
        const int count = int(menu.style_names.size());
        const float span = (right - left - 106) / std::max(count, 1);
        button(left + 29, 128, 20, 23);
        button(right - 29, 128, 21, 23);
        for (int i = 0; i < count; ++i) {
            float x = left + 53 + i * span;
            bool active = i == menu.style;
            box(x + 2, 102, span - 4, 53, 8, active ? white : steel, active ? ice : dim, active ? cyan : dim);
            const float edge = active ? 3 : 1;
            box(x + 2 + edge, 102 + edge, span - 4 - edge * 2, 53 - edge * 2, 7, active ? 0x2081a0 : dark, active ? 0x156887 : ink, dark);
            text(x + span * .5f, 128, menu.style_names[i], 19, active ? white : cyan, span - 24, .5f);
        }
    }
    if (menu.guide.size() == 7) {
        const float span = (right - left - 42) * .5f;
        text(width * .5f, 182, menu.guide[0].value, 14, ice, 300, .5f);
        for (int i = 0; i < 6; ++i) {
            const auto& binding = menu.guide[i + 1];
            float x = left + 16 + (i % 2) * (span + 10), cy = 226 + (i / 2) * 58;
            box(x, cy - 24, span, 48, 6, dim, dim, dark);
            box(x + 1, cy - 23, span - 2, 46, 5, dark, ink, ink);
            if (i < 4) {
                constexpr unsigned pad[] = {16, 17, 19, 18};
                button(x + 26, cy, pad[i], 24);
            } else
                icon(binding.icon, x + 26, cy, 14, ice);
            text(x + 50, cy, binding.name, 14, ice, span * .42f - 26);
            text(x + span - 14, cy, binding.value, 15, white, span * .58f - 48, 1);
        }
        return;
    }
    const int start = std::max(int(menu.tabs), menu.top);
    const int visible = std::min(int(menu.lines.size()) - start, menu.capacity());
    const bool scroll = menu.count > std::min(int(menu.lines.size()), menu.capacity() + int(menu.tabs));
    float x = left + 13, end = row_end(menu);
    for (int i = 0; i < visible; ++i) {
        const auto& row = menu.lines[start + i];
        const bool active = menu.selected == start + i;
        float top = y + i * pitch + 1, height = pitch - 2, cy = top + height * .5f;
        box(x, top, end - x, height, 7, active ? white : steel, active ? ice : dim, active ? cyan : 0x123b54);
        const float b = active ? 2 : 1;
        box(x + b, top + b, end - x - 2 * b, height - 2 * b, 6, active ? 0x218da8 : 0x0e435b, active ? 0x126684 : dark,
            active ? 0x0c4964 : 0x061d31);
        if (!menu.slots.empty()) {
            slot(start + i, top, height, x, end);
            continue;
        }
        float tile = std::min(57.f, height + 12);
        box(x + 4, top + 3, tile, height - 6, 5, active ? ice : dim, active ? cyan : 0x103953, active ? 0x559cb4 : ink);
        icon(row.icon, x + 4 + tile * .5f, cy, std::min(15.f, height * .36f), active ? ink : ice);
        const float a = x + tile + 18, font = std::min(18.f, height * .5f);
        const bool link = row.action == Action::Open;
        const bool change = row.action == Action::Change || row.action == Action::Detect || row.action == Action::Confirm;
        const float field = MenuLayout::field(menu, row);
        text(a, cy, row.name, font, !row.enabled ? steel : active ? white : 0xb9deeb, end - a - field - (link ? 51 : 26));
        if (link) {
            text(end - 46, cy, row.value, font * .81f, active ? ice : 0x87b9cc, field, 1);
            path({{end - 30, cy - 7}, {end - 22, cy}, {end - 30, cy + 7}}, 2.4f, active ? white : cyan);
        } else {
            const float r = end - 16;
            if (row.action == Action::Volume) {
                float bar = (right - left) * .45f - 26;
                float px = left + (right - left) * .55f;
                rect(px, cy + 13, bar, 4, dim);
                rect(px, cy + 13, bar * std::clamp(std::atoi(row.value.c_str()), 0, 100) / 100.f, 4, ice);
            }
            if (change && active) {
                for (int d : {-1, 1}) {
                    float tip = d == 1 ? r : r - field + 10;
                    path({{tip - 6 * d, cy - 6}, {tip, cy}, {tip - 6 * d, cy + 6}}, 2, ice);
                }
            }
            text(r - (change ? 17 : 0), cy, row.value, font * .94f, active ? white : cyan, field - (change ? 44 : 0), 1);
        }
    }
    if (scroll) {
        const float span = pitch * visible - 6, a = end + 10;
        rect(a, y + 3, 3, span, dim);
        rect(a - 1, y + 3 + span * start / menu.count, 5, span * visible / menu.count, ice);
    }
}

void Screen::footer() {
    const auto action = menu.lines[menu.selected].action;
    const bool overwrite = action == Action::Overwrite;
    frame(401, 55, overwrite ? 0x854314 : 0x103c53, overwrite ? 0x391c0f : 0x081f30);
    icon(Icon::Help, left + 28, 428, 12, cyan);
    const float space = right - left - 68;
    const auto& help = menu.body == MenuBody::Quick ? menu.detail : menu.help;
    float best = measure(help);
    size_t split = std::string::npos;
    if (best * 1.3f > space) {
        for (size_t i = 1; i < help.size(); ++i)
            if (help[i] == ' ') {
                float length = std::max(measure(help.substr(0, i)), measure(help.substr(i + 1)));
                if (length < best) best = length, split = i;
            }
    }
    text(left + 49, split == std::string::npos ? 428 : 419, help.substr(0, split), 14, white, space);
    if (split != std::string::npos) text(left + 49, 438, help.substr(split + 1), 14, white, space);

    frame(465, 42, 0x0e3c56, 0x061e31);
    if (action == Action::Busy) return;
    if (overwrite) return answers();
    enum Key { Choose, Change, Cross, Style, Back, Resume };
    struct Prompt {
        Key key;
        std::string name;
    };
    std::vector<Prompt> prompts;
    auto add = [&](Key k, const char* en, const char* fr, const char* de, const char* es, const char* it) {
        const char* labels[] = {en, fr, de, es, it};
        prompts.push_back({k, menu_encode(labels[menu.language])});
    };
    if (menu.browse || menu.count > 1 + int(menu.tabs)) add(Choose, "Choose", "Choisir", "Wählen", "Elegir", "Scegli");
    if (action == Action::Change || action == Action::Detect || action == Action::Confirm)
        add(Change, "Change", "Modifier", "Ändern", "Cambiar", "Cambia");
    if (action == Action::Volume) add(Change, "Change", "Modifier", "Ändern", "Cambiar", "Cambia");
    if (menu.body == MenuBody::Quick) add(Style, "Slot", "Case", "Platz", "Hueco", "Slot");
    if (action == Action::Select && !menu.tiles.empty())
        add(Cross, "Equip", "Équiper", "Ausrüsten", "Equipar", "Equipaggia");
    else if (action == Action::Select)
        add(Cross, "Select", "Valider", "Auswählen", "Seleccionar", "Seleziona");
    if (action == Action::Toggle) add(Cross, "Change", "Modifier", "Ändern", "Cambiar", "Cambia");
    if (action == Action::Open) add(Cross, "Open", "Ouvrir", "Öffnen", "Abrir", "Apri");
    if (action == Action::Bind) add(Cross, "Assign", "Affecter", "Belegen", "Asignar", "Assegna");
    if (action == Action::Detect) add(Cross, "Detect", "Détecter", "Erkennen", "Detectar", "Rileva");
    if (action == Action::Reset && !menu.confirm) add(Cross, "Reset", "Rétablir", "Zurücksetzen", "Restablecer", "Ripristina");
    if (menu.confirm || action == Action::Confirm) add(Cross, "Confirm", "Confirmer", "Bestätigen", "Confirmar", "Conferma");
    if (menu.tabs) add(Style, "Style", "Style", "Stil", "Estilo", "Stile");
    add(Back, "Back", "Retour", "Zurück", "Volver", "Indietro");
    if (!menu.front) add(Resume, "Resume", "Reprendre", "Weiter", "Reanudar", "Riprendi");
    const float step = (right - left - 18) / prompts.size();
    float x = left + 9;
    for (const auto& [key, name] : prompts) {
        float pad = key == Style ? 55 : key == Resume ? 53 : 29;
        float len = std::min(step - pad - 10, measure(name) * 1.1f), a = x + (step - pad - len) * .5f;
        if (key == Cross || key == Back) button(a + 11, 486, key == Cross ? 16 : 18, 21);
        if (key == Style) {
            button(a + 11, 486, 20, 18);
            button(a + 36, 486, 21, 18);
        }
        if (key == Resume) {
            box(a, 477, 46, 18, 4, steel, steel, dim);
            box(a + 1, 478, 44, 16, 3, dark, ink, ink);
            text(a + 23, 486, "START", 9, white, 39, .5f);
        }
        if (key == Choose && !menu.tiles.empty())
            icon(Icon::Dpad, a + 11, 486, 10, ice);
        else if (key == Choose || key == Change)
            for (int d : {-1, 1}) {
                auto at = [&](float i, float j) { return key == Choose ? Point{a + 11 + j, 486 + d * i} : Point{a + 11 + d * i, 486 + j}; };
                path({at(3, -5), at(8, 0), at(3, 5)}, 2, ice);
            }
        text(a + pad, 486, name, 12.5f, white, len);
        x += step;
    }
}

} // namespace

const uint32_t* MenuPicture::get(int w, int h) {
    if (w <= 0 || h <= 0) return nullptr;
    output_aspect.store(float(w) / h, std::memory_order_relaxed);
    std::shared_ptr<const MenuView> view;
    {
        std::lock_guard lock(view_mutex);
        view = published;
    }
    if (!view) {
        last_.reset();
        return nullptr;
    }
    auto frame = view->content ? menu_content_get(view->content) : nullptr;
    if (last_ != view || width_ != w || height_ != h || content_ != frame) {
        auto scene = menu_scene_get(view->scene);
        if (!scene) return nullptr;
        pixels_.resize(size_t(w) * h);
        for (int y = 0; y < h; ++y) {
            const auto* row = scene->pixels.data() + (y * scene->height / h) * scene->width;
            for (int x = 0; x < w; ++x) {
                const auto rgb = row[x * scene->width / w];
                pixels_[size_t(y) * w + x] = 0xff000000 | (((rgb & 0xfefefe) >> 1) + ((rgb & 0xfcfcfc) >> 2));
            }
        }
        Screen screen(*view, pixels_.data(), w, h);
        screen.draw(*scene, frame.get());
        content_ = std::move(frame);
        last_ = view;
        width_ = w;
        height_ = h;
    }
    return pixels_.data();
}

} // namespace rac2::rc
