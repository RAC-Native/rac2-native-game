// The GS on the GPU for the renderer's API, or headless on a given one (src/render/gs_renderer.h).
#include "render/gs_renderer.h"
#include "render/gs/gs_core.h"

#include <runtime/gs/gs_emu.h>
#include <runtime/mrp/chain_2d.h>
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/mrp_view.h>
#include <runtime/mrp/sun_look.h>
#include <runtime/mrp/texture_assets.h>
#include <runtime/mrp/tie_mrp.h>
#include <runtime/mrp/world_assets.h>
#include <runtime/vu/vu1.h>

#if RAC2_HAS_NATIVE_DRAW
#include "native/world_draw.h"
#if RAC2_MATERIALS
#include "native/materials.h"
#endif
#endif

#include "native/world_cast.h"

#include <rac/gs_gpu/gs_hooks.h>

#include <algorithm>
#include <mutex>
#include <utility>

#if RAC2_HAVE_D3D12
#include "render/d3d12/d3d12_renderer.h"
#endif

namespace rac2::render {

namespace {
// What the engine's GS core asks of rac2 (rac-engine src/rac/gs_gpu/gs_hooks.h): what rac2's own core read in place
struct Rac2GsHooks final : rac::gs_gpu::Hooks {
    rac::gs_gpu::PrimMarks marks(const gs::Primitive& p) override {
        rac::gs_gpu::PrimMarks m;
        m.moby = gs::moby(p), m.wide = gs::wide(p), m.sub = gs::sub(p), m.fx = gs::fx(p), m.fx_id = gs::fx_id(p);
        return m;
    }
#if RAC2_HAS_NATIVE_DRAW
#if RAC2_MATERIALS
    uint16_t moby_material(const gs::Primitive& p, const mrp::TieDraw* draw) override {
        if (!native::material_data()) return 0;
        const auto* part = draw ? draw->native.get() : nullptr;
        return native::material_slot(part && part->skin ? part->skin->o_class : -1, p.tex.get());
    }
#endif
    void scene_prepare(std::uint32_t id, const rac::gs_gpu::SceneTarget& t) override { native::scene_prepare(id, t); }
    void scene_draw(std::uint32_t id, const rac::gs_gpu::SceneTarget& t) override { native::scene_draw(id, t); }
    bool scene_z(std::uint32_t id, double& at_far, double& per_q) override { return native::scene_z(id, at_far, per_q); }
#endif
    bool look_view(std::uint32_t id, rac::gs_gpu::LookView& out) override {
        static_assert(mrp::kSunMark == rac::gs_gpu::kLookMark);
        mrp::SunFrame f;
        if (!mrp::sun_frame(id, f)) return false;
        native::world_cast_frame(id);
        mrp::g_look_near = f.near_z;
        const auto three = [](const float (&from)[3], float (&to)[3]) { std::copy(from, from + 3, to); };
        three(f.right, out.right), three(f.down, out.down), three(f.ahead, out.ahead), three(f.eye, out.eye), three(f.to, out.to), three(f.key, out.key);
        mrp::half_pixel(out.ahead, out.right, out.down, view_tan_x(), view_tan_y(), 416.0f);
        out.fog_near = f.fog_near, out.fog_far = f.fog_far, out.clear_near = f.clear_near, out.clear_far = f.clear_far;
        out.weight = f.weight, out.away = f.away;
        return true;
    }
    std::uint64_t program_hash(std::uint32_t page) override { return vu1::program_hash(page); }
    bool starts_ui_pass(const rac::gs::Primitive& p) override { return (p.marks & gs::marks::kUiStart) != 0; }
    // The game freezes this back buffer for the pause menu.
    bool preserve_scaled_store(std::uint32_t fbp) override { return fbp == 0x1e80; }
    float hud_squeeze() override { return gs::hud_squeeze(); }
    bool race_checking() override { return gs::g_race_check != nullptr; }
    void race_check(std::uint32_t lo, std::uint32_t hi, bool write, const char* what) override {
        if (gs::g_race_check != nullptr) gs::g_race_check(lo, hi, write, what);
    }
    int chain_2d_mode() override { return mrp::chain_2d_mode(); }
    int moby_draw_mode() override { return mrp::moby_draw_mode(); }
    bool texture_assets_start() override { return mrp::texture_assets_start(); }
    bool texture_assets_ready() override { return mrp::texture_assets_ready(); }
    bool world_native_on() override { return mrp::world_native_on(); }
    bool world_assets_start() override { return mrp::world_assets_start(); }
    float view_tan_x() override { return mrp::g_view_tan_x.load(std::memory_order_relaxed); }
    float view_tan_y() override { return mrp::g_view_tan_y.load(std::memory_order_relaxed); }
#if RAC_GS_GPU_MRP
    void tie_triangles(const mrp::TieDraw& d, std::uint32_t group, std::uint64_t xyoffset, bool flat, std::vector<gs::Vertex>& out) override {
        rac::gs_gpu::mrp::tie_triangles_rac2(d, group, xyoffset, flat, out);
    }
    bool tfrag_triangles(const mrp::TfragDraw& d, std::uint32_t group, std::uint64_t xyoff, bool flat, std::vector<gs::Vertex>& out,
                         std::vector<std::uint8_t>* adc) override {
        return rac::gs_gpu::mrp::tfrag_triangles_rac2(d, group, xyoff, flat, out, adc);
    }
    const std::vector<std::uint32_t>& tie_col(const mrp::TieDraw& d) override { return mrp::tie_col(d); }
    void moby_native_cpu(const mrp::TieDraw& d, std::vector<std::uint32_t>& mv, std::vector<std::uint32_t>& col) override {
        mrp::moby_native_cpu(d, mv, col);
    }
    const rac2::formats::Texture* texture_asset(std::uint64_t hash, int& mip, std::uint64_t& id) override { return mrp::texture_asset(hash, mip, id); }
    const rac2::formats::Texture* world_group_texture(const mrp::TieTemplate& t, std::uint32_t group, std::uint64_t& id) override {
        return mrp::world_group_texture(t, group, id);
    }
#endif
};
}  // namespace

std::unique_ptr<GsRenderer> make_gs_core(std::unique_ptr<GsDevice> device, std::string& error) {
    static Rac2GsHooks hooks;
    rac::gs_gpu::set_hooks(&hooks);
    gs::set_scene_marker(rac::gs_gpu::kScene);  // (a write to its register, only the host's: a native scene's, the sun's mark)
    return rac::gs_gpu::create_gs_core(std::move(device), error);
}

#if RAC2_HAVE_D3D12
// The core on Direct3D 12, whose device is the engine's own: it can draw the engine's world too, once it has started
static std::unique_ptr<GsRenderer> d3d12_core(std::unique_ptr<GsDevice> device, std::string& error) {
    std::unique_ptr<GsRenderer> core = make_gs_core(std::move(device), error);
#if RAC2_HAS_NATIVE_DRAW
    if (core != nullptr) native::scene_ready(nullptr);
#endif
    return core;
}
#endif

std::unique_ptr<GsRenderer> create_gpu_gs(Renderer& renderer, std::string& error) {
    switch (renderer.api()) {
    case Api::Vulkan:
#if RAC2_HAVE_VULKAN
        return create_vulkan_gs(renderer, error);
#else
        error = "this build has no Vulkan";
        return nullptr;
#endif
    case Api::Metal:
#ifdef __APPLE__
        return create_metal_gs(renderer, error);
#else
        error = "Metal is macOS's";
        return nullptr;
#endif
    case Api::D3D12:
#if RAC2_HAVE_D3D12
        {
            D3d12Context c;
            if (!d3d12_context(renderer, c)) {
                error = "not a Direct3D 12 renderer";
                return nullptr;
            }
            std::unique_ptr<GsDevice> device = create_d3d12_gs_device(c, error);
            return device ? d3d12_core(std::move(device), error) : nullptr;
        }
#else
        error = "this build has no Direct3D 12";
        return nullptr;
#endif
    }
    error = "unknown graphics API";
    return nullptr;
}

std::unique_ptr<GsRenderer> create_headless_gs(Api api, std::string& error) {
    switch (api) {
    case Api::Vulkan:
#if RAC2_HAVE_VULKAN
        return create_headless_vulkan_gs(error);
#else
        error = "this build has no Vulkan";
        return nullptr;
#endif
    case Api::Metal:
#ifdef __APPLE__
        return create_headless_metal_gs(error);
#else
        error = "Metal is macOS's";
        return nullptr;
#endif
    case Api::D3D12:
#if RAC2_HAVE_D3D12
        {
            static std::mutex queue_mutex;
            static D3d12Context c;  // (rac2-boot's one device, kept until the program ends)
            c.queue_mutex = &queue_mutex;
            std::string name;
            if (c.device == nullptr && !create_d3d12_device(c, name, error)) return nullptr;
            std::unique_ptr<GsDevice> device = create_d3d12_gs_device(c, error);
            return device ? d3d12_core(std::move(device), error) : nullptr;
        }
#else
        error = "this build has no Direct3D 12";
        return nullptr;
#endif
    }
    error = "unknown graphics API";
    return nullptr;
}

}  // namespace rac2::render
