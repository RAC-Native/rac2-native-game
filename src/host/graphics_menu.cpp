// See graphics_menu.h.
#include "host/graphics_menu.h"

#include <runtime/kernel/ee_memory.h>

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>

// the font, embedded at build time (cmake/embed.cmake: Dear ImGui's misc/fonts/Roboto-Medium.ttf, Apache 2.0)
extern const unsigned char rac2_font_roboto[];
extern const std::size_t rac2_font_roboto_size;

namespace rac2::host {

namespace {

constexpr std::uint32_t kRamBytes = 32u << 20;
constexpr std::uint32_t kOne = 0x3f800000u;  // 1.0f, an item's alpha
// the Options list's text ids, in order (graphics_menu.h)
constexpr std::uint32_t kOptionIds[8] = {0x2d93, 0x2d94, 0x2d95, 0x2d61, 0x2d97, 0x2d98, 0x2d99, 0x2d9b};
// where the menu's current page is looked for: the game's globals (level 0's 0x1fec54, level 13's 0x1ff754)
constexpr std::uint32_t kGlobalsLo = 0x180000, kGlobalsHi = 0x240000;

ImFont* g_font = nullptr;

std::uint32_t rd(std::uint32_t addr) {
    if (ee_detail::g_ram == nullptr || addr >= kRamBytes - 4 || (addr & 3) != 0) return 0;
    std::uint32_t v;
    std::memcpy(&v, ee_detail::g_ram + addr, 4);
    return v;
}

bool list_at(std::uint32_t a) {
    for (int k = 0; k < 8; ++k)
        if (rd(a + k * 0x14u) != kOne || rd(a + k * 0x14u + 4) != kOptionIds[k]) return false;
    return true;
}

// the page's buttons, the game's way (a dark disc, the symbol in its colour)
enum class Icon { kCross, kSquare, kTriangle, kCircle };

// ---- The options: a row each, on its page ----
// A page holds up to kRowsPerPage rows (the panel's room above the description). A new option: a Settings field (and
// its key in settings.cpp), then a row here; main.cpp applies it.
constexpr int kRowsPerPage = 5;
const char* const kPages[] = {"Display", "Picture"};
constexpr int kPageCount = 2;

const char* const kScales[] = {"1x  (640\xc3\x97" "448)", "2x  (1280\xc3\x97" "896)", "3x  (1920\xc3\x97" "1344)", "4x  (2560\xc3\x97" "1792)",
                               "5x  (3200\xc3\x97" "2240, 4K)"};
const char* const kAa[] = {"Off", "FXAA"};
const char* const kOnOff[] = {"Off", "On"};
const char* const kScreens[] = {"Auto", "4:3"};
const char* const kHuds[] = {"4:3", "16:9", "21:9", "Fit Screen"};
const char* const kDisplays[] = {"Window", "Full Screen"};
const char* const kCaps[] = {"30", "60", "120", "144", "240", "Unlimited"};

struct Option {
    int page;
    const char* label;
    int Settings::*field;
    int lo, hi;
    const char* const* values;  // values[v - lo]
    const char* about;
};
const Option kOptions[] = {
    {0, "Display", &Settings::fullscreen, 0, 1, kDisplays, "The game in a window, or full screen on the window's display (F11 too)."},
    {0, "Screen", &Settings::screen, 0, 1, kScreens,
     "Auto: the picture takes the window's shape, and wide windows see more of the world at the sides. 4:3: the original picture, with bars at the sides."},
    {0, "V-Sync", &Settings::vsync, 0, 1, kOnOff,
     "On: each frame waits for the display's refresh (no tearing). Off: shown at once (less delay, may tear)."},
    {0, "Frame Rate Cap", &Settings::fps_cap, 0, 5, kCaps,
     "The window's frames a second at most, with V-Sync off. With V-Sync on the display sets the pace (the game runs on its refresh at 60, 120 and 240 Hz) and only 30 applies."},
    {0, "Vibration", &Settings::vibration, 0, 1, kOnOff, "The gamepad's rumble, as the game asks for it."},
    {1, "Resolution", &Settings::scale, 1, Settings::kMaxScale, kScales,
     "Draws the game at a multiple of the PS2's resolution: sharper, heavier on the GPU. Above the window's size it also smooths the edges. 5x covers 4K."},
    {1, "Anti-aliasing", &Settings::aa, 0, 1, kAa, "Smooths the jagged edges of the picture (FXAA)."},
    {1, "HUD", &Settings::hud, 0, 3, kHuds,
     "How wide the HUD spreads in a wide picture: its side elements at the edges of a box of this shape. 4:3: as the original."},
};
constexpr int kOptionCount = static_cast<int>(sizeof kOptions / sizeof kOptions[0]);
static_assert(kOptionCount <= 32, "GraphicsMenu::kMaxOptions");

// a value the window's picture (`aspect`) shows differently from the others (the rows step over the rest)
bool supported(const Option& o, int v, float aspect) {
    if (o.field == &Settings::hud) return Settings::hud_supported(v, aspect);
    return true;
}
// the next value from `v` the picture supports, `d` (+1 / -1) at a time; round: past the ends to the other; v when none
int next_value(const Option& o, int v, int d, bool round, float aspect) {
    for (int n = v + d;; n += d) {
        if (n > o.hi || n < o.lo) {
            if (!round) return v;
            n = n > o.hi ? o.lo : o.hi;
        }
        if (n == v) return v;
        if (supported(o, n, aspect)) return n;
    }
}

// the option of a page's row (-1: none), the rows on a page
int option_at(int page, int row) {
    for (int i = 0, n = 0; i < kOptionCount; ++i)
        if (kOptions[i].page == page && n++ == row) return i;
    return -1;
}
int rows_on(int page) {
    int n = 0;
    for (const Option& o : kOptions) n += o.page == page;
    return n;
}

}  // namespace

void GraphicsMenu::load_font() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->AddFontDefault();  // (the debug overlay's, first: the default)
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    cfg.RasterizerDensity = 2.0f;  // (drawn large on a Retina screen)
    g_font = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(rac2_font_roboto), static_cast<int>(rac2_font_roboto_size), 40.0f, &cfg);
}

