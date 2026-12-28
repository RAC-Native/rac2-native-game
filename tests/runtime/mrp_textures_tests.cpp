// The .mrpt files' textures read one at a time (formats::TextureFile) against the whole file's (read_textures_by_index): the same
// textures, at addresses that stay, a file cut short anywhere the same textures before the cut.
#include <formats/mrp_textures.h>

#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

using namespace rac2::formats;

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    if (!ok) ++g_failed, std::fprintf(stderr, "FAILED: %s\n", what);
}
bool same(const Texture& a, const Texture& b) { return a.width == b.width && a.height == b.height && a.palette == b.palette && a.mips == b.mips; }

void compare(const std::string& path, std::size_t asked) {
    std::vector<Texture> whole;
    std::string whole_error, error;
    read_textures_by_index(path, whole, whole_error);
    TextureFile file(path);
    std::vector<const Texture*> at(asked);
    for (std::size_t k = 0; k < asked; ++k) {  // (out of order)
        const std::size_t i = (k * 7 + 3) % asked;
        std::string e;
        at[i] = file.get(i, e);
        if (!e.empty()) check(error.empty() && k == 0, "the error said once"), error = e;
    }
    check(error == whole_error, "the same error");
    for (std::size_t i = 0; i < asked; ++i) {
        check((at[i] != nullptr) == (i < whole.size()), "the same textures there");
        if (at[i] != nullptr && i < whole.size()) check(same(*at[i], whole[i]), "the same texture");
        std::string e;
        check(file.get(i, e) == at[i] && e.empty(), "the same address");
    }
}
}  // namespace

int main() {
    std::mt19937 rng(1);
    std::vector<Texture> tex(23);
    for (std::size_t i = 0; i < tex.size(); ++i) {
        Texture& t = tex[i];
        t.width = 8u << rng() % 5, t.height = 8u << rng() % 5;
        for (auto& c : t.palette) c = rng();
        for (std::size_t m = 0; m < 1 + i % 4; ++m) {
            t.mips.emplace_back((t.width >> m) * (t.height >> m));
            for (auto& p : t.mips.back()) p = static_cast<std::uint8_t>(rng());
        }
    }
    const std::string path = (std::filesystem::temp_directory_path() / "rac2_mrp_textures_test.mrpt").string();
    std::string error;
    check(write_textures(path, tex, error), "the file written");
    compare(path, tex.size() + 2);
    const auto size = std::filesystem::file_size(path);
    for (int k = 0; k < 200; ++k) {
        std::filesystem::resize_file(path, 0);
        check(write_textures(path, tex, error), "the file written again");
        std::filesystem::resize_file(path, k < 20 ? static_cast<std::uintmax_t>(k) : rng() % size);
        compare(path, tex.size() + 2);
    }
    std::filesystem::remove(path);
    compare(path, 2);
    if (g_failed == 0) std::printf("mrp textures: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
