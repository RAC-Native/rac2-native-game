#include <runtime/mrp/world_chain.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_page_filter.h>
#include <runtime/mrp/tie_mrp.h>

#include <cstdlib>
#include <vector>

namespace rac2::mrp {

namespace {
struct Note {
    uint32_t first, end;
    uint64_t vsync, tag0, tag1;
};
// (no lock: every caller is on the game's thread -- render_frame's notes, the DMA's sink asking for each VIF1 transfer, gpu_vsync;
// three locks a transfer were about 6 % of that thread)
std::vector<Note> g_cur, g_prev;
EePageFilter g_pages;  // (the pages g_cur's and g_prev's notes touch)
uint64_t g_vsync = 0;
}  // namespace

void world_chain_frame() {
    g_prev.swap(g_cur);
    g_cur.clear();
    g_pages.clear();
    for (const Note& n : g_prev) g_pages.add(n.first, n.end);
}

void world_chain_note(uint32_t first, uint32_t end) {
    first &= 0x01ffffffu;
    end &= 0x01ffffffu;
    if (end <= first) return;
    g_cur.push_back({first, end, g_vsync, ee_read<uint64_t>(first), ee_read<uint64_t>(first + 8)});
    g_pages.add(first, end);
}

bool world_chain_at(uint32_t addr) {
    addr &= 0x01ffffffu;
    if (!g_pages.maybe(addr)) return false;
    for (const auto* v : {&g_cur, &g_prev})
        for (const Note& n : *v)
            if (addr >= n.first && addr < n.end && n.vsync + 4 >= g_vsync && ee_read<uint64_t>(n.first) == n.tag0 &&
                ee_read<uint64_t>(n.first + 8) == n.tag1)
                return true;
    return false;
}

void world_chain_vsync() {
    ++g_vsync;
}

int world_chain_mode() {
    static const int mode = !world_native_on() ? 0 : std::getenv("RAC2_MRP_WORLD_CHAIN") != nullptr ? std::atoi(std::getenv("RAC2_MRP_WORLD_CHAIN")) : 1;
    return mode;
}

bool world_sides_on() {
    static const bool on = std::getenv("RAC2_MRP_WORLD_SIDES") == nullptr || std::atoi(std::getenv("RAC2_MRP_WORLD_SIDES")) != 0;
    return on;
}

int world_state_check() {
    static const int mode = std::getenv("RAC2_MRP_WORLD_STATE_CHECK") != nullptr ? std::atoi(std::getenv("RAC2_MRP_WORLD_STATE_CHECK")) : 0;
    return mode;
}

}  // namespace rac2::mrp
