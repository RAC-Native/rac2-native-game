// Layout shared by the GS lists and the frozen-scene card/dialog painter.
// Coordinates are in the game's 512 x 416 space. Colours are RRGGBBAA,
// with GS alpha (0x80 is opaque).
#pragma once
#include "rc_menu_screen.h"
#include <cstdio>

namespace rac2::rc {

class MenuPainter {
  protected:
    explicit MenuPainter(const MenuView& view) : page(view) {}
    const MenuView& page;
    const bool remastered = hd_icons();
    const Icon* icon(uint8_t ch) const { return remastered && ch >= Dpad && ch <= Horizontal ? &button_icon(ch) : nullptr; }
    using Colour = uint32_t;
    static constexpr Colour rim = 0x70c0f055, fill = 0x002d4460, ice = 0x8ddeff80, white = 0xf0f0f080;
    static constexpr Colour text = 0xc3d9e180, accent = 0x86ccd980;

    struct Point {
        float x, y;
    };
    virtual void tri(Point a, Point b, Point c, Colour colour) = 0;
    virtual void glyph(unsigned char ch, float x, float y, float kx, float ky, Colour colour) = 0;
    void quad(Point a, Point b, Point c, Point d, Colour colour) {
        tri(a, b, c, colour);
        tri(a, c, d, colour);
    }
    void rect(float l, float t, float r, float b, Colour colour) { quad({l, t}, {r, t}, {r, b}, {l, b}, colour); }
    // The title's two triangular end caps also indicate a field which can change.
    void arrow(float x, float y, float dx, float dy, Colour colour) { tri({x + dx, y + dy}, {x - dy, y + dx}, {x + dy, y - dx}, colour); }
    // Keep the bevel sizes fixed. Grow only the straight runs.
    void bar(float l, float r, float y, float h, float cut, Colour inner, Colour edge, float w = 1.5f) {
        auto outline = [&](float inset, float bevel) {
            float a = l + inset, b = r - inset, t = y - h * .5f + inset, u = y + h * .5f - inset;
            return std::array<Point, 8>{
                {{a + bevel, t}, {b - bevel, t}, {b, t + bevel}, {b, u - bevel}, {b - bevel, u}, {a + bevel, u}, {a, u - bevel}, {a, t + bevel}}};
        };
        auto outer = outline(0, cut), mid = outline(w, std::max(0.f, cut - w * .58f));
        for (int i = 0; i < 8; ++i) {
            int j = (i + 1) % 8;
            if (edge) quad(outer[i], outer[j], mid[j], mid[i], edge);
            if (inner) tri({(l + r) * .5f, y}, mid[i], mid[j], inner);
        }
    }

    void panel_frame(bool title_plate, bool separator = true) {
        if (title_plate) {
            bar(118, 394, 26, 38, 12, fill, rim, 3);
            bar(124, 388, 26, 28, 8, 0, rim, 1);
            arrow(137, 25, 5, 0, ice);
            arrow(375, 25, -5, 0, ice);
        }
        // The small plate linking the header to the main panel.
        quad({198, 46}, {312, 46}, {323, 56}, {187, 56}, rim);
        bar(26, 486, 202, 296, 14, fill, rim, 3.5f);
        bar(32, 480, 202, 284, 10, 0, rim, 1.5f);
        // Keep the help separate from the scrolling part of the list.
        if (separator) rect(45, 309, 467, 310.5f, rim);
        quad({185, 350}, {327, 350}, {319, 358}, {193, 358}, rim);
        bar(38, 474, 379, 40, 7, fill, rim, 3);
        bar(43, 469, 379, 30, 4, 0, rim, 1.25f);
        quad({40, 399}, {472, 399}, {465, 405}, {47, 405}, rim);
    }

    float units(const std::string& str) const {
        float total = 0;
        for (unsigned char ch : str) total += page.font->metrics[ch].advance + 1;
        return std::max(1.f, total - 1);
    }
    void label(float x, float y, const std::string& str, float width, float scale, Colour colour, float align = 0) {
        const float len = units(str);
        const float kx = std::min(width / len, scale * .91f);
        x -= kx * len * align;
        for (unsigned char ch : str) {
            const auto m = page.font->metrics[ch];
            if (ch >= 128 && ch < 168) {
                // In the accent table the last byte is an x offset, not an advance.
                const auto mark = page.font->metrics[ch + 64];
                glyph(ch + 64, x + mark.advance * kx, y + (mark.offset - 8) * scale, kx, scale, colour);
            }
            if (ch != ' ' && m.advance > 0) glyph(ch, x, y + (m.offset - 8) * scale, kx, scale, ch < 32 ? 0x80808080 : colour);
            x += (m.advance + 1) * kx;
        }
    }
    void key(float x, float y, int ch, float scale = 1.f) {
        const auto* art = icon(ch);
        const float half = art ? art->width * .46f : 11.f;
        glyph(ch, x - half * scale, y - 8 * scale, .92f * scale, scale, 0x80808080);
    }
    void header() {
        const int index = page.selected + 1 - int(page.tabs);
        const int count = page.dialog ? 0 : int(page.lines.size()) - int(page.tabs);
        if (count < 2) {
            label(255, 24, page.title, 200, 1.27f, white, .5f);
            return;
        }
        char pos[32];
        std::snprintf(pos, sizeof(pos), "%02d / %02d", index, count);
        label(217, 24, page.title, 136, 1.24f, white, .5f);
        rect(294, 16, 295.5f, 33, rim);
        label(329, 24, pos, 58, 1, ice, .5f);
    }
    void help();
    void prompts();
};
} // namespace rac2::rc
