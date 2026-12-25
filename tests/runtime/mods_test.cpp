// The player's mods as the game reads them (runtime/kernel/mods.cpp), on made-up mods and a made-up disc image: no disc and no assets
// needed. docs/mods.md. Each case is a run of its own (the mods are found once a run): the program starts itself with the case's name.
#include <platform/platform.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/mod_steps.h>
#include <runtime/kernel/mods.h>

#include <rac/content/sector_overlay.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace rac2;

namespace {
int g_bad = 0;
#define CHECK(x) ((x) ? void() : (void)(++g_bad, std::printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #x)))

void put(const fs::path& p, const std::string& s) {
    if (p.has_parent_path()) fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
std::string image() {
    std::string disc(32 * 2048, '\0');
    for (size_t i = 0; i < disc.size(); ++i) disc[i] = static_cast<char>(i / 2048 + 1);
    return disc;
}
std::string table() {
    std::ifstream f(mods_file("textures", "mrp/a.mrpt", "own"), std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

void none() {
    std::string got(32 * 2048, '\0');
    CHECK(disc_read(0, 32, got.data()) && got == image());
    CHECK(mods_file("textures", "mrp/a.mrpt", "own") == "own" && mods_library().list().empty());
}
void modded() {
    std::string got(32 * 2048, '\0'), want = image();
    std::memset(want.data() + 4 * 2048, 'x', 2048);
    CHECK(disc_read(0, 32, got.data()) && got == want);
    CHECK(disc_read_image(0, 32, got.data()) && got == image());
    CHECK(table() == "mine");
    CHECK(mods_library().list().size() == 2 && mods_library().active_count() == 1);  // (the other one waits for the setup)
    // (a read that ends inside a sector, as a file's: nothing written past its end)
    std::vector<uint8_t> part(2048 + 100 + 8, 0xee);
    disc_mods_after_read(3, 2148, part.data());
    CHECK(part[2047] == 0xee && part[2048] == 'x' && part[2147] == 'x' && part[2148] == 0xee);
}

int run(const std::string& self, const char* name) {
#if defined(_WIN32)
    const int r = std::system(("\"\"" + self + "\" " + name + "\"").c_str());
#else
    const int r = std::system(("\"" + self + "\" " + name).c_str());
#endif
    std::printf("%s: %s\n", name, r == 0 ? "ok" : "FAILED");
    std::fflush(stdout);
    return r == 0 ? 0 : 1;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) {
        mods_install("disc.iso");
        std::string(argv[1]) == "modded" ? modded() : none();
        return g_bad == 0 ? 0 : 1;
    }
    const std::string self = fs::absolute(argv[0]).string();
    const fs::path root = fs::temp_directory_path() / "rac2-mods-test";
    fs::remove_all(root);
    fs::create_directories(root);
    fs::current_path(root);
    const std::string disc = image();
    put("disc.iso", disc);
    platform::set_environment("RAC2_ISO", "disc.iso");
    platform::set_environment("RAC2_MODS_FILE", "chosen.txt");
    int bad = run(self, "none");
    put("mods/one/textures/mrp/a/0.png", "x");
    put("mods/new/textures/mrp/a/0.png", "x");
    const fs::path build = "assets/generated/mods/one";
    const rac::content::ToolCooker c(mod_steps()[0].tool, {}, "python3");
    put(build / "textures.json", "{\"cooker\": \"textures\", \"version\": " + std::to_string(c.version()) + ", \"inputs\": \"" +
                                     rac::content::stamp_text(c.inputs("mods/one")) + "\"}");
    put(build / "textures.log", "");
    put(build / "textures/mrp/a.mrpt", "mine");
    char orig[32];
    std::snprintf(orig, sizeof orig, "fnv1a64 %016llx", static_cast<unsigned long long>(rac::content::SectorOverlay::stamp(disc.data() + 4 * 2048, 2048)));
    put(build / "sectors/00000004.bin", std::string(2048, 'x'));
    put(build / "sectors/00000004.orig", orig);
    bad += run(self, "modded");
    platform::set_environment("RAC2_MODS", "0");
    bad += run(self, "none");
    std::printf(bad == 0 ? "mods: passed\n" : "mods: %d case(s) FAILED\n", bad);
    return bad;
}
