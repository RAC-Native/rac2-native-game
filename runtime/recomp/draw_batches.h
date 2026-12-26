// The drawing's items (rc_gpu.cpp's DrawStage) in batches used again, their storage kept from use to use -- up to a limit.
//
// An item keeps its vertices' storage, and its upload's bytes, for the next one made in its place: neither is allocated for each
// primitive. But a slot meets primitives of every size in time and keeps the largest: with 64 batches of 256 items the slots took
// hundreds of megabytes, more slowly as fewer were left to grow. So what the slots hold is counted, and past the limit some of
// the batches let it go at each vsync: those lying free, the longest unused first, and those about to be filled again, each of these at
// most once in kUses uses. (The free ones alone are not enough: with the drawing a frame behind none may be free at a vsync.)
//
// An item also refers to what it draws (its textures, its record), let go when the slot is filled again: on the thread that made them. But
// a batch is handed on at each transfer and each vsync, filled or not, and is seldom filled to its end: its last slots kept what they
// drew minutes ago, each something else, 5.5 KB a tfrag record and a texture's texels. So a batch handed on lets go what its slots past
// those filled still refer to (handed), and the batch free the longest does at each vsync (trim).
#ifndef RAC2_RECOMP_DRAW_BATCHES_H
#define RAC2_RECOMP_DRAW_BATCHES_H

#include <algorithm>
#include <cstddef>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace rac2::rc {

// `Item`: storage(), the bytes it holds outside itself; let_go(), frees them; drop(), what it refers to let go, its storage kept. One thread makes the items (take, next, count, trim), another
// gives the batches back once done with them (give).
template <class Item>
class DrawBatches {
public:
    struct Batch {
        std::vector<Item> items;
        std::size_t n = 0;
        std::size_t held = 0;  // (the maker's thread) its items' storage, as counted
        unsigned uses = 0;     // (the maker's thread) since it last let it go
        std::size_t refs = 0;  // (the maker's thread) the slots that may refer to something: the first so many
    };
    static constexpr unsigned kUses = 8;  // (a vsync lets go one batch in kUses, two at least: a slot's storage serves several frames)

    // `limit` bytes; 0: none
    explicit DrawBatches(std::size_t limit) : limit_(limit) {}

    Batch* take() {
        Batch* b = nullptr;
        {
            std::lock_guard<std::mutex> lock(m_);
            if (!free_.empty()) {
                b = free_.back();
                free_.pop_back();
            }
        }
        if (b != nullptr) {
            if (++b->uses >= kUses && over()) let_go(*b);
            return b;
        }
        all_.push_back(std::make_unique<Batch>());
        return all_.back().get();
    }
    static Item& next(Batch& b) {
        if (b.n == b.items.size()) b.items.emplace_back();
        return b.items[b.n++];
    }
    // an item of `b` held `before` bytes, now `after`
    void count(Batch& b, std::size_t before, std::size_t after) {
        b.held += after - before;
        held_ += after - before;
    }
    // (the maker's thread) `b` filled, before it is handed on
    void handed(Batch& b) {
        for (std::size_t i = b.n; i < b.refs; ++i) b.items[i].drop();
        b.refs = b.n;
    }
    void give(Batch* b) {
        b->n = 0;
        std::lock_guard<std::mutex> lock(m_);
        free_.push_back(b);
    }
    // (once a vsync) past the limit, the free batches given back longest ago let their items' storage go
    void trim() {
        may_ = std::max<std::size_t>(2, all_.size() / kUses);
        if (Batch* b = oldest([](const Batch* f) { return f->refs != 0; }); b != nullptr) {
            for (std::size_t i = 0; i < b->refs; ++i) b->items[i].drop();
            b->refs = 0;
            put_first(b);
        }
        while (over()) {
            Batch* b = oldest([](const Batch* f) { return f->held != 0; });
            if (b == nullptr) return;
            let_go(*b);
            put_first(b);
        }
    }
    // (the maker's thread)
    std::size_t held() const { return held_; }
    std::size_t batches() const { return all_.size(); }
    const std::vector<std::unique_ptr<Batch>>& all() const { return all_; }

private:
    bool over() const { return limit_ != 0 && held_ > limit_ && may_ != 0; }
    // the batch free the longest that `is`, out of the free ones; put_first: back among them
    template <class Is>
    Batch* oldest(Is is) {
        std::lock_guard<std::mutex> lock(m_);
        const auto it = std::find_if(free_.begin(), free_.end(), is);
        if (it == free_.end()) return nullptr;
        Batch* b = *it;
        free_.erase(it);
        return b;
    }
    void put_first(Batch* b) {
        std::lock_guard<std::mutex> lock(m_);
        free_.insert(free_.begin(), b);
    }
    void let_go(Batch& b) {
        for (Item& i : b.items) i.let_go();
        b.refs = 0;
        held_ -= b.held;
        b.held = 0;
        b.uses = 0;
        --may_;
    }
    const std::size_t limit_;
    std::size_t may_ = 0;  // (batches that may still let go before the next vsync)
    std::size_t held_ = 0;
    std::vector<std::unique_ptr<Batch>> all_;
    std::mutex m_;
    std::vector<Batch*> free_;  // (the last given back at the end: taken first, still in the caches)
};

}  // namespace rac2::rc

#endif
