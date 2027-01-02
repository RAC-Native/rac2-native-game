#include "rc_font.h"
#include "rc_icons.h"
#include <rac/gs/gs_replica.h>
#include "oozla_data.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <span>
#include <string_view>

// Use ImGui's pinned stb_truetype privately and only on our built-in data.
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <imstb_truetype.h>
#include "oozla_layout.h"

namespace rac2::rc {
namespace {
std::atomic<bool> enabled{true};
std::atomic<int> output_height{720};

// Rasterize once per output size bucket. Preserve the game's original UV
// layout and advances. The TTF's horizontal units already include the
// label routine's .91 scale, so undo it before the game scales the quad.
int density(int h) { return (std::clamp(h, 720, 4320) + 180) / 360; }

using Face = oozla::Style;

// The three game faces position the same letters differently. Compensate
// inside the cell so that the original packets keep their geometry.
int extra_offset(Face face, int row, int col) {
    if (face == Face::Label) return 0;
    const bool heavy = face == Face::Heavy;
    switch (row * 16 + col) {
        case 0x4b: case 0x54: case 0x55: return -1; // TM, apostrophe, hyphen
        case 0x50: return 1;                 // period
        case 0x5f: return heavy ? -2 : -1;   // quotation mark
        case 0x74: case 0x75: case 0x76: case 0x77: return heavy ? -2 : -1;
        case 0x7f: return heavy ? 2 : 1;
        default: return 0;
    }
}

std::shared_ptr<const FontAtlas> rasterize(int scale, Face face) {
    stbtt_fontinfo info{};
    if (!stbtt_InitFont(&info, oozla_ttf, 0)) return {};
    auto out = std::make_shared<FontAtlas>();
    out->scale = scale;
    const int stride = 256 * scale, cell = 16 * scale;
    out->alpha.resize(stride * 128 * scale);
    // The row at 96 shares its oe ligature with a separate set of pad icons.
    constexpr std::u32string_view rows[] = {
        U"ABCDEFGHIJKLM", U"NOPQRSTUVWXYZ", U"abcdefghijklm", U"nopqrstuvwxyz",
        U"0123456789/™-°", U".,?!'-():;+><¿¡\"", U"            œ", U"´`ˆ¨´`ˆ¨ÑñÇçIıß…"
    };
    // Compensate for vertical offsets already applied by the game. E.g.
    // the apostrophe quad starts seven units above the regular baseline.
    constexpr int punctuation[] = {-1, 1, 0, 0, -7, -3, 0, 0, 0, 0, -2, -2, -2, 0, 0, -7};
    std::vector<unsigned char> mask(cell * cell);
    for (int row = 0; row < 8; ++row) {
        for (int col = 0; col < int(rows[row].size()); ++col) {
            const auto code = rows[row][col];
            if (code == ' ') continue;
            if (oozla::letter(code)) {
                if (!oozla::draw(info, face, code, row == 7 && col == 12, mask.data(), scale)) return {};
                for (int y = 0; y < cell; ++y) {
                    auto* dst = &out->alpha[(row * cell + y) * stride + col * cell];
                    for (int i = 0; i < cell; ++i) dst[i] = (mask[y * cell + i] + 1) / 2;
                }
                continue;
            }
            const int glyph = stbtt_FindGlyphIndex(&info, int(code));
            if (!glyph) return {};
            float x = 0, baseline = 13;
            if (row == 4 && col == 11) baseline += 9;
            if (row == 5) baseline -= punctuation[col];
            if (row == 7) {
                if (col < 8) {
                    x = 1;
                    baseline = col < 4 ? 12 : 10.5f;
                } else if (col == 15) baseline += 2;
            }
            baseline -= extra_offset(face, row, col);
            const float sx = scale / 91.f, sy = scale / 100.f;
            // Keep the entire stroke in this cell, including descenders
            // and marks that would otherwise bleed into the next row.
            int left, top, right, bottom;
            stbtt_GetGlyphBitmapBox(&info, glyph, sx, sy, &left, &top, &right, &bottom);
            const int w = right - left, h = bottom - top;
            if (w <= 0 || h <= 0 || w > cell || h > cell) return {};
            const int dx = std::clamp(left + int(x * scale), 0, cell - w);
            const int dy = std::clamp(top + int(baseline * scale + .5f), 0, cell - h);
            stbtt_MakeGlyphBitmap(&info, mask.data(), w, h, w, sx, sy, glyph);
            for (int y = 0; y < h; ++y) {
                auto* dst = &out->alpha[(row * cell + dy + y) * stride + col * cell + dx];
                for (int i = 0; i < w; ++i) dst[i] = (mask[y * w + i] + 1) / 2;
            }
        }
    }
    return out;
}

} // namespace

void set_hd_fonts(bool on) { enabled.store(on, std::memory_order_relaxed); }
void font_output_height(int pixels) { output_height.store(pixels, std::memory_order_relaxed); }

std::shared_ptr<const FontAtlas> font_atlas(int height) {
    if (!enabled.load(std::memory_order_relaxed)) return {};
    static std::mutex lock;
    static std::shared_ptr<const FontAtlas> current;
    std::lock_guard guard(lock);
    if (!current || current->scale != density(height)) current = rasterize(density(height), Face::Label);
    return current;
}

static Face identify(std::span<const uint32_t> pixels) {
    if (pixels.size() != 256 * 128) return Face::Unknown;
    // The title, levels and movies relocate the sheet and quantize its
    // palette differently. Match ink across A, N, a and 0 in all three faces.
    auto ink = [&](int y) {
        unsigned mask = 0;
        for (int x = 0; x < 13; ++x) mask |= unsigned((pixels[256 * y + x] >> 24) > 35) << x;
        return mask;
    };
    const auto first = ink(3);
    if (first == 0xff8 && ink(6) == 0x1c0c && ink(22) == 0xc6c && ink(38) == 0xfc && ink(72) == 0xc0e) return Face::Label;
    if (first == 0x1c0e && ink(6) == 0x1806 && ink(22) == 0x1866 && ink(38) == 0x1fc && ink(72) == 0x1006) return Face::Shaded;
    if (first == 0x1c0f && ink(6) == 0x1807 && ink(22) == 0x1877 && ink(38) == 0x7fc && ink(72) == 0x1007) return Face::Heavy;
    return Face::Unknown;
}

bool font_packet(rac::gs::Gs& gs, rac::gs::Primitive& p, std::optional<rac::gs::Primitive>& bitmap) {
    bitmap.reset();
    if (p.vu || p.type != 3 || !p.tex || p.tex->w != 256 || p.tex->h != 128 || (p.st.prim & ~8u) != 0x154 ||
        p.v.size() < 3 || p.v.size() % 3) return false;
    const bool fonts = enabled.load(std::memory_order_relaxed), icons = hd_icons();
    if (!fonts && !icons) return false;
    auto is_button = [](const rac::gs::Vertex* tri) {
        const float u = std::min({tri[0].u, tri[1].u, tri[2].u});
        const float v = std::min({tri[0].v, tri[1].v, tri[2].v});
        return (v >= 96 && v < 112 && (u < 192 || u >= 208)) || (u >= 208 && v < 64);
    };
    const auto face = identify(p.tex->px);
    if (face == Face::Unknown) return false;
    size_t original_count = 0;
    if (fonts != icons) {
        for (size_t i = 0; i < p.v.size(); i += 3)
            if (is_button(p.v.data() + i) != icons) original_count += 3;
        if (original_count == p.v.size()) return false;
    }
    const int height = output_height.load(std::memory_order_relaxed);
    struct Cached {
        std::shared_ptr<const rac::gs::TexImage> sheet;
        bool fonts, icons;
    };
    static std::array<Cached, 3> sheets{};
    auto& cache = sheets[size_t(face)];
    const int scale = density(height);
    if (!cache.sheet || cache.sheet->w != scale * 256 || cache.fonts != fonts || cache.icons != icons) {
        auto image = std::make_shared<rac::gs::TexImage>();
        image->id = gs.new_tex_id();
        image->w = 256 * scale;
        image->h = 128 * scale;
        if (fonts) {
            const auto atlas = face == Face::Label ? font_atlas(height) : rasterize(scale, face);
            if (!atlas) return false;
            image->px.reserve(atlas->alpha.size());
            for (const auto a : atlas->alpha) image->px.push_back(0x808080 | (uint32_t(a) << 24));
        } else {
            image->px.resize(image->w * image->h);
        }
        if (icons) draw_icons(image->px, scale);
        cache = {std::move(image), fonts, icons};
    }
    // Keep the original texture and UVs for the disabled part of a mixed
    // list. Resampling those glyphs onto a larger sheet changes their edges.
    if (original_count) {
        bitmap.emplace(p);
        size_t hd = 0, original = 0;
        for (size_t i = 0; i < p.v.size(); i += 3) {
            const bool replace = is_button(p.v.data() + i) == icons;
            auto& dst = replace ? p.v : bitmap->v;
            auto& next = replace ? hd : original;
            for (int j = 0; j < 3; ++j) dst[next++] = p.v[i + j];
        }
        bitmap->v.resize(original);
        p.v.resize(hd);
    }
    p.tex = cache.sheet;
    p.st.clamp = 5; // clamp to the HD image, beyond GS REGION_CLAMP's 10-bit range
    // A native white text tint can double the brightness of coloured
    // icons. Keep fades and shadows, cap the multiplier at GS unity.
    if (icons) {
        for (size_t i = 0; i + 2 < p.v.size(); i += 3) {
            if (!is_button(p.v.data() + i)) continue;
            for (int j = 0; j < 3; ++j) {
                auto& v = p.v[i + j];
                const int peak = std::max({v.r, v.g, v.b});
                if (peak > 128) {
                    v.r = v.r * 128 / peak;
                    v.g = v.g * 128 / peak;
                    v.b = v.b * 128 / peak;
                }
            }
        }
    }
    for (auto& vertex : p.v) {
        vertex.u *= scale;
        vertex.v *= scale;
    }
    return true;
}
} // namespace rac2::rc
