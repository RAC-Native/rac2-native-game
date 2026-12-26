// The drawing's items used again (runtime/recomp/draw_batches.h): what they keep is counted right, stays by the limit however long the
// game runs, is let go oldest first, a few batches a vsync, also with none free at the vsync, and never while the other thread still reads it. Without a limit the same
// frames show the growth it stops.
#include <runtime/recomp/draw_batches.h>

#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <random>
#include <thread>

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
    g_failed += !ok;
}

struct Item {
    std::vector<std::uint32_t> v;
    std::shared_ptr<int> ref;  // (what it draws)
    std::uint32_t seed = 0;
    std::size_t storage() const { return v.capacity() * sizeof(std::uint32_t); }
    void let_go() { std::vector<std::uint32_t>().swap(v), ref.reset(); }
    void drop() { ref.reset(); }
};
using Batches = rac2::rc::DrawBatches<Item>;

std::size_t really_held(const Batches& b) {
    std::size_t n = 0;
    for (const auto& x : b.all())
        for (const Item& i : x->items) n += i.storage();
    return n;
}

// `frames` of 40 batches of 256 items, most of a few words, one in 50 of thousands -- the runs of triangles of a real frame, at other
// places every time -- made here and read on another thread. The storage held at the end; `wrong` items read back other than written
std::size_t play(std::size_t limit, int frames, std::size_t& at_half, std::size_t& wrong, bool& counted) {
    Batches b(limit);
    std::mutex m;
    std::condition_variable work, idle;
    std::deque<Batches::Batch*> queue;
    bool stop = false, busy = false;
    wrong = 0;
    std::thread drawing([&] {
        for (;;) {
            Batches::Batch* x;
            {
                std::unique_lock<std::mutex> lock(m);
                work.wait(lock, [&] { return stop || !queue.empty(); });
                if (queue.empty()) return;
                x = queue.front();
                queue.pop_front();
                busy = true;
            }
            for (std::size_t i = 0; i < x->n; ++i)
                for (std::size_t k = 0; k < x->items[i].v.size(); k += 97) wrong += x->items[i].v[k] != x->items[i].seed + k;
            std::lock_guard<std::mutex> lock(m);
            b.give(x);
            busy = false;
            idle.notify_all();
        }
    });
    std::mt19937 rng(7);
    std::vector<Batches::Batch*> made;  // (handed on a frame at once: the batches in use the same whatever the threads' pace)
    for (int f = 0; f < frames; ++f) {
        for (int k = 0; k < 40; ++k) {
            Batches::Batch* x = b.take();
            for (int i = 0; i < 256; ++i) {
                Item& it = Batches::next(*x);
                const std::size_t before = it.storage();
                it.seed = rng();
                it.v.resize(rng() % 50 == 0 ? 2000 + rng() % 6000 : 30);
                for (std::size_t j = 0; j < it.v.size(); ++j) it.v[j] = it.seed + static_cast<std::uint32_t>(j);
                b.count(*x, before, it.storage());
            }
            b.handed(*x);
            made.push_back(x);
        }
        {
            std::lock_guard<std::mutex> lock(m);
            queue.insert(queue.end(), made.begin(), made.end());
        }
        made.clear();
        work.notify_one();
        b.trim();
        if (f == frames / 2) at_half = b.held();
        std::unique_lock<std::mutex> lock(m);
        idle.wait(lock, [&] { return queue.empty() && !busy; });
    }
    {
        std::lock_guard<std::mutex> lock(m);
        stop = true;
    }
    work.notify_all();
    drawing.join();
    counted = b.held() == really_held(b);
    return b.held();
}
}  // namespace

int main() {
    std::size_t half = 0, wrong = 0;
    bool counted = false;
    constexpr std::size_t kLimit = 16u << 20;
    const std::size_t all = play(0, 300, half, wrong, counted);
    std::printf("no limit: %zu MB after 150 frames, %zu MB after 300\n", half >> 20, all >> 20);
    check(all > 8 * kLimit && all > half + half / 10, "without a limit the items keep growing");
    check(counted && wrong == 0, "  counted right, read as written");
    const std::size_t some = play(kLimit, 300, half, wrong, counted);
    std::printf("16 MB: %zu MB after 150 frames, %zu MB after 300\n", half >> 20, some >> 20);
    check(some < 3 * kLimit && half < 3 * kLimit, "with one they stay by it");
    check(counted && wrong == 0, "  counted right, read as written");

    // the order: the batches given back longest ago, two a vsync; the ones given back last keep theirs
    Batches b(1700);  // (two of the six fit)
    std::vector<Batches::Batch*> x;
    for (int i = 0; i < 6; ++i) {
        x.push_back(b.take());
        Item& it = Batches::next(*x.back());
        it.v.reserve(200);
        b.count(*x.back(), 0, it.storage());
    }
    for (int i = 1; i < 6; ++i) b.give(x[i]);  // (the first still with the drawing)
    b.trim();
    check(x[0]->held != 0 && x[1]->held == 0 && x[2]->held == 0 && x[3]->held != 0 && x[5]->held != 0, "two batches a vsync, the oldest");
    b.trim(), b.trim(), b.trim();
    check(x[0]->held != 0 && x[5]->held != 0 && b.held() <= 1600 && b.held() == really_held(b), "the drawing's own never, no more than needed");
    check(b.take() == x[5], "the last given back taken first");

    // what the items refer to: 30 batches in use at once, then a few a frame, most handed on with a few items, some full. Only what the
    // last frames drew is still held, not what the slots seldom filled drew long ago
    Batches as_was(0), c(0);
    std::deque<std::pair<int, std::weak_ptr<int>>> drawn;
    const auto frame = [&](Batches& c, int f, int batches, bool end) {
        std::vector<Batches::Batch*> now;
        for (int k = 0; k < batches; ++k) {
            now.push_back(c.take());
            const int n = (f * 31 + k * 17) % 8 == 0 ? 256 : 1 + (f * 7 + k * 13) % 40;
            for (int i = 0; i < n; ++i) {
                Item& it = Batches::next(*now.back());
                it.ref = std::make_shared<int>(f);
                drawn.emplace_back(f, it.ref);
            }
            if (end) c.handed(*now.back());
        }
        if (end) c.trim();
        for (Batches::Batch* b2 : now) c.give(b2);
    };
    const auto old_held = [&](int before) {
        std::size_t n = 0;
        for (const auto& [f, w] : drawn) n += f < before && !w.expired();
        return n;
    };
    for (int f = 0; f < 200; ++f) frame(as_was, f, f % 50 == 0 ? 30 : 5, false);
    const std::size_t as_before = old_held(150);
    drawn.clear();
    for (int f = 0; f < 200; ++f) frame(c, f, f % 50 == 0 ? 30 : 5, true);
    const std::size_t now_old = old_held(150);
    std::printf("held of what was drawn over 50 frames ago: %zu before, %zu now\n", as_before, now_old);
    check(as_before > 500 && now_old == 0, "what a slot drew is let go though the slot is not filled again");
    std::printf("%s\n", g_failed == 0 ? "passed" : "FAILED");
    return g_failed != 0;
}
