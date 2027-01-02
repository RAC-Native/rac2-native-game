// See fx_native.h.
#include <runtime/mrp/fx_native.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_page_filter.h>
#include <runtime/mrp/mark_cache.h>

#include <atomic>
#include <cstdio>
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
uint64_t g_gen = 0;  // (mark_cache.h: moved at each note, frame and vsync)
MarkCache g_cache;

bool valid(const Note& n) { return n.vsync + 4 >= g_vsync && ee_read<uint64_t>(n.first) == n.tag0 && ee_read<uint64_t>(n.first + 8) == n.tag1; }

// the scan (an address on a page the notes touch): the producer of the first valid note covering `addr`; `e` the range the answer
// holds for and its note (mark_cache.h), e.gen ~0 when it is not to be kept
uint8_t fx_scan(uint32_t addr, MarkCache::Entry& e) {
    e.gen = g_gen;
    e.lo = 0, e.hi = 0x04000000u;  // (the 64 MB: the EE's 32 and the host's lists above them)
    e.check = 0;
    e.val = 0;
    int covering = 0;
    for (const auto* v : {&g_cur, &g_prev})
        for (const Note& n : *v) {
            mark_bounds(addr, n.first, n.end, e.lo, e.hi);
            if (addr < n.first || addr >= n.end) continue;
            ++covering;
            if (e.val == 0 && valid(n)) e.val = n.kind, e.check = n.first, e.tag0 = n.tag0, e.tag1 = n.tag1;
        }
    // (kept: no note there, or one valid note -- checked again at each use)
    if (covering > 1 || (covering == 1 && e.val == 0)) e.gen = ~0ull;
    return static_cast<uint8_t>(e.val);
}

std::atomic<uint64_t> g_check_n[3][2];
}  // namespace

bool marks_check_on() {
    static const bool on = std::getenv("RAC2_MRP_MARKS_CHECK") != nullptr && std::atoi(std::getenv("RAC2_MRP_MARKS_CHECK")) != 0;
    return on;
}

void marks_check(int kind, bool same) { g_check_n[kind][same ? 0 : 1].fetch_add(1, std::memory_order_relaxed); }

void marks_check_vsync() {
    static uint64_t n = 0;
    if (!marks_check_on() || ++n % 600 != 0) return;
    std::fprintf(stderr, "[mrp-marks] check: the HUD's %llu answers from the cache, %llu different; the effects' %llu, %llu; the sky's %llu, %llu\n",
                 (unsigned long long)g_check_n[0][0].load(), (unsigned long long)g_check_n[0][1].load(), (unsigned long long)g_check_n[1][0].load(),
                 (unsigned long long)g_check_n[1][1].load(), (unsigned long long)g_check_n[2][0].load(), (unsigned long long)g_check_n[2][1].load());
}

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

bool fx_marks_env() {
    const char* r = std::getenv("RAC2_RENDERER");
    return r != nullptr && std::string(r) == "mrp";
}

void fx_frame() {
    ++g_gen;
    g_prev.swap(g_cur);
    g_cur.clear();
    g_pages.clear();
    for (const Note& n : g_prev) g_pages.add(n.first, n.end);
}

void fx_note(uint8_t kind, uint32_t first, uint32_t end) {
    first &= 0x03ffffffu;
    end &= 0x03ffffffu;
    if (end <= first || end - first >= 0x100000u) return;
    ++g_gen;
    g_cur.push_back({first, end, g_vsync, ee_read<uint64_t>(first), ee_read<uint64_t>(first + 8), kind});
    g_pages.add(first, end);
}

uint8_t fx_at(uint32_t addr) {
    addr &= 0x03ffffffu;
    if (!g_pages.maybe(addr)) return 0;  // (most transfers: a page no note touches -- a moby's model data a ref tag points to)
    if (const MarkCache::Entry* c = g_cache.find(g_gen, addr);
        c != nullptr && (c->check == 0 || (ee_read<uint64_t>(c->check) == c->tag0 && ee_read<uint64_t>(c->check + 8) == c->tag1))) {
        if (marks_check_on()) {
            MarkCache::Entry e;
            marks_check(1, fx_scan(addr, e) == c->val);
        }
        return static_cast<uint8_t>(c->val);
    }
    MarkCache::Entry e;
    const uint8_t kind = fx_scan(addr, e);
    if (e.gen != ~0ull) g_cache.put(e);
    return kind;
}

void fx_vsync() {
    ++g_vsync;
    ++g_gen;
    marks_check_vsync();
}

}  // namespace rac2::mrp
