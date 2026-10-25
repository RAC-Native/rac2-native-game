// (testing, RAC2_MRP_ASSET_CHECK=<dir>) The MRP's exported textures (docs/formats/level-core.md, `rac2-extract export`)
// against the game's: every T8 texture with a CT32 CLUT the GS replica decodes is looked for, by content, among the
// exported ones (each mip of each texture of every level, its indices through its palette). The counts on stderr:
// those found, those not -- a texture the levels' data does not hold (the HUD's, the fonts', the effects', the
// frame's) is not, but one of an exported size that is not found is reported.
#include <runtime/gs/gs_emu.h>

#include <formats/mrp_textures.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <set>
#include <unordered_set>

namespace rac2::mrp {

namespace {

std::unordered_set<std::uint64_t> g_known;          // (the exported images' hashes)
std::set<std::pair<int, int>> g_sizes;              // (their sizes)
std::atomic<std::uint64_t> g_found{0}, g_missed{0}, g_other{0};
std::mutex g_mu;
std::set<std::uint64_t> g_seen;                     // (decodes counted once by content)

std::uint64_t image_hash(int w, int h, const std::uint32_t* px, std::size_t n) {
    std::uint64_t k = 0xcbf29ce484222325ull ^ (static_cast<std::uint64_t>(w) << 32 | static_cast<std::uint32_t>(h));
    for (std::size_t i = 0; i < n; ++i) k = (k ^ px[i]) * 0x100000001b3ull;
    return k;
}

void load(const std::string& dir) {
    std::size_t n = 0;
    for (int l = 0; l <= 26; ++l)
        for (const char* kind : {"tfrag", "moby", "tie", "shrub"}) {
            std::vector<formats::Texture> tex;
            std::string error;
            const auto path = std::filesystem::path(dir) / ("level" + std::to_string(l)) / (std::string("textures_") + kind + ".mrpt");
            if (!formats::read_textures(path.string(), tex, error)) continue;
            for (const formats::Texture& t : tex)
                for (std::size_t m = 0; m < t.mips.size(); ++m) {
                    const int w = t.width >> m, h = t.height >> m;
                    std::vector<std::uint32_t> px(t.mips[m].size());
                    for (std::size_t i = 0; i < px.size(); ++i) px[i] = t.palette[t.mips[m][i]];
                    g_known.insert(image_hash(w, h, px.data(), px.size()));
                    g_sizes.emplace(w, h);
                    ++n;
                }
        }
    std::fprintf(stderr, "[mrp-assets] %zu exported images (%zu distinct) from %s\n", n, g_known.size(), dir.c_str());
}

void on_decode(std::uint64_t tex0, const gs::TexImage& img) {
    const std::uint32_t psm = (tex0 >> 20) & 0x3f, cpsm = (tex0 >> 51) & 0xf, csm = (tex0 >> 55) & 1;
    if (psm != 0x13 || cpsm != 0 || csm != 0) return;
    const std::uint64_t k = image_hash(img.w, img.h, img.px.data(), img.px.size());
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_seen.insert(k).second) return;
    if (g_known.count(k) != 0) {
        ++g_found;
    } else if (g_sizes.count({img.w, img.h}) != 0) {
        if (++g_missed <= 12) std::fprintf(stderr, "[mrp-assets] a %dx%d T8 texture (TEX0 %016llx) is none of the exported\n", img.w, img.h, static_cast<unsigned long long>(tex0));
    } else {
        ++g_other;
    }
    const std::uint64_t t = g_found + g_missed + g_other;
    if ((t & (t - 1)) == 0 && t >= 16)
        std::fprintf(stderr, "[mrp-assets] %llu distinct T8 textures decoded: %llu exported, %llu of an exported size not, %llu of other sizes\n",
                     static_cast<unsigned long long>(t), static_cast<unsigned long long>(g_found.load()), static_cast<unsigned long long>(g_missed.load()),
                     static_cast<unsigned long long>(g_other.load()));
}

}  // namespace

// (rc_gpu's start) the check on, from RAC2_MRP_ASSET_CHECK
void asset_check_start() {
    const char* dir = std::getenv("RAC2_MRP_ASSET_CHECK");
    if (dir == nullptr || *dir == 0) return;
    load(dir);
    gs::set_decode_hook(on_decode);
}

}  // namespace rac2::mrp
