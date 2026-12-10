// The images' table (docs/image-table.md): RC2's engine is linked again into every image (front, level00 .. level26) at
// its own addresses, so one hand port serves all of a function's copies by reading its globals and callees here (rac1's
// `OV()` through its overlay maps). Generated and checked against the disc by tools/recomp/image_table.py
// (image_table.inc): every field found in every image, one address each.
#ifndef RAC2_GAME_IMAGE_TABLE_H
#define RAC2_GAME_IMAGE_TABLE_H

#include "game/image_table.inc"

#include <runtime/recomp/rc_oracle.h>
#include <runtime/recomp/rc_runtime.h>

#include <cstdint>

namespace rac2::game {

struct ImageTable {
    const char* image;      // "front", "level00" .. "level26"
    uint32_t render_frame;  // the frame's drawing (L1 0x2db388)
    uint32_t gp;            // (the resident code's: the same in every image)
    struct Globals {
#define RAC2_FIELD(name, l1) uint32_t name;
        RAC2_IMAGE_GLOBALS(RAC2_FIELD)
    } g;
    struct Functions {  // render_frame's callees (and theirs: fog_setup's, packet_mark's globals are in g)
        RAC2_IMAGE_FUNCTIONS(RAC2_FIELD)
#undef RAC2_FIELD
    } f;
};

// The table of the overlay loaded now (rc::overlay_name), or null (none, or one with no row).
const ImageTable* image_table();
// The row of a named image, or null.
const ImageTable* image_table(const char* image);
// All the rows (28).
const ImageTable* image_tables(int* n);
// The row of the overlay loaded now; a port's way in (it stops the game, naming the port, when there is none).
const ImageTable& image_row(const char* port);

// A port of one of the table's functions registered over every image's copy (rc::register_port_copies: the oracle's /
// the port checker's name), unless RAC2_GENERATED names it (a comma list: the generated copies kept, for comparison).
void register_copies(uint32_t (*addr)(const ImageTable&), rc::Fn port, const char* name);
// The same with what the port returns (the oracle compares it), the images where the table has no copy (0) left out.
void register_copies(uint32_t (*addr)(const ImageTable&), rc::Fn port, const char* name, rc::Ret ret);

}  // namespace rac2::game

#endif
