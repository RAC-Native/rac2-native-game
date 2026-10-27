// See tfrag_assets.h.
#include <runtime/mrp/tfrag_assets.h>

#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/vu/vu1.h>

#include <algorithm>
#include <cstring>
#include <memory>

namespace rac2::mrp {

namespace {

// a VIF list (codes and their data) into the VU's memory; the program starts in it are not run
void vif_list(vu1::Vu1& vu, const std::uint8_t* p, std::size_t n) {
    for (std::size_t i = 0; i + 4 <= n;) {
        std::uint32_t code;
        std::memcpy(&code, p + i, 4);
        i += 4;
        const std::uint32_t nb = vu1::vif_data_bytes(vu, code);
        const std::uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd == 0x14 || cmd == 0x15 || cmd == 0x17) {
            i += nb;
            continue;
        }
        if (i + nb > n) break;
        vu1::vif1_command(vu, code & 0x7fffffffu, p + i, {});
        i += nb;
    }
}

}  // namespace

void tfrag_image(const formats::TfragEntry& t, int lod, TfragImage& out) {
    const formats::TfragLod& l = t.lods[static_cast<std::size_t>(lod)];
    auto run = [&](vu1::Vu1& vu) {
        for (const auto& r : l.refs) {
            if (r[1] == 0) continue;
            vu.cl = vu.wl = 4;  // (the chain's STCYCL before each REF)
            const std::size_t off = 16u * r[0], len = 16u * r[1];
            if (off + len > t.data.size()) continue;
            vif_list(vu, t.data.data() + off, len);
        }
    };
    // twice: on zeros, and on a marker, which the quadwords the lists do not write keep
    auto a = std::make_unique<vu1::Vu1>(), b = std::make_unique<vu1::Vu1>();
    std::fill(b->st.mem.begin(), b->st.mem.end(), static_cast<std::uint8_t>(0xa5));
    run(*a);
    run(*b);
    std::uint32_t top = 0;
    out.written.assign(kTfragImageQw, 0);
    for (std::uint32_t q = 0; q < kTfragImageQw; ++q) {
        bool marker = true;
        for (int k = 0; k < 16; ++k) marker = marker && b->st.mem[16 * q + static_cast<std::uint32_t>(k)] == 0xa5;
        out.written[q] = marker ? 0 : 1;
        if (!marker) top = q + 1;
    }
    out.written.resize(top);
    out.image.assign(a->st.mem.begin(), a->st.mem.begin() + static_cast<std::ptrdiff_t>(top) * 16);
}

}  // namespace rac2::mrp
