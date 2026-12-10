// See image_table.h.
#include "game/image_table.h"

#include <runtime/recomp/rc_oracle.h>
#include <runtime/recomp/rc_runtime.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace rac2::game {

namespace {
const ImageTable kRows[] = {RAC2_IMAGE_ROWS};
}  // namespace

const ImageTable* image_table(const char* image) {
    if (image == nullptr) return nullptr;
    for (const ImageTable& t : kRows)
        if (std::strcmp(t.image, image) == 0) return &t;
    return nullptr;
}

const ImageTable* image_table() {
    // (the overlay's name is a pointer into its registration: the last one looked up kept)
    static const char* last = nullptr;
    static const ImageTable* row = nullptr;
    const char* name = rc::overlay_name();
    if (name != last) {
        last = name;
        row = image_table(name);
    }
    return row;
}

const ImageTable* image_tables(int* n) {
    *n = static_cast<int>(std::size(kRows));
    return kRows;
}

const ImageTable& image_row(const char* port) {
    const ImageTable* t = image_table();
    if (t == nullptr) {
        std::fprintf(stderr, "[port] %s: no images' table row for the overlay %s\n", port, rc::overlay_name() ? rc::overlay_name() : "-");
        std::abort();
    }
    return *t;
}

void register_copies(uint32_t (*addr)(const ImageTable&), rc::Fn port, const char* name) {
    if (const char* gen = std::getenv("RAC2_GENERATED")) {
        const std::string list = std::string(",") + gen + ",";
        if (list.find(std::string(",") + name + ",") != std::string::npos) {
            std::fprintf(stderr, "[port] %s: the generated copies (RAC2_GENERATED)\n", name);
            return;
        }
    }
    std::vector<rc::Site> sites;
    for (const ImageTable& t : kRows) sites.push_back({t.image, addr(t)});
    rc::register_port_copies(sites, port, name, rc::Ret::None);
}

void register_copies(uint32_t (*addr)(const ImageTable&), rc::Fn port, const char* name, rc::Ret ret) {
    if (const char* gen = std::getenv("RAC2_GENERATED")) {
        const std::string list = std::string(",") + gen + ",";
        if (list.find(std::string(",") + name + ",") != std::string::npos) {
            std::fprintf(stderr, "[port] %s: the generated copies (RAC2_GENERATED)\n", name);
            return;
        }
    }
    std::vector<rc::Site> sites;
    for (const ImageTable& t : kRows)
        if (addr(t) != 0) sites.push_back({t.image, addr(t)});  // (0: none in that image)
    rc::register_port_copies(sites, port, name, ret);
}

}  // namespace rac2::game
