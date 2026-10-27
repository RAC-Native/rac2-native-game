// See moby_native.h.
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/tie_mrp.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace rac2::mrp {

MobyNativeAt g_moby_native_at = nullptr;

bool moby_native_on() {
    static const bool on = [] {
        const char* r = std::getenv("RAC2_RENDERER");
        if (r == nullptr || std::string(r) != "mrp" || moby_draw_mode() != 1 || moby_mode() != 1) return false;
        const char* e = std::getenv("RAC2_MRP_MOBYS");
        return e == nullptr || (std::string(e) != "replica" && std::string(e) != "0");
    }();
    return on;
}

MobyNativeMoby* moby_native_at(uint32_t a) { return g_moby_native_at != nullptr ? g_moby_native_at(a) : nullptr; }

namespace {
// (the VU1 stage's thread) the moby marked last and its next part
std::shared_ptr<const MobyNativeMoby> g_current, g_next;
uint32_t g_part = 0, g_before = 0;
MobyNativeCounts g_counts;
}  // namespace

void moby_native_mark(MobyNativeMoby* m) {
    if (g_next != nullptr) {  // (a mark before the one waiting started: that one now)
        g_current = std::move(g_next);
        g_part = 0;
    }
    g_before = m->starts_before;
    if (g_before != 0) {
        g_next.reset(m);
    } else {
        g_current.reset(m);
        g_part = 0;
    }
    g_counts.marks.fetch_add(1, std::memory_order_relaxed);
}

const MobyNativeMoby* moby_native_start(uint32_t& part) {
    if (g_next != nullptr && g_before-- == 0) {
        g_current = std::move(g_next);
        g_part = 0;
    }
    part = g_part++;
    return g_current.get();
}

MobyNativeCounts& moby_native_counts() { return g_counts; }

void moby_native_report() {
    const MobyNativeCounts& c = g_counts;
    static std::atomic<bool> said{false};
    if (c.chunks.load() == 0 || said.exchange(true)) return;
    std::fprintf(stderr,
                 "[mrp-mobys] %llu marks; %llu chunks: %llu drawn natively (%llu of them clipping starts), left to the records: %llu outside a "
                 "marked moby, %llu of a moby without its pose (a shadow mesh's record, or not skinned), %llu past its parts, %llu a part not resolved, %llu no template; "
                 "%llu occurrences not sent by their part (VU1's memory's); %llu not drawn (the skinning skipped, not resolved)\n",
                 static_cast<unsigned long long>(c.marks.load()), static_cast<unsigned long long>(c.chunks.load()),
                 static_cast<unsigned long long>(c.native.load()), static_cast<unsigned long long>(c.clip.load()),
                 static_cast<unsigned long long>(c.no_moby.load()), static_cast<unsigned long long>(c.no_pose.load()),
                 static_cast<unsigned long long>(c.no_part.load()),
                 static_cast<unsigned long long>(c.unresolved.load()), static_cast<unsigned long long>(c.no_template.load()),
                 static_cast<unsigned long long>(c.from_memory.load()), static_cast<unsigned long long>(c.dropped.load()));
}

}  // namespace rac2::mrp
