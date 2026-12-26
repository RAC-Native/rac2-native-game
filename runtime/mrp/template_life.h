// How long the MRP's templates live (runtime/mrp/tie_mrp.h TieTemplate; docs/mrp-performance.md, "The templates let go").
//
// The game's ring of texture slots makes a template of a class again each time its texture addresses are others, and each was kept to
// the end of the run. One not drawn for a while is now let go. Its pointers are in four threads' hands, so it goes the way the records
// go, and its one owner changes on the way (TieOwner, nothing counted per record):
//
//   the table        tie_mrp.cpp g_templates, from tie_intern / moby_intern until tie_retire (the game's thread, once a VIF1 chain)
//                    takes it out: from then on nobody can find it there
//   the game's       KnownTemplates::forget: the walk's keys of it. What the walk made with it is in the VU1 stage's queue already,
//   thread           before the list
//   the VU1 stage    (the list handed on in the queue: Stage::kTplDrop) the classes' tables and what VU1's memory holds
//                    (ClassTable::forget, g_tie_forget / g_shrub_forget). A moby's still held there (TiePin) goes back to the table.
//                    What this thread made with it is in the GS stage's queue already, before the list
//   the GS stage     (the list handed on again) TemplateGrave: its last primitives are in the drawing's queue; the list is kept until
//                    the drawing has done the items made so far, then freed
//
// How long ago a template was drawn only says which to choose: one chosen while still in use is made anew, never read after it is
// freed. The first template of each geometry (TieTemplate::geo) is never let go: the others and gs_core's tables go by its address.
#ifndef RAC2_RUNTIME_MRP_TEMPLATE_LIFE_H
#define RAC2_RUNTIME_MRP_TEMPLATE_LIFE_H

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rac2::mrp {

struct TieTemplate;

// A template's own part in this (a template made from another begins its own)
struct TieLife {
    TieLife() = default;
    TieLife(const TieLife&) {}
    TieLife& operator=(const TieLife&) { return *this; }
    std::atomic<uint32_t> used{0};  // (tie_clock when the GS stage last had a record of it)
    std::atomic<uint32_t> pins{0};  // (TiePin; written by the VU1 stage's thread)
    bool retired = false;           // (KnownTemplates' lock) not to be learnt any more
    std::vector<uint64_t> keys;     // (the same) the keys it is known by
    std::vector<std::pair<uint64_t, uint64_t>> classes;  // (the VU1 stage's thread) its keys in the classes' tables
};

// a template's one owner, and the templates on their way out
struct TieDelete {
    void operator()(TieTemplate* t) const;
};
using TieOwner = std::unique_ptr<TieTemplate, TieDelete>;
using TieDead = std::vector<TieOwner>;

// (the VU1 stage's thread) a template held for longer than an item of the queue: not let go meanwhile
class TiePin {
public:
    TiePin() = default;
    explicit TiePin(const TieTemplate* t);
    TiePin(const TiePin& o) : TiePin(o.t_) {}
    TiePin(TiePin&& o) noexcept : t_(std::exchange(o.t_, nullptr)) {}
    TiePin& operator=(TiePin o) noexcept {
        std::swap(t_, o.t_);
        return *this;
    }
    TiePin& operator=(const TieTemplate* t) { return *this = TiePin(t); }
    ~TiePin();
    operator const TieTemplate*() const { return t_; }
    const TieTemplate* operator->() const { return t_; }

private:
    const TieTemplate* t_ = nullptr;
};

// The templates the VU1 stage learnt, by class key, and the game's thread's own copy of those it has asked for
class KnownTemplates {
public:
    struct Known {
        const TieTemplate* t = nullptr;
        uint32_t start = 0;
    };
    // (the VU1 stage's thread) the first learnt for a key stays; one being let go is not learnt
    void learn(uint64_t key, const TieTemplate* t, uint32_t start);
    // (any thread)
    Known at(uint64_t key) const;
    // (any thread) the keys learnt, and the bytes of both tables, about (RAC2_MEM_STATS)
    size_t size() const;
    size_t bytes() const;
    // (the game's thread) t null: not known. The lock only for a key not asked for before
    Known known(uint64_t key);
    // (the game's thread) the keys of `dead` forgotten; `each` told every one
    template <class F>
    void forget(const TieDead& dead, F&& each);
    // (the game's thread) one more at each forget: what was looked up before is looked up anew
    uint32_t generation() const { return gen_; }

private:
    mutable std::mutex m_;
    std::unordered_map<uint64_t, Known> all_;
    std::unordered_map<uint64_t, Known> mine_;  // (the game's thread's)
    uint32_t gen_ = 1;
};

// (the GS stage's thread) the templates nothing makes primitives of any more, until the drawing is past those made
class TemplateGrave {
public:
    // `made`: the drawing's items made so far
    void bury(uint64_t made, std::unique_ptr<TieDead> dead) { q_.push_back({made, std::move(dead)}); }
    // `done`: the drawing's items done
    void reap(uint64_t done);

private:
    struct Entry {
        uint64_t made;
        std::unique_ptr<TieDead> dead;
    };
    std::deque<Entry> q_;
};

// RAC2_MRP_TPL_KEEP=<frames>: how long a template not drawn is kept, 3600 by default (a minute), 0 for good, as before.
// RAC2_MRP_TPL_STATS=<frames> (testing): every so many frames how many are held and how many were let go, and their bytes. The frames
// are those with a record drawn: a pause ages nothing.
struct TieCounts {
    uint64_t made = 0, retired = 0, restored = 0, freed = 0;  // (templates; restored: held by a moby, put back)
    uint64_t held = 0, held_bytes = 0, freed_bytes = 0;       // (held: made and not freed, those on their way out too)
    uint64_t geometries = 0, geometry_bytes = 0;              // (the first templates' vertices, strips and packets, kept for good)
};
TieCounts tie_counts();

// (the GS stage's thread) a record of `t` came
void tie_used(const TieTemplate& t);
// (any thread) `t` was not drawn for as long as one is kept
bool tie_old(const TieTemplate& t);
// (the game's thread, once a frame) the templates to let go now, out of the table; null: none
std::unique_ptr<TieDead> tie_retire();
// (the VU1 stage's thread) those of `dead` that are pinned back into the table, the others' classes forgotten (g_tie_forget)
void tie_vu_forget(TieDead& dead);
// (any thread, with no pointer to them left) freed and counted
void tie_free(std::unique_ptr<TieDead> dead);
// (the VU1 stage's thread; src/game/render/vu1_tie.cpp, vu1_shrub.cpp) `dead` out of their tables
extern void (*g_tie_forget)(const TieDead& dead);
extern void (*g_shrub_forget)(const TieDead& dead);

}  // namespace rac2::mrp

#endif
