// See image_table.h.
#include "game/image_table.h"

#include <runtime/recomp/rc_runtime.h>

#include <cstring>
#include <iterator>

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

}  // namespace rac2::game
