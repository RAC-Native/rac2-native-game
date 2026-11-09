// See d2_native.h.
#include <runtime/mrp/d2_native.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_page_filter.h>
#include <runtime/mrp/chain_2d.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

namespace rac2::mrp {

namespace {

// a call's primitive and the packet it wrote: its bytes' hash (the memory as the call left it: the 2D's packet buffers are written
// again two frames later, and not every writer of them is a call made here)
struct Note {
    D2Quad q;
    uint32_t lo = 0, hi = 0;
    uint64_t hash = 0;
    uint64_t vsync = 0;
};
std::unordered_map<uint32_t, Note> g_notes;  // (by the address of the packet's data, past its DMA tag)
EePageFilter g_pages;                        // (the pages the notes' packets touch: the sink's other transfers answered at once)
uint64_t g_vsync = 0;
uint64_t g_noted = 0, g_stale = 0;
std::atomic<uint64_t> g_sent{0};

uint64_t bytes_hash(uint32_t lo, uint32_t hi) {
    const uint8_t* p = ee_detail::g_ram + lo;
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = 0; i < hi - lo; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
        h = (h ^ w) * 1099511628211ull;
    }
    return h;
}

}  // namespace

int d2_mode() {
    static const int mode = [] {
        if (chain_2d_mode() != 1) return 0;  // (the MRP's 2D reader drawing: RAC2_RENDERER=mrp, RAC2_MRP_CHAIN=mrp)
        const char* e = std::getenv("RAC2_MRP_2D_CALLS");
        if (e == nullptr) return 1;
        if (std::string(e) == "check") return 2;
        return std::atoi(e) != 0 ? 1 : 0;
    }();
    return mode;
}

void d2_note(uint32_t lo, uint32_t hi, const D2Quad& q) {
    lo &= 0x01ffffffu, hi &= 0x01ffffffu;
    if (hi <= lo + 16 || hi > 0x02000000u) return;
    Note& n = g_notes[lo + 16];
    n.q = q;
    n.lo = lo, n.hi = hi;
    n.hash = bytes_hash(lo, hi);
    n.vsync = g_vsync;
    g_pages.add(lo + 16, hi);
    ++g_noted;
}

const D2Quad* d2_at(uint32_t addr, uint32_t qwc) {
    addr &= 0x01ffffffu;
    if (!g_pages.maybe(addr)) return nullptr;
    auto it = g_notes.find(addr);
    if (it == g_notes.end()) return nullptr;
    const Note& n = it->second;
    if (n.hi - n.lo - 16 != qwc * 16u) return nullptr;
    if (bytes_hash(n.lo, n.hi) != n.hash) {  // (written again since by another)
        ++g_stale;
        g_notes.erase(it);
        return nullptr;
    }
    return &n.q;
}

void d2_sent() { g_sent.fetch_add(1, std::memory_order_relaxed); }

void d2_vsync() {
    ++g_vsync;
    // (a packet is sent the frame after it was written: the notes of three vsyncs ago and older forgotten, the filter made again)
    bool dropped = false;
    for (auto it = g_notes.begin(); it != g_notes.end();) {
        if (it->second.vsync + 3 < g_vsync) {
            it = g_notes.erase(it);
            dropped = true;
        } else {
            ++it;
        }
    }
    if (dropped) {
        g_pages.clear();
        for (const auto& [a, n] : g_notes) g_pages.add(a, n.hi);
    }
    static const bool stats = std::getenv("RAC2_MRP_2D_CALLS_STATS") != nullptr || d2_mode() == 2;
    if (stats && g_vsync % 600 == 0)
        std::fprintf(stderr, "[mrp-2d-calls] vsync %llu: %llu primitives made by the calls, %llu handed on in their packets' place, %llu packets written again "
                             "since\n",
                     static_cast<unsigned long long>(g_vsync), static_cast<unsigned long long>(g_noted),
                     static_cast<unsigned long long>(g_sent.load()), static_cast<unsigned long long>(g_stale));
}

}  // namespace rac2::mrp
