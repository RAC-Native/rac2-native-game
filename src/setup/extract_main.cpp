// rac2-extract: identifies the player's disc image, and writes the MRP's assets from it (docs/formats/level-core.md).
// Host code (the setup).
#include <formats/iso9660.h>
#include <formats/level_core.h>
#include <formats/mrp_textures.h>
#include <formats/mrp_mobys.h>
#include <formats/mrp_world.h>
#include <formats/sky.h>
#include <formats/tie_class.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace {

using namespace rac2::formats;

// export <out> [level ...]: each level's textures as <out>/level<n>/textures_<kind>.mrpt (all 27 levels by default)
int export_assets(const Iso& iso, int argc, char** argv) {
    const std::string out = argv[3];
    std::vector<int> levels;
    for (int i = 4; i < argc; ++i) levels.push_back(std::atoi(argv[i]));
    if (levels.empty())
        for (int l = 0; l <= 26; ++l) levels.push_back(l);
    int failed = 0;
    for (const int l : levels) {
        const auto t0 = std::chrono::steady_clock::now();
        LevelCore core;
        std::string error;
        if (!read_level_core(iso, l, core, error)) {
            std::fprintf(stderr, "level %d: %s\n", l, error.c_str());
            ++failed;
            continue;
        }
        const std::filesystem::path dir = std::filesystem::path(out) / ("level" + std::to_string(l));
        std::filesystem::create_directories(dir);
        std::printf("level %2d:", l);
        for (int k = 0; k < static_cast<int>(TextureKind::Count); ++k) {
            std::vector<Texture> tex;
            int bad = 0, elsewhere = 0;
            for (const TextureRecord& r : core.textures[static_cast<std::size_t>(k)]) {
                Texture t;
                const bool bank = k >= static_cast<int>(TextureKind::Particle);  // (the particles' and effects': their banks)
                if (!(bank ? decode_bank_texture(core, static_cast<TextureKind>(k), tex.size(), t, error) : decode_texture(core, r, t, error))) ++bad;
                elsewhere += t.mips.empty() ? 1 : 0;
                tex.push_back(std::move(t));
            }
            const std::string path = (dir / (std::string("textures_") + texture_kind_name(static_cast<TextureKind>(k)) + ".mrpt")).string();
            if (!write_textures(path, tex, error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                ++failed;
            }
            std::printf(" %s %zu%s%s", texture_kind_name(static_cast<TextureKind>(k)), tex.size(),
                        elsewhere != 0 ? (" (" + std::to_string(elsewhere) + " elsewhere)").c_str() : "", bad != 0 ? (" (" + std::to_string(bad) + " bad)").c_str() : "");
            failed += bad != 0;
        }
        {  // the world: the tie classes (world.mrpw)
            std::size_t packets = 0, verts = 0;
            int bad = 0;
            World world;
            auto& ties = world.ties;
            for (const ClassRecord& c : core.tie_classes) {
                TieClass t;
                if (!decode_tie_class(core, c, t, error)) {
                    if (bad++ < 3) std::fprintf(stderr, "level %d tie class %u: %s\n", l, c.id, error.c_str());
                    t = TieClass{};
                    t.id = c.id;
                }
                for (const auto& lod : t.lods)
                    for (const auto& p : lod) {
                        ++packets;
                        verts += p.verts.size();
                    }
                ties.push_back(std::move(t));
            }
            std::size_t spackets = 0;
            for (const ClassRecord& c : core.shrub_classes) {
                ShrubClass sc;
                if (!decode_shrub_class(core, c, sc, error)) {
                    if (bad++ < 3) std::fprintf(stderr, "level %d shrub class %u: %s\n", l, c.id, error.c_str());
                    sc = ShrubClass{};
                    sc.id = c.id;
                }
                spackets += sc.packets.size();
                world.shrubs.push_back(std::move(sc));
            }
            std::printf("; shrubs %zu packets", spackets);
            if (!decode_tfrags(core, world.tfrags, error)) {
                std::fprintf(stderr, "level %d tfrags: %s\n", l, error.c_str());
                ++bad;
            }
            std::printf("; tfrags %zu", world.tfrags.size());
            if (!write_world((dir / "world.mrpw").string(), world, error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                ++failed;
            }
            std::printf("; ties %zu packets %zu vertices%s", packets, verts, bad != 0 ? (" (" + std::to_string(bad) + " bad)").c_str() : "");
            failed += bad != 0;
        }
        {  // the moby classes (mobys.mrpm)
            std::vector<MobyClass> mobys;
            std::size_t decoded = 0, packets = 0;
            int bad = 0;
            for (const ClassRecord& c : core.moby_classes) {
                MobyClass m;
                if (!decode_moby_class(core, c, m, error)) {
                    if (bad++ < 3) std::fprintf(stderr, "level %d moby class %u: %s\n", l, c.id, error.c_str());
                    m = MobyClass{};
                    m.id = c.id;
                }
                decoded += m.decoded ? 1 : 0;
                packets += m.packets.size();
                mobys.push_back(std::move(m));
            }
            if (!write_mobys((dir / "mobys.mrpm").string(), mobys, error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                ++failed;
            }
            std::printf("; mobys %zu decoded, %zu packets%s", decoded, packets, bad != 0 ? (" (" + std::to_string(bad) + " bad)").c_str() : "");
            failed += bad != 0;
        }
        {  // the sky (sky.mrps)
            Sky sky;
            if (!decode_sky(core, sky, error) || !write_sky((dir / "sky.mrps").string(), sky, error)) {
                std::fprintf(stderr, "level %d sky: %s\n", l, error.c_str());
                ++failed;
            } else {
                std::size_t clusters = 0, tris = 0;
                for (const auto& sh : sky.shells)
                    for (const auto& c : sh.clusters) {
                        ++clusters;
                        tris += c.tris.size();
                    }
                std::printf("; sky %zu textures %zu shells %zu clusters %zu triangles", sky.textures.size(), sky.shells.size(), clusters, tris);
            }
        }
        std::printf("; %zu moby, %zu tie, %zu shrub classes (%.1f s)\n", core.moby_classes.size(), core.tie_classes.size(), core.shrub_classes.size(),
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    }
    // the hero's armors (armor/armor<k>.mrpm, textures_armor<k>.mrpt) and gadgets (gadgets/gadgets.mrpm), the levels' all
    {
        std::string error;
        std::vector<Armor> armors;
        std::vector<MobyClass> gadgets;
        if (!read_armors(iso, armors, error) || !read_gadgets(iso, gadgets, error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        const std::filesystem::path ad = std::filesystem::path(out) / "armor", gd = std::filesystem::path(out) / "gadgets";
        std::filesystem::create_directories(ad);
        std::filesystem::create_directories(gd);
        std::size_t packets = 0;
        for (std::size_t k = 0; k < armors.size(); ++k) {
            packets += armors[k].mesh.packets.size();
            if (!write_mobys((ad / ("armor" + std::to_string(k) + ".mrpm")).string(), {armors[k].mesh}, error) ||
                !write_textures((ad / ("textures_armor" + std::to_string(k) + ".mrpt")).string(), armors[k].textures, error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                ++failed;
            }
        }
        std::size_t gpackets = 0;
        for (const MobyClass& m : gadgets) gpackets += m.packets.size();
        if (!write_mobys((gd / "gadgets.mrpm").string(), gadgets, error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            ++failed;
        }
        std::printf("armors: %zu (%zu packets); gadgets: %zu classes (%zu packets)\n", armors.size(), packets, gadgets.size(), gpackets);
    }
    return failed != 0 ? 1 : 0;
}

// core <level> <dir>: a level's index, gs_ram and core_data, decompressed, as <dir>/level<n>_{index,gs_ram,core}.bin (study)
int dump_core(const Iso& iso, char** argv) {
    LevelCore core;
    std::string error;
    const int l = std::atoi(argv[3]);
    if (!read_level_core(iso, l, core, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    for (const auto& [name, blob] : {std::pair<const char*, const std::vector<std::uint8_t>*>{"index", &core.index}, {"gs_ram", &core.gs_ram}, {"core", &core.data}}) {
        const std::string path = std::string(argv[4]) + "/level" + std::to_string(l) + "_" + name + ".bin";
        std::FILE* f = std::fopen(path.c_str(), "wb");
        if (f == nullptr) return 1;
        std::fwrite(blob->data(), 1, blob->size(), f);
        std::fclose(f);
    }
    return 0;
}

// texture <mrpt> <index> <out.pam> [mip]: one texture's mip as an RGBA PAM (checking by eye)
int dump_texture(int argc, char** argv) {
    std::vector<Texture> tex;
    std::string error;
    if (!read_textures(argv[2], tex, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const std::size_t i = std::strtoul(argv[3], nullptr, 0), m = argc > 5 ? std::strtoul(argv[5], nullptr, 0) : 0;
    if (i >= tex.size() || m >= tex[i].mips.size()) {
        std::fprintf(stderr, "no such texture or mip\n");
        return 1;
    }
    const Texture& t = tex[i];
    const int w = t.width >> m, h = t.height >> m;
    std::FILE* f = std::fopen(argv[4], "wb");
    if (f == nullptr) return 1;
    std::fprintf(f, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", w, h);
    for (const std::uint8_t px : t.mips[m]) {
        std::uint32_t c = palette_colour(t, px);
        const std::uint32_t a = std::min(255u, ((c >> 24) & 0xff) * 2);
        c = (c & 0xffffff) | a << 24;
        std::fwrite(&c, 4, 1, f);
    }
    std::fclose(f);
    return 0;
}

}  // namespace

int run(int argc, char** argv);

int main(int argc, char** argv) {
    try {  // (a folder that cannot be made, say: said, not an abort without a word)
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "rac2-extract: %s\n", e.what());
        return 1;
    }
}

int run(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: rac2-extract <iso> identify|list | <iso> export <out> [level ...] | <iso> core <level> <dir> | texture <mrpt> <index> <out.pam> [mip]\n");
        return 2;
    }
    if (std::strcmp(argv[1], "texture") == 0 && argc >= 5) return dump_texture(argc, argv);
    rac2::formats::Iso iso;
    if (!iso.open(argv[1])) {
        std::fprintf(stderr, "%s\n", iso.error().c_str());
        return 1;
    }
    if (std::strcmp(argv[2], "export") == 0 && argc >= 4) return export_assets(iso, argc, argv);
    if (std::strcmp(argv[2], "core") == 0 && argc >= 5) return dump_core(iso, argv);
    if (std::strcmp(argv[2], "list") == 0) {
        for (const auto& [name, f] : iso.files()) std::printf("%8u %10u %s\n", f.lba, f.size, name.c_str());
        return 0;
    }
    std::vector<std::uint8_t> cnf;
    if (!iso.read_file("SYSTEM.CNF", cnf)) {
        std::fprintf(stderr, "no SYSTEM.CNF: not a PS2 disc\n");
        return 1;
    }
    std::fwrite(cnf.data(), 1, cnf.size(), stdout);
    return 0;
}