bool GraphicsMenu::find_list() {
    list_ = options_page_ = current_ = candidate_ = 0;
    candidate_n_ = 0;
    links_.clear();
    if (ee_detail::g_ram == nullptr) return false;
    for (std::uint32_t a = 0x100000; a < 0x800000; a += 4) {
        if (rd(a + 4) != kOptionIds[0] || !list_at(a)) continue;
        // an item's page (Subtitles'), its parent the Options page
        const std::uint32_t page = rd(a + 6 * 0x14u + 0xc);
        const std::uint32_t options = page != 0 ? rd(page + 0xe0) : 0;
        if (options < 0x100000 || options >= kRamBytes) continue;
        list_ = a;
        options_page_ = options;
        for (std::uint32_t g = kGlobalsLo; g < kGlobalsHi; g += 4)
            if (rd(g) == options) links_.push_back(g);
        return true;
    }
    return false;
}

bool GraphicsMenu::options_shown() {
    if (list_ == 0 || !list_at(list_)) {  // (a level's load replaced it)
        list_ = 0;
        if (scan_wait_ > 0) {
            --scan_wait_;
            return false;
        }
        scan_wait_ = 60;
        if (!find_list()) return false;
    }
    if (current_ != 0) return rd(current_) == options_page_;
    // not known yet: a word of the globals that holds the Options page, did not when the list was found and keeps it
    // 10 vsyncs (the page asked for, the word before it, holds it a moment)
    std::uint32_t found = 0;
    for (std::uint32_t g = kGlobalsLo; g < kGlobalsHi && found == 0; g += 4)
        if (rd(g) == options_page_ && std::find(links_.begin(), links_.end(), g) == links_.end()) found = g;
    if (found != 0 && found == candidate_) {
        if (++candidate_n_ >= 10) current_ = found;
    } else {
        candidate_ = found;
        candidate_n_ = 0;
    }
    return current_ != 0;
}

