// The MRP's sun shadows and rays (docs/mrp-sun.md) on a headless Vulkan device: a plane, a box above it and a sky, the triangles a VU1
// program would kick, with the frame's mark (gs_hooks.h's kLookMark) after them. The shadow has to be where the sun puts it, the rays round
// the sun, and with both off the picture the same with and without the mark. Then a level's own geometry (native/world_cast.h), made up: what
// it casts is what the game's draws of the same things cast, and what the view does not see casts too. sun_look_tests <a folder for the pictures>;
// tests/render/run_sun_look.sh builds and runs it (a software Vulkan device does).
#include "game/ovl/sun_zone.h"
#include "native/moby_cast.h"
#include "native/world_cast.h"
#include "native/world_draw.h"
#include "render/gs/gs_core.h"
#include "render/gs_renderer.h"
#include "render/vk/vk_context.h"
#include "render/vk/vk_look.h"
#include "render/vk/vk_renderer.h"

#include <rac/gs_gpu/gs_hooks.h>
#include <rac/vk/gpu_vk_device.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/mrp/sun_look.h>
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
    const auto seen = [&](float blend) { return rac2::game::sun_seen(weight(1, 0, blend)); };
    check(seen(2.0f / 256) == 0 && seen(0) == 0, "what a doorway leaves of it on who walked in is none");
    check(seen(8.0f / 256) > 0 && near(seen(0.32f), 0.32f), "and it is back at the door");
    // (out of a room: some of it the first frame after)
    rac::look::SunEase ease;
    ease.step(rac2::game::zone_sun(sets, 1, 0, 0.32f), {});
    check(rac2::game::sun_seen(ease.weight) > 0, "at once");
    check(near(weight(255, 255, 0), 1) && near(weight(15, 1, 0.5f), 1), "no set: the level's own");
    check(near(rac2::game::zone_sun(sets, 2, 2, 0).to.y, std::sqrt(0.5f)), "it stands where the first set has it");
    light(0, 0.1f, 0, 1, 1), light(1, 0.9f, 1, 0, 1);
    const rac::look::Sun own = rac2::game::zone_sun(sets, 1, 1, 0);
    check(near(own.weight, 1) && near(own.to.x, std::sqrt(0.5f)) && near(own.key[0], 0.9f), "the first set dark: the zone's own sun");
    check(near(weight(0, 0, 0), 0), "and none in the dark");
}

constexpr int kW = 512, kH = 448;
constexpr float kTanX = 1.0f, kTanY = 0.875f;
constexpr float kNear = 32.0f / 1024.0f;  // the games' near plane, units: their w is a distance over it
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
        if (id == 0) return false;  // (kForgetWorld)
        ++asked;
        out = view;
        rac2::mrp::half_pixel(out.ahead, out.right, out.down, kTanX, kTanY, static_cast<float>(kH));
        rac2::native::world_cast_frame(id);
        rac2::mrp::g_look_near = kNear;
        return true;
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
                o.q = kNear / at.z;  // (the GS's 1 / w)
                o.z = static_cast<std::uint32_t>(16777216.0 * kNear / at.z - 480.0);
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

// A level of boxes, its instances: the ground (a class of one), the box the picture shows, and one the view never sees (`kUnseen`), high
// and far ahead, whose shadow falls near the camera
constexpr std::uint32_t kSeen = 1, kUnseen = 2;
constexpr V3 kAway{-3, 64, 40};
struct Level {
    rac2::native::CastLevel frame;
    std::shared_ptr<rac::level::LevelModel> model = std::make_shared<rac::level::LevelModel>();
    std::vector<rac::scene::Moved> moved;

