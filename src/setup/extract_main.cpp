// rac2-extract: identifies the player's disc image. Host code (the setup).
#include <formats/iso9660.h>

#include <cstdio>
#include <cstring>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: rac2-extract <iso> identify|list\n");
        return 2;
    }
    rac2::formats::Iso iso;
    if (!iso.open(argv[1])) {
        std::fprintf(stderr, "%s\n", iso.error().c_str());
        return 1;
    }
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