rc::PadState GraphicsMenu::filter(const rc::PadState& in) {
    const bool shown = options_shown();
    // the d-pad's bits, the left stick's too, for the page's moves
    std::uint16_t b = in.buttons;
    if (in.ly < 0x40) b |= rc::kPadUp;
    if (in.ly > 0xc0) b |= rc::kPadDown;
    if (in.lx < 0x40) b |= rc::kPadLeft;
    if (in.lx > 0xc0) b |= rc::kPadRight;
    const std::uint16_t pressed = b & ~prev_;
    prev_ = b;
    rc::PadState out = in;
    if (!shown) open_ = false;
    if (open_) {
        if (pressed & (rc::kPadTriangle | rc::kPadCircle)) {
            open_ = false;
            held_mask_ = in.buttons;  // (the game does not get the button that closed the page)
        } else if (pressed & (rc::kPadL1 | rc::kPadR1)) {  // (the pages, round)
            page_ = (page_ + ((pressed & rc::kPadR1) ? 1 : kPageCount - 1)) % kPageCount;
            row_ = 0;
        } else if (pressed & rc::kPadUp) {
            row_ = std::max(row_ - 1, 0);
        } else if (pressed & rc::kPadDown) {
            row_ = std::min(row_ + 1, rows_on(page_) - 1);
        } else if (const int opt = option_at(page_, row_); opt >= 0) {
            if (pressed & rc::kPadLeft) step_[opt] = -1;
            else if (pressed & rc::kPadRight) step_[opt] = 1;
            else if (pressed & rc::kPadCross) step_[opt] = 100;  // (the next value, round)
        }
        out.buttons = 0;
        out.lx = out.ly = out.rx = out.ry = 0x80;
    } else if (shown) {
        if (pressed & rc::kPadSquare) {
            open_ = true;
            row_ = 0;  // (the page last shown kept)
        }
        out.buttons &= static_cast<std::uint16_t>(~rc::kPadSquare);
    }
    held_mask_ &= in.buttons;
    out.buttons &= static_cast<std::uint16_t>(~held_mask_);
    std::lock_guard<std::mutex> lock(m_);
    shown_ = open_ ? Shown::kPage : shown ? Shown::kButton : Shown::kNone;
    shown_page_ = page_;
    shown_row_ = row_;
    return out;
}

