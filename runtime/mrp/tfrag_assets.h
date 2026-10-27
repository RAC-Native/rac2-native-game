// The MRP's tfrag assets (src/formats/tfrag.h) as the tfrag program finds them: an entry's image for a level of detail -- what its
// lists unpack into the input buffer (0x148 quadwords from the buffer's base), as rac1-native's tfrag_image -- and which of its
// quadwords the lists write (the rest the frame's: the view matrix, the lit colours, what the buffer held before).
#ifndef RAC2_RUNTIME_MRP_TFRAG_ASSETS_H
#define RAC2_RUNTIME_MRP_TFRAG_ASSETS_H

#include <formats/tfrag.h>

#include <cstdint>
#include <vector>

namespace rac2::mrp {

struct TfragImage {
    std::vector<std::uint8_t> image;    // 16 bytes a quadword, up to the last one written
    std::vector<std::uint8_t> written;  // per quadword: 1 if a list wrote it
};
void tfrag_image(const formats::TfragEntry& t, int lod, TfragImage& out);

}  // namespace rac2::mrp

#endif
