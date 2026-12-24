// The DMA sink's lookups by address -- the HUD's notes (rc::hud_side_at), the effects' (fx_at), the sky's (sky_at) --: their last
// answers and the addresses each holds for. The sink asks for every VIF1 and GIF transfer, by its data's address and by its tag's
// (rc_gpu.cpp's hud_mark, fx_mark, sky_mark), and a chain's transfers follow one another through the same ranges.
//
// A transfer on a page no note touches is answered by the page filter first (EePageFilter: most of them, a moby's model data a ref
// tag points to -- scattered, a cache of them missed nearly always and cost more than the filter). On the notes' pages an answer
// holds between the notes' bounds around the address asked (the notes that cover it are the same there), while the notes are the
// same: `gen`, which their owner moves at each note made, dropped or changed, and wherever the answer depends on the time (a
// vsync). An answer taken from a note whose validity depends on the memory (its first quadword unchanged since) is checked again
// at each use; an answer for an address that invalid notes cover is not kept.
//
// RAC2_MRP_MARKS_CHECK=1 (testing): every answer from the cache compared with the scan's; a line every 600 vsyncs.
#ifndef RAC2_RUNTIME_MRP_MARK_CACHE_H
#define RAC2_RUNTIME_MRP_MARK_CACHE_H

#include <cstdint>

namespace rac2::mrp {

class MarkCache {
public:
    struct Entry {
        uint64_t gen = ~0ull;
        uint32_t lo = 0, hi = 0;  // [lo, hi): the addresses the answer holds for
        uint32_t check = 0;       // the note's first address whose first quadword is checked at each use (0 none)
        uint64_t tag0 = 0, tag1 = 0;
        uint32_t val = 0;  // the answer (its owner's)
    };
    // the entry holding `a` under `gen`, null none (the most recent first)
    const Entry* find(uint64_t gen, uint32_t a) const {
        for (const Entry& e : e_)
            if (e.gen == gen && a - e.lo < e.hi - e.lo) return &e;
        return nullptr;
    }
    // an answer kept, in the place of the older entry
    void put(const Entry& e) {
        e_[1] = e_[0];
        e_[0] = e;
    }

private:
    Entry e_[2];  // (two: a transfer's data and the tag that pointed to it lie in two places)
};

// the bounds of the range around `a` that [first, end) does not cross: lo / hi narrowed to it. lo / hi start at 0 and 0x04000000,
// above every address asked (the host's lists are above the EE's 32 MB, the vendor's HUD models among them: a bound of 0x02000000
// below `a` made an entry whose lo passed its hi -- held for every address above lo, a stale answer for the next buffer, issue 62)
inline void mark_bounds(uint32_t a, uint32_t first, uint32_t end, uint32_t& lo, uint32_t& hi) {
    for (const uint32_t b : {first, end}) {
        if (b <= a && b > lo) lo = b;
        if (b > a && b < hi) hi = b;
    }
}

// (testing) RAC2_MRP_MARKS_CHECK
bool marks_check_on();
// (testing) a cached answer compared with the scan's: `kind` 0 the HUD's, 1 the effects', 2 the sky's
void marks_check(int kind, bool same);
// (testing) the check's line, every 600 vsyncs
void marks_check_vsync();

}  // namespace rac2::mrp

#endif
