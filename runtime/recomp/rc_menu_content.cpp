#include "rc_menu_content.h"

#include <rac/gs/gs_raster.h>
#include <runtime/gs/gs_emu.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <utility>

namespace rac2::rc {

std::atomic<bool> menu_active{false};
std::atomic<uint32_t> menu_content_page{0}, menu_scene_request{0}, menu_map_page{0};

namespace {
std::mutex lock;
std::shared_ptr<const MenuContent> current, scene;

std::unique_ptr<MenuContent> pending;
std::unique_ptr<rac::gs::Gs> model;
bool model_drawn = false;
int map_x = 0, map_y = 0;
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
    if (model) rac::gs::raster_forget(*model);
    model.reset();
    pending.reset();
    scene_due = 0;
    menu_scene_clear();
}

// Consume the two menu targets before they can reach the renderer. Only
// semantic text and the isolated object/planet texture leave this stage.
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
        model_drawn = false;
    }
    auto& out = *pending;
    // A map consists of a grid, clipped terrain and markers. Use only
    // these textures, transformed into the map's own local coordinates.
    const bool map = page == menu_map_page.load(std::memory_order_relaxed);
    if (map) {
        if (p.type == 6 && p.st.prim == 0x156 && p.tex && p.v.size() == 2 && p.v[1].u >= 512) {
            const auto clip = p.st.scissor;
            map_x = clip & 2047;
            map_y = (clip >> 32) & 2047;
            out.width = std::clamp(int((clip >> 16) & 2047) - map_x + 1, 1, 512);
            out.height = std::clamp(int((clip >> 48) & 2047) - map_y + 1, 1, 448);
        }
    }
    const bool terrain = map && p.tex &&
                         ((p.type == 6 && p.st.prim == 0x156 && p.v.size() == 2 && (p.v[1].u >= 512 || p.tex->w <= 64)) ||
                          (p.type == 3 && p.st.prim == 0x154 && p.tex->w == 64));
    if (terrain || (p.st.frame & 0x3f01ff) == 0x401df) {
        // The mission viewer renders into a separate 256-square target.
        if (!model) model = std::make_unique<rac::gs::Gs>();
        if (!terrain) out.width = out.height = 256;
        if (!model_drawn) std::memset(model->vram(), 0, terrain ? 512 * 448 * 4 : 256 * 256 * 4);
        model_drawn = true;
        auto part = p;
        part.st.frame = (terrain ? 8ull : 4ull) << 16;
        if (terrain) part.st.scissor = (uint64_t(out.width - 1) << 16) | (uint64_t(out.height - 1) << 48);
        part.st.zbuf = 1ull << 32;
        part.st.test = (part.st.test & 0x3fff) | (3 << 16);
        const size_t stride = p.type == 3 ? 3 : p.v.size();
        part.v.resize(stride);
        for (size_t i = 0; i + stride <= p.v.size(); i += stride) {
            std::copy_n(p.v.begin() + i, stride, part.v.begin());
            if (terrain)
                for (auto& vertex : part.v) {
                    vertex.x -= map_x;
                    vertex.y -= map_y;
                }
            rac::gs::raster(*model, part);
        }
        return true;
    }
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
    } else if (tex.w == 256 && tex.h == 256 && tex.px.size() >= 256 * 256 && p.v[1].u - p.v[0].u == 256 && p.v[2].v - p.v[0].v == 256) {
        out.width = out.height = 256;
        out.pixels.assign(tex.px.begin(), tex.px.begin() + 256 * 256);
    }
    return true;
}

void menu_content_end() {
    if (!pending) return;
    auto frame = std::move(pending);
    if (frame->page != menu_content_page.load(std::memory_order_relaxed)) return;
    if (model_drawn) {
        const bool map = frame->page == menu_map_page.load(std::memory_order_relaxed);
        frame->pixels.resize(frame->width * frame->height);
        for (int j = 0; j < frame->height; ++j) model->read_row(0, 0, map ? 8 : 4, j, 0, frame->width, frame->pixels.data() + frame->width * j);
    }
    std::lock_guard guard(lock);
    if (current && frame->page == current->page && current->width == frame->width && current->height == frame->height && current->glyphs == frame->glyphs &&
        current->pixels == frame->pixels)
        return;
    current = std::move(frame);
}

std::shared_ptr<const MenuContent> menu_content_get(uint32_t page) {
    std::lock_guard guard(lock);
    return current && current->page == page ? current : nullptr;
}

} // namespace rac2::rc
