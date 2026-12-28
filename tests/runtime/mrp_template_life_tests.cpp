// The MRP's templates let go (runtime/mrp/template_life.h) on four threads as rc_gpu.cpp has them -- the game's, the VU1 stage's, the
// GS stage's, the drawing's --, with the real table (tie_mrp.cpp), the walk's keys (KnownTemplates), the classes' table (ClassTable)
// and the wait for the drawing (TemplateGrave); the queues between them are the test's own. Classes come back with other textures all
// the time, as the game's ring of texture slots makes them: every template drawn must be its record's to the last, and those held must
// stay few. Built with -fsanitize=thread and -fsanitize=address it also says that nothing reads one freed, or without order.
// RAC2_MRP_TPL_KEEP=0: none let go, as before.
#include <game/render/vu1_mrp.h>
#include <runtime/mrp/moby_mrp.h>
#include <runtime/mrp/world_assets.h>

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <random>
#include <thread>

using namespace rac2::mrp;
using rac2::game::vu1mrp::ClassKey;
using rac2::game::vu1mrp::ClassTable;

// (what tie_mrp.cpp asks of the rest of the runtime: not reached here)
namespace rac2::mrp {
bool world_asset_geometry(TieTemplate&, WorldAssetRef&) { return false; }
const std::vector<uint32_t>& tie_col(const TieDraw& d) { return d.col; }
}  // namespace rac2::mrp

namespace {

constexpr uint32_t kFrames = 4000, kClasses = 40, kMobys = 12;

template <class T>
class Queue {
public:
    void put(T v) {
        {
            std::lock_guard<std::mutex> lock(m_);
            q_.push_back(std::move(v));
        }
        cv_.notify_one();
    }
    T take() {
        std::unique_lock<std::mutex> lock(m_);
        cv_.wait(lock, [this] { return !q_.empty(); });
        T v = std::move(q_.front());
        q_.pop_front();
        return v;
    }

private:
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<T> q_;
};

// what a template is made of: its class (its vertices) and its texture's address
struct What {
    uint32_t cls = 0;
    uint64_t tex = 0;
    bool moby = false;
    uint64_t key() const { return (tex * 0x9e3779b97f4a7c15ull ^ cls * 0xc2b2ae3d27d4eb4full) | 1; }
};
struct Item {
    enum Kind { kClass, kRecord, kMoby, kDrop, kFrame, kEnd } kind = kEnd;
    What w;
    const TieTemplate* t = nullptr;
    TieDead* dead = nullptr;
};

// a packet of an A+D tag with a texture's address, and a tag of three vertices
TieTemplate make(const What& w) {
    TieTemplate t;
    std::vector<uint64_t> q = {1ull | 1ull << 60, 0xe, w.tex, 0x06, 3ull | 1ull << 15 | 1ull << 46 | 3ull << 47 | 3ull << 60, 0x412};
    q.resize(q.size() + 9 * 2);
    t.skel.append(reinterpret_cast<const uint8_t*>(q.data()), reinterpret_cast<const uint8_t*>(q.data() + q.size()));
    t.slot.resize(12, -1);
    for (int i = 0; i < 9; ++i) t.slot[static_cast<size_t>(3 + i)] = i;
    if (w.moby) {
        t.nocc = 3;
        for (uint16_t i = 0; i < 3; ++i) t.gv.push_back(i);
        t.packets.push_back(12);
        t.packets.push_back(w.cls);  // (its class told by it)
        return t;
    }
    for (uint32_t i = 0; i < 3; ++i) {
        TieVertex v{};
        v.pos[0] = w.cls, v.pos[1] = i;
        t.verts.push_back(v);
    }
    return t;
}
bool is(const TieTemplate& t, const What& w) {
    return t.skel_low(1) == w.tex && t.geo != nullptr && (w.moby ? t.moby && t.packets[1] == w.cls : !t.moby && t.verts[0].pos[0] == w.cls);
}

std::atomic<uint64_t> g_records{0}, g_wrong{0}, g_known_hits{0};
ClassTable g_table;  // (the VU1 stage's thread)

// one held by a moby after the game's thread chose it: back into the table, the same one found again
bool put_back() {
    const What w{0, 77, true};
    const TieTemplate* t = moby_intern(make(w));
    std::unique_ptr<TieDead> dead;
    for (int i = 0; i < 1000 && dead == nullptr; ++i) {
        tie_used(*t->geo);  // (a frame with a record, not of it)
        dead = tie_retire();
        if (dead != nullptr && std::none_of(dead->begin(), dead->end(), [t](const auto& x) { return x.get() == t; })) tie_free(std::move(dead));
    }
    if (dead == nullptr) return false;
    const TiePin pin(t);
    const uint64_t before = tie_counts().restored;
    tie_vu_forget(*dead);
    for (const auto& x : *dead)
        if (x.get() == t) return false;
    tie_free(std::move(dead));
    return tie_counts().restored == before + 1 && is(*t, w) && moby_intern(make(w)) == t;
}

}  // namespace

