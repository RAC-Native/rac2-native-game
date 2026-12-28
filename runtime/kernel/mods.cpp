// See mods.h.
#include "mods.h"

#include "disc.h"
#include "mod_steps.h"

#include <cstdint>
#include <filesystem>
#include <system_error>

namespace rac2 {

namespace {
std::string g_image;  // (the image the host was given)

rac::mods::Builds::Disc disc() {
    const std::string path = g_image.empty() ? disc_path() : g_image;
    disc_open(path);
    std::error_code ec;
    const auto bytes = std::filesystem::file_size(path, ec);
    // (each patch taken only when the sectors it replaces are this disc's as it was made from: another region's are not)
    return {ec ? 0 : bytes / 2048, [](std::uint64_t lba, std::uint64_t n, void* dst) {
        return lba + n <= 0xffffffffu && disc_read_image(static_cast<uint32_t>(lba), static_cast<uint32_t>(n), dst);
    }};
}

rac::mods::Installed& mods() {
    static rac::mods::Installed m({"rac2", "rac2-native", mod_steps(), disc});
    return m;
}

void mods_sectors(uint32_t lba, uint32_t sectors, void* dst) { mods().builds().disc_sectors(lba, sectors, dst); }
}  // namespace

void mods_install(const std::string& iso) {
    g_image = iso;
    disc_set_sectors_hook(mods_sectors);
}

rac::mods::Library& mods_library() { return mods().library(); }

std::string mods_file(const std::string& sub, const std::string& rel, const std::string& fallback) {
    return mods().builds().file(sub, rel, fallback);
}

}  // namespace rac2
