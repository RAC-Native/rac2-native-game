// Synthetic GS packets, no window or game data.
#include <runtime/gs/gs_emu.h>
#include <runtime/gs/menu_observer.h>
#include <runtime/recomp/rc_menu_content.h>
#include <runtime/recomp/rc_menu_paint.h>
#include <runtime/recomp/rc_menu_screen.h>
#include <runtime/recomp/rc_font.h>
#include <runtime/recomp/rc_intro.h>
#include <runtime/recomp/rc_pad.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

// No VU0 code is needed for synthetic 2D packets.
namespace rac2::vu0 {
void register_generated_programs() {}
}

int weapon_menu_tests();
int main() {
    using namespace rac2::rc;
    int failed = 0;
    auto check = [&](bool ok, const char* message) {
        if (!ok) {
            std::fprintf(stderr, "FAIL %s\n", message);
            ++failed;
        }
    };
    rac2::gs::Gs gs;
    int submitted = 0;
    int ui_starts = 0;
    gs.set_primitive_sink([&](rac::gs::Primitive& packet) {
        ++submitted;
        if (packet.marks & rac2::gs::marks::kUiStart) ++ui_starts;
    });
    rac2::gs::set_menu_observer(menu_content_draw);
    rac::gs::Primitive strip;
    strip.type = 6;
    strip.st.frame = 0x800f4;
    strip.st.prim = 0x146;
    strip.v = {{0, 0}, {32, 416}};
    gs.emit_2d(strip);
    check(submitted == 1 && ui_starts == 0, "A dimming strip without a background must stay at the original scale");

    menu_scene_request = 1;
    menu_active = true;
    gs.emit_2d(strip);
    check(submitted == 1, "The MRP reader leaked a strip before the first page");
    check(!menu_scene_get(1), "Read the replica before the frame was drawn");
    check(!menu_scene_take(), "Dimming before the upload captured the old HUD");
    gs.parsed_reg(0x50, 0x01081e8000000000ull);
    gs.parsed_reg(0x52, (416ull << 32) | 512);
    gs.parsed_reg(0x53, 0);
    gs.emit_2d(strip);
    check(submitted == 2 && ui_starts == 1, "The first uploaded strip must start a native UI pass");
    check(menu_scene_take() == 1 && !menu_scene_take(), "Expected one capture request");
    rac::gs::TexImage scene;
    scene.w = 1920;
    scene.h = 1080;
    scene.px.resize(scene.w * scene.h, 0xff123456);
    menu_scene_publish(1, {});
    check(menu_scene_request == 1, "A skipped display lost the request");
    menu_scene_publish(2, scene);
    check(!menu_scene_get(2), "Accepted the wrong generation");
    menu_scene_publish(1, scene);
    auto frozen = menu_scene_get(1);
    check(frozen && frozen->width == scene.w && frozen->height == scene.h && frozen->pixels == scene.px, "Lost display pixels");
    gs.emit_2d(strip);
    check(submitted == 3, "The game must keep dimming subsequent background uploads");
    check(!menu_scene_take(), "Repeated the capture during pause");
    check(menu_scene_get(2) == nullptr, "A new menu reused the previous scene");
    strip.st.frame = 0x1080000;
    gs.emit_2d(strip);
    check(submitted == 4 && ui_starts == 2, "A reused packet leaked the UI flag to another target");

    menu_content_page = 22;
    strip.st.frame = 0x800f4;
    strip.st.prim = 0x106;
    gs.emit_2d(strip);
    menu_content_end();
    auto page = menu_content_get(22);
    check(page && page->pixels.empty(), "Legacy chrome reached the page");
    check(submitted == 4, "Legacy chrome reached the renderer");

    auto preview = std::make_shared<rac::gs::TexImage>();
    preview->w = preview->h = 256;
    preview->px.resize(256 * 256, 0x80123456);
    rac::gs::Primitive quad;
    quad.type = 3;
    quad.st.frame = 0x800f4;
    quad.st.prim = 0x154;
    quad.tex = preview;
    quad.v.resize(3);
    quad.v[1].u = quad.v[2].v = 256;
    gs.emit_2d(quad);
    menu_content_end();
    page = menu_content_get(22);
    check(page && page->pixels.empty() && page->glyphs.empty(), "A preview entered the dialog text");

    auto font = std::make_shared<rac::gs::TexImage>();
    font->w = 256;
    font->h = 128;
    quad.tex = font;
    quad.st.prim = 0x15c;
    quad.v[1].u = quad.v[2].v = 16;
    gs.emit_2d(quad);
    menu_content_page = 23;
    menu_content_end();
    check(!menu_content_get(23), "An in-flight packet leaked into a different page");
    gs.emit_2d(quad);
    menu_content_end();
    page = menu_content_get(23);
    check(page && page->glyphs.size() == 1 && page->pixels.empty(), "A label should produce only a glyph");
    menu_active = false;
    menu_content_page = 0;
    gs.emit_2d(strip);
    check(submitted == 5, "Classic rendering did not resume");
    rac2::gs::set_menu_observer(nullptr);
    menu_content_stop();
    {  // the 2D in a 16:9 picture (issue 62): what is narrowed, and the space battles' HUD
        rac2::gs::set_hud_squeeze(4.f / 3);
        rac2::gs::Gs wide;
        float lo = 0, hi = 0;
        wide.set_primitive_sink([&](rac::gs::Primitive& packet) { lo = packet.v[0].x, hi = packet.v[1].x; });
        auto draw = [&](float x0, float y0, float x1, float y1, uint64_t tex0) {
            rac::gs::Primitive sprite;
            sprite.type = 6;
            sprite.st.frame = 0x80000;                           // 512 wide, at block 0
            sprite.st.zbuf = 0x0100008cull;                      // 24-bit depth at block 0x1180
            sprite.st.scissor = 511ull << 16 | 415ull << 48;
            sprite.st.prim = tex0 ? 0x116 : 0x106;
            sprite.st.tex0 = tex0;
            sprite.v = {{x0, y0}, {x1, y1}};
            wide.emit_2d(sprite);
        };
        auto at = [&](float a, float b) { return std::abs(lo - a) < .01f && std::abs(hi - b) < .01f; };
        auto tex0 = [](uint64_t block, uint64_t width, uint64_t format, uint64_t size) { return block | width << 14 | format << 20 | size << 26 | size << 30; };
        const uint64_t bolt = tex0(0x17d0, 1, 0x1b, 5);
        draw(441, 0, 473, 31, bolt);
        check(at(394.75f, 418.75f), "A texture in the depth buffer's high byte was left stretched");
        draw(441, 0, 473, 31, tex0(0x17d0, 1, 0x1, 5));
        check(at(441, 473), "The depth buffer read as a texture was narrowed");
        draw(100, 0, 200, 31, tex0(0, 8, 0x1b, 9));
        check(at(100, 200), "The frame's alpha read as a texture was narrowed");
        rac2::gs::set_hud_widen(4.f / 3);
        wide.set_hud_side(4);
        draw(12, 50, 137, 90, 0);
        check(at(9, 102.75f), "The mines' box did not go to its side");
        draw(12, 20, 137, 60, 0);
        check(at(9, 102.75f), "The ships' box did not go to its side");
        draw(200, 50, 312, 90, 0);
        check(at(214, 298), "The middle of the space battles' HUD moved");
        draw(12, 150, 137, 200, 0);
        check(at(73, 166.75f), "The space battles' middle rows moved");
        rac2::gs::set_hud_widen(1);
        rac2::gs::set_hud_squeeze(1);
    }
    // A combining mark's signed x offset must not move the base or the next letter.
    struct Probe final : MenuPainter {
        explicit Probe(const MenuView& view) : MenuPainter(view) {}
        using MenuPainter::label;
        std::vector<Point> positions;
        void tri(Point, Point, Point, Colour) override {}
        void glyph(unsigned char, float x, float y, float, float, Colour) override { positions.push_back({x, y}); }
    };
    MenuView view;
    auto metrics = std::make_shared<MenuFont>();
    metrics->metrics[0x95] = {208, 112, 0, 6};
    metrics->metrics[0xd5] = {16, 112, 0, -2};
    metrics->metrics['g'] = {96, 32, 0, 10};
    view.font = metrics;
    Probe probe(view);
    probe.label(10, 30, "\x95g", 100, 1, 0);
    const auto& pos = probe.positions;
    check(pos.size() == 3 && pos[0].x < pos[1].x && pos[1].x == 10 && pos[2].x > 16 && pos[2].y == pos[1].y, "Accent displaced the baseline or advance");
    // The font is compiled into both hosts. Check the actual rasterizer
    // and both PS2 sheet signatures without shipping game textures.
    for (int height : {480, 720, 1080, 1440, 2160, 4320}) {
        auto atlas = font_atlas(height);
        check(atlas && atlas == font_atlas(height), "No reusable Oozla atlas");
        if (!atlas) continue;
        int cell = 16 * atlas->scale, stride = cell * 16;
        check(atlas->alpha.size() == size_t(stride * 8 * cell), "Wrong atlas size");
        auto ink = [&](int x, int y) {
            for (int i = 0; i < cell; ++i) {
                auto p = atlas->alpha.begin() + (y * cell + i) * stride + x * cell;
                if (*std::max_element(p, p + cell) > 0) return true;
            }
            return false;
        };
        constexpr int count[] = {13, 13, 13, 13, 14, 16, 0, 16};
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 16; ++x)
                check(ink(x, y) == (x < count[y] || (y == 6 && x == 12)), "Missing glyph or non-empty pad cell");
    }
    auto source = std::make_shared<rac::gs::TexImage>();
    source->w = 256;
    source->h = 128;
    source->px.resize(256 * 128);
    std::optional<rac::gs::Primitive> fallback;
    auto replace = [&](auto& packet) { return font_packet(gs, packet, fallback); };
    quad.tex = source;
    check(!replace(quad) && quad.tex == source, "Replaced a 256x128 picture");
    auto signature = [&](std::array<unsigned, 5> rows) {
        int i = 0;
        for (int y : {3, 6, 22, 38, 72}) {
            unsigned mask = rows[i++];
            for (int x = 0; x < 13; ++x) source->px[y * 256 + x] = mask & (1u << x) ? 0x80808080 : 0;
        }
    };
    signature({0xff8, 0x1c0c, 0xc6c, 0xfc, 0xc0e});
    set_hd_icons(false);
    set_hd_fonts(false);
    check(!font_atlas(720) && !replace(quad), "Original font option ignored");
    set_hd_fonts(true);
    font_output_height(1080);
    quad.v[0].v = quad.v[1].v = 96;
    quad.v[2].v = 112;
    check(!replace(quad), "Replaced a disabled button");
    set_hd_icons(true);
    auto button = quad;
    check(replace(button) && button.tex->w == 768, "Standalone icon was not remastered");
    auto has_colour = [](const rac::gs::TexImage& tex, const Icon& icon) {
        const int s = tex.w / 256;
        for (int y = icon.v * s; y < (icon.v + 16) * s; ++y)
            for (int x = icon.u * s; x < (icon.u + icon.width) * s; ++x)
                if (tex.px[y * tex.w + x] >> 24) return true;
        return false;
    };
    for (int id = Dpad; id <= Horizontal; ++id)
        check(has_colour(*button.tex, button_icon(id)), "Missing button cell");
    check(binding_icon("Square") == Square && binding_icon("Left Stick") == StickL &&
          binding_icon("L3") == L3 && binding_icon("A") == NoButton, "Controller label mapping");
    set_hd_fonts(false);
    auto bitmap = quad;
    check(replace(bitmap) && bitmap.tex != button.tex, "Button depends on HD Fonts");
    auto ligature = quad;
    for (auto& vertex : ligature.v) vertex.u += 192;
    check(!replace(ligature), "Replaced oe as a button");
    source->px[96 * 256 + 192] = 0x80808080;
    auto mixed = quad;
    mixed.v.resize(12);
    check(replace(mixed) && mixed.v.size() == 3 && has_colour(*mixed.tex, button_icon(Cross)), "No icon in bitmap list");
    check(fallback && fallback->tex == source && fallback->v.size() == 9, "Resampled original text");
    set_hd_fonts(true);
    set_hd_icons(false);
    auto classic = quad;
    classic.v.resize(12);
    check(replace(classic) && classic.v.size() == 9 && !has_colour(*classic.tex, button_icon(Cross)), "Button cache survived disabling");
    check(fallback && fallback->tex == source && fallback->v.size() == 3 && fallback->v[0].v == 96, "Resampled original icon");
    check(has_colour(*classic.tex, Icon{192, 96, 16, nullptr}), "Button row lost the oe ligature");
    set_hd_icons(true);
    quad.v[0].v = quad.v[1].v = 0;
    quad.v[2].v = 16;
    auto original = quad;
    check(replace(quad) && quad.tex->w == 768 && quad.v[2].v == 48, "Failed to replace label UVs");
    auto again = original;
    check(replace(again) && again.tex == quad.tex, "Rebuilt texture for unchanged size");
    signature({0x1c0e, 0x1806, 0x1866, 0x1fc, 0x1006});
    font_output_height(2160);
    check(replace(original) && original.tex->w == 1536 && quad.tex->w == 768, "Lost old texture on resize");
    signature({0x1c0f, 0x1807, 0x1877, 0x7fc, 0x1007});
    auto heavy = quad;
    heavy.tex = source;
    check(replace(heavy) && heavy.tex != original.tex, "Heavy face did not use its own offsets");
    // The ink in I should be one vertical stroke of H. Sample above
    // the crossbar and integrate coverage to include subpixel edges.
    for (const auto& page : {quad.tex, original.tex, heavy.tex}) {
        const int scale = page->w / 256;
        auto stroke = [&](int col) {
            int sum = 0;
            for (int x = 0; x < 16 * scale; ++x)
                sum += page->px[5 * scale * page->w + 16 * scale * col + x] >> 24;
            return sum;
        };
        const int h = stroke(7), i = stroke(8);
        check(i > 0 && std::abs(h - 2 * i) <= h / 10, "Capital I is wider or thinner than H's upright");
    }
    // Shaded and heavy receive a lower g quad. The top of the drawn
    // bowl must land at the same y as the adjacent lowercase a.
    auto top = [](const rac::gs::TexImage& sheet, int col) {
        const int cell = sheet.w / 16;
        for (int y = 0; y < cell; ++y)
            for (int x = 0; x < cell; ++x)
                if (sheet.px[(2 * cell + y) * sheet.w + col * cell + x] >> 24) return y;
        return -1;
    };
    check(top(*original.tex, 0) - top(*original.tex, 6) == 2 * 6, "Shaded g baseline drift");
    check(top(*heavy.tex, 0) - top(*heavy.tex, 6) == 3 * 6, "Heavy g baseline drift");
    {  // Intro Movies: Skip: the front end's own movies only
        IntroMovies m;
        check(m.own("front") && !m.own("level00"), "The movies before the first vsync");
        m.vsync(nullptr, kPadCross);
        m.vsync("front", kPadCross);  // (held since before the front end)
        m.vsync("front", kPadCross);
        m.vsync("front", 0);
        check(m.own("front"), "A button held as the front end loads took for a press");
        m.vsync("front", kPadCross);
        m.vsync("front", 0);
        check(!m.own("front"), "New Game's movie skipped");
        m.vsync("level01", 0);
        m.vsync("front", 0);
        check(m.own("front"), "Back to the title: its movies are its own again");
        // (after Quit Game the front end is the other image, "front2")
        m.vsync("level01", kPadCross);
        m.vsync("front2", kPadCross);
        m.vsync("front2", 0);
        check(m.own("front2"), "Quit Game: the title's movies play");
        m.vsync("front2", kPadCross);
        check(!m.own("front2"), "New Game's movie skipped after Quit Game");
    }
    {  // Save, Load and the messages: the scene in the shape of the game's picture, black bars around it
        MenuView page;
        page.font = metrics;
        page.lines.push_back({"", "", Action::Busy});
        menu_publish(page);
        rac::gs::TexImage plain;
        plain.w = 512;
        plain.h = 448;
        plain.px.assign(512 * 448, 0x00345678);
        menu_scene_publish(menu_scene_request, plain);
        MenuPicture picture;
        auto pixel = [&](int w, int h, float aspect, int x, int y) {
            const auto* px = picture.get(w, h, aspect);
            return px ? px[size_t(y) * w + x] : 0u;
        };
        constexpr uint32_t black = 0xff000000, lit = 0xff345678;
        check(pixel(1600, 900, 16.f / 9, 1, 1) == lit && pixel(1600, 900, 16.f / 9, 1598, 898) == lit, "The scene does not fill its window");
        check(pixel(1600, 900, 4.f / 3, 199, 1) == black && pixel(1600, 900, 4.f / 3, 201, 1) == lit && pixel(1600, 900, 4.f / 3, 1398, 1) == lit &&
                  pixel(1600, 900, 4.f / 3, 1401, 1) == black, "A 4:3 scene was stretched to a wide window");
        check(pixel(800, 700, 16.f / 9, 1, 100) == black && pixel(800, 700, 16.f / 9, 1, 128) == lit && pixel(800, 700, 16.f / 9, 1, 580) == black,
              "A wide scene was stretched to a taller window");
        menu_hide();
        check(!picture.get(1600, 900, 16.f / 9), "The menu's picture outlived it");
    }
    failed += weapon_menu_tests();
    if (!failed) std::puts("Menu packet tests passed");
    return failed != 0;
}