    void thing(V3 from, V3 size, rac::scene::Surface surface) {
        namespace sc = rac::scene;
        auto& m = *model;
        const auto base = static_cast<std::uint32_t>(m.mesh.vertices.size()), first = static_cast<std::uint32_t>(m.mesh.indices.size());
        for (int i = 0; i < 8; ++i) {
            sc::Vertex v;
            v.pos = {i & 1 ? size.x : 0, i & 2 ? size.y : 0, i & 4 ? size.z : 0};
            v.u = i & 1 ? 1.0f : 0.0f, v.v = i & 2 ? 1.0f : 0.0f, v.colours = sc::vertex_colour(0);
            m.mesh.vertices.push_back(v);
        }
        for (const std::uint32_t i : {0, 1, 3, 0, 3, 2, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 3, 7, 1, 7, 5}) m.mesh.indices.push_back(base + i);
        sc::Range r;
        r.first_index = first, r.index_count = 36, r.surface = surface;
        sc::Mesh mesh;
        for (int d = 0; d < 3; ++d) mesh.part[d] = {static_cast<std::uint32_t>(m.mesh.ranges.size()), 1};
        m.mesh.ranges.push_back(r);
        sc::WorldClass c;
        c.first_instance = static_cast<std::uint32_t>(m.instances.size()), c.instance_count = 1, c.mesh = static_cast<std::uint32_t>(m.meshes.size());
        m.meshes.push_back(mesh);
        m.classes.push_back(c);
        m.instances.push_back(bounds(from, size));
        m.placements.push_back(place(from));
    }
    static rac::scene::WorldInstance bounds(V3 from, V3 size) {
        rac::scene::WorldInstance i;
        i.bounds = {{from.x + size.x / 2, from.y + size.y / 2, from.z + size.z / 2}, 0.5f * std::sqrt(dot(size, size))};
        i.distance = 1000;
        return i;
    }
    static rac::scene::Placement place(V3 at) {
        rac::scene::Placement p;
        p.pos = {at.x, at.y, at.z};
        return p;
    }
    Level() {
        model->colours.assign(1, 0xa0808080u);
        model->mesh.arrays.push_back({8, 8, {{rac::level::kKinds, 0}}});
        model->mesh.textures.push_back({});
        thing({-60, 12, -1}, {120, 120, 1}, rac::scene::Surface::Opaque);
        thing({-3, 28, 3}, {6, 6, 3}, rac::scene::Surface::Opaque);
        thing(kAway, {6, 8, 4}, rac::scene::Surface::Cutout);
        frame.classes = model->classes, frame.instances = model->instances;
    }
    // Instead of the unseen box a plane as a level has them, its left half drawn with `alpha` (0x80: solid), its right half empty; upright or
    // level, in the same place over the ground's. What leave_out_light leaves of it. How many triangles it took
    std::size_t plane(rac::scene::WorldKind kind, std::uint32_t alpha, bool upright, bool glows) {
        auto& m = *model;
        rac::formats::Texture t;
        t.width = t.height = 8;
        t.palette.fill(0x00808080u), t.palette[1] = alpha << 24 | 0x808080u;
        auto& texels = t.mips.emplace_back(64, std::uint8_t{0});
        for (std::size_t i = 0; i < 64; ++i) texels[i] = i % 8 < 4;
        auto own = std::make_shared<rac::level::OwnTextures>();
        own->of[rac::level::kTies].push_back(std::move(t));
        m.textures = own;
        m.mesh.textures.push_back({static_cast<std::uint32_t>(m.mesh.arrays.size()), 3});
        m.mesh.arrays.push_back({8, 8, {{rac::level::kTies, 0}}});
        m.classes.resize(kUnseen), m.meshes.resize(kUnseen), m.instances.resize(kUnseen), m.placements.resize(kUnseen);
        if (upright) thing({kAway.x, kAway.y, 35}, {6, 0, 7.3f}, rac::scene::Surface::Cutout);
        else thing({kAway.x, kAway.y, 42}, {6, 8, 0}, rac::scene::Surface::Cutout);
        m.mesh.ranges.back().texture = static_cast<std::uint16_t>(m.mesh.textures.size() - 1);
        m.classes[kUnseen].kind = kind, m.classes[kUnseen].cutout = 0.25f;  // (the shrubs')
        const std::size_t out = rac2::native::leave_out_light(m, [&](std::uint32_t cls, std::uint32_t colour) { return glows && cls == kUnseen && colour == 0; });
        frame.classes = m.classes, frame.instances = m.instances;
        return out;
    }
    void move(std::uint32_t thing, V3 at, V3 size) {
        frame.instances[thing] = bounds(at, size);
        moved.push_back({thing, place(at), frame.instances[thing].bounds});
    }
    void put(std::uint32_t id, const Camera& c) {
        rac::level::WorldFrame f;
        f.id = id, f.model = model;
        f.view.tan_x = kTanX, f.view.tan_y = kTanY;
        f.view.eye = {c.eye.x, c.eye.y, c.eye.z}, f.view.right = {c.right.x, c.right.y, c.right.z};
        f.view.up = {-c.down.x, -c.down.y, -c.down.z}, f.view.forward = {c.ahead.x, c.ahead.y, c.ahead.z};
        rac::level::ColourTable none;
        rac2::native::CastLevel l = frame;
        l.id = id;
        rac2::native::cast_level_put(std::move(l));
        f.moved = std::exchange(moved, {});
        rac2::native::world_frames().put(std::move(f), none);
    }
};

