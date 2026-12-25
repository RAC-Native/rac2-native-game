// The MRP's sun shadows and rays (docs/mrp-sun.md) on a headless Vulkan device: a plane, a box above it and a sky, the triangles a VU1
// program would kick, with the frame's mark (gs_hooks.h's kLookMark) after them. The shadow has to be where the sun puts it, the rays round
// the sun, and with both off the picture the same with and without the mark. sun_look_tests <a folder for the pictures>;
// tests/render/run_sun_look.sh builds and runs it (a software Vulkan device does).
#include "game/ovl/sun_zone.h"
#include "render/gs/gs_core.h"
#include "render/gs_renderer.h"
#include "render/vk/vk_context.h"
#include "render/vk/vk_renderer.h"

#include <rac/gs_gpu/gs_hooks.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/tie_mrp.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace gs = rac::gs;
namespace core = rac::gs_gpu;

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("[sun_look] %s: %s\n", what, ok ? "ok" : "FAILED");
    g_bad += !ok;
}

// How strong the sun is by its zone's light (sun_zone.h): sets made up, one light each, coming down from ahead or from the right
void zones() {
    float sets[rac::look::kLightSets * rac::look::kLightSetFloats] = {};
    const auto light = [&](int set, float bright, float x, float y, float z) {
        float* s = sets + rac::look::kLightSetFloats * set;
        s[0] = s[1] = s[2] = bright, s[4] = -x, s[5] = -y, s[6] = -z;
    };
    const auto weight = [&](unsigned a, unsigned b, float blend) { return rac2::game::zone_sun(sets, a, b, blend).weight; };
    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-3f; };
    light(0, 0.95f, 0, 1, 1), light(1, 0.3f, 1, 0, 1), light(2, 0.5f, 1, 0, 1), light(3, 0.9f, 1, 0, -1);
    check(near(weight(0, 0, 0), 1), "a day's sun is whole");
    check(near(weight(1, 1, 0), 0), "a dim room has none");
    check(near(weight(2, 2, 0), 0.25f), "a dim zone has little");
    check(near(weight(3, 3, 0), 0) && near(weight(9, 9, 0), 0), "nor a light from below, nor a set with none");
    check(near(weight(0, 1, 0.5f), 0.5f), "half of it halfway into the room");
    check(near(weight(255, 255, 0), 1) && near(weight(15, 1, 0.5f), 1), "no set: the level's own");
    check(near(rac2::game::zone_sun(sets, 2, 2, 0).to.y, std::sqrt(0.5f)), "it stands where the first set has it");
    light(0, 0.1f, 0, 1, 1), light(1, 0.9f, 1, 0, 1);
    const rac::look::Sun own = rac2::game::zone_sun(sets, 1, 1, 0);
    check(near(own.weight, 1) && near(own.to.x, std::sqrt(0.5f)) && near(own.key[0], 0.9f), "the first set dark: the zone's own sun");
    check(near(weight(0, 0, 0), 0), "and none in the dark");
}

constexpr int kW = 512, kH = 448;
constexpr float kTanX = 1.0f, kTanY = 0.875f;
struct V3 {
    float x, y, z;
};
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

struct Game final : core::Hooks {
    core::LookView view;
    int asked = 0;
    float view_tan_x() override { return kTanX; }
    float view_tan_y() override { return kTanY; }
    bool look_view(std::uint32_t id, core::LookView& out) override {
        ++asked;
        out = view;
        return id == 7;
    }
} g_game;

// A camera at `eye`, `pitch` radians down from the horizon, looking along y
struct Camera {
    V3 eye, right, down, ahead;
    Camera(V3 e, float pitch) : eye(e), right{1, 0, 0}, down{0, -std::sin(pitch), -std::cos(pitch)}, ahead{0, std::cos(pitch), -std::sin(pitch)} {}
    // the picture's place of a point, and its depth
    V3 at(V3 p) const {
        const V3 d = p - eye;
        const float z = dot(d, ahead);
        return {kW * 0.5f + kW * 0.5f / kTanX * dot(d, right) / z, kH * 0.5f + kH * 0.5f / kTanY * dot(d, down) / z, z};
    }
};

gs::DrawState state(std::uint32_t test) {
    gs::DrawState s;
    s.prim = 3 | 1 << 3;
    s.frame = std::uint64_t{kW / 64} << 16;
    s.zbuf = 0x1c0;
    s.scissor = std::uint64_t{kW - 1} << 16 | std::uint64_t{kH - 1} << 48;
    s.test = test;
    s.xyoffset = std::uint64_t{(2048 - kW / 2) * 16} | std::uint64_t{(2048 - kH / 2) * 16} << 32;
    return s;
}

