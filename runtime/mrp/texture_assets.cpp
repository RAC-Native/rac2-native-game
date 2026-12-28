// See texture_assets.h.
#include <runtime/mrp/texture_assets.h>

#include <formats/mrp_textures.h>
#include <platform/platform.h>
#include <runtime/kernel/mods.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace rac2::mrp {

namespace {

struct Ref {
    std::uint16_t file;
    std::uint16_t index;
    std::uint8_t mip;
};

std::vector<std::string> g_files;                          // the .mrpt files (the index's numbering)
std::unordered_map<std::uint64_t, Ref> g_index;            // an image's hash -> where it is
std::atomic<bool> g_ready{false};                           // (the index built: read without the lock from then on)
std::mutex g_mu;                                            // the files' textures, read on demand
std::unordered_map<std::uint16_t, formats::TextureFile> g_loaded;  // (each holds the textures asked for, not the whole file)

}  // namespace

std::filesystem::path assets_dir() {
    if (const char* d = std::getenv("RAC2_MRP_ASSETS"); d != nullptr && *d != 0) return d;
    std::error_code ec;
    const std::filesystem::path exe = platform::executable_path();
    for (const std::filesystem::path& base : {exe.empty() ? std::filesystem::path() : exe.parent_path().parent_path(), std::filesystem::current_path(ec)}) {
        const std::filesystem::path p = base / "assets" / "generated" / "mrp";
        if (!base.empty() && std::filesystem::is_directory(p, ec)) return p;
    }
    return {};
}

namespace {

void build(std::filesystem::path dir) {
    std::size_t images = 0;
    std::vector<std::filesystem::path> paths;
    for (int l = 0; l <= 30; ++l)
        for (const char* kind : {"tfrag", "tie", "shrub", "moby", "particle", "effect"})
            paths.push_back(dir / ("level" + std::to_string(l)) / (std::string("textures_") + kind + ".mrpt"));
    for (int k = 0; k < 64; ++k) paths.push_back(dir / "armor" / ("textures_armor" + std::to_string(k) + ".mrpt"));
    std::error_code ec;
    for (const std::filesystem::path& path : paths) {
        if (!std::filesystem::is_regular_file(path, ec) || g_files.size() >= 0xffff) continue;
        std::vector<formats::Texture> tex;
        std::string error;
        if (!formats::read_textures(path.string(), tex, error)) continue;
        const auto file = static_cast<std::uint16_t>(g_files.size());
        // (found by the disc's picture, shown from a mod's table when one has it: docs/mods.md)
        g_files.push_back(mods_file("textures", "mrp/" + path.lexically_relative(dir).generic_string(), path.string()));
        std::vector<std::uint32_t> px;
        for (std::size_t i = 0; i < tex.size() && i < 0xffff; ++i) {
            const formats::Texture& t = tex[i];
            for (std::size_t m = 0; m < t.mips.size(); ++m) {
                const int w = std::max(static_cast<int>(t.width >> m), 1), h = std::max(static_cast<int>(t.height >> m), 1);
                px.resize(t.mips[m].size());
                for (std::size_t j = 0; j < px.size(); ++j) px[j] = formats::palette_colour(t, t.mips[m][j]);
                // (the first wins: the same image in several levels is the same texture)
                g_index.emplace(image_hash(w, h, px.data(), px.size()), Ref{file, static_cast<std::uint16_t>(i), static_cast<std::uint8_t>(m)});
                ++images;
            }
        }
    }
    std::fprintf(stderr, "[mrp] the full textures: %zu images (%zu distinct) from %zu files in %s\n", images, g_index.size(), g_files.size(),
                 dir.string().c_str());
    g_ready.store(true, std::memory_order_release);
}

}  // namespace

bool texture_assets_start() {
    static std::once_flag once;
    static bool ok = false;
    std::call_once(once, [] {
        const std::filesystem::path dir = assets_dir();
        if (dir.empty()) {
            std::fprintf(stderr, "[mrp] no MRP assets (assets/generated/mrp, RAC2_MRP_ASSETS): the textures are the GS's\n");
            return;
        }
        ok = true;
        std::thread(build, dir).detach();
    });
    return ok;
}

bool texture_assets_ready() { return g_ready.load(std::memory_order_acquire); }

const formats::Texture* texture_asset(std::uint64_t hash, int& mip, std::uint64_t& id) {
    if (!g_ready.load(std::memory_order_acquire)) return nullptr;
    const auto it = g_index.find(hash);
    if (it == g_index.end()) return nullptr;
    const Ref r = it->second;
    std::lock_guard<std::mutex> lock(g_mu);
    std::string error;
    const formats::Texture* t = g_loaded.try_emplace(r.file, g_files[r.file]).first->second.get(r.index, error);
    if (!error.empty()) std::fprintf(stderr, "[mrp] %s\n", error.c_str());
    if (t == nullptr || r.mip >= t->mips.size()) return nullptr;
    mip = r.mip;
    id = static_cast<std::uint64_t>(r.file) << 16 | r.index;
    return t;
}

}  // namespace rac2::mrp
