#include "rc_menu_content.h"

#include <rac/gs/gs_raster.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace rac2::rc {

std::atomic<uint32_t> menu_content_page{0}, menu_scene_request{0};

namespace {
std::mutex lock;
std::shared_ptr<const MenuContent> current, scene;

// Keep the game's 3D previews, grid cells, icons, save details and their
// animated selections. Replay the foreground packets on a private surface.
// No readback from the window and no changes to the replica or its VRAM.
struct ContentPass {
    rac::gs::Gs target;
    uint32_t page = 0;
    int height = 416;
    rac::gs::Primitive part;
    std::shared_ptr<rac::gs::TexImage> preview;
    std::vector<MenuGlyph> glyphs;
};
std::unique_ptr<ContentPass> pass;
} // namespace

// The game re-uploads its frozen RGB picture at 0x1e80 before the
// black dimming strips. Read it once per menu, before the first strip.
// This works with either GS backend, without reading a GPU target.
void menu_scene_capture(const rac::gs::Gs& gs, const rac::gs::Primitive& p) {
    if (p.type != 6 || (p.st.frame & 0x3f01ff) != 0x800f4 || p.st.prim != 0x146 || p.v.size() != 2 || p.v[0].x > 1 || p.v[1].y < 400) return;
    const auto request = menu_scene_request.exchange(0);
    if (!request) return;
    auto frame = std::make_shared<MenuContent>();
    frame->page = request;
    frame->height = p.v[1].y > 430 ? 448 : 416;
    frame->pixels.resize(512 * frame->height);
    for (int j = 0; j < frame->height; ++j)
        gs.read_row(1, 0x1e80, 8, j, 0, 512, frame->pixels.data() + 512 * j);
    std::lock_guard guard(lock);
    scene = std::move(frame);
}

std::shared_ptr<const MenuContent> menu_scene_get(uint32_t generation) {
    std::lock_guard guard(lock);
    return scene && scene->page == generation ? scene : nullptr;
}

// Release the private depth buffers while the engine is still running.
void menu_content_stop() {
    if (pass) rac::gs::raster_forget(pass->target);
    pass.reset();
    std::lock_guard guard(lock);
    current.reset();
    scene.reset();
}

void menu_content_draw(const rac::gs::Primitive& p) {
    if (!menu_content_page.load(std::memory_order_relaxed) || p.type > 6 || p.v.empty()) return;
    constexpr uint32_t previewBlock = 0x1df * 32;
    const bool renderPreview = (p.st.frame & 0x3f01ff) == 0x401df;
    const bool samplePreview = (p.st.prim & 16) && (p.st.tex0 & 0xfffff) == (previewBlock | (4u << 14));
    if ((p.st.prim & 16) && !p.tex && !samplePreview) return;
    // The full-size copy of the scene and the empty margin strips are
    // separate sprite packets.
    if (p.type == 6 && p.v.size() == 2 && std::abs(p.v[1].y - p.v[0].y) > 370) return;
    if (!pass) pass = std::make_unique<ContentPass>();
    auto& dst = *pass;
    if (!dst.page) {
        dst.glyphs.clear();
        dst.height = 416;
        dst.page = menu_content_page.load(std::memory_order_relaxed);
        if (!dst.page) return;
        std::memset(dst.target.vram(), 0, 512 * 448 * 4);
    }
    if (!renderPreview && ((p.st.scissor >> 48) & 2047) > 430) dst.height = 448;
    // A modal message is made of pairs of triangles on the font sheet.
    // Keep the first corner of each glyph, including the actual button
    // prompts. Save and quit use different confirmation buttons.
    if (p.type == 3 && p.st.prim == 0x154 && p.tex && p.tex->w == 256 && p.tex->h == 128 && p.v.size() >= 3) {
        const auto& a = p.v[0];
        const float width = p.v[1].u - a.u;
        if ((width == 16 || width == 24) && p.v[2].v - a.v == 16 && a.u >= 0 && a.u + width <= 256 && a.v >= 0 && a.v <= 112)
            dst.glyphs.push_back({a.x, a.y, int(a.u), int(a.v), int(width)});
    }
    auto& part = dst.part;
    part.type = p.type;
    part.st = p.st;
    part.st.frame = renderPreview ? 0x401df : 8ull << 16;
    part.st.zbuf = 1ull << 32;
    part.st.test = (part.st.test & 0x3fff) | (3 << 16);
    // Missions render the picture into a 256-square surface before
    // sampling it in the page. Only the private pass has those pixels.
    if (samplePreview) {
        if (!dst.preview) {
            dst.preview = std::make_shared<rac::gs::TexImage>();
            dst.preview->w = dst.preview->h = 256;
            dst.preview->px.resize(256 * 256);
        }
        for (int j = 0; j < 256; ++j)
            dst.target.read_row(0, previewBlock, 4, j, 0, 256, dst.preview->px.data() + j * 256);
        part.tex = dst.preview;
    } else {
        part.tex = p.tex;
    }
    const auto stride = p.type == 3 ? 3u : p.v.size();
    part.v.resize(stride);
    for (size_t i = 0; i + stride <= p.v.size(); i += stride) {
        std::copy_n(p.v.begin() + i, stride, part.v.begin());
        rac::gs::raster(dst.target, part);
    }
}

void menu_content_end() {
    if (!pass || !pass->page) {
        if (menu_content_page.load(std::memory_order_relaxed)) {
            std::lock_guard guard(lock);
            current.reset();
        }
        return;
    }
    auto& dst = *pass;
    const uint32_t page = dst.page;
    dst.page = 0;
    if (page != menu_content_page.load(std::memory_order_relaxed)) return;
    auto frame = std::make_shared<MenuContent>();
    frame->page = page;
    frame->height = dst.height;
    frame->glyphs = dst.glyphs;
    frame->pixels.resize(512 * frame->height);
    for (int j = 0; j < frame->height; ++j)
        dst.target.read_row(0, 0, 8, j, 0, 512, frame->pixels.data() + 512 * j);
    std::lock_guard guard(lock);
    current = std::move(frame);
}

std::shared_ptr<const MenuContent> menu_content_get(uint32_t page) {
    std::lock_guard guard(lock);
    return current && current->page == page ? current : nullptr;
}

} // namespace rac2::rc
