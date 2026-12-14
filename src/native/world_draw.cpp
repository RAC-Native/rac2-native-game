#include "native/world_draw.h"

#include <rac/gs_gpu/gs_device.h>
#include <rac/gs_gpu/gs_facade_device.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <string>

namespace rac2::native {

using namespace rac::scene;
namespace gpu = rac::gpu;

namespace {

constexpr uint32_t kWorldVertSpv[] = {
#include "rac2_world.vert.spv.inc"
};
constexpr uint32_t kWorldFragSpv[] = {
#include "rac2_world.frag.spv.inc"
};
constexpr uint32_t kCutoutFragSpv[] = {
#include "rac2_world_cutout.frag.spv.inc"
};
constexpr uint32_t kFringeFragSpv[] = {
#include "rac2_world_fringe.frag.spv.inc"
};
constexpr uint32_t kTerrainVertSpv[] = {
#include "rac2_world_terrain.vert.spv.inc"
};
constexpr uint32_t kStandInVertSpv[] = {
#include "rac2_world_stand_in.vert.spv.inc"
};

constexpr gpu::ShaderId kFirst = 64;  // (the GS's facade has 1 .. 17)

// The drawing's: one thread's, the one that gives the core its primitives
struct Drawing {
    gpu::Device* device = nullptr;
    std::unique_ptr<WorldRenderer> renderer;
    std::shared_ptr<const WorldModel> model;  // as loaded
    std::vector<gpu::Image*> images;          // its arrays'
    std::array<std::vector<gpu::Buffer*>, rac::gs_gpu::kGsSlots> staging;  // by slot: read by the GPU until the slot comes again
    std::optional<WorldFrames::Prepared> now;
    std::shared_ptr<const WorldModel> failed;  // (said once)
};
Drawing& drawing() {
    static Drawing* d = new Drawing;  // (never destroyed: the device goes before the program's statics do)
    return *d;
}

bool load(Drawing& d, int slot, const std::shared_ptr<const WorldModel>& model, std::string& error) {
    const WorldModel& m = *model;
    std::vector<gpu::Image*> images;
    const auto drop = [&] {
        for (gpu::Image* i : images) d.device->destroy(i);
    };
    std::vector<uint32_t> px;
    for (const MeshBuilder::Array& a : m.mesh.arrays) {
        const uint32_t mips = mips_of(a.w, a.h);
        px.clear();
        for (const uint32_t t : a.textures) add_texels((*m.textures)[t], mips, px);
        gpu::Image* image = d.device->make_image(gpu::ImageKind::Texture, a.w, a.h, static_cast<uint32_t>(a.textures.size()), mips);
        gpu::Buffer* from = d.device->make_buffer(gpu::BufferKind::Staging, px.size() * 4);
        if (from != nullptr) d.staging[static_cast<size_t>(slot)].push_back(from);
        if (image != nullptr) images.push_back(image);
        if (image == nullptr || from == nullptr) {
            error = "no memory for the textures";
            return drop(), false;
        }
        std::memcpy(from->ptr, px.data(), px.size() * 4);
        uint64_t at = 0;
        for (uint32_t layer = 0; layer < a.textures.size(); ++layer)
            for (uint32_t l = 0; l < mips; ++l) {
                d.device->upload_image(image, layer, l, from, at);
                at += uint64_t{4} * (a.w >> l) * (a.h >> l);
            }
        d.device->sample(image);
    }
    std::vector<Texture> textures;
    for (const auto& [array, clamp] : m.mesh.textures) {
        Texture t;
        t.image = images[static_cast<size_t>(array)];
        t.sampler.linear = t.sampler.mip_linear = t.sampler.anisotropic = 1;
        t.sampler.clamp_u = static_cast<uint8_t>(clamp & 1), t.sampler.clamp_v = static_cast<uint8_t>(clamp >> 1 & 1);
        textures.push_back(t);
    }
    WorldLevel level;
    level.classes = m.classes, level.instances = m.instances, level.placements = m.placements;
    WorldMeshes w;
    w.vertices = m.mesh.vertices, w.indices = m.mesh.indices, w.ranges = m.mesh.ranges, w.meshes = m.meshes;
    w.textures = textures;
    w.colours = m.colours;
    const bool good = d.renderer->load(level, w, error);  // (it waits for the GPU: the images before are free)
    for (gpu::Image* i : d.images) d.device->destroy(i);
    d.images = std::move(images);
    d.model = model;  // (its classes are the renderer's to read)
    return good;
}

}  // namespace

uint32_t mips_of(uint32_t w, uint32_t h) {
    uint32_t mips = 1;
    while (mips < 8 && w >> mips != 0 && h >> mips != 0) ++mips;
    return mips;
}

void add_texels(const formats::Texture& t, uint32_t mips, std::vector<uint32_t>& out) {
    size_t above = 0;
    for (uint32_t l = 0; l < mips; ++l) {
        const uint32_t w = static_cast<uint32_t>(t.width) >> l, h = static_cast<uint32_t>(t.height) >> l;
        const size_t at = out.size(), n = static_cast<size_t>(w) * h;
        if (l < t.mips.size() && t.mips[l].size() >= n) {
            for (size_t q = 0; q < n; ++q) {
                const uint32_t p = t.palette[t.mips[l][q]];
                out.push_back((p & 0xffffff) | std::min(255u, (p >> 24) * 2) << 24);
            }
        } else {
            const uint32_t row = static_cast<uint32_t>(t.width) >> (l - 1);
            for (uint32_t y = 0; y < h; ++y)
                for (uint32_t x = 0; x < w; ++x) {
                    uint32_t o = 0;
                    for (uint32_t c = 0; c < 32; c += 8) {
                        uint32_t sum = 2;
                        for (uint32_t q = 0; q < 4; ++q) sum += out[above + (2 * y + (q >> 1)) * row + 2 * x + (q & 1)] >> c & 255;
                        o |= sum / 4 << c;
                    }
                    out.push_back(o);
                }
        }
        above = at;
    }
}

WorldFrames& world_frames() {
    static WorldFrames f;
    return f;
}

std::vector<gpu::ShaderBlob> scene_shaders() {
    using enum gpu::ShaderStage;
    return {{kFirst + kWorldVert, Vertex, kWorldVertSpv, sizeof kWorldVertSpv},
            {kFirst + kWorldFrag, Fragment, kWorldFragSpv, sizeof kWorldFragSpv},
            {kFirst + kWorldCutoutFrag, Fragment, kCutoutFragSpv, sizeof kCutoutFragSpv},
            {kFirst + kWorldFringeFrag, Fragment, kFringeFragSpv, sizeof kFringeFragSpv},
            {kFirst + kTerrainVert, Vertex, kTerrainVertSpv, sizeof kTerrainVertSpv},
            {kFirst + kStandInVert, Vertex, kStandInVertSpv, sizeof kStandInVertSpv}};
}

void scene_prepare(uint32_t id, const rac::gs_gpu::SceneTarget& t) {
    Drawing& d = drawing();
    d.now.reset();
    if (t.device == nullptr || t.slot < 0 || t.slot >= rac::gs_gpu::kGsSlots) return;
    if (d.device == nullptr) {
        d.device = t.device;
        d.renderer = std::make_unique<WorldRenderer>(*d.device, kFirst, rac::gs_gpu::kGsSlots);
    }
    for (gpu::Buffer* b : d.staging[static_cast<size_t>(t.slot)]) d.device->destroy(b);
    d.staging[static_cast<size_t>(t.slot)].clear();
    std::optional<WorldFrames::Prepared> p = world_frames().prepare(id);
    if (!p || p->frame.model == nullptr || p->frame.model == d.failed) return;
    if (p->frame.model != d.model) {
        std::string error;
        if (!load(d, t.slot, p->frame.model, error)) {
            std::fprintf(stderr, "[native-world] %s\n", error.c_str());
            d.failed = p->frame.model;
            d.model.reset();
            return;
        }
    }
    std::vector<Relit> relit;
    for (const TieLight::Changes& c : p->before) relit.insert(relit.end(), c.relit.begin(), c.relit.end());
    relit.insert(relit.end(), p->frame.changes.relit.begin(), p->frame.changes.relit.end());
    d.renderer->begin_frame(t.slot, relit);  // (copied)
    d.now = std::move(p);
}

void scene_draw(uint32_t, const rac::gs_gpu::SceneTarget& t) {
    Drawing& d = drawing();
    if (!d.now) return;
    View v = d.now->frame.view;
    v.near_z = t.near_z / d.now->frame.w_scale;  // (the target's depth: near_z over the GS's w)
    d.renderer->draw(v, d.now->frame.list);
}

}  // namespace rac2::native
