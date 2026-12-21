// Synthetic GS packets, no window or game data.
#include <runtime/gs/gs_emu.h>
#include <runtime/gs/menu_observer.h>
#include <runtime/recomp/rc_menu_content.h>

#include <cstdio>

// No VU0 code is needed for synthetic 2D packets.
namespace rac2::vu0 {
void register_generated_programs() {}
}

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
    gs.set_primitive_sink([&](rac::gs::Primitive&) { ++submitted; });
    rac2::gs::set_menu_observer(menu_content_draw);
    rac::gs::Primitive strip;
    strip.type = 6;
    strip.st.frame = 0x800f4;
    strip.st.prim = 0x146;
    strip.v = {{0, 0}, {32, 416}};
    gs.emit_2d(strip);
    check(submitted == 1, "Classic packets must reach the renderer");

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
    check(!menu_scene_take(), "Repeated the capture during pause");
    check(menu_scene_get(2) == nullptr, "A new menu reused the previous scene");
    strip.st.frame = 0x1080000;
    gs.emit_2d(strip);
    check(submitted == 2, "Unrelated targets must pass through");

    menu_content_page = 22;
    strip.st.frame = 0x800f4;
    strip.st.prim = 0x106;
    gs.emit_2d(strip);
    menu_content_end();
    auto page = menu_content_get(22);
    check(page && page->pixels.empty(), "Legacy chrome reached the page");
    check(submitted == 2, "Legacy chrome reached the renderer");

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
    check(submitted == 3, "Classic rendering did not resume");
    rac2::gs::set_menu_observer(nullptr);
    menu_content_stop();
    if (!failed) std::puts("Menu packet tests passed");
    return failed != 0;
}