// A quad (a, a + u, a + v, a + u + v) in n x n pieces, all of it ahead of the camera
gs::Primitive quad(const Camera& c, V3 a, V3 u, V3 v, int n, std::uint8_t grey) {
    gs::Primitive p;
    p.type = 3, p.vu = true, p.st = state(1u << 16 | 2u << 17);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
            for (int k : {0, 1, 3, 0, 3, 2}) {
                const float s = static_cast<float>(i + (k & 1)) / static_cast<float>(n), t = static_cast<float>(j + (k >> 1)) / static_cast<float>(n);
                const V3 at = c.at({a.x + s * u.x + t * v.x, a.y + s * u.y + t * v.y, a.z + s * u.z + t * v.z});
                gs::Vertex o;
                o.x = at.x, o.y = at.y;
                o.q = 1.0f / (16.0f * at.z);  // (the MRP's: a sixteenth of the world's unit)
                o.z = static_cast<std::uint32_t>(16777216.0 / (16.0 * at.z) - 480.0);
                o.r = o.g = o.b = grey, o.a = 0x80;
                p.v.push_back(o);
            }
    return p;
}

struct Picture {
    int w = 0, h = 0;
    std::vector<unsigned char> px;
    int at(float x, float y) const {  // (red, of the GS's pixel)
        const auto i = 3 * (static_cast<std::size_t>(y * static_cast<float>(h) / kH) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x * static_cast<float>(w) / kW));
        return i < px.size() ? px[i] : -1;
    }
};
Picture read(const std::string& path) {
    Picture r;
    std::ifstream f(path, std::ios::binary);
    std::string magic;
    int most = 0;
    f >> magic >> r.w >> r.h >> most;
    f.get();
    r.px.assign(std::istreambuf_iterator<char>(f), {});
    return r;
}

struct Test {
    core::GsRenderer& r;
    std::string dir;
    gs::Gs replica;
    int frame = 0;
    // The scene for a few frames (every slot), the last one's picture
    Picture run(const Camera& c, int shadows, int rays, bool mark, const char* name) {
        r.set_sun_shadows(shadows), r.set_sun_rays(rays);
        g_game.view.eye[0] = c.eye.x, g_game.view.eye[1] = c.eye.y, g_game.view.eye[2] = c.eye.z;
        const V3 axes[3] = {c.right, c.down, c.ahead};
        float* to[3] = {g_game.view.right, g_game.view.down, g_game.view.ahead};
        for (int i = 0; i < 3; ++i) to[i][0] = axes[i].x, to[i][1] = axes[i].y, to[i][2] = axes[i].z;
        gs::Pcrtc crtc;
        crtc.pmode = 1;
        crtc.dispfb1 = std::uint64_t{kW / 64} << 9;
        crtc.display1 = std::uint64_t{kW - 1} << 32 | std::uint64_t{kH - 1} << 44;
        for (int f = 0; f < 5; ++f) {
            // (the sky: no depth written, so the depth stays the farthest)
            gs::Primitive sky = quad(c, {c.eye.x - 500, c.eye.y + 400, c.eye.z - 500}, {1000, 0, 0}, {0, 0, 1000}, 1, 200);
            sky.st.zbuf |= std::uint64_t{1} << 32;
            r.draw(replica, sky);
            r.draw(replica, quad(c, {-60, c.eye.y + 12, 0}, {120, 0, 0}, {0, 120, 0}, 24, 100));
            r.draw(replica, quad(c, {-3, 28, 6}, {6, 0, 0}, {0, 6, 0}, 2, 160));  // the box's top, bottom, front and back
            r.draw(replica, quad(c, {-3, 28, 3}, {6, 0, 0}, {0, 6, 0}, 2, 160));
            r.draw(replica, quad(c, {-3, 28, 3}, {6, 0, 0}, {0, 0, 3}, 2, 160));
            r.draw(replica, quad(c, {-3, 34, 3}, {6, 0, 0}, {0, 0, 3}, 2, 160));
            if (mark) {
                gs::Primitive m;
                m.type = core::kScene, m.group = core::kLookMark | 7u, m.st = state(1u << 16 | 2u << 17);
                r.draw(replica, m);
            }
            r.vsync(replica, crtc);
            ++frame;
        }
        const std::string from = dir + "/picture_" + std::to_string(frame) + ".ppm", to_path = dir + "/" + name + ".ppm";
        std::error_code e;
        std::filesystem::rename(from, to_path, e);
        return read(to_path);
    }
};
}  // namespace

