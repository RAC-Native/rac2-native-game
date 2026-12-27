#include "native/moby_cast.h"

#include <formats/moby_class.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

namespace rac2::native {

namespace {
constexpr std::uint32_t kAlphaTest = 0x60;  // (the mobys' pass: TEST 5360b, alpha >= 0x60 of 0x80; under it no depth is written)
constexpr std::uint32_t kSolid = 0x78;      // (the engine's, mesh_builder.cpp)
}  // namespace

bool moby_source(const formats::MobyClass& c, rac::level::MobySource& out, std::string& error) {
    if (!c.decoded || c.high_count == 0) return error = "no mesh of its own", false;
    // (as an armor's file: a header with the counts and the packets' table, 16 bytes a packet)
    std::vector<std::uint8_t> file(16 + 16 * c.packets.size());
    const auto put = [&](std::size_t at, auto v) { std::memcpy(file.data() + at, &v, sizeof v); };
    const auto add = [&](const std::vector<std::uint8_t>& bytes) {
        const auto at = static_cast<std::uint32_t>(file.size());
        file.insert(file.end(), bytes.begin(), bytes.end());
        file.resize((file.size() + 15) & ~std::size_t{15});
        return at;
    };
    put(0, c.high_count), put(1, c.low_count), put(4, std::uint32_t{16});
    std::size_t entry = 16;
    for (const std::uint8_t lod : {0, 1})
        for (const formats::MobyPacket& p : c.packets) {
            if (p.lod != lod) continue;
            const std::uint32_t vif = add(p.vif), data = add(p.vdata);
            put(entry, vif), put(entry + 4, static_cast<std::uint16_t>((p.vif.size() + 15) / 16));
            put(entry + 8, data), put(entry + 12, static_cast<std::uint8_t>((p.vdata.size() + 15) / 16));
            entry += 16;
        }
    if (entry != 16 + 16 * (std::size_t{c.high_count} + c.low_count)) return error = "packets missing", false;
    out = {};
    if (!rac::formats::read_moby_mesh(file, out.shape, error)) return false;
    out.name = c.id;
    out.shape.joints = c.joint_count, out.shape.scale = c.scale, out.shape.bounds = c.bsphere;
    out.textures = c.textures;
    return true;
}

std::shared_ptr<const rac::level::MobyModels> moby_casters(std::vector<rac::level::MobySource> classes, std::vector<rac::formats::Texture> textures) {
    if (classes.empty() || textures.empty()) return nullptr;
    enum : std::uint8_t { Solid, Cut, Empty };
    std::vector<std::uint8_t> kinds(textures.size(), Solid), used(textures.size());
    for (std::size_t i = 0; i < textures.size(); ++i) {
        const rac::formats::Texture& t = textures[i];
        if (t.mips.empty()) continue;
        std::array<std::uint32_t, 256> alpha;
        for (std::uint32_t k = 0; k < alpha.size(); ++k) alpha[k] = rac::formats::palette_colour(t, k) >> 24;
        std::uint32_t least = 0xff, most = 0;
        for (const std::uint8_t k : t.mips[0]) least = std::min(least, alpha[k]), most = std::max(most, alpha[k]);
        kinds[i] = least >= kSolid ? Solid : most >= kAlphaTest ? Cut : Empty;
    }
    for (rac::level::MobySource& s : classes)
        for (rac::formats::MobyDetail& d : s.shape.details)
            std::erase_if(d.parts, [&](rac::formats::MobyPart& p) {
                const std::size_t local = static_cast<std::size_t>(p.texture);
                const std::size_t own = p.texture >= 0 && local < s.textures.size() ? s.textures[local] : textures.size();
                const std::uint8_t kind = own < kinds.size() ? kinds[own] : Solid;
                if (kind == Solid) p.texture = -1, p.use = {};
                else used[own] = 1;
                return kind == Empty;
            });
    for (std::size_t i = 0; i < textures.size(); ++i)
        if (used[i] == 0 || kinds[i] != Cut) textures[i].mips.clear();
    auto own = std::make_shared<rac::level::OwnTextures>();
    own->of[rac::level::kMobys] = std::move(textures);
    return rac::level::make_moby_models(classes, std::move(own));
}

bool wholly_seen(const rac::scene::View& v, const rac::scene::Sphere& s) {
    const rac::scene::Vec3 d{s.centre.x - v.eye.x, s.centre.y - v.eye.y, s.centre.z - v.eye.z};
    const auto along = [&](const rac::scene::Vec3& a) { return d.x * a.x + d.y * a.y + d.z * a.z; };
    const float z = along(v.forward), r = 1.1f * s.radius;
    const auto inside = [&](float across, float tan) { return tan * z - std::fabs(across) >= std::sqrt(1.0f + tan * tan) * r; };
    return z > r && inside(along(v.right), v.tan_x) && inside(along(v.up), v.tan_y);
}

}  // namespace rac2::native