bool GraphicsMenu::draw(float aspect) {
    // the player's changes
    bool changed = false;
    for (int i = 0; i < kOptionCount; ++i) {
        const int s = step_[i].exchange(0);
        if (s == 0) continue;
        const Option& o = kOptions[i];
        int& v = settings_.*o.field;
        const int n = s == 100 ? next_value(o, v, 1, true, aspect) : next_value(o, v, s, false, aspect);
        changed |= n != v;
        v = n;
    }

    Shown shown;
    int page, row;
    {
        std::lock_guard<std::mutex> lock(m_);
        shown = shown_;
        page = shown_page_;
        row = shown_row_;
    }
    if (shown == Shown::kNone) return changed;

    // the game's 640 x 448 in the window (the picture's box: the renderer's; the page's, 4:3 at its centre)
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    float bw = disp.x, bh = disp.y;
    if (bw / bh > aspect) bw = bh * aspect;
    else bh = bw / aspect;
    if (shown == Shown::kPage) bw = std::min(bw, bh * (4.0f / 3.0f));
    const float bx = (disp.x - bw) * 0.5f, by = (disp.y - bh) * 0.5f, sx = bw / 640.0f, sy = bh / 448.0f;
    auto g = [&](float x, float y) { return ImVec2(bx + x * sx, by + y * sy); };
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* font = g_font != nullptr ? g_font : ImGui::GetFont();
    const float text_size = 17.0f * sy;

    // the game's colours: deep blue glass, light blue rims, white text
    const ImU32 kFill = IM_COL32(16, 52, 92, 200), kRim = IM_COL32(110, 190, 240, 255), kText = IM_COL32(232, 242, 250, 255);
    const ImU32 kRowFill = IM_COL32(14, 44, 80, 190), kRowRim = IM_COL32(86, 160, 214, 255);
    const ImU32 kSelFill = IM_COL32(52, 112, 168, 220), kSelRim = IM_COL32(255, 255, 255, 255);
    auto panel = [&](float x0, float y0, float x1, float y1, float c, ImU32 fill, ImU32 rim, float thick) {
        const ImVec2 a = g(x0, y0), b = g(x1, y1);
        const float cx = c * sx, cy = c * sy;
        const ImVec2 pts[8] = {{a.x + cx, a.y}, {b.x - cx, a.y}, {b.x, a.y + cy}, {b.x, b.y - cy},
                               {b.x - cx, b.y}, {a.x + cx, b.y}, {a.x, b.y - cy}, {a.x, a.y + cy}};
        dl->AddConvexPolyFilled(pts, 8, fill);
        dl->AddPolyline(pts, 8, rim, ImDrawFlags_Closed, thick * sy);
    };
    auto text = [&](float x, float y, const char* s, ImU32 col, float size, int align) {  // align: -1 left, 0 centre, 1 right; y: the centre
        const ImVec2 sz = font->CalcTextSizeA(size, FLT_MAX, 0.0f, s);
        ImVec2 p = g(x, y);
        p.x -= align < 0 ? 0.0f : align == 0 ? sz.x * 0.5f : sz.x;
        p.y -= sz.y * 0.5f;
        dl->AddText(font, size, p, col, s);
    };
    auto icon = [&](float x, float y, Icon k) {  // centred at (x, y)
        const ImVec2 c = g(x, y);
        const float r = 8.0f * sy;
        dl->AddCircleFilled(c, r, IM_COL32(28, 34, 48, 255));
        dl->AddCircle(c, r, IM_COL32(170, 180, 196, 255), 0, 1.0f * sy);
        const float s = r * 0.5f, t = 1.6f * sy;
        switch (k) {
        case Icon::kCross:
            dl->AddLine({c.x - s, c.y - s}, {c.x + s, c.y + s}, IM_COL32(124, 172, 238, 255), t);
            dl->AddLine({c.x - s, c.y + s}, {c.x + s, c.y - s}, IM_COL32(124, 172, 238, 255), t);
            break;
        case Icon::kSquare: dl->AddRect({c.x - s, c.y - s}, {c.x + s, c.y + s}, IM_COL32(240, 128, 220, 255), 0.0f, 0, t); break;
        case Icon::kTriangle:
            dl->AddTriangle({c.x, c.y - s * 1.1f}, {c.x + s * 1.05f, c.y + s * 0.75f}, {c.x - s * 1.05f, c.y + s * 0.75f},
                            IM_COL32(70, 220, 160, 255), t);
            break;
        case Icon::kCircle: dl->AddCircle(c, s, IM_COL32(240, 96, 96, 255), 0, t); break;
        }
    };
    auto arrow = [&](float x, float y, float dir, float size, ImU32 col) {  // a small triangle pointing left (-1) or right (1)
        dl->AddTriangleFilled(g(x + dir * size, y), g(x, y - size * 0.8f), g(x, y + size * 0.8f), col);
    };

    if (shown == Shown::kButton) {
        // under the Options screen's panels: its own small one
        panel(250, 396, 390, 426, 7, kFill, kRim, 1.5f);
        icon(282, 411, Icon::kSquare);
        text(298, 411, "Graphics", kText, text_size, -1);
        return changed;
    }

    // the page: the game's picture dimmed, a title, the settings, their description, the buttons
    dl->AddRectFilled(ImVec2(0, 0), disp, IM_COL32(0, 8, 20, 205));
    panel(200, 24, 440, 54, 8, kFill, kRim, 1.5f);
    arrow(196, 39, -1, 9, kRim);
    arrow(444, 39, 1, 9, kRim);
    {
        char title[64];
        std::snprintf(title, sizeof title, "Graphics: %s", kPages[page]);
        text(320, 39, title, kText, 19.0f * sy, 0);
    }
    panel(110, 64, 530, 330, 14, kFill, kRim, 2.0f);

    struct Row {
        const char* label;
        const char* value;
        bool at_lo, at_hi;
        const char* about;
    };
    Row rows[kRowsPerPage] = {};
    const int nrows = std::min(rows_on(page), kRowsPerPage);
    for (int i = 0; i < nrows; ++i) {
        const Option& o = kOptions[option_at(page, i)];
        const int v = std::clamp(settings_.*o.field, o.lo, o.hi);
        rows[i] = {o.label, o.values[v - o.lo], next_value(o, v, -1, false, aspect) == v, next_value(o, v, 1, false, aspect) == v, o.about};
    }
    row = std::clamp(row, 0, nrows - 1);
    for (int i = 0; i < nrows; ++i) {
        const float y0 = 78.0f + static_cast<float>(i) * 34.0f, yc = y0 + 15.0f;
        const bool sel = i == row;
        panel(132, y0, 508, y0 + 30, 8, sel ? kSelFill : kRowFill, sel ? kSelRim : kRowRim, sel ? 2.0f : 1.2f);
        text(150, yc, rows[i].label, kText, text_size, -1);
        text(474, yc, rows[i].value, sel ? IM_COL32(255, 220, 120, 255) : kText, text_size, 1);
        if (sel) {
            const float w = font->CalcTextSizeA(text_size, FLT_MAX, 0.0f, rows[i].value).x / sx;
            if (!rows[i].at_lo) arrow(474 - w - 10, yc, -1, 6, kSelRim);
            if (!rows[i].at_hi) arrow(484, yc, 1, 6, kSelRim);
        }
    }
    // the selected row's description, wrapped in the panel
    {
        const ImVec2 p = g(140, 254);
        dl->AddText(font, 15.0f * sy, p, kText, rows[row].about, nullptr, 360.0f * sx);
    }
    panel(160, 342, 480, 404, 10, kFill, kRim, 1.5f);
    icon(198, 359, Icon::kCross);
    text(212, 359, "Change", kText, text_size, -1);
    icon(198, 386, Icon::kTriangle);
    text(212, 386, "Back", kText, text_size, -1);
    text(330, 372, "L1 / R1  Pages", kText, text_size, -1);
    return changed;
}

}  // namespace rac2::host
