// See fx_native.h.
#include <runtime/mrp/fx_native.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_page_filter.h>

#include <cstdlib>
#include <string>
#include <vector>

namespace rac2::mrp {

namespace {
struct Note {
    uint32_t first, end;
    uint64_t vsync, tag0, tag1;
    uint8_t kind;
};
// (no lock: every caller is on the game's thread -- render_frame's notes, the DMA's sink asking for each VIF1 transfer, gpu_vsync;
// three locks a transfer were about 6 % of that thread)
std::vector<Note> g_cur, g_prev;
EePageFilter g_pages;  // (the pages g_cur's and g_prev's notes touch)
uint64_t g_vsync = 0;
}  // namespace

const char* fx_kind_name(uint8_t kind) {
    static const char* const names[kFxKinds] = {"none", "draw list d880", "lens flares", "decals", "particles", "draw list da80", "sparkles",
                                                "callbacks", "screen effects"};
    return kind < kFxKinds ? names[kind] : "?";
}

bool fx_native_on() {
    static const bool on = [] {
        const char* r = std::getenv("RAC2_RENDERER");
        if (r == nullptr || std::string(r) != "mrp") return false;
        const char* e = std::getenv("RAC2_MRP_FX");
        return e == nullptr || (std::string(e) != "replica" && std::string(e) != "0");
    }();
    return on;
}

bool fx_marks_on() {
    static const bool on = [] {
        const char* r = std::getenv("RAC2_RENDERER");
        return r != nullptr && std::string(r) == "mrp";
    }();
    return on;
}

void fx_frame() {
    g_prev.swap(g_cur);
    g_cur.clear();
    g_pages.clear();
    for (const Note& n : g_prev) g_pages.add(n.first, n.end);
}

void fx_note(uint8_t kind, uint32_t first, uint32_t end) {
    first &= 0x01ffffffu;
    end &= 0x01ffffffu;
    if (end <= first || end - first >= 0x100000u) return;
    g_cur.push_back({first, end, g_vsync, ee_read<uint64_t>(first), ee_read<uint64_t>(first + 8), kind});
    g_pages.add(first, end);
}

uint8_t fx_at(uint32_t addr) {
    addr &= 0x01ffffffu;
    if (!g_pages.maybe(addr)) return 0;
    for (const auto* v : {&g_cur, &g_prev})
        for (const Note& n : *v)
            if (addr >= n.first && addr < n.end && n.vsync + 4 >= g_vsync && ee_read<uint64_t>(n.first) == n.tag0 &&
                ee_read<uint64_t>(n.first + 8) == n.tag1)
                return n.kind;
    return 0;
}

void fx_vsync() {
    ++g_vsync;
}

}  // namespace rac2::mrp
