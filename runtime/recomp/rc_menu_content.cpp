#include "rc_menu_content.h"

#include <runtime/gs/gs_emu.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <utility>

namespace rac2::rc {

std::atomic<bool> menu_active{false};
std::atomic<uint32_t> menu_content_page{0}, menu_scene_request{0};

namespace {
std::mutex lock;
std::shared_ptr<const MenuContent> current, scene;

std::unique_ptr<MenuContent> pending;
uint32_t scene_due = 0;  // GS thread only
} // namespace

// Carry the request with this frame through the draw queue. The GS
// memory can still hold an older image while the GPU owns the scene.
uint32_t menu_scene_take() { return std::exchange(scene_due, 0); }

void menu_scene_publish(uint32_t generation, rac::gs::TexImage image) {
    if (!generation || image.w <= 0 || image.h <= 0 || image.px.size() != size_t(image.w) * image.h) return;
    auto frame = std::make_shared<MenuContent>();
    frame->page = generation;
    frame->width = image.w;
    frame->height = image.h;
    frame->pixels = std::move(image.px);
    std::lock_guard guard(lock);
    if (menu_scene_request.compare_exchange_strong(generation, 0)) scene = std::move(frame);
}

void menu_scene_clear() {
    std::lock_guard guard(lock);
    menu_scene_request.store(0);
    scene.reset();
    current.reset();
}

std::shared_ptr<const MenuContent> menu_scene_get(uint32_t generation) {
    std::lock_guard guard(lock);
    return scene && scene->page == generation ? scene : nullptr;
}

void menu_content_stop() {
    pending.reset();
    scene_due = 0;
    menu_scene_clear();
}

// Consume the two menu targets before they can reach the renderer. Only
// the glyphs of blocking questions leave this stage.
// In particular there is no framebuffer for the old page.
bool menu_content_draw(const rac2::gs::Gs& gs, const rac::gs::Primitive& p) {
    if (!menu_active.load(std::memory_order_relaxed)) return false;
    // Menu dimming starts here. The HD pass consumes the strips, so
    // this frame's display copy contains just the undimmed background.
    if (p.type == 6 && p.st.prim == 0x146 && (p.st.frame & 0x3f01ff) == 0x800f4 && p.v.size() == 2 && p.v[0].x <= 1 && p.v[1].y >= 400 &&
        gs.menu_background_uploaded())
        scene_due = menu_scene_request.load(std::memory_order_relaxed);
    const auto page = menu_content_page.load(std::memory_order_relaxed);
    if (!page || p.v.empty()) return true;
    if (!pending || pending->page != page) {
        pending = std::make_unique<MenuContent>();
        pending->page = page;
    }
    auto& out = *pending;
    if (p.type != 3 || (p.st.prim & ~8u) != 0x154 || !p.tex || p.v.size() < 3) return true;
    const auto& tex = *p.tex;
    if (tex.w == 256 && tex.h == 128) {
        // A glyph is two triangles. Runs can be batched by the GS.
        for (size_t i = 0; i + 2 < p.v.size(); i += 3) {
            const auto& a = p.v[i];
            const float width = p.v[i + 1].u - a.u;
            if ((width == 16 || width == 24) && p.v[i + 2].v - a.v == 16 && a.u >= 0 && a.u + width <= 256 && a.v >= 0 && a.v <= 112)
                out.glyphs.push_back({a.x, a.y, (p.v[i + 1].x - a.x) / width, int(a.u), int(a.v), int(width),
                                      (uint32_t(a.a) << 24) | (uint32_t(a.r) << 16) | (uint32_t(a.g) << 8) | a.b});
        }
    }
    return true;
}

void menu_content_end() {
    if (!pending) return;
    auto frame = std::move(pending);
    if (frame->page != menu_content_page.load(std::memory_order_relaxed)) return;
    std::lock_guard guard(lock);
    if (current && frame->page == current->page && current->glyphs == frame->glyphs) return;
    current = std::move(frame);
}

std::shared_ptr<const MenuContent> menu_content_get(uint32_t page) {
    std::lock_guard guard(lock);
    return current && current->page == page ? current : nullptr;
}

} // namespace rac2::rc
