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
std::atomic<bool> confirming_exit{false};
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

void menu_presentation(bool on) {
    static const char* sections = std::getenv("RAC2_PAUSE_SECTIONS");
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
    v.language = std::clamp(text_language_loaded() - 1, 0, 4);
    return true;
}

// Own the menu from the first transition tick, before any widget has
// focus. The replica can still display the previous HUD during entry.
void menu_begin() {
    confirming_exit = false;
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
    confirming_exit = list && list->lines[list->selected].action == Action::Confirm;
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
    confirming_exit = false;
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
    return confirming_exit || (published && published->affirmative);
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
            dialog.dialog = true;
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

// Only the memory card and blocking messages suspend the menu dispatcher.
// Keep the full-resolution scene and compose their blue panels once per edit.
// Every other page goes through the game renderer.
namespace {
using Colour = uint32_t;
constexpr Colour rim = 0x70c0f0, white = 0xf0f0f0, ice = 0x8ddeff, fill = 0x002d44;

class CardScreen {
    const MenuView& menu;
    uint32_t* pixels;
    int w, h;
    float sx, sy, offset;
    static uint32_t rgba(Colour c) { return 0xff000000 | ((c & 255) << 16) | (c & 0xff00) | ((c >> 16) & 255); }
    static Colour mix(Colour a, Colour b, float t) {
        const unsigned k = unsigned(std::clamp(t, 0.f, 1.f) * 256);
        auto channel = [&](unsigned mask) { return (((a & mask) * (256 - k) + (b & mask) * k) >> 8) & mask; };
        return channel(0xff00ff) | channel(0xff00);
    }
    int X(float x) const { return std::clamp(int((x + offset) * sx + .5f), 0, w); }
    int Y(float y) const { return std::clamp(int(y * sy + .5f), 0, h); }
    // Eight short bevels and straight edges, in the same units as ListLayout.
    void bar(float l, float r, float y, float height, float cut, Colour inner, Colour edge, float weight = 2) {
        const float top = y - height * .5f;
        for (int j = Y(top); j < Y(top + height); ++j) {
            const float distance = height * .5f - std::abs((j + .5f) / sy - y);
            const float bevel = std::max(0.f, cut - distance);
            const float inset = std::max(weight, cut - distance + 1.414f * weight);
            const int a = X(l + bevel), b = X(r - bevel);
            const int i0 = X(l + inset), i1 = X(r - inset);
            for (int i = a; i < b; ++i) {
                auto& dest = pixels[j * w + i];
                if (distance < weight || i < i0 || i >= i1)
                    dest = 0xff000000 | mix(dest, rgba(edge), edge == rim ? .68f : .98f);
                else if (inner)
                    dest = 0xff000000 | mix(dest, rgba(inner), .8f);
            }
        }
    }
    void sprite(unsigned ch, float x, float y, float kx, float ky, Colour c) {
        const auto& g = menu.font->metrics[ch];
        stamp(g.x, g.y, ch < 32 ? 24 : 16, x, y, kx, ky, c);
    }
    void stamp(int u0, int v0, int dx, float x, float y, float kx, float ky, Colour c) {
        if (u0 + dx > 256 || v0 > 112) return;
        const auto* src = menu.font->pixels.data() + v0 * 256 + u0;
        const int x1 = X(x + dx * kx), y1 = Y(y + 16 * ky);
        for (int j = Y(y); j < y1; ++j) {
            float v = std::clamp(((j + .5f) / sy - y) / ky - .5f, 0.f, 14.999f);
            const int row = int(v) * 256;
            v -= int(v);
            for (int i = X(x); i < x1; ++i) {
                float u = std::clamp(((i + .5f) / sx - offset - x) / kx - .5f, 0.f, dx - 1.001f);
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

    void answers() {
        const char* yes[] = {"Yes", "Oui", "Ja", "Sí", "Sì"};
        const char* no[] = {"No", "Non", "Nein", "No", "No"};
        for (int i = 0; i < 2; ++i) {
            const float x = 256 + (i - 1) * CardLayout::answer_width, y = CardLayout::answer_y;
            const bool active = menu.yes == (i == 0);
            bar(x + 2, x + 204, y, 24, 9, active ? 0x0e6084 : fill, active ? white : rim);
            if (active) button(x + 41, y, 16, 16);
            if (i == 1) button(x + 165, y, 18, 16);
            text(x + 103, y, menu_encode((i ? no : yes)[menu.language]), 12, active ? white : ice, 98, .5f);
        }
    }
    void dialog(const MenuContent* data) {
        if (!data) return;
        struct Run {
            float y, x;
            std::string value;
            std::string field;
        };
        std::vector<Run> runs;
        for (size_t i = 0; i < data->glyphs.size(); ++i) {
            const auto& g = data->glyphs[i];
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
                runs.push_back({baseline, g.x, {}, {}});
            auto& line = runs.back();
            // The GS rounds both edges of scaled glyphs. Leave room
            // for that error before inferring a word break.
            if (g.x - line.x >= 3.2f * g.scale) line.value += ' ';
            line.value += char(ch);
            line.x = g.x + (menu.font->metrics[ch].advance + .35f) * g.scale;
        }
        std::stable_sort(runs.begin(), runs.end(), [](const auto& a, const auto& b) { return a.y < b.y; });
        std::vector<Run> rows;
        for (auto& run : runs) {
            if (!rows.empty() && std::abs(rows.back().y - run.y) < 5 && rows.back().field.empty()) {
                auto& row = rows.back();
                if (row.x > run.x) std::swap(row.value, run.value);
                row.field = std::move(run.value);
            } else
                rows.push_back(std::move(run));
        }
        if (!rows.empty()) {
            // Keep modal actions separate from the message.
            auto prompt = [](const std::string& value) { return !value.empty() && value.front() >= 16 && value.front() <= 19; };
            const auto& last = rows.back();
            if (prompt(last.value) && (last.field.empty() || prompt(last.field))) {
                if (menu.affirmative) answers();
                else {
                    const auto span = 410.f / (last.field.empty() ? 1 : 2);
                    text(51 + span * .5f, 379, last.value, 12, white, span - 14, .5f);
                    if (!last.field.empty()) text(51 + span * 1.5f, 379, last.field, 12, white, span - 14, .5f);
                }
                rows.pop_back();
            }
        }
        float pitch = std::min(24.f, 260.f / std::max(1, int(rows.size())));
        float y = 201 - pitch * (int(rows.size()) - 1) / 2;
        for (const auto& row : rows) {
            auto line = row.field.empty() ? row.value : row.value + "  " + row.field;
            text(256, y, line, std::min(13.f, pitch * .63f), white, 409, .5f);
            y += pitch;
        }
    }
    void slots() {
        for (int i = 0; i < int(menu.slots.size()); ++i) {
            const auto& row = menu.lines[i];
            const auto& card = menu.slots[i];
            const float y = CardLayout::top + (i + .5f) * CardLayout::pitch;
            const bool active = i == menu.selected;
            bar(43, 469, y, 55, 10, active ? 0x0e6084 : 0x002338, active ? white : rim);
            text(64, y, std::to_string(i + 1), 14, active ? white : ice, 18, .5f);
            if (card.preview) {
                const int x0 = X(83), x1 = X(167), y0 = Y(y - 21), y1 = Y(y + 21);
                for (int j = y0; j < y1; ++j)
                    for (int x = x0; x < x1; ++x)
                        pixels[j * w + x] = (*card.preview)[(j - y0) * 128 / (y1 - y0) * 256 + (x - x0) * 256 / (x1 - x0)];
            }
            const float a = card.preview ? 181 : 84;
            text(a, y - (row.value.empty() ? 0 : 10), row.name, 12.5f, active ? white : ice, 450 - a);
            text(a, y + 10, card.bolts, 10, white, 308 - a);
            text(451, y + 10, row.value, 10, white, 135, 1);
        }
        const auto action = menu.lines[menu.selected].action;
        // The localized overwrite notice can be much longer than a slot
        // caption. Break it on spaces before fitting individual lines.
        std::vector<std::string> help;
        for (size_t start = 0, end; start < menu.help.size(); start = end + 1) {
            end = menu.help.find(' ', start);
            if (end == std::string::npos) end = menu.help.size();
            if (start == end) continue;
            const auto word = menu.help.substr(start, end - start);
            if (help.empty() || measure(help.back() + " " + word) > 411)
                help.push_back(word);
            else
                help.back() += " " + word;
        }
        const float pitch = std::min(15.f, 37.f / std::max<size_t>(1, help.size()));
        float y = 325 - pitch * (int(help.size()) - 1) * .5f;
        for (const auto& line : help) {
            text(256, y, line, std::min(11.f, pitch * .78f), white, 411, .5f);
            y += pitch;
        }
        if (action == Action::Busy) return;
        if (menu.affirmative) return answers();
        const char* select[] = {"Select", "Valider", "Auswählen", "Seleccionar", "Seleziona"};
        const char* back[] = {"Back", "Retour", "Zurück", "Volver", "Indietro"};
        const char* resume[] = {"Resume", "Reprendre", "Weiter", "Reanudar", "Riprendi"};
        const char* choose[] = {"Choose", "Choisir", "Wählen", "Elegir", "Scegli"};
        const float dx = 414.f / (menu.front ? 3 : 4);
        for (int i = 0; i < (menu.front ? 3 : 4); ++i) {
            const float x = 49 + dx * i;
            const char* const* labels[] = {choose, select, back, resume};
            if (i == 0) {
                // Slots follow the vertical arrows of the game list.
                for (int j = Y(371); j < Y(387); ++j) {
                    const float dy = std::abs((j + .5f) / sy - 379);
                    if (dy < 2) continue;
                    const float half = std::max(0.f, 8 - dy);
                    std::fill(pixels + j * w + X(x + 15 - half), pixels + j * w + X(x + 15 + half), rgba(ice));
                }
            } else if (i == 3) text(x + 20, 379, "START", 9, ice, 35, .5f);
            else button(x + 15, 379, i == 1 ? 16 : 18, 18);
            const float start = i == 3 ? 41 : 29;
            text(x + start, 379, menu_encode(labels[i][menu.language]), 10, white, dx - start - 4);
        }
    }

  public:
    CardScreen(const MenuView& v, uint32_t* dst, int width, int height)
        : menu(v), pixels(dst), w(width), h(height), sx(w / CardLayout::width(float(w) / h)), sy(h / 416.f), offset(CardLayout::offset(float(w) / h)) {}
    void draw(const MenuContent* data) {
        bar(118, 394, 26, 38, 12, fill, rim, 3);
        bar(124, 388, 26, 28, 8, 0, rim, 1);
        text(256, 25, menu.title, 13, white, 235, .5f);
        bar(190, 322, 50, 10, 5, rim, rim, 1);
        bar(26, 486, 202, 296, 14, fill, rim, 3.5f);
        bar(32, 480, 202, 284, 10, 0, rim, 1.5f);
        bar(190, 322, 354, 8, 4, rim, rim, 1);
        bar(38, 474, 379, 40, 7, fill, rim, 3);
        bar(43, 469, 379, 30, 4, 0, rim, 1.25f);
        if (menu.dialog) dialog(data);
        else slots();
    }
};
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
        CardScreen screen(*view, pixels_.data(), w, h);
        screen.draw(frame.get());
        content_ = std::move(frame);
        last_ = view;
        width_ = w;
        height_ = h;
    }
    return pixels_.data();
}

} // namespace rac2::rc