struct Test {
    core::GsRenderer& r;
    std::string dir;
    gs::Gs replica;
    int frame = 0;
    Level* level = nullptr;  // casts too
    bool forget = false;     // and the game's draws do not
    int frames = 5;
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
        for (int f = 0; f < frames; ++f) {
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
                m.type = core::kScene, m.group = core::kLookMark, m.st = state(1u << 16 | 2u << 17);
                if (forget) r.draw(replica, m);
                const auto id = static_cast<std::uint32_t>(frame + 1);
                if (level != nullptr) level->put(id, c);
                m.group |= id;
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
namespace rac2::ee_detail {
unsigned char *g_ram = nullptr, *g_spr = nullptr;
}
namespace rac2::rc {
template <class T> T rd_slow(std::uint32_t) { return {}; }
template std::uint32_t rd_slow<std::uint32_t>(std::uint32_t);
}  // namespace rac2::rc
namespace rac2::render {
bool vulkan_context(Renderer&, VkContext&) { return false; }
std::unique_ptr<rac::gpu::Device> create_engine_device(const VkContext& c) {
    rac::vk::GpuContext g;
    g.instance = c.instance, g.physical = c.physical, g.device = c.device;
    g.queue_family = c.queue_family, g.queue = c.queue, g.queue_mutex = c.queue_mutex;
    g.local_read = c.local_read;
    return rac::vk::create_gpu_device(g);
}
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

    // the level's own geometry
    const V3 unseen = above.at({0, 17.6f, 0});  // (under the unseen box's middle, 42 up at y 68)
    const auto apart = [](const Picture& a, const Picture& b) {  // (pixels that differ by more than the maps' rounding)
        std::size_t n = a.px.size() == b.px.size() ? 0 : a.px.size();
        for (std::size_t i = 0; n < a.px.size() && i < a.px.size(); i += 3) n += std::abs(a.px[i] - b.px[i]) > 2;
        return n;
    };
    {
        Level level;
        level.frame.classes[kUnseen].hidden = true;
        const Picture drawn = t.run(above, 3, 0, true, "drawn");
        t.level = &level, t.forget = true;
        const Picture own = t.run(above, 3, 0, true, "level");
        check(rac2::native::world_cast_wanted() && rac2::native::world_cast_ready(level.model.get()), "the level is on the GPU");
        const std::size_t n = apart(drawn, own);
        std::printf("[sun_look] the level's shadows against the draws': %zu pixels of %zu differ\n", n, own.px.size() / 3);
        check(n < own.px.size() / 3 / 500, "the level casts what the game's draws did");
        check(own.at(unseen.x, unseen.y) == off.at(unseen.x, unseen.y), "what is hidden does not cast");
        level.frame.classes[kUnseen].hidden = false;
        const Picture all = t.run(above, 3, 0, true, "level_unseen");
        std::printf("[sun_look] under what the view does not see: %d of %d\n", all.at(unseen.x, unseen.y), off.at(unseen.x, unseen.y));
        const auto light_shade = [](int s, int o) { return s < o * 95 / 100 && s > o * 4 / 5; };  // (from 60 units above: a quarter of the whole)
        check(light_shade(all.at(unseen.x, unseen.y), off.at(unseen.x, unseen.y)), "what the view does not see casts, lightly from so far");
        level.move(kUnseen, {kAway.x + 14, kAway.y, kAway.z}, {6, 8, 4});
        const Picture gone = t.run(above, 3, 0, true, "level_moved");
        const V3 there = above.at({14, 17.6f, 0});
        check(gone.at(unseen.x, unseen.y) == off.at(unseen.x, unseen.y) && light_shade(gone.at(there.x, there.y), off.at(there.x, there.y)), "and its shadow goes with it");
        // (the far maps are drawn in turn: not after the view jumped)
        const Camera other({30, 10, 30}, 0.6f);
        t.run(other, 3, 0, true, "other");
        t.frames = 1;
        check(t.run(above, 3, 0, true, "level_cut").px == gone.px, "a cut's first frame is whole");
        t.frames = 5;
        t.level = nullptr;
        check(apart(t.run(above, 3, 0, true, "none_casts"), off) == 0, "no level that frame and no draws: no shadows");
        t.forget = false;
        check(t.run(above, 3, 0, true, "drawn_again").px == drawn.px, "without a level, the game's draws as before");
    }
    // a moby the game does not draw: the same shadow as the level's thing of its shape and place, by its class's mesh, its pose and its place
    {
        namespace fm = rac::formats;
        Level level;
        t.level = &level, t.forget = true;
        rac2::mrp::g_look_id = 5, rac2::mrp::g_look_shadowed = 0;  // (look_view's, gs_factory.cpp)
        t.run(above, 0, 3, true, "moby_rays");
        check(rac2::mrp::g_look_shadowed == 0, "without the shadows the game keeps its own");
        const Picture thing = t.run(above, 3, 0, true, "moby_thing");
        check(rac2::mrp::g_look_shadowed == 5, "with them it is told");
        level.frame.classes[kUnseen].hidden = true;
        const Picture none = t.run(above, 3, 0, true, "moby_none");
        // (a texture of each kind: solid; half solid, half empty; nothing over the mobys' alpha test)
        std::vector<fm::Texture> textures(3);
        for (std::size_t k = 0; k < textures.size(); ++k) {
            fm::Texture& x = textures[k];
            x.width = x.height = 8;
            x.palette.fill(0x00808080u), x.palette[1] = (k == 2 ? 0x50u : 0x80u) << 24 | 0x808080u;
            auto& texels = x.mips.emplace_back(64, std::uint8_t{1});
            for (std::size_t i = 0; k == 1 && i < 64; ++i) texels[i] = i % 8 < 4;
        }
        rac::level::MobySource source;
        source.name = 7, source.shape.joints = 2;
        source.textures.fill(0xff), source.textures[0] = 0, source.textures[1] = 1, source.textures[2] = 2;
        fm::MobyDetail& d = source.shape.details[0];
        for (int i = 0; i < 8; ++i) {
            fm::MobyVertex x;
            x.pos = {static_cast<std::int16_t>(i & 1 ? 6 * 1024 : 0), static_cast<std::int16_t>(i & 2 ? 8 * 1024 : 0), static_cast<std::int16_t>(i & 4 ? 4 * 1024 : 0)};
            x.st = {static_cast<std::int16_t>(i & 1 ? 4096 : 0), static_cast<std::int16_t>(i & 2 ? 4096 : 0)};
            x.joints = 1, x.joint[0] = 1;
            d.vertices.push_back(x);
        }
        d.parts.push_back({0, {}, 0, {0, 1, 3, 0, 3, 2, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 3, 7, 1, 7, 5}});
        const auto moby = [&](int texture, V3 at, V3 pose) {
            source.shape.details[0].parts[0].texture = texture;
            rac2::native::CastLevel& f = level.frame;
            f.moby_models = rac2::native::moby_casters({source}, textures);
            f.mobys.clear(), f.joints.clear();
            const auto* cls = f.moby_models->find(7);
            if (cls == nullptr || cls->high < 0) return false;
            std::vector<std::uint8_t> record(0x100);  // (a moby as the game has it: its sphere, its place, its scale, its axes)
            const auto put = [&](std::size_t a, float x) { std::memcpy(&record[a], &x, 4); };
            put(0, (at.x + 3) * 1024), put(4, (at.y + 4) * 1024), put(8, (at.z + 2) * 1024), put(12, 6 * 1024);
            put(0x10, at.x), put(0x14, at.y), put(0x18, at.z), put(0x2c, 1), put(0xc0, 1), put(0xd4, 1), put(0xe8, 1);
            const float joints[32] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 9000, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, pose.x * 1024, pose.y * 1024, pose.z * 1024, 1}, dark[8][4] = {};
            f.mobys.push_back(rac::level::moby_object(record, 0, cls->high, dark, joints, f.joints));
            f.mobys.back().opacity = 1;
            return true;
        };
        check(moby(0, kAway, {}), "a moby's class has a mesh");
        const Picture same = t.run(above, 3, 0, true, "moby");
        std::printf("[sun_look] a moby out of the view against the level's thing: %zu pixels differ; with none of the two %zu\n", apart(same, thing), apart(none, thing));
        check(apart(none, thing) > 100 && apart(same, thing) == 0, "a moby the game does not draw casts");
        moby(0, {kAway.x - 2, kAway.y, kAway.z - 1}, {2, 0, 1});
        check(apart(t.run(above, 3, 0, true, "moby_posed"), thing) == 0, "in its pose");
        moby(1, kAway, {});
        const Picture cut = t.run(above, 3, 0, true, "moby_cut");
        const V3 half = above.at({1.5f, 17.6f, 0}), whole = above.at({-1.5f, 17.6f, 0});
        check(cut.at(whole.x, whole.y) == thing.at(whole.x, whole.y) && cut.at(half.x, half.y) == off.at(half.x, half.y), "what its texture cuts out does not");
        check(!moby(2, kAway, {}), "nor does what the alpha test leaves nothing of");
        level.frame.mobys.clear();
        check(apart(t.run(above, 3, 0, true, "moby_gone"), none) == 0, "and its shadow goes with it");
        t.level = nullptr, t.forget = false;

        rac::scene::View v;
        v.right = {1, 0, 0}, v.up = {0, 0, 1}, v.forward = {0, 1, 0}, v.tan_x = 1, v.tan_y = 0.75f;
        const auto seen = [&](V3 at) { return rac2::native::wholly_seen(v, {{at.x, at.y, at.z}, 2}); };
        check(seen({0, 50, 0}) && !seen({49, 50, 0}) && !seen({0, 50, -36}) && !seen({0, 1, 0}) && !seen({0, -50, 0}), "a moby across the view's edge is not left to the game's draws");
    }
    // which maps a frame draws: the farthest one frame in four, never with the middle one
    {
        int drawn[3] = {}, most = 0;
        for (std::uint32_t f = 0; f < 8; ++f) {
            int n = 0;
            for (int k = 0; k < 3; ++k)
                if (rac2::render::VkLook::turn_of(k, f)) ++drawn[k], ++n;
            most = std::max(most, n);
        }
        check(drawn[0] == 8 && drawn[1] == 4 && drawn[2] == 2 && most == 2, "the far maps' turns");
    }
    // what of a map's casters is left out before it is drawn: the eye at 0 looking along y, the sun high on the right
    {
        rac::scene::View v;
        v.right = {1, 0, 0}, v.up = {0, 0, 1}, v.forward = {0, 1, 0}, v.tan_x = 1, v.tan_y = 0.75f;
        rac::look::CascadeView cv;
        cv.up = {0, 0, 1}, cv.ahead = {0, 1, 0};
        rac::look::CascadeFit fit;
        rac::look::CascadeOptions o;
        o.keep = false;
        fit.fit(cv, {0.6f, 0, 0.8f}, o);
        struct Thing {
            rac::scene::Sphere s;
            bool left;
            const char* what;
        };
        const Thing things[] = {{{{0, 100, 0}, 5}, true, "a thing in the view"},        {{{250, 100, 0}, 5}, true, "one on the sun's side of it"},
                                {{{-250, 100, 0}, 5}, false, "one on the other side"},   {{{0, -100, 0}, 5}, false, "one behind the eye"},
                                {{{0, 100, 200}, 5}, true, "one high above"},            {{{0, 100, -200}, 5}, false, "one under it"},
                                {{{0, 100, 0}, 0.1f}, false, "one too small for the map"}, {{{0, 0, 0}, 600}, false, "a sky round it all"}};
        std::vector<rac::scene::WorldInstance> all;
        rac::scene::DrawList list;
        for (const Thing& t : things) {
            all.emplace_back().bounds = t.s;
            list.items.push_back({static_cast<std::uint32_t>(all.size() - 1), 0.0f, 1.0f});
        }
        list.groups = {{0, rac::scene::Part::Detail0, false, 0, 4}, {1, rac::scene::Part::Detail0, false, 4, 2}, {2, rac::scene::Part::Detail0, false, 6, 2}};
        rac2::native::keep_casters(list, all, v, fit.at[2]);
        for (std::uint32_t i = 0; i < all.size(); ++i)
            check(std::any_of(list.items.begin(), list.items.end(), [&](const rac::scene::Item& it) { return it.instance == i; }) == things[i].left,
                  (std::string(things[i].what) + (things[i].left ? " is drawn in the far map" : " is not")).c_str());
        check(list.groups.size() == 2 && list.groups[0].count == 2 && list.groups[1].first == 2 && list.groups[1].count == 1, "and the groups follow");
        // (one the game has hidden, on its record: no zone's groups)
        all[0].zone_groups = 0;
        list.items = {{0, 0.0f, 1.0f}, {1, 0.0f, 1.0f}};
        list.groups = {{0, rac::scene::Part::Detail0, false, 0, 2}};
        rac2::native::keep_casters(list, all, v, fit.at[2]);
        check(list.items.size() == 1 && list.items[0].instance == 1, "a thing the game has hidden is not drawn in the maps");
    }
    // what of the level casts, by how its texture and its colours are
    {
        using rac::scene::WorldKind;
        struct Kind {
            const char* name;
            WorldKind kind;
            std::uint32_t alpha;
            bool upright, glows, casts;
        };
        const V3 under = above.at({-1.5f, 17.6f, 0}), beside = above.at({1.5f, 17.6f, 0});  // (its drawn half, its empty one)
        for (const Kind& k : {Kind{"grate", WorldKind::Tie, 0x80, false, false, true}, Kind{"leaves", WorldKind::Shrub, 0x80, true, false, true}, Kind{"glass", WorldKind::Tie, 0x50, false, false, false},
                              Kind{"beam", WorldKind::Shrub, 0x50, true, false, false}, Kind{"hologram", WorldKind::Tie, 0x80, false, true, false}, Kind{"mark", WorldKind::Shrub, 0x80, false, false, false}}) {
            Level level;
            const std::size_t out = level.plane(k.kind, k.alpha, k.upright, k.glows);
            t.level = &level, t.forget = true;
            const Picture p = t.run(above, 3, 0, true, k.name);
            t.level = nullptr, t.forget = false;
            const int s = p.at(under.x, under.y), o = off.at(under.x, under.y);
            std::printf("[sun_look] %s: %zu triangles left out, under it %d of %d\n", k.name, out, s, o);
            check(k.casts ? out == 0 && s < o * 95 / 100 : out == 12 && s == o, k.casts ? "what an alpha test cuts casts" : "what is light, or lets it through, does not cast");
            check(p.at(beside.x, beside.y) == off.at(beside.x, beside.y), "nor do its holes");
        }
    }
    // a thing's solid ranges made one, and only what is cut out keeps its texture: the same shadows
    for (const std::uint32_t array : {1u, 2u}) {
        Level level;
        level.plane(rac::scene::WorldKind::Tie, 0x80, false, false);
        auto& m = *level.model;
        // (the plane's texture second in its array, or its vertices read by another array's name too; the box in two ranges; one that nothing reads)
        m.mesh.arrays[1].layers.insert(m.mesh.arrays[1].layers.begin(), {rac::level::kKinds, 0});
        for (std::size_t i = m.mesh.vertices.size() - 8; i < m.mesh.vertices.size(); ++i) m.mesh.vertices[i].layer = 1;
        const auto halve = [&](std::uint32_t thing, std::uint16_t second) {
            const std::uint32_t at = m.meshes[thing].part[0].first, first = static_cast<std::uint32_t>(m.mesh.ranges.size());
            rac::scene::Range a = m.mesh.ranges[at], b = a;
            a.index_count = 18, b.first_index += 18, b.index_count = 18, b.texture = second;
            m.mesh.ranges.push_back(a), m.mesh.ranges.push_back(b);
            for (int d = 0; d < 3; ++d) m.meshes[thing].part[d] = {first, 2};
        };
        halve(1, 1);
        if (array == 2) {
            m.mesh.arrays.push_back({8, 8, {{rac::level::kKinds, 0}, {rac::level::kKinds, 0}, {rac::level::kTies, 0}}});
            m.mesh.arrays[2].layers[1] = {rac::level::kTies, 0};
            m.mesh.textures.push_back({2, 3});
            halve(kUnseen, 2);
        }
        t.level = &level, t.forget = true;
        const Picture before = t.run(above, 3, 0, true, "ranges");
        Level merged;
        *merged.model = m, merged.frame = level.frame;
        const std::size_t vertices = m.mesh.vertices.size();
        const rac2::native::Merged n = rac2::native::merge_solid(*merged.model);
        t.level = &merged;
        const Picture after = t.run(above, 3, 0, true, "ranges_merged");
        t.level = nullptr, t.forget = false;
        std::printf("[sun_look] %zu ranges in %zu, %zu textures of %zu, %zu vertices of %zu\n", n.before, n.after, n.layers_after, n.layers_before, merged.model->mesh.vertices.size(), vertices);
        check(n.before == (array == 1 ? 4u : 5u) && n.after == (array == 1 ? 3u : 4u) && n.layers_after == array, "a solid thing is one range, and what nothing reads is left out");
        check(before.px == after.px && before.px != off.px, "and the shadows are the same");
    }
    // other windows and Render Resolutions: the shadow in its place, the level's where the draws' is
    struct Size {
        int w, h;
        float scale;
    };
    for (const Size& z : {Size{1280, 960, 1.5f}, Size{1280, 960, 1.0f}, Size{1920, 1080, 1.0f}, Size{1720, 720, 0.75f}, Size{1267, 977, 1.5f}}) {
        r->set_output_size(z.w, z.h), r->set_render_scale(z.scale);
        t.frames = 20;  // (a new size is taken after a while)
        t.level = nullptr, t.forget = false;
        const Picture none = t.run(above, 0, 0, true, "size_off"), drawn = t.run(above, 3, 0, true, "size_drawn");
        Level level;
        level.frame.classes[kUnseen].hidden = true;
        t.level = &level, t.forget = true;
        const Picture own = t.run(above, 3, 0, true, "size_level");
        t.level = nullptr, t.forget = false;
        const std::size_t n = apart(drawn, own);
        std::printf("[sun_look] %d x %d at %.2f: a picture of %d x %d, in the shadow %d of %d, %zu pixels of %zu differ\n", z.w, z.h, static_cast<double>(z.scale), own.w, own.h,
                    own.at(shade.x, shade.y), none.at(shade.x, shade.y), n, own.px.size() / 3);
        check(own.at(shade.x, shade.y) < none.at(shade.x, shade.y) * 3 / 4 && own.at(lit.x, lit.y) >= none.at(lit.x, lit.y) - 1, "the shadow is in its place");
        check(n < own.px.size() / 3 / 500, "the level's too");
    }
    r->set_output_size(kW, kH), r->set_render_scale(1.0f);
    t.frames = 20, t.run(above, 0, 0, true, "size_back"), t.frames = 5;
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