// (what the device asks of the rest of rac2, not in this test: no windowed renderer, no facade device, no tfrags of the GPU's)
namespace rac2::mrp {
bool g_tfrag_gpu = false;
int tfrag_mode() { return 0; }
bool tfrag_triangles(const TfragDraw&, std::uint32_t, std::uint64_t, bool, std::vector<rac::gs::Vertex>&, std::vector<std::uint8_t>*) { return false; }
bool tfrag_w_bounds(const TfragRecord&, double&, double&) { return false; }
bool world_native_on() { return false; }
}  // namespace rac2::mrp
namespace rac2::render {
bool vulkan_context(Renderer&, VkContext&) { return false; }
std::unique_ptr<GsDevice> create_facade_gs_device(const VkContext&, std::string&) { return nullptr; }
std::unique_ptr<GsRenderer> make_gs_core(std::unique_ptr<GsDevice> device, std::string& error) { return core::create_gs_core(std::move(device), error); }
}  // namespace rac2::render

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    zones();
    setenv("RAC2_RENDERER", "mrp", 1), setenv("RAC2_DUMP_PICTURE", argv[1], 1), setenv("RAC2_DUMP_EVERY", "1", 1);
    std::string error;
    auto r = rac2::render::create_headless_vulkan_gs(error);
    if (!r) return std::printf("[sun_look] no Vulkan device: %s\n", error.c_str()), 2;
    core::set_hooks(&g_game);
    Test t{*r, argv[1], {}};

    core::LookView& v = g_game.view;
    const float n = std::sqrt(0.6f * 0.6f + 0.5f * 0.5f);
    v.to[0] = 0, v.to[1] = 0.6f / n, v.to[2] = 0.5f / n;  // (ahead and up: its shadows come toward the camera)
    v.weight = 1, v.key[0] = v.key[1] = v.key[2] = 1.5f, v.away = 0.2f;

    // the shadows, from above
    const Camera above({0, 0, 16}, 0.45f);
    const Picture off = t.run(above, 0, 0, false, "off"), marked = t.run(above, 0, 0, true, "off_marked");
    check(off.w >= kW && off.px.size() == static_cast<std::size_t>(3 * off.w * off.h), "a picture");
    check(off.px == marked.px, "both off: the mark changes nothing");
    check(g_game.asked == 0, "both off: the game is not asked for its view");
    const V3 lit = above.at({12, 31, 0});
    // (the box's middle, 4.5 up at y 31: its shadow's 4.5 * 0.6 / 0.5 toward the camera; the box hides none of it from above)
    const V3 shade = above.at({0, 31 - 4.5f * 1.2f, 0}), top = above.at({0, 31, 6});
    for (int level = 1; level <= 3; ++level) {
        const Picture p = t.run(above, level, 0, true, ("shadows_" + std::to_string(level)).c_str());
        const int o = off.at(shade.x, shade.y), s = p.at(shade.x, shade.y);
        std::printf("[sun_look] level %d: in the shadow %d of %d, on the plane %d of %d, on the box %d of %d\n", level, s, o, p.at(lit.x, lit.y), off.at(lit.x, lit.y),
                    p.at(top.x, top.y), off.at(top.x, top.y));
        check(s > 0 && s < o * 3 / 4, "the shadow is where the sun puts it");
        check(std::abs(p.at(lit.x, lit.y) - off.at(lit.x, lit.y)) <= 1 && std::abs(p.at(top.x, top.y) - off.at(top.x, top.y)) <= 1, "nothing on what the sun reaches");
        // (its edges, a little inside and outside: 3 to each side)
        const V3 in = above.at({2.4f, 31 - 5.4f, 0}), out = above.at({3.6f, 31 - 5.4f, 0});
        check(p.at(in.x, in.y) < o * 3 / 4 && p.at(out.x, out.y) >= o - 2, "its edges too");
    }
    v.weight = 0;
    check(t.run(above, 3, 3, true, "no_sun").px == off.px, "no sun: the picture as it was");
    v.weight = 1;

    // the rays, looking at the sun
    const Camera level_view({0, 0, 16}, -0.2f);
    const Picture dark = t.run(level_view, 0, 0, true, "rays_off");
    const V3 sun = level_view.at({0, 600, 16 + 500});
    for (int level = 1; level <= 3; ++level) {
        const Picture p = t.run(level_view, 0, level, true, ("rays_" + std::to_string(level)).c_str());
        std::printf("[sun_look] level %d: at the sun (%.0f %.0f) %d of %d, below it %d of %d, in the corner %d of %d\n", level, static_cast<double>(sun.x), static_cast<double>(sun.y),
                    p.at(sun.x, sun.y), dark.at(sun.x, sun.y), p.at(sun.x, sun.y + 60), dark.at(sun.x, sun.y + 60), p.at(5, kH - 5), dark.at(5, kH - 5));
        check(p.at(sun.x, sun.y + 60) > dark.at(sun.x, sun.y + 60) + 3, "the rays round the sun");
        check(p.at(5, kH - 5) >= dark.at(5, kH - 5) && p.at(5, kH - 5) - dark.at(5, kH - 5) < (p.at(sun.x, sun.y) - dark.at(sun.x, sun.y)) * 4 / 5, "less of them far from it");
    }
    check(t.run(above, 3, 3, true, "behind").px == t.run(above, 3, 3, true, "behind_again").px, "the same frame twice");
    r.reset();
    core::set_hooks(nullptr);
    std::printf("[sun_look] %s\n", g_bad == 0 ? "passed" : "FAILED");
    return g_bad != 0;
}
