#include <runtime/mrp/world_chain.h>

#include <runtime/mrp/tie_mrp.h>

#include <cstdlib>
#include <mutex>
#include <utility>
#include <vector>

namespace rac2::mrp {

namespace {
std::mutex g_mu;
std::vector<std::pair<uint32_t, uint32_t>> g_cur, g_prev;
}  // namespace

void world_chain_frame() {
    std::lock_guard<std::mutex> lock(g_mu);
    g_prev.swap(g_cur);
    g_cur.clear();
}

void world_chain_note(uint32_t first, uint32_t end) {
    if (end <= first) return;
    std::lock_guard<std::mutex> lock(g_mu);
    g_cur.emplace_back(first & 0x01ffffffu, end & 0x01ffffffu);
}

bool world_chain_at(uint32_t addr) {
    addr &= 0x01ffffffu;
    std::lock_guard<std::mutex> lock(g_mu);
    for (const auto& v : {&g_cur, &g_prev})
        for (const auto& [a, b] : *v)
            if (addr >= a && addr < b) return true;
    return false;
}

int world_chain_mode() {
    static const int mode = !world_native_on() ? 0 : std::getenv("RAC2_MRP_WORLD_CHAIN") != nullptr ? std::atoi(std::getenv("RAC2_MRP_WORLD_CHAIN")) : 1;
    return mode;
}

int world_state_check() {
    static const int mode = std::getenv("RAC2_MRP_WORLD_STATE_CHECK") != nullptr ? std::atoi(std::getenv("RAC2_MRP_WORLD_STATE_CHECK")) : 0;
    return mode;
}

}  // namespace rac2::mrp