int main() {
#ifdef _WIN32
    if (std::getenv("RAC2_MRP_TPL_KEEP") == nullptr) _putenv_s("RAC2_MRP_TPL_KEEP", "20");
#else
    setenv("RAC2_MRP_TPL_KEEP", "20", 0);
#endif
    const bool lets_go = std::atoi(std::getenv("RAC2_MRP_TPL_KEEP")) != 0;
    g_tie_forget = [](const TieDead& dead) { g_table.forget(dead); };
    KnownTemplates known;
    Queue<Item> to_vu, to_gs;
    Queue<std::vector<Item>> to_draw;
    std::atomic<uint64_t> drawn{0}, frames_drawn{0};

    std::thread vu([&] {
        std::vector<std::pair<uint64_t, TiePin>> variants[kMobys];  // (moby_direct.h MobyDirectTemplate::variants)
        for (;;) {
            Item it = to_vu.take();
            if (it.kind == Item::kClass) {  // (a class the walk does not know: found or made, learnt, drawn)
                const ClassKey k{it.w.key(), it.w.cls};
                const TieTemplate* const* f = g_table.find(k);
                it.t = f != nullptr ? *f : g_table.insert(k, tie_intern(make(it.w)));
                known.learn(it.w.key(), it.t, 0);
                it.kind = Item::kRecord;
            } else if (it.kind == Item::kMoby) {
                auto& list = variants[it.w.cls];
                const auto at = std::find_if(list.begin(), list.end(), [&](const auto& v) { return v.first == it.w.tex; });
                if (at != list.end()) {
                    it.t = at->second;
                } else {
                    it.t = moby_intern(make(it.w));
                    std::erase_if(list, [](const auto& v) { return tie_old(*v.second); });
                    if (list.size() > 8) list.clear();
                    list.emplace_back(it.w.tex, it.t);
                }
                it.kind = Item::kRecord;
            } else if (it.kind == Item::kDrop) {
                tie_vu_forget(*it.dead);
            }
            const bool end = it.kind == Item::kEnd;
            to_gs.put(it);
            if (end) return;
        }
    });
    std::thread gs([&] {
        TemplateGrave grave;
        uint64_t made = 0;
        std::vector<Item> batch;
        const auto flush = [&] {
            if (!batch.empty()) to_draw.put(std::move(batch));
            batch.clear();
        };
        for (;;) {
            Item it = to_gs.take();
            if (it.kind == Item::kDrop) {
                grave.bury(made, std::unique_ptr<TieDead>(it.dead));
                grave.reap(drawn.load(std::memory_order_acquire));
                continue;
            }
            if (it.kind == Item::kRecord) {
                tie_used(*it.t);
                g_wrong += is(*it.t, it.w) ? 0 : 1;
            }
            batch.push_back(it);
            ++made;
            if (batch.size() >= 64 || it.kind != Item::kRecord) flush();
            if (it.kind != Item::kEnd) continue;
            while (drawn.load(std::memory_order_acquire) < made) std::this_thread::yield();
            grave.reap(made);
            return;
        }
    });
    std::thread draw([&] {
        for (;;) {
            bool end = false;
            for (const Item& it : to_draw.take()) {
                if (it.kind == Item::kRecord) {
                    ++g_records;
                    g_wrong += is(*it.t, it.w) ? 0 : 1;
                }
                if (it.kind == Item::kFrame) frames_drawn.fetch_add(1);
                end = end || it.kind == Item::kEnd;
                drawn.fetch_add(1, std::memory_order_release);
            }
            if (end) return;
        }
    });

    // the game's thread
    std::mt19937 rng(1);
    uint64_t held_most = 0;
    uint64_t tex[kClasses] = {};
    for (uint32_t f = 0; f < kFrames; ++f) {
        for (uint32_t c = 0; c < kClasses; ++c) {
            if (f % 200 >= 150 && c >= kClasses / 2) continue;  // (half of them out of sight for a while: longer than they are kept)
            if (rng() % 8 == 0) tex[c] = rng() % 4 == 0 ? rng() % 3 : 1000 + f * 100ull + c;  // (another slot: one had before, or a new one)
            const What w{c, tex[c], false};
            const TieTemplate* t = known.known(w.key()).t;
            if (t != nullptr) g_known_hits += 1, g_wrong += is(*t, w) ? 0 : 1;
            to_vu.put({t != nullptr ? Item::kRecord : Item::kClass, w, t, nullptr});
        }
        for (uint32_t m = 0; m < kMobys; ++m) to_vu.put({Item::kMoby, {m, rng() % 6 == 0 ? f + 10ull : m, true}, nullptr, nullptr});
        if (auto dead = tie_retire()) {
            known.forget(*dead, [](uint64_t) {});
            to_vu.put({Item::kDrop, {}, nullptr, dead.release()});
        }
        to_vu.put({Item::kFrame, {}, nullptr, nullptr});
        while (frames_drawn.load() + 2 < f) std::this_thread::yield();  // (the stages at most two frames behind)
        held_most = std::max(held_most, tie_counts().held);
    }
    to_vu.put({Item::kEnd, {}, nullptr, nullptr});
    vu.join(), gs.join(), draw.join();

    if (lets_go && !put_back()) std::printf("one held by a moby was not put back\n"), ++g_wrong;
    const TieCounts c = tie_counts();
    std::printf("%llu records (%llu of templates the walk knew), %llu wrong; %llu templates made, %llu freed, %llu put back, at most %llu held at once, "
                "%llu geometries\n", (unsigned long long)g_records.load(), (unsigned long long)g_known_hits.load(), (unsigned long long)g_wrong.load(),
                (unsigned long long)c.made, (unsigned long long)c.freed, (unsigned long long)c.restored, (unsigned long long)held_most,
                (unsigned long long)c.geometries);
    bool ok = g_wrong == 0 && g_known_hits > g_records / 4 && c.geometries == kClasses + kMobys;
    ok = ok && c.held == c.made - c.freed && (lets_go ? c.freed > c.made / 2 && held_most < c.made / 4 : c.freed == 0);
    std::printf("%s\n", ok ? "ok" : "BAD");
    return ok ? 0 : 1;
}
