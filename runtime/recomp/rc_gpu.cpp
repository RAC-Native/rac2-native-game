// See rc_gpu.h.
#include <runtime/recomp/rc_gpu.h>
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_hw.h>
#include <runtime/recomp/rc_kernel.h>

#include <runtime/gs/gs_backend.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/mem_stats.h>
#include <runtime/mrp/chain_2d.h>
#include <runtime/mrp/d2_native.h>
#include <runtime/mrp/fx_native.h>
#include <runtime/mrp/fx_particles.h>
#include <runtime/mrp/moby_direct.h>
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/sky_native.h>
#include <runtime/mrp/tie_mrp.h>
#include <runtime/mrp/world_chain.h>
#include <runtime/mrp/world_direct.h>
#include <runtime/mrp/world_tfrag_direct.h>
#include <runtime/mrp/world_state.h>
#include <runtime/vu/vu1_instead.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/gs/gs_raster.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu1.h>
#include "rac_game/prof.h"
#include <rac/profiler/stall_dump.h>

#include "draw_batches.h"
#include "rc_menu_content.h"
#include "rc_font.h"
#include "rc_menu_list.h"
#include <runtime/gs/menu_observer.h>
#include <algorithm>
#if defined(__aarch64__) || defined(__arm64__)
#include <sse2neon.h>  // (_mm_pause)
#else
#include <immintrin.h>
#endif
#include <cmath>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#if defined(__linux__) || defined(__APPLE__)
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#define RAC2_VIF1_REF_PTR_OK 1
#endif

namespace rac2::mrp {
void asset_check_start();  // (runtime/mrp/asset_check.cpp)
}  // namespace rac2::mrp

namespace rac2::rc {

namespace {

uint64_t g_prims = 0;
gs::Backend* g_backend = nullptr;
void mem_note_images(const gs::Primitive& p);
void mem_tell_gs_stage();

std::atomic<uint64_t> g_published{0};  // (gpu_vsyncs_published)

void draw_vsync(gs::Gs& gs, const gs::Pcrtc& crtc, uint32_t capture) {
    if (!capture || menu_scene_request.load(std::memory_order_relaxed) != capture) {
        g_backend->vsync(gs, crtc);
        g_published.fetch_add(1, std::memory_order_release);
        return;
    }
    rac::gs::TexImage image;
    g_backend->vsync_capture(gs, crtc, &image);
    g_published.fetch_add(1, std::memory_order_release);
    menu_scene_publish(capture, std::move(image));
}

// (testing, RAC2_GPU_STATS) per frame: the primitives by frame buffer and source
struct Stat {
    uint64_t n = 0, vu = 0, tex = 0;
};
std::map<uint32_t, Stat> g_stats;
const bool g_stats_on = std::getenv("RAC2_GPU_STATS") != nullptr;

// (testing, RAC2_PASS_STATS=<from vsync>) the GS replica's and the drawing's time, primitives and pixels per VU1 program
// (vu1::g_last_prog; 0: the EE's own GIF data), from that vsync to the end (pass_report)
struct PassStat {
    uint64_t gs_ns = 0, draw_ns = 0, prims = 0, pixels = 0;
};
const long g_pass_from = std::getenv("RAC2_PASS_STATS") != nullptr ? std::atol(std::getenv("RAC2_PASS_STATS")) : -1;
std::atomic<bool> g_pass_on{false};
PassStat g_pass[vu1::kStatProgs];
// (RAC2_PASS_STATS) the EE's GIF path (g_pass[0]) by kind: its packets that start with an IMAGE tag (the textures' uploads),
// those of a HUD element (rc::hud_side_at), the rest (the 2D, the effects drawn by the EE, the GS state)
struct GifStat {
    uint64_t ns = 0, packets = 0, qw = 0;
};
GifStat g_gif_image, g_gif_hud, g_gif_sprite, g_gif_rest;
// (RAC2_PASS_STATS) the records the GS stage turns into primitives (Gs::tie_draw): the mobys' (kMobyPtr) and the ties' and shrubs' (kTie),
// whatever program tag they carry -- ns, records, their groups (packets: records; qw: groups)
GifStat g_rec_moby, g_rec_tie;
GifStat g_draw_moby, g_draw_tie;  // (the drawing thread's side of them: ns, primitives -- a group each)
uint64_t g_pass_vsyncs = 0;
uint64_t pass_now() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
// a primitive's area in pixels (its bounding box for a sprite, its triangle's area; lines and points 1)
uint64_t pass_area(const gs::Primitive& p) {
    if (p.v.size() < 2) return 1;
    if (p.type == 6 || p.v.size() == 2) return static_cast<uint64_t>(std::fabs((p.v[1].x - p.v[0].x) * (p.v[1].y - p.v[0].y)));
    float sum = 0.0f;
    for (size_t i = 0; i + 2 < p.v.size(); i += 3) {  // (a run: each triangle)
        const gs::Vertex* v = &p.v[i];
        sum += std::fabs((v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y)) * 0.5f;
    }
    return static_cast<uint64_t>(sum);
}
// (the window's pacing, src/host/game.cpp) told as the last of the GS threads finishes a vsync (its picture published), when they
// may be behind the game's by more than one (gpu_vsync_drawn_async)
std::atomic<void (*)(void*)> g_drawn_fn{nullptr};
std::atomic<void*> g_drawn_arg{nullptr};
void drawn_notify(uint64_t vsyncs) {
    void (*fn)(void*) = g_drawn_fn.load(std::memory_order_acquire);
    if (fn == nullptr) return;
    void* arg = g_drawn_arg.load(std::memory_order_acquire);
    for (uint64_t i = 0; i < vsyncs; ++i) fn(arg);
}
// --- the GS threads -------------------------------------------------------------------------------------------------
// The GS's work in two stages after the game thread, each on its own thread, fed copies in batches:
//   the VU1 stage: the VIF1 data (VIF codes, the VU1 programs), the path 3 GIF data passed on in their order;
//   the GS stage: the GIF data (the VU1's XGKICK, DIRECT, path 3) -- Gs::gif: the GS replica, the backend's drawing --
//   and the vsync's present.
// What reads the GS or the VIF1 from the game thread (CSR FINISH, VIF1_STAT, the GS -> EE image, the testing pictures)
// drains both first. A vsync waits for the one before it: at most a frame in flight. RAC2_GS_THREAD=0: all on the game
// thread; RAC2_GS_THREAD=1: the GS stage only (the VIF1 / VU1 on the game thread).
// (the stages' batches) bytes a resize leaves as they are: every byte of a record is written by put / put_open, the zero-fill was a
// third of put's time on the game's thread
template <class T>
struct NoFill : std::allocator<T> {
    template <class U>
    struct rebind {
        using other = NoFill<U>;
    };
    NoFill() = default;
    template <class U>
    NoFill(const NoFill<U>&) noexcept {}
    template <class U>
    void construct(U* p) noexcept {
        ::new (static_cast<void*>(p)) U;
    }
    template <class U, class... A>
    void construct(U* p, A&&... a) {
        ::new (static_cast<void*>(p)) U(std::forward<A>(a)...);
    }
};
using StageBuf = std::vector<uint8_t, NoFill<uint8_t>>;
class Stage {
public:
    enum Kind : uint32_t { kGif, kVuKick, kVsync, kVif1, kTie, kHud, kTfrag, kMoby, kMobyMark, kWorld, kSky, kFx, kWorldKey, kShrubRaw, kShadow, kShadowMark, kTieSkip, kShrubSkip, kTfragBegin, kTfragRec, kTfragSync, kMobyDirect, kMobyPtr, kD2, kParticles, kTfragRaw, kMobyBatch, kTieSnap, kTieLearn, kVif1Ref, kChainEnd, kTplDrop };
    using Handler = void (*)(Kind k, const uint8_t* d, uint32_t qwc, uint32_t start);
    bool last = false;  // (the last of the GS threads: drawn_notify at its vsyncs)
    // (`zone`: the profiler's stage for its batches; `name`: its thread's)
    void start(Handler h, prof::Stage zone, const char* name) {
        handler_ = h;
        zone_ = zone;
        name_ = name;
        t_ = std::thread([this] { run(); });
    }
    // (the producer's thread only) a record: its header, then `n1` + `n2` quadwords
    void put(Kind k, const void* p1, uint32_t n1, uint32_t start, const void* p2 = nullptr, uint32_t n2 = 0) {
        const uint32_t h[4] = {k, n1 + n2, start, 0};
        const size_t at = cur_.size();
        cur_.resize(at + 16 + static_cast<size_t>(n1 + n2) * 16);
        std::memcpy(cur_.data() + at, h, 16);
        if (n1 != 0) std::memcpy(cur_.data() + at + 16, p1, static_cast<size_t>(n1) * 16);
        if (n2 != 0) std::memcpy(cur_.data() + at + 16 + static_cast<size_t>(n1) * 16, p2, static_cast<size_t>(n2) * 16);
        if (cur_.size() >= (256u << 10)) flush();
    }
    // (the producer's thread only) a record of `n` quadwords the caller fills at the pointer before its next put (the batch handed on
    // before, not after: nothing reads it while it is being filled)
    uint8_t* put_open(Kind k, uint32_t n, uint32_t start) {
        if (cur_.size() >= (256u << 10)) flush();
        const uint32_t h[4] = {k, n, start, 0};
        const size_t at = cur_.size();
        cur_.resize(at + 16 + static_cast<size_t>(n) * 16);
        std::memcpy(cur_.data() + at, h, 16);
        return cur_.data() + at + 16;
    }
    // (the producer's thread only) the batch being filled handed on
    void flush() {
        if (cur_.empty()) return;
        StageBuf next;
        {
            std::lock_guard<std::mutex> lock(m_);
            queue_.push_back(std::move(cur_));
            if (!free_.empty()) {
                next = std::move(free_.back());
                free_.pop_back();
            }
        }
        work_cv_.notify_one();
        next.clear();
        cur_ = std::move(next);
    }
    void wait_vsync(uint64_t n) {  // until n vsyncs are done
        std::unique_lock<std::mutex> lock(m_);
        rac::stall::Wait sw("a stage's vsync done (obj: the vsync, arg: its queue; the stage's name next)", n, queue_.size());
        rac::stall::Wait sw_name(name_);
        done_cv_.wait(lock, [&] { return done_vsyncs_ >= n; });
    }
    void wait_idle() {  // until what was handed on is done (the producer flushed it)
        std::unique_lock<std::mutex> lock(m_);
        rac::stall::Wait sw("a stage idle (wait_idle; obj: the stage, arg: its queue)", reinterpret_cast<uintptr_t>(this), queue_.size());
        done_cv_.wait(lock, [this] { return queue_.empty() && !busy_; });
    }
    void stop() {
        {
            std::lock_guard<std::mutex> lock(m_);
            stop_ = true;
        }
        work_cv_.notify_all();
        t_.join();
    }
    Stage* next = nullptr;  // (the stage this one feeds: flushed after each batch)
    void (*after_batch)() = nullptr;  // (the same for the draw stage)
    std::atomic<uint64_t> busy_ns{0};  // (RAC2_THREAD_STATS) the time spent on batches

private:
    void run() {
        prof::thread_name(name_);
        for (;;) {
            StageBuf b;
            {
                std::unique_lock<std::mutex> lock(m_);
                rac::stall::Wait sw("work: an empty queue (obj: the stage)", reinterpret_cast<uintptr_t>(this), done_vsyncs_);
                work_cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
                if (queue_.empty()) return;
                b = std::move(queue_.front());
                queue_.pop_front();
                busy_ = true;
            }
            uint64_t vsyncs = 0;
            const auto t0 = std::chrono::steady_clock::now();
            prof::Zone zone(zone_);
            for (size_t i = 0; i + 16 <= b.size();) {
                uint32_t h[4];
                std::memcpy(h, b.data() + i, 16);
                handler_(static_cast<Kind>(h[0]), b.data() + i + 16, h[1], h[2]);
                vsyncs += h[0] == kVsync;
                i += 16 + static_cast<size_t>(h[1]) * 16;
            }
            if (next != nullptr) next->flush();  // (before this batch counts as done: a drain finds it in the next stage)
            if (after_batch != nullptr) after_batch();
            busy_ns.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()),
                              std::memory_order_relaxed);
            {
                std::lock_guard<std::mutex> lock(m_);
                busy_ = false;
                done_vsyncs_ += vsyncs;
                if (free_.size() < 8) free_.push_back(std::move(b));
            }
            done_cv_.notify_all();
            if (last && vsyncs != 0) drawn_notify(vsyncs);
        }
    }
    Handler handler_ = nullptr;
    prof::Stage zone_ = prof::kGsReplica;
    const char* name_ = "GS stage";
    StageBuf cur_;
    std::mutex m_;
    std::condition_variable work_cv_, done_cv_;
    std::deque<StageBuf> queue_;
    std::vector<StageBuf> free_;
    uint64_t done_vsyncs_ = 0;
    bool busy_ = false, stop_ = false;
    std::thread t_;
};

// --- the draw stage -------------------------------------------------------------------------------------------------
// The GS stage split in two: the GS replica (GIF data -> primitives, their textures decoded at the kick) on the GS stage's
// thread, the backend's drawing (GsCore::draw, the uploads' and the stores' bookkeeping, the vsync's present) on this one,
// fed copies of the primitives in batches. They share the local memory:
//  - the replica writes it (an IMAGE transfer, host -> local) only with this stage idle: the upload hook hands the
//    upload on and waits; a local -> host transfer (the store hook) the same, then reads it;
//  - the backend reads and writes it (its targets' rows put back / taken in, a CLUT inside a frame, a texture decoded
//    again) under g_mem_mu, which the replica holds while it reads GIF data (released while it waits for this stage);
//  - a primitive whose textures were decoded before the backend's last write into the memory is decoded again here.
// RAC2_DRAW_THREAD=0: the drawing on the GS stage's thread.
std::mutex g_mem_mu;
// (testing, RAC2_RACE_CHECK=1) each 8 KiB page of the local memory: the last transfer (numbered on the GS stage's thread) into it;
// an item handed on carries the number current when it was made, the drawing's thread the number of the item it draws. The
// backend's reads and writes of the memory (gs::g_race_check) of a page a later transfer rewrote are reported (three per
// kind, totals at exit). Debug recipe: if RAC2_DRAW_THREAD=0 fixes a difference, this (and RAC2_WAIT_ALL) finds the hazard.
std::atomic<uint64_t> g_page_seq[512];
std::atomic<uint64_t> g_xfer_seq{0};
uint64_t g_draw_seq = 0;                      // (the drawing's thread)
const char* g_draw_what = "";                 // (the drawing's thread)
const gs::Primitive* g_draw_prim = nullptr;   // (the drawing's thread)
uint32_t g_page_xfer[512][7];                 // the last transfer into each page: the upload hook's arguments (read racily)
void race_check(uint32_t lo, uint32_t hi, bool write, const char* what) {
    static std::map<std::string, int> reports;  // (the drawing's thread only)
    for (uint32_t pg = lo / 8192; pg < std::min(512u, (hi + 8191) / 8192); ++pg) {
        const uint64_t q = g_page_seq[pg].load(std::memory_order_relaxed);
        if (q <= g_draw_seq) continue;
        if (reports.empty())
            std::atexit([] {
                for (const auto& [w, n] : reports) std::fprintf(stderr, "[race] total %s: %d\n", w.c_str(), n);
            });
        const gs::Primitive* p = g_draw_prim;
        char key[160];
        std::snprintf(key, sizeof key, "%s %s frame %llx tex0 %llx", what, write ? "w" : "r",
                      p != nullptr ? static_cast<unsigned long long>(p->st.frame) : 0ull,
                      p != nullptr ? static_cast<unsigned long long>(p->st.tex0 & 0xffffffffffull) : 0ull);
        if (reports[key]++ < 3) {
            const uint32_t* x = g_page_xfer[pg];
            std::fprintf(stderr,
                         "[race] vs %llu %s %s bytes %06x..%06x: page %u rewritten by transfer %llu (bp %x bw %u psm %x %u,%u %ux%u), the "
                         "drawing at %llu (%s",
                         static_cast<unsigned long long>(kernel_vsyncs()), what, write ? "writes" : "reads", lo, hi, pg,
                         static_cast<unsigned long long>(q), x[0], x[1], x[2], x[3], x[4], x[5], x[6], static_cast<unsigned long long>(g_draw_seq),
                         g_draw_what);
            if (p != nullptr)
                std::fprintf(stderr, " frame %llx tex0 %llx vu %x type %d n %zu", static_cast<unsigned long long>(p->st.frame),
                             static_cast<unsigned long long>(p->st.tex0), p->vu_start, p->type, p->v.size());
            std::fprintf(stderr, ")\n");
        }
        return;
    }
}
std::unique_lock<std::mutex>* g_gs_lock = nullptr;  // (the GS stage's thread) its hold on g_mem_mu while it reads GIF data

// (the GS stage's thread) f() with g_mem_mu let go, if held
template <typename F>
void gs_unlocked(F&& f) {
    std::unique_lock<std::mutex>* l = g_gs_lock;
    if (l != nullptr && l->owns_lock()) {
        l->unlock();
        f();
        l->lock();
    } else {
        f();
    }
}

void race_tex_check(uint64_t tex0);  // (RAC2_RACE_CHECK) a texture decoded again: its bytes

// (RAC2_MRP_READER_FAST, 1 by default: the MRP reader's -- the GS stage's thread's -- cheaper ways, each beside the one it replaces;
// 0 the ones before, docs/mrp-performance.md "The MRP reader (round 7)")
bool reader_fast() {
    static const bool on = std::getenv("RAC2_MRP_READER_FAST") == nullptr || std::atoi(std::getenv("RAC2_MRP_READER_FAST")) != 0;
    return on;
}
// (a line asked for to be written: held by this core alone when it comes -- __builtin_prefetch's write hint is prefetcht0 without
// -mprfchw, a shared line written then asks the other core again)
inline void prefetch_w(const void* p) {
#if defined(__x86_64__) || defined(__i386__)
    asm volatile("prefetchw %0" : : "m"(*static_cast<const char*>(p)));
#else
    __builtin_prefetch(p, 1, 3);
#endif
}
class DrawStage {
public:
    enum Kind : uint32_t { kPrim, kUpload, kStore, kVsync };
    struct Item {
        Kind kind = kPrim;
        uint32_t writes = 0;  // (kPrim) the backend's memory writes when its textures were decoded
        uint64_t seq = 0;     // (RAC2_RACE_CHECK) g_xfer_seq when it was made
        bool reread = false;  // (kPrim) its textures touch a target: decoded again after the backend wrote the memory
        uint32_t a[7] = {};   // (kUpload, kStore) the hook's arguments
        std::vector<uint8_t> bytes;  // (kUpload) the memory's bytes from bytes_lo its data left (Backend::upload_bytes)
        uint32_t bytes_lo = 0;
        gs::Pcrtc crtc;       // (kVsync)
        gs::Primitive p;      // (kPrim)
        // (DrawBatches) what the slot keeps for the next item; an upload's big buffer is not kept (run())
        static constexpr size_t kKeepBytes = 256u << 10;
        size_t storage() const { return p.v.capacity() * sizeof(gs::Vertex) + (bytes.capacity() <= kKeepBytes ? bytes.capacity() : 0); }
        void let_go() {
            p = gs::Primitive{};  // (its texture and record too)
            std::vector<uint8_t>().swap(bytes);
        }
        void drop() {  // (its textures, its record)
            p.tex.reset();
            for (auto& t : p.mip_tex) t.reset();
            p.record.reset();
        }
    };
    using Batch = DrawBatches<Item>::Batch;
    void start() { t_ = std::thread([this] { run(); }); }
    void stop() {
        {
            std::lock_guard<std::mutex> lock(m_);
            stop_ = true;
        }
        work_cv_.notify_all();
        t_.join();
    }
    // (the GS stage's thread) the next item to fill, then commit()
    Item& next_item() {
        ++made_;
        if (cur_ == nullptr) cur_ = batches_.take();
        Item& it = batches_.next(*cur_);
        it.seq = g_xfer_seq.load(std::memory_order_relaxed);
        return it;
    }
    void commit() {
        if (cur_->n >= 256) flush();
    }
    // (the GS stage's thread) the item being filled held `before` bytes (Item::storage), now `after`
    void count(size_t before, size_t after) { batches_.count(*cur_, before, after); }
    // (the GS stage's thread, a vsync) past the limit, what the batches longest unused hold let go
    void trim() { batches_.trim(); }
    // (RAC2_MEM_STATS, the GS stage's thread)
    void tell() const {
        mem_stats_tell("the drawing's batches: the items themselves", batches_.batches(), batches_.batches() * 256 * sizeof(Item));
        mem_stats_tell("the drawing's batches: the items' vertices and uploads (RAC2_DRAW_KEEP_MB)", batches_.batches() * 256, batches_.held());
    }
    // (the GS stage's thread) the batch handed on (waits while too many are queued)
    void flush() {
        if (cur_ == nullptr || cur_->n == 0) return;
        Batch* b = cur_;
        cur_ = nullptr;
        batches_.handed(*b);
        {
            std::unique_lock<std::mutex> lock(m_);
            if (queue_.size() >= 64) {
                lock.unlock();
                gs_unlocked([&] {
                    std::unique_lock<std::mutex> l2(m_);
                    rac::stall::Wait sw("the drawing's queue: room (64 batches queued)", reinterpret_cast<uintptr_t>(this), queue_.size());
                    done_cv_.wait(l2, [&] { return queue_.size() < 64; });
                });
                lock.lock();
            }
            queue_.push_back(b);
        }
        work_cv_.notify_one();
    }
    void wait_idle() {
        std::unique_lock<std::mutex> lock(m_);
        rac::stall::Wait sw("the drawing idle (arg: its queue)", reinterpret_cast<uintptr_t>(this), queue_.size());
        done_cv_.wait(lock, [this] { return queue_.empty() && !busy_; });
    }
    void wait_vsync(uint64_t n) {
        std::unique_lock<std::mutex> lock(m_);
        rac::stall::Wait sw("the drawing's vsync (obj: the vsync waited for, arg: its queue)", n, queue_.size());
        done_cv_.wait(lock, [&] { return done_vsyncs_ >= n; });
    }
    // (the GS stage's thread) the items made so far, numbered from 1 (the last one made: made()); those done
    uint64_t made() const { return made_; }
    uint64_t done() const { return done_.load(std::memory_order_seq_cst); }
    // (the GS stage's thread) until item n is done (flushed first)
    void wait_item(uint64_t n) {
        flush();
        std::unique_lock<std::mutex> lock(m_);
        want_.store(n, std::memory_order_seq_cst);
        rac::stall::Wait sw("the drawing's item (obj: the item, arg: those done)", n, done_.load());
        done_cv_.wait(lock, [&] { return done_.load(std::memory_order_seq_cst) >= n; });
        want_.store(0, std::memory_order_relaxed);
    }
    std::atomic<uint64_t> busy_ns{0};

private:
    void run();
    // RAC2_DRAW_KEEP_MB: the storage the items keep for the next ones (0: all of it, as before)
    static size_t keep_limit() {
        const char* e = std::getenv("RAC2_DRAW_KEEP_MB");
        return static_cast<size_t>(e != nullptr ? std::max(0, std::atoi(e)) : 48) << 20;
    }
    DrawBatches<Item> batches_{keep_limit()};
    std::mutex m_;
    std::condition_variable work_cv_, done_cv_;
    std::deque<Batch*> queue_;
    Batch* cur_ = nullptr;
    uint64_t done_vsyncs_ = 0;
    bool busy_ = false, stop_ = false;
    std::thread t_;
    uint64_t made_ = 0;                                   // (the GS stage's thread)
    std::atomic<uint64_t> done_{0}, want_{0};             // (written by this stage's thread / by a waiter)
};

// (testing the pacing, RAC2_TEST_DRAW_MS=<ms>[,<ms>...]) the drawing's thread busy that long at each vsync, the list in
// turn: a host that cannot keep up (30,5: the game's 30 frames a second, a heavy vsync and a light one; docs/pacing.md)
void test_load() {
    static const std::vector<double> ms = [] {
        std::vector<double> v;
        if (const char* e = std::getenv("RAC2_TEST_DRAW_MS"))
            for (const char* p = e; *p != 0;) {
                char* end = nullptr;
                v.push_back(std::strtod(p, &end));
                if (end == p) break;
                p = *end == ',' ? end + 1 : end;
            }
        return v;
    }();
    if (ms.empty()) return;
    static size_t i = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double, std::milli>(ms[i++ % ms.size()]);
    while (std::chrono::steady_clock::now() < until) {
    }
}

void DrawStage::run() {
    prof::thread_name("drawing");
    gs::Gs& gs = gs::gs_global();
    for (;;) {
        Batch* b;
        {
            std::unique_lock<std::mutex> lock(m_);
            rac::stall::Wait sw("work: the drawing's queue empty (arg: vsyncs done)", reinterpret_cast<uintptr_t>(this), done_vsyncs_);
            work_cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
            if (queue_.empty()) return;
            b = queue_.front();
            queue_.pop_front();
            busy_ = true;
        }
        const auto t0 = std::chrono::steady_clock::now();
        uint64_t vsyncs = 0;
        prof::Zone zone(prof::kDrawPrims);  // (the batch; its transfers and vsyncs in their own stages)
        for (size_t i = 0; i < b->n; ++i) {
            Item& it = b->items[i];
            if (gs::g_race_check != nullptr) {
                g_draw_seq = it.seq;
                g_draw_what = it.kind == kPrim ? "prim" : it.kind == kUpload ? "upload" : it.kind == kStore ? "store" : "vsync";
                g_draw_prim = it.kind == kPrim ? &it.p : nullptr;
            }
            switch (it.kind) {
            case kPrim: {
                gs::Primitive& p = it.p;
                if (it.reread && it.writes != g_backend->memory_writes()) {
                    // (decoded before the backend wrote into the memory: decoded again, as the replica would now)
                    std::lock_guard<std::mutex> lock(g_mem_mu);
                    if (gs::g_race_check != nullptr && p.tex != nullptr) race_tex_check(p.st.tex0);
                    if (p.tex != nullptr) p.tex = gs.texture_at_kick(p.st.tex0, p.st.texa);
                    for (int l = 0; l < 3; ++l)
                        if (p.mip_tex[l] != nullptr) p.mip_tex[l] = gs.texture_at_kick(p.mip_tex0[l], p.st.texa);
                }
                if (g_pass_on.load(std::memory_order_relaxed)) {
                    const uint64_t t = pass_now();
                    g_backend->draw(gs, p);
                    PassStat& ps = g_pass[std::min(p.vu_start >> 12, vu1::kStatProgs - 1)];
                    const uint64_t dt = pass_now() - t;
                    ps.draw_ns += dt;
                    if (p.type == 9 && gs::tie(p) != nullptr && gs::tie(p)->t != nullptr) {  // (the records' primitives, by kind: the drawing's side)
                        GifStat& g = gs::tie(p)->t->moby ? g_draw_moby : g_draw_tie;
                        g.ns += dt, ++g.packets;
                    }
                    ps.prims += p.type == 3 && p.v.size() > 3 ? p.v.size() / 3 : 1;
                    ps.pixels += pass_area(p);
                } else {
                    g_backend->draw(gs, p);
                }
                // (nothing let go here: the instances' records are not freed on this thread from the GS stage's heap -- a quarter of
                // this thread's samples on level 1, the heap's lock between the two --, a TieDraw given back by tie_keep, a TfragDraw
                // where the GS stage fills this item again, it.p = ..., or hands its batch on without filling it (DrawBatches); nor the textures' counts taken down here that the GS stage took
                // up -- the same count's cache line between the two threads, 16 % of this one on level 1 --: the GS stage's it.p = ...
                // too)
                break;
            }
            case kUpload: {
                RAC_PROF_ZONE(kDrawXfers);
                g_backend->upload(gs, it.a[0], it.a[1], it.a[2], it.a[3], it.a[4], it.a[5], it.a[6]);
                g_backend->upload_bytes(gs, it.bytes_lo, it.bytes.data(), static_cast<uint32_t>(it.bytes.size()));
                if (it.bytes.capacity() > Item::kKeepBytes) std::vector<uint8_t>().swap(it.bytes);  // (an item slot keeps no big buffer)
                break;
            }
            case kStore: {
                RAC_PROF_ZONE(kDrawXfers);
                g_backend->store(gs, it.a[0], it.a[1], it.a[2]);
                break;
            }
            case kVsync: {
                RAC_PROF_ZONE(kDrawVsync);
                test_load();
                draw_vsync(gs, it.crtc, it.a[0]);
                ++vsyncs;
                break;
            }
            }
            // (one more done: a transfer waiting for it woken. A release store, not a full fence each item -- it waited for this item's
            // writes into the GPU's buffers, 12 % of this thread on level 1: a waiter that sets want_ just as this reads it is woken
            // at the batch's end instead, done_cv_ under m_ there)
            const uint64_t d = done_.load(std::memory_order_relaxed) + 1;
            done_.store(d, std::memory_order_release);
            if (const uint64_t w = want_.load(std::memory_order_acquire); w != 0 && d >= w) {
                { std::lock_guard<std::mutex> lock(m_); }
                done_cv_.notify_all();
            }
        }
        busy_ns.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()),
                          std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(m_);
            busy_ = false;
            done_vsyncs_ += vsyncs;
            batches_.give(b);
        }
        done_cv_.notify_all();
        if (vsyncs != 0) drawn_notify(vsyncs);
    }
}

// (RAC2_THREAD_STATS) the image transfers that waited for the drawing, and how long
std::atomic<uint64_t> g_xfer_waits{0}, g_xfer_wait_ns{0};

void ref_pages_release();
void ref_read(const uint8_t* d);
// (0.1: solid 60) the vsyncs the GS threads may be behind the game's: RAC2_GS_DEPTH=<n> (1 by default: the vsync before drawn first).
// With two, a slow vsync in one stage (the VU1 stage, the MRP reader, the drawing, the GPU) overlaps the game's next one instead of
// holding it: what the stages are handed is theirs (copies, records, REF pieces by address under their pages' guard), and what reads
// the GS from the game's thread drains them first, as before. Measured headless (docs/mrp-performance.md, "0.1: solid 60"): the 1 %
// lows the same, a picture a vsync later -- so not the default.
uint64_t gs_depth() {
    static const uint64_t d = [] {
        const char* e = std::getenv("RAC2_GS_DEPTH");
        const long v = e != nullptr ? std::strtol(e, nullptr, 10) : 1;
        return static_cast<uint64_t>(std::clamp<long>(v, 1, 4));
    }();
    return d;
}
class GsThreads {
public:
    bool on() const { return on_; }
    bool vu() const { return vu_on_; }  // (the VIF1 / VU1 on their stage)
    bool split() const { return draw_on_; }  // (the drawing on its own stage)
    void start(bool vu_stage, bool draw_stage);
    // (the game thread) the data for the first stage
    void put(Stage::Kind k, const void* p1, uint32_t n1, uint32_t start, const void* p2 = nullptr, uint32_t n2 = 0) {
        first().put(k, p1, n1, start, p2, n2);
    }
    uint8_t* put_open(Stage::Kind k, uint32_t n, uint32_t start) { return first().put_open(k, n, start); }
    void vsync(const gs::Pcrtc& c) {
        static_assert(sizeof(gs::Pcrtc) <= 64);
        uint8_t q[64] = {};
        std::memcpy(q, &c, sizeof c);
        first().put(Stage::kVsync, q, 4, 0);
        first().flush();
        ++vsyncs_;
        const auto t0 = std::chrono::steady_clock::now();
        {
            RAC_PROF_ZONE(kGameGsWait);
            const uint64_t d = gs_depth();
            if (vsyncs_ > d) {
                if (draw_on_) draw_.wait_vsync(vsyncs_ - d);
                else gs_.wait_vsync(vsyncs_ - d);
            }
        }
        wait_ns_ += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
        static const bool stats = std::getenv("RAC2_THREAD_STATS") != nullptr;  // (testing) the stages' load a second
        if (stats && vsyncs_ % 60 == 0) {
            const auto now = std::chrono::steady_clock::now();
            const double secs = std::chrono::duration<double>(now - stats_t0_).count();
            const uint64_t vu = vu_.busy_ns.exchange(0), gs = gs_.busy_ns.exchange(0), dr = draw_.busy_ns.exchange(0);
            const uint64_t xw = g_xfer_waits.exchange(0), xns = g_xfer_wait_ns.exchange(0);
            std::fprintf(stderr, "[threads] vsync %llu: %.1f vsync/s, VU stage %.0f%%, GS stage %.0f%%, draw stage %.0f%%, game waits for the GS %.0f%%, drains %.0f%%, "
                         "transfers waiting for the drawing %.1f a vsync (%.0f%%)\n",
                         static_cast<unsigned long long>(vsyncs_), 60.0 / secs, vu * 1e-7 / secs, gs * 1e-7 / secs, dr * 1e-7 / secs,
                         wait_ns_ * 1e-7 / secs, drain_ns_ * 1e-7 / secs, xw / 60.0, xns * 1e-7 / secs);
            stats_t0_ = now;
            wait_ns_ = drain_ns_ = 0;
        }
    }
    // (draw: the drawing waited for too; not when what is read next is memory the drawing does not write)
    void drain(bool draw = true) {
        if (!on_) return;
        RAC_PROF_ZONE(kGameDrain);
        const auto t0 = std::chrono::steady_clock::now();
        first().flush();
        if (vu_on_) vu_.wait_idle();
        gs_.wait_idle();
        if (draw_on_ && draw) draw_.wait_idle();
        drain_ns_ += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    }
    void stop() {
        if (!on_) return;
        ref_pages_release();  // (RAC2_VIF1_REF_PTR: the memory writable again before the stages go)
        drain();
        if (vu_on_) vu_.stop();
        gs_.stop();
        if (draw_on_) draw_.stop();
        on_ = vu_on_ = draw_on_ = false;
    }
    Stage vu_, gs_;
    DrawStage draw_;

private:
    Stage& first() { return vu_on_ ? vu_ : gs_; }
    bool on_ = false, vu_on_ = false, draw_on_ = false;
    uint64_t vsyncs_ = 0;
    uint64_t wait_ns_ = 0, drain_ns_ = 0;  // (RAC2_THREAD_STATS)
    std::chrono::steady_clock::time_point stats_t0_ = std::chrono::steady_clock::now();
};
GsThreads g_gs_thread;

// (the replica's thread) An image transfer waits for the drawing's thread only when that thread may still read or write
// the memory it writes, out of order. The drawing touches the local memory:
//   - (not for a render target's rows an upload marked: it reloads them from its own copy of the memory, which the
//     transfer's item carries -- DrawStage::Item::bytes -- not from the replica's)
//   - for a texture inside rows the GPU drew: it downloads the target and decodes the texture again; and for a T8
//     sampled from inside a target, its CLUT;
//   - when a target is made, grown or redrawn in another width: it may download its neighbours.
// A transfer elsewhere goes ahead at once (into a target, handed on: the drawing reloads its rows after what comes
// before, from the bytes its item carries). It waits when it rewrites a texture or CLUT kept, or the drawing may download.
struct MemRange {
    uint32_t lo, hi;
};
struct Target {
    uint32_t lo, hi, fbw, psm;  // (psm: the last drawn, as the backend keeps it)
    uint32_t dlo, dhi;          // the bytes drawn since a transfer last rewrote them (the backend's drawn rows)
};
uint64_t g_item = 0;  // the draw stage's item being made (its number: DrawStage::made), whose marks these are
// memory the drawing may read or write, up to item `item` handed on
struct Hazard {
    uint32_t lo, hi;
    uint64_t item;
};
void mark(std::vector<Hazard>& v, uint32_t lo, uint32_t hi) {
    for (Hazard& h : v)
        if (h.lo <= lo && h.hi >= hi) {
            h.item = g_item;
            return;
        }
    v.push_back({lo, hi, g_item});
}
// the last item handed on touching [lo, hi) (0: none)
uint64_t hazard_item(const std::vector<Hazard>& v, uint32_t lo, uint32_t hi) {
    uint64_t n = 0;
    for (const Hazard& h : v)
        if (h.lo < hi && h.hi > lo) n = std::max(n, h.item);
    return n;
}
std::vector<Target> g_targets;
std::vector<Hazard> g_reread;  // (since the drawing was last idle) the textures and CLUTs it may read
// (the GS stage's: whether the last image read from the memory -- the store hook -- was of rows the drawing may write; when not, the
// game's read of it waits for the GS stage alone)
std::atomic<bool> g_store_drawn{true};
bool g_download = false;  // (since the drawing was last idle) it may download a target to the memory (one made or grown)
uint64_t g_download_item = 0;  // (g_download) the last item that may
std::vector<Hazard> g_dl_rows;  // (since the drawing was last idle) the targets' rows it may download for a texture
uint64_t g_gen = 0;        // bumped when the targets' bounds change (note_reread's last answer stands)


// the drawing done up to item `done`: the marks of the items before forgotten
void drawing_done(uint64_t done) {
    const auto old = [done](const Hazard& h) { return h.item <= done; };
    g_reread.erase(std::remove_if(g_reread.begin(), g_reread.end(), old), g_reread.end());
    g_dl_rows.erase(std::remove_if(g_dl_rows.begin(), g_dl_rows.end(), old), g_dl_rows.end());
    if (g_download && g_download_item <= done) g_download = false;
}

bool in_target(uint32_t lo, uint32_t hi) {
    for (const Target& t : g_targets)
        if (t.lo < hi && t.hi > lo) return true;
    return false;
}

// the drawing's thread is idle: nothing handed on reads or writes the memory
void drawing_idle() {
    g_reread.clear();
    g_download = false;
    g_dl_rows.clear();
    ++g_gen;
}

// (the replica's thread) an upload the backend is told of once its data are in the memory: its rectangle, its bytes
struct UploadOpen {
    bool open = false;
    uint32_t a[7] = {};
    uint32_t lo = 0, hi = 0;
};
UploadOpen g_upload_open;
// the open upload's bytes to the backend (Backend::upload_bytes), as the memory holds them now: in the drawing's item (whose
// thread reloads a target's marked rows from them, not from the memory, which may already hold later transfers' bytes)
void upload_bytes_handed() {
    UploadOpen& u = g_upload_open;
    if (!u.open) return;
    u.open = false;
    if (u.hi <= u.lo || u.hi > 0x400000u) {  // (an empty or wrong range: nothing to hand on -- it threw length_error, level 17)
        static int logged = 0;
        if (logged++ < 4)
            std::fprintf(stderr, "[gs] an upload's bytes %x..%x (bp %x bw %u psm %x at %u,%u %ux%u): not handed on\n", u.lo, u.hi, u.a[0], u.a[1], u.a[2],
                         u.a[3], u.a[4], u.a[5], u.a[6]);
        return;
    }
    const uint8_t* mem = gs::gs_global().vram();
    if (!g_gs_thread.split()) {
        g_backend->upload_bytes(gs::gs_global(), u.lo, mem + u.lo, u.hi - u.lo);
        return;
    }
    DrawStage::Item& it = g_gs_thread.draw_.next_item();
    it.kind = DrawStage::kUpload;
    it.drop();
    std::memcpy(it.a, u.a, sizeof u.a);
    it.bytes_lo = u.lo;
    const size_t before = it.storage();
    it.bytes.assign(mem + u.lo, mem + u.hi);
    g_gs_thread.draw_.count(before, it.storage());
    g_gs_thread.draw_.commit();
}

// a buffer's bytes from block `bp`, `bw` x 64 pixels wide, rows y .. y + rows, in format `psm`, by whole rows of pages (as
// the backend counts them: 64 x 32 pixels for 32 bits, 64 x 64 for 16, 128 x 64 for T8, 128 x 128 for T4)
MemRange mem_range(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t y, uint32_t rows) {
    uint32_t pw = 64, ph = 32;
    if (psm == 0x02 || psm == 0x0a || psm == 0x32 || psm == 0x3a) ph = 64;
    else if (psm == 0x13) { pw = 128; ph = 64; }
    else if (psm == 0x14) { pw = 128; ph = 128; }
    const uint32_t ppr = std::max(1u, bw * 64 / pw);
    return {bp * 256 + y / ph * ppr * 8192, bp * 256 + (y + std::max(rows, 1u) + ph - 1) / ph * ppr * 8192};
}

// (the sink) the buffer a primitive draws into, as the backend's target holds it: from FBP, its rows down to the
// primitive's lowest inside the scissor (`GsCore::draw`, `GsCore::target`)
void note_target(const gs::Primitive& p) {
    const gs::DrawState& s = p.st;
    const uint32_t fbw = static_cast<uint32_t>((s.frame >> 16) & 0x3f), psm = static_cast<uint32_t>((s.frame >> 24) & 0x3f);
    const bool b16 = psm == 0x02 || psm == 0x0a || psm == 0x32 || psm == 0x3a;
    if (fbw == 0 || !(b16 || psm == 0x00 || psm == 0x01)) return;
    const size_t need = p.type == 0 ? 1 : (p.type == 1 || p.type == 2 || p.type == 6) ? 2 : 3;
    float miny, maxy;
    if (p.type == 9 || p.type == 10) {  // (a tie's or a tfrag record's strips: anywhere inside the scissor)
        miny = static_cast<float>((s.scissor >> 32) & 0x7ff);
        maxy = static_cast<float>((s.scissor >> 48) & 0x7ff);
    } else {
        if (p.v.size() < need) return;
        miny = p.v[0].y, maxy = p.v[0].y;
        for (size_t i = 1; i < p.v.size(); ++i) {  // (a run of triangles: all of them)
            miny = std::min(miny, p.v[i].y);
            maxy = std::max(maxy, p.v[i].y);
        }
    }
    if (!(maxy >= 0.0f)) maxy = 0.0f;  // (NaN, or above the buffer: row 0)
    if (!(miny >= 0.0f)) miny = 0.0f;
    const uint32_t sy0 = static_cast<uint32_t>((s.scissor >> 32) & 0x7ff), sy1 = static_cast<uint32_t>((s.scissor >> 48) & 0x7ff);
    const uint32_t rows = std::min({sy1, 1023u, static_cast<uint32_t>(std::min(std::ceil(maxy), 2047.0f))}) + 1;
    const uint32_t row0 = std::min(rows - 1, std::max(sy0, static_cast<uint32_t>(std::min(std::floor(miny), 2047.0f))));
    const uint32_t pr = b16 ? 64 : 32;
    const uint32_t lo = static_cast<uint32_t>(s.frame & 0x1ff) * 32 * 256, hi = lo + (rows + pr - 1) / pr * fbw * 8192;
    const uint32_t dlo = lo + row0 / pr * fbw * 8192;
    Target* t = nullptr;
    for (Target& r : g_targets)
        if (r.lo == lo) t = &r;
    if (t == nullptr || t->fbw != fbw || t->hi < hi) {
        // (new, grown, or another width at the same block: the backend may download a target there or nearby)
        g_download = true;
        g_download_item = g_item;
        if (t == nullptr) {
            g_targets.push_back({lo, hi, fbw, psm, dlo, hi});
            t = &g_targets.back();
        } else {
            t->hi = std::max(t->hi, hi);
            t->fbw = fbw;
        }
        ++g_gen;
    }
    if (t->psm != psm || t->dhi <= t->dlo || dlo < t->dlo || hi > t->dhi) {
        if (t->dhi <= t->dlo) t->dlo = dlo, t->dhi = hi;
        else t->dlo = std::min(t->dlo, dlo), t->dhi = std::max(t->dhi, hi);
        t->psm = psm;
        ++g_gen;
    }
}

// (the replica's thread, gs::set_tex_frame_hook) a 32-bit texture from a 32-bit target's page, as wide as it or inside one page
// (note_reread's first case, every target there so): VkGs reads it from the target's image -- the MRP's, for a frame it draws
// (mrp_source) -- whether the GPU drew its rows or not, so the replica does not decode it. The game's copies of its frame:
// on level 1 a frame's 512 x 448 texels decoded again for each copy whenever an upload had changed the memory.
bool tex_frame(uint64_t tex0) {
    if (!g_gs_thread.split()) return false;
    const uint32_t tbp = static_cast<uint32_t>(tex0 & 0x3fff), tbw = static_cast<uint32_t>((tex0 >> 14) & 0x3f), tpsm = static_cast<uint32_t>((tex0 >> 20) & 0x3f);
    const bool one_page = ((tex0 >> 26) & 0xf) <= 6 && ((tex0 >> 30) & 0xf) <= 5;
    if (tpsm > 0x01) return false;
    bool any = false;
    for (const Target& t : g_targets) {
        if (tbp * 256 < t.lo || tbp * 256 >= t.hi) continue;
        if (t.psm > 0x01 || !(tbw == t.fbw || one_page) || (tbp * 256 - t.lo) % 8192 != 0 || !g_backend->frame_texture(tpsm, t.psm)) return false;
        any = true;
    }
    return any;
}

MemRange tex_range(uint64_t tex0) {
    // (its rows from TBP, one page more: a texture wider than TBW, or starting inside a page)
    const uint32_t th = 1u << std::min(10u, static_cast<uint32_t>((tex0 >> 30) & 0xf));
    MemRange r = mem_range(static_cast<uint32_t>(tex0 & 0x3fff), static_cast<uint32_t>((tex0 >> 14) & 0x3f),
                           static_cast<uint32_t>((tex0 >> 20) & 0x3f), 0, th);
    r.hi += 8192;
    return r;
}
void race_tex_check(uint64_t tex0) {
    const MemRange r = tex_range(tex0);
    race_check(r.lo, r.hi, false, "reread");
}

// (the sink) a primitive's textures: inside a target, the drawing may sample them from its image, and a T8's CLUT from
// the memory (kept); inside rows the GPU drew (not a 24-bit frame's upper byte, which it never draws),
// it may download the target and decode them again (kept, with their CLUTs): true.
bool note_reread(const gs::Primitive& p) {
    if ((p.type > 6 && p.type != 9 && p.type != 10) || (p.tex == nullptr && p.mip_n == 0)) return false;
    // (the same textures as the last primitive's, nothing changed since: the same answer, its marks already made)
    // (its marks made again, with this item's number)
    struct Mark {
        int kind;  // 1 g_reread, 2 g_dl_rows
        uint32_t lo, hi;
    };
    static uint64_t last_gen = ~0ull, last_tex[4];
    static bool last_touch = false;
    static std::vector<Mark> marks;
    const auto apply = [](const Mark& k) { mark(k.kind == 1 ? g_reread : g_dl_rows, k.lo, k.hi); };
    const uint64_t tex[4] = {p.tex != nullptr ? p.st.tex0 : 0, p.mip_tex[0] != nullptr ? p.mip_tex0[0] : 0,
                             p.mip_tex[1] != nullptr ? p.mip_tex0[1] : 0, p.mip_tex[2] != nullptr ? p.mip_tex0[2] : 0};
    if (last_gen == g_gen && std::memcmp(tex, last_tex, sizeof tex) == 0) {
        for (const Mark& k : marks) apply(k);
        return last_touch;
    }
    marks.clear();
    bool touch = false;
    const auto put = [&](int kind, uint32_t lo, uint32_t hi) {
        if (lo >= hi) return;
        marks.push_back({kind, lo, hi});
        apply(marks.back());
    };
    const auto keep = [&](MemRange r) { put(1, r.lo, r.hi); };
    // (testing, RAC2_REREAD_LOG=<n>) the first n textures (TEX0s) kept for a download and decode again: which, the targets there
    static long reread_log = std::getenv("RAC2_REREAD_LOG") != nullptr ? std::atol(std::getenv("RAC2_REREAD_LOG")) : 0;
    const auto log_kept = [](uint64_t tex0, MemRange r, const char* why) {
        static std::set<uint64_t> seen;
        if (reread_log <= 0 || !seen.insert(tex0).second) return;
        --reread_log;
        std::fprintf(stderr, "[reread] %s: tbp %x tbw %u psm %x %ux%u cbp %x cpsm %x (bytes %x..%x)", why, static_cast<unsigned>(tex0 & 0x3fff),
                     static_cast<unsigned>((tex0 >> 14) & 0x3f), static_cast<unsigned>((tex0 >> 20) & 0x3f), 1u << ((tex0 >> 26) & 0xf),
                     1u << ((tex0 >> 30) & 0xf), static_cast<unsigned>((tex0 >> 37) & 0x3fff), static_cast<unsigned>((tex0 >> 51) & 0xf), r.lo, r.hi);
        for (const Target& t : g_targets)
            if (t.lo < r.hi && t.hi > r.lo) std::fprintf(stderr, "; target %06x..%06x fbw %u psm %x drawn %06x..%06x", t.lo, t.hi, t.fbw, t.psm, t.dlo, t.dhi);
        std::fprintf(stderr, "\n");
    };
    const auto check = [&](uint64_t tex0) {
        const MemRange r = tex_range(tex0);
        const uint32_t tpsm = static_cast<uint32_t>((tex0 >> 20) & 0x3f), cbp = static_cast<uint32_t>((tex0 >> 37) & 0x3fff);
        const MemRange c = {cbp * 256, cbp * 256 + 2048};  // (256 entries of 32 bits, an offset CSA's 16 at most)
        const bool upper = tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c, clut = tpsm == 0x13 || tpsm == 0x14 || upper;
        bool drawn = false, clut_drawn = false;
        for (const Target& t : g_targets) {
            if (t.dlo < r.hi && t.dhi > r.lo && t.dlo < t.dhi && !(upper && t.psm == 0x01)) drawn = true;
            if (t.dlo < c.hi && t.dhi > c.lo && t.dlo < t.dhi) clut_drawn = true;
        }
        // (a 32-bit texture from a 32-bit target's page, as wide as it or inside one page: sampled from the target's
        // image -- no download, no decode)
        const uint32_t tbp = static_cast<uint32_t>(tex0 & 0x3fff), tbw = static_cast<uint32_t>((tex0 >> 14) & 0x3f);
        const bool one_page = ((tex0 >> 26) & 0xf) <= 6 && ((tex0 >> 30) & 0xf) <= 5;
        for (const Target& t : g_targets)
            if (drawn && tbp * 256 >= t.lo && tbp * 256 < t.hi && tpsm <= 0x01 && t.psm <= 0x01 && (tbw == t.fbw || one_page) &&
                (tbp * 256 - t.lo) % 8192 == 0)
                drawn = false;
        // (a CT16 / CT16S texture from a target of its format, from a page, as wide as it or inside one page, inside its rows:
        // the same -- VkGs::draw's `sixteen`; level 22's reduced copy of the frame read back)
        const uint32_t tw = 1u << std::min(10u, static_cast<uint32_t>((tex0 >> 26) & 0xf)), th = 1u << std::min(10u, static_cast<uint32_t>((tex0 >> 30) & 0xf));
        if (drawn && (tpsm == 0x02 || tpsm == 0x0a)) {
            int ok = 0;
            for (const Target& t : g_targets) {
                if (tbp * 256 < t.lo || tbp * 256 >= t.hi) continue;
                const uint32_t fbw = std::max(1u, t.fbw), page = (tbp * 256 - t.lo) / 8192, rows = (t.hi - t.lo) / (fbw * 8192) * 64;
                if (!g_backend->frame_texture(tpsm, t.psm) || (tbp * 256 - t.lo) % 8192 != 0 || !(tbw == t.fbw || (tw <= 64 && th <= 64)) ||
                    page % fbw * 64 + tw > fbw * 64 || page / fbw * 64 + th > rows) {
                    ok = -1;
                    break;
                }
                ok = 1;
            }
            if (ok == 1) drawn = false;
        }
        // (a T8 texture from a target's rows, all its pages inside them, its CLUT (CT32 / CT16 / CT16S) in no drawn rows: its
        // bytes read from the target's image on the GPU, its CLUT from the memory -- VkGs::draw's T8 inside a frame, t8_inside;
        // level 22's textures under its reduced copy of the frame, a CT16 target)
        const uint32_t cpsm = static_cast<uint32_t>((tex0 >> 51) & 0xf);
        // (every target there so: the backend keeps one where this side may still know an older one)
        if (drawn && tpsm == 0x13 && !clut_drawn && (cpsm == 0x00 || cpsm == 0x02 || cpsm == 0x0a)) {
            int ok = 0;
            for (const Target& t : g_targets) {
                if (tbp * 256 < t.lo || tbp * 256 >= t.hi) continue;
                const uint32_t pages = ((th + 63) / 64 - 1) * std::max(1u, tbw / 2) + (tw + 127) / 128;
                const uint32_t last = (tbp * 256 - t.lo + pages * 8192 - 1) / 8192;
                if (t.fbw == 0 || !g_backend->frame_texture(tpsm, t.psm) || t.lo + (last / t.fbw + 1) * t.fbw * 8192 > t.hi) {
                    ok = -1;
                    break;
                }
                ok = 1;
            }
            if (ok == 1) {
                keep(c);
                drawn = false;
            }
        }
        // (starting outside every target, or in rows of one the GPU did not draw: the backend downloads, and decodes again,
        // only when its blocks -- and its CLUT's -- lie in drawn rows; then the rows of pages they lie in)
        // (GsCore::tex_drawn's span, a page more)
        const uint32_t tpw = tpsm <= 0x02 || tpsm == 0x0a || upper || tpsm >= 0x30 ? 64 : 128;
        const uint32_t tph = tpsm <= 0x01 || upper ? 32 : tpsm == 0x02 || tpsm == 0x0a || tpsm >= 0x30 ? 64 : tpsm == 0x14 ? 128 : 64;
        const uint32_t tppr = std::max(1u, tbw * 64 / tpw), twid = 1u << std::min(10u, static_cast<uint32_t>((tex0 >> 26) & 0xf));
        const uint32_t thei = 1u << std::min(10u, static_cast<uint32_t>((tex0 >> 30) & 0xf));
        const uint32_t span_hi = std::max(r.hi, tbp * 256 + (((thei + tph - 1) / tph - 1) * tppr + std::max(tppr, (twid + tpw - 1) / tpw)) * 8192 + 8192);
        bool inside = false;
        for (const Target& t : g_targets) inside = inside || (tbp * 256 >= t.lo && tbp * 256 < t.hi && t.dlo < t.dhi && r.lo < t.dhi && span_hi > t.dlo);
        if (drawn && !inside) {
            const bool t32 = tpsm <= 0x01 || upper, t16 = tpsm == 0x02 || tpsm == 0x0a || tpsm == 0x30 || tpsm == 0x31 || tpsm == 0x32 || tpsm == 0x3a;
            const uint32_t bwp = t32 ? 8 : t16 || tpsm == 0x13 ? 16 : 32, bhp = t32 || t16 ? 8 : 16;
            const uint32_t nbx = (tw + bwp - 1) / bwp, nby = (th + bhp - 1) / bhp;
            struct Rows {
                uint32_t r0 = 0xffffffffu, r1 = 0;
            };
            std::vector<Rows> rows(g_targets.size());
            const auto note = [&](uint32_t a) {
                for (size_t i = 0; i < g_targets.size(); ++i) {
                    const Target& t = g_targets[i];
                    if (a < t.lo || a >= t.hi || t.fbw == 0) continue;
                    const uint32_t q = (a - t.lo) / (t.fbw * 8192);
                    rows[i].r0 = std::min(rows[i].r0, q);
                    rows[i].r1 = std::max(rows[i].r1, q + 1);
                }
            };
            for (uint32_t by = 0; by < nby; ++by)
                for (uint32_t bx = 0; bx < nbx; ++bx) {
                    const uint32_t x = bx * bwp, y = by * bhp;
                    uint32_t a;
                    if (t32) a = gs::Gs::addr32(tbp, tbw, x, y);
                    else if (t16) a = gs::Gs::addr16(tbp, tbw, x, y, tpsm == 0x0a || tpsm == 0x3a);
                    else if (tpsm == 0x13) a = gs::Gs::addr8(tbp, tbw, x, y);
                    else a = gs::Gs::addr4(tbp, tbw, x, y) >> 1;
                    note(a & ~255u);
                }
            if (clut)
                for (uint32_t k = 0; k < 4; ++k) note(cbp * 256 + k * 256);
            bool any = false;
            for (size_t i = 0; i < g_targets.size(); ++i) {
                const Target& t = g_targets[i];
                if (rows[i].r1 <= rows[i].r0 || t.dhi <= t.dlo || (upper && t.psm == 0x01)) continue;
                const uint32_t lo = t.lo + rows[i].r0 * t.fbw * 8192, hi = t.lo + rows[i].r1 * t.fbw * 8192;
                if (hi <= t.dlo || lo >= t.dhi) continue;  // (rows the GPU did not draw: the memory has them)
                any = true;
                put(2, lo, hi);
            }
            if (any) {
                log_kept(tex0, r, "runs into drawn rows");
                keep(r);
                if (clut) keep(c);
                touch = true;
            }
            drawn = false;
        }
        if (drawn) {
            log_kept(tex0, r, "inside drawn rows");
            keep(r);
            if (clut) keep(c);
            touch = true;
            // the rows a download for it rewrites: the targets' whole rows of pages over its pages (GsCore::draw_split's
            // spans, a page row more), and over its CLUT
            const bool t32 = tpsm <= 0x01 || upper, t16 = tpsm == 0x02 || tpsm == 0x0a || tpsm == 0x30 || tpsm == 0x31 || tpsm == 0x32 || tpsm == 0x3a;
            const uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
            const uint32_t ppr = std::max(1u, tbw * 64 / pw), prow = (th + ph - 1) / ph - 1, pcol = (tw + pw - 1) / pw;
            const uint32_t hi = std::max({r.hi, tbp * 256 + (prow * ppr + pcol) * 8192 + 8192, tbp * 256 + (prow * ppr + std::max(ppr, pcol)) * 8192});
            const MemRange spans[2] = {{r.lo, hi}, c};
            for (int k = 0; k < (clut ? 2 : 1); ++k) {
                const MemRange x = spans[k];
                for (const Target& t : g_targets) {
                    if (t.lo >= x.hi || t.hi <= x.lo || t.fbw == 0) continue;
                    const uint32_t rb = t.fbw * 8192;
                    const MemRange d = {t.lo + (std::max(x.lo, t.lo) - t.lo) / rb * rb, t.lo + ((std::min(x.hi, t.hi) - t.lo) / rb + 1) * rb};
                    put(2, d.lo, d.hi);
                }
            }
        }
    };
    if (p.tex != nullptr) check(p.st.tex0);
    for (int l = 0; l < 3; ++l)
        if (p.mip_tex[l] != nullptr) check(p.mip_tex0[l]);
    last_gen = g_gen, last_touch = touch;
    std::memcpy(last_tex, tex, sizeof tex);
    return touch;
}

// (the MRP, mrp::g_tie_sink: the VU1 stage's thread) a tie instance handed on as a record: its template, rows, morph factor and fog
// (five quadwords), its colours (RGBA, a byte each: what the GS reads of RGBAQ's words)
// (RAC2_MRP_TIE_PRIMS=0, testing: the packets made on the GS stage's thread and read as kicks)
const bool g_tie_prims = std::getenv("RAC2_MRP_TIE_PRIMS") == nullptr || std::atoi(std::getenv("RAC2_MRP_TIE_PRIMS")) != 0;
// (RAC2_MRP_WORLD_SHADOW, the VU1 stage's thread) the records the chain made, waiting for the VU1's
std::deque<std::vector<uint8_t>> g_shadow;
uint64_t g_shadow_n = 0, g_shadow_bad = 0, g_shadow_left = 0;
// (mrp::g_particle_sink: the VU1 stage's thread) a particle batch's primitives handed on in place of its kick (mrp/fx_particles.h);
// `check` in the start's bit 31
void particles_put(const mrp::FxParticle* p, uint32_t n, bool check) {
    if (n == 0) return;
    g_gs_thread.gs_.put(Stage::kParticles, p, n * static_cast<uint32_t>(sizeof(mrp::FxParticle) / 16),
                        (vu1::g_last_start | vu1::g_last_prog << 12) | (check ? 0x80000000u : 0u));
}
// (the GS stage, the particles' check) the next VU1 kick is the program's a checked batch's particles are compared with
bool g_particles_kick_next = false;
void tie_put(const mrp::TieInstance& in) {
    alignas(16) uint32_t head[20];
    const uint64_t t = reinterpret_cast<uintptr_t>(in.t);
    head[0] = static_cast<uint32_t>(t);
    head[1] = static_cast<uint32_t>(t >> 32);
    head[2] = in.factor;
    head[3] = in.fog;
    _mm_store_si128(reinterpret_cast<__m128i*>(&head[4]), in.m.r0);
    _mm_store_si128(reinterpret_cast<__m128i*>(&head[8]), in.m.r1);
    _mm_store_si128(reinterpret_cast<__m128i*>(&head[12]), in.m.r2);
    _mm_store_si128(reinterpret_cast<__m128i*>(&head[16]), in.m.r3c);
    const size_t nv = in.col.size() / 4;
    thread_local std::vector<uint32_t> col;
    col.assign((nv + 3) / 4 * 4, 0);
    for (size_t i = 0; i < nv; ++i)
        col[i] = (in.col[i * 4] & 0xff) | (in.col[i * 4 + 1] & 0xff) << 8 | (in.col[i * 4 + 2] & 0xff) << 16 | (in.col[i * 4 + 3] & 0xff) << 24;
    g_gs_thread.gs_.put(Stage::kTie, head, 5, vu1::g_last_start | vu1::g_last_prog << 12, col.data(), static_cast<uint32_t>(col.size() / 4));
    if (mrp::world_direct_pending_key() != 0) mrp::world_direct_learn(in.t, vu1::g_last_start | vu1::g_last_prog << 12);
    if (!g_shadow.empty()) {  // (RAC2_MRP_WORLD_SHADOW) the record the chain made for this instance
        const std::vector<uint8_t> r = std::move(g_shadow.front());
        g_shadow.pop_front();
        ++g_shadow_n;
        const size_t ncol = std::min(in.col.size() / 4, (r.size() - 80) / 4);
        bool same = r.size() >= 80 && std::memcmp(r.data(), head, 80) == 0 && in.col.size() / 4 <= (r.size() - 80) / 4 &&
                    std::memcmp(r.data() + 80, col.data(), ncol * 4) == 0;
        if (!same && ++g_shadow_bad <= 12) {
            uint32_t a[20];
            std::memcpy(a, r.data(), 80);
            std::fprintf(stderr, "[world-shadow] record %llu differs (start %x):", static_cast<unsigned long long>(g_shadow_n), vu1::g_last_start);
            for (int i = 0; i < 20; ++i)
                if (a[i] != head[i]) std::fprintf(stderr, " w%d %08x/%08x", i, a[i], head[i]);
            for (size_t i = 0; i < ncol; ++i) {
                uint32_t x;
                std::memcpy(&x, r.data() + 80 + i * 4, 4);
                if (x != col[i]) {
                    std::fprintf(stderr, " col%zu %08x/%08x", i, x, col[i]);
                    break;
                }
            }
            std::fprintf(stderr, " (chain / VU1)\n");
        }
        if ((g_shadow_n & (g_shadow_n - 1)) == 0 && g_shadow_n >= 1024)
            std::fprintf(stderr, "[world-shadow] %llu records compared, %llu different\n", static_cast<unsigned long long>(g_shadow_n),
                         static_cast<unsigned long long>(g_shadow_bad));
    }
}
// (the GS stage's thread) a record of tie_put back as an instance
// (the GS stage's records, tie_get / moby_get) the TieDraws used again, their vectors' storage kept: each record made three or four
// allocations on the GS stage's thread, freed on the drawing's (a seventh of the GS stage on level 4). Given back by its one owner's
// release (tie_keep's, once drawn; a unique pointer: no shared pointer's control block made and counted for each), emptied there.
class TieDrawPool;
struct TieDrawBack {
    TieDrawPool* pool = nullptr;
    void operator()(mrp::TieDraw* p) const;
};
using TieDrawPtr = std::unique_ptr<mrp::TieDraw, TieDrawBack>;
class TieDrawPool {
public:
    TieDrawPtr get() {
        // (the GS stage's thread takes them; the ones it gives back -- the drawing's thread no longer lets them go, rc_gpu.cpp's
        // DrawStage -- come back to its own list, no lock: the lock a take and a give were 14 % of that thread on level 1)
        const std::thread::id me = std::this_thread::get_id();
        std::thread::id none;
        // (RAC2_MRP_READER_FAST: the owner set once; the locked exchange each take waited for the copies' stores before it, 3 % of
        // the MRP reader on level 1)
        if (!reader_fast() || owner_.load(std::memory_order_relaxed) == none) owner_.compare_exchange_strong(none, me, std::memory_order_relaxed);
        mrp::TieDraw* d = nullptr;
        if (owner_.load(std::memory_order_relaxed) == me && reader_fast()) {
            // (RAC2_MRP_READER_FAST: taken oldest first, from head_ on. Each take's record was a miss -- last read by the drawing's
            // thread --, a fifth of the MRP reader on level 1; the coming ones' lines are asked for now, to be written, well ahead (the
            // takes come one after another): the sixteenth one's record, the eighth one's colours' first lines, its record asked for
            // eight takes ago. Newest first, as before, the ones given back in a burst every 256 records went on top of those asked for)
            if (head_ == local_.size()) {
                local_.clear();
                head_ = 0;
                std::lock_guard<std::mutex> lock(m_);
                local_.swap(shared_);
            }
            if (head_ < local_.size()) {
                d = local_[head_++];
                const size_t n = local_.size() - head_;
                if (n >= 16) {
                    const char* r = reinterpret_cast<const char*>(local_[head_ + 15]);
                    for (size_t b = 0; b < sizeof(mrp::TieDraw); b += 64) prefetch_w(r + b);
                }
                if (n >= 8) {
                    const char* c = reinterpret_cast<const char*>(local_[head_ + 7]->col.data());
                    if (c != nullptr)
                        for (size_t b = 0; b < 512; b += 64) prefetch_w(c + b);
                }
                if (head_ >= 4096 && 2 * head_ >= local_.size()) {  // (the taken ones' slots let go)
                    local_.erase(local_.begin(), local_.begin() + static_cast<std::ptrdiff_t>(head_));
                    head_ = 0;
                }
            }
        } else if (owner_.load(std::memory_order_relaxed) == me) {
            if (local_.empty()) {
                std::lock_guard<std::mutex> lock(m_);
                local_.swap(shared_);
            }
            if (!local_.empty()) {
                d = local_.back();
                local_.pop_back();
            }
        } else {
            std::lock_guard<std::mutex> lock(m_);
            if (!shared_.empty()) {
                d = shared_.back();
                shared_.pop_back();
            }
        }
        if (d == nullptr) {
            d = new mrp::TieDraw();
        } else {  // (emptied here, where it is written next anyway, not when given back: one cache miss for it, not two)
            std::vector<uint32_t> col = std::move(d->col), mv = std::move(d->mv);
            std::vector<float> gq = std::move(d->group_q);
            std::vector<const mrp::TieDraw*> batch;
            if (reader_fast()) batch = std::move(d->batch);  // (a batch's first's storage kept too: it was freed and made again)
            *d = mrp::TieDraw{};
            col.clear();
            mv.clear();
            gq.clear();
            batch.clear();
            d->col = std::move(col);
            d->mv = std::move(mv);
            d->group_q = std::move(gq);
            d->batch = std::move(batch);
        }
        return TieDrawPtr(d, TieDrawBack{this});
    }
    void put(mrp::TieDraw* p) {
        if (std::this_thread::get_id() == owner_.load(std::memory_order_relaxed)) {
            if (local_.size() - head_ < 65536) local_.push_back(p);
            else delete p;
            return;
        }
        std::lock_guard<std::mutex> lock(m_);
        if (shared_.size() < 65536) shared_.push_back(p);
        else delete p;
    }
    // (RAC2_MEM_STATS, the thread that takes the records) those waiting to be used again, and what they hold
    void tell(const char* what) {
        size_t n = 0, bytes = 0;
        const auto add = [&](const std::vector<mrp::TieDraw*>& v, size_t from) {
            for (size_t i = from; i < v.size(); ++i)
                bytes += sizeof(mrp::TieDraw) + mem_of(v[i]->col) + mem_of(v[i]->mv) + mem_of(v[i]->batch) + mem_of(v[i]->group_q);
            n += v.size() - from;
        };
        add(local_, head_);
        std::lock_guard<std::mutex> lock(m_);
        add(shared_, 0);
        mem_stats_tell(what, n, bytes);
    }
    std::atomic<std::thread::id> owner_{};  // (the first to take one)
    std::vector<mrp::TieDraw*> local_;  // (the owner's thread only)
    size_t head_ = 0;  // (RAC2_MRP_READER_FAST: local_'s first not taken yet; 0 otherwise)
    std::mutex m_;
    std::vector<mrp::TieDraw*> shared_;  // (given back on another thread)
};
void TieDrawBack::operator()(mrp::TieDraw* p) const { pool->put(p); }
TieDrawPool& tie_draw_pool() {
    static auto* pool = new TieDrawPool;  // (never destroyed: records may outlive the statics at exit)
    return *pool;
}
// (the VU1 stage's: the mobys' records it makes and hands on by their pointer, given back by the GS stage)
TieDrawPool& moby_draw_pool() {
    static auto* pool = new TieDrawPool;
    return *pool;
}

// the record's colours' alpha bounds (TieDraw::col_alpha), worked out here as they are copied in -- by the drawing's thread on its
// first primitive, the colours cold there, it was 14 % of that thread on level 1
void tie_col_alpha(mrp::TieDraw& d) {
    uint32_t lo = 255, hi = 0;
    for (const uint32_t c : d.col) {
        lo = std::min(lo, c >> 24);
        hi = std::max(hi, c >> 24);
    }
    d.col_alpha = lo | hi << 8;
}
// (RAC2_MRP_READER_FAST) the alphas' lowest | highest << 8 of `n` colours, read where they come from, before they are copied: the
// copy then reads them from the cache, and the copied colours are not read again (their second read, tie_col_alpha's, was 16 % of
// the MRP reader on level 1 -- the copy's large stores had left them out of the cache)
uint32_t col_alpha_of(const uint32_t* c, size_t n) {
    __m128i lo4 = _mm_set1_epi32(-1), hi4 = _mm_setzero_si128();
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {  // (bytewise: each colour's alpha its lane's top byte)
        const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(c + i)), b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(c + i + 4));
        lo4 = _mm_min_epu8(lo4, _mm_min_epu8(a, b));
        hi4 = _mm_max_epu8(hi4, _mm_max_epu8(a, b));
    }
    alignas(16) uint32_t l[4], h[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(l), _mm_srli_epi32(lo4, 24));
    _mm_store_si128(reinterpret_cast<__m128i*>(h), _mm_srli_epi32(hi4, 24));
    uint32_t lo = std::min(std::min(l[0], l[1]), std::min(l[2], l[3])), hi = std::max(std::max(h[0], h[1]), std::max(h[2], h[3]));
    for (; i < n; ++i) {
        lo = std::min(lo, c[i] >> 24);
        hi = std::max(hi, c[i] >> 24);
    }
    return lo | hi << 8;
}

TieDrawPtr tie_get(const uint8_t* d, uint32_t qwc) {
    static uint64_t serial = 0;
    auto in = tie_draw_pool().get();
    uint32_t head[20];
    std::memcpy(head, d, sizeof head);
    in->t = reinterpret_cast<const mrp::TieTemplate*>(static_cast<uintptr_t>(head[0]) | static_cast<uintptr_t>(head[1]) << 32);
    mrp::tie_used(*in->t);
    in->factor = head[2];
    in->fog = head[3];
    in->m.r0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&head[4]));
    in->m.r1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&head[8]));
    in->m.r2 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&head[12]));
    in->m.r3c = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&head[16]));
    in->serial = ++serial;
    in->batch.clear();
    const size_t nv = std::min(in->t->verts.size(), static_cast<size_t>(qwc - 5) * 4);
    // (the colours copied, only the ones past the record's zeroed: the whole vector filled first was a tenth of the reader's samples)
    const uint32_t* src = reinterpret_cast<const uint32_t*>(d + 5 * 16);
    if (reader_fast()) {
        const size_t nt = in->t->verts.size();
        uint32_t a = col_alpha_of(src, nv);
        if (nv < nt) a &= 0xff00u;  // (the zeroed ones past the record's: alpha 0)
        in->col_alpha = nv == 0 ? (nt == 0 ? 255u : 0u) : a;
        in->col.assign(src, src + nv);
        in->col.resize(nt, 0);
        return in;
    }
    in->col.assign(src, src + nv);
    in->col.resize(in->t->verts.size(), 0);
    tie_col_alpha(*in);
    return in;
}

// (the MRP, mrp::g_moby_sink: the VU1 stage's thread) a moby chunk handed on as its record: its template, numerator, fogs, serial and
// occurrences' count, rows and offset, its native data (a pointer to a copy of TieDraw::native, or 0), the lighting's entries
// (eight quadwords), its occurrences (two quadwords each), its colours (RGBA, four to a quadword); with its lighting left to the
// GPU (TieDraw::lit) then the light rows and the entries
thread_local bool g_moby_batch_open = false;
thread_local std::vector<uint64_t> g_moby_batch_q;
// (RAC2_MRP_MOBY_WORKER, 1 by default; 0: on the VU1 stage's thread, as before) a moby record's skipped skinning's fill
// (moby_native_fill), its mip bounds (moby_groups_q) and its colours' alpha bounds made on a thread of their own: they were a third of the
// VU1 stage's thread on level 17, which binds it. The record goes on to the GS stage at once; the GS stage waits for its
// TieDraw::pending to fall before it draws it (moby_ready). The worker runs them with the VU1 stage's MXCSR, so they come out the same
bool moby_worker_on() {
    static const bool on = std::getenv("RAC2_MRP_MOBY_WORKER") == nullptr || std::atoi(std::getenv("RAC2_MRP_MOBY_WORKER")) != 0;
    return on;
}
void moby_finish(mrp::TieDraw& r) {
    if (r.fill) mrp::moby_native_fill(r);
    tie_col_alpha(r);
    if (mrp::moby_group_q_early()) mrp::moby_groups_q(r, r.group_q);
}
// NDK r27 libc++ lacks C++20 atomic_ref. Keep the same acquire/release
// pairing without changing the layout of the shared MRP record.
#if defined(__ANDROID__) && !defined(__cpp_lib_atomic_ref)
struct PendingRef {
    uint32_t& word;
    explicit PendingRef(uint32_t& v) : word(v) {}
    uint32_t load(std::memory_order) const { return __atomic_load_n(&word, __ATOMIC_ACQUIRE); }
    void store(uint32_t value, std::memory_order order) {
        if (order == std::memory_order_relaxed) __atomic_store_n(&word, value, __ATOMIC_RELAXED);
        else __atomic_store_n(&word, value, __ATOMIC_RELEASE);
    }
};
#else
using PendingRef = std::atomic_ref<uint32_t>;
#endif
struct MobyWorker {
    std::mutex m;
    std::condition_variable cv;
    std::vector<std::pair<mrp::TieDraw*, unsigned>> q, mine;  // (the record, the MXCSR to run it with)
    void run() {
        prof::thread_name("moby worker");
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(m);
                rac::stall::Wait sw("work: the moby worker's queue empty");
                cv.wait(lock, [&] { return !q.empty(); });
                mine.swap(q);
            }
            for (const auto& [r, csr] : mine) {
                const unsigned was = _mm_getcsr();
                if (was != csr) _mm_setcsr(csr);
                moby_finish(*r);
                if (was != csr) _mm_setcsr(was);
                PendingRef(r->pending).store(0, std::memory_order_release);
            }
            mine.clear();
        }
    }
    void add(mrp::TieDraw* r) {
        PendingRef(r->pending).store(1, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(m);
            q.emplace_back(r, _mm_getcsr());
        }
        cv.notify_one();
    }
};
MobyWorker& moby_worker() {
    static MobyWorker* w = [] {
        auto* x = new MobyWorker;  // (never destroyed: the thread runs to the process's end)
        std::thread([x] { x->run(); }).detach();
        return x;
    }();
    return *w;
}
// (the GS stage, before a moby record is read) its worker's part done
inline void moby_ready(const mrp::TieDraw& r) {
    PendingRef p(const_cast<uint32_t&>(r.pending));  // (read only: libc++ has no atomic_ref<const T>)
    for (int spin = 0; p.load(std::memory_order_acquire) != 0; ++spin) {
        if (spin < 64) {
            _mm_pause();
        } else {
            if (spin == 64 && rac::stall::on()) {  // (RAC2_STALL_DUMP: a record the moby worker has not filled yet)
                rac::stall::Wait sw("the moby worker: a record's fill (spinning; obj: the record, arg: its serial)",
                                     reinterpret_cast<uintptr_t>(&r), r.serial);
                while (p.load(std::memory_order_acquire) != 0) std::this_thread::yield();
                return;
            }
            std::this_thread::yield();
        }
    }
}
void moby_put(const mrp::TieDraw& d) {
    // (by its pointer: a record from the VU1 stage's pool, its fields copied once; the GS stage gives it back when it is drawn -- the
    // record's occurrences and colours were copied into the queue and out of it again, a tenth of the GS stage on level 1)
    TieDrawPtr r = moby_draw_pool().get();
    r->t = d.t;
    mrp::tie_used(*d.t);
    r->num = d.num;
    r->fog = d.fog;
    r->fog_adc = d.fog_adc;
    r->serial = d.serial;
    r->m = d.m;
    r->off = d.off;
    r->native = d.native;
    r->lit = d.lit;
    // (the fill made on the record's copy as on `d`'s: the same vertices when the copy keeps them all -- else here, before it)
    const bool same_n = d.mv.size() == size_t{d.t->nocc} * 8 && d.col.size() == d.t->nocc;
    if (d.fill && !(same_n && moby_worker_on())) mrp::moby_native_fill(const_cast<mrp::TieDraw&>(d));
    // (RAC2_MRP_MOBY_TAKE, 1 by default; 0: copied) the moby draw's own record's vectors taken -- the pool's record's given in their place,
    // their room kept --, not copied: the copies were a tenth of the VU1 stage's thread on level 17
    static const bool take_on = std::getenv("RAC2_MRP_MOBY_TAKE") == nullptr || std::atoi(std::getenv("RAC2_MRP_MOBY_TAKE")) != 0;
    if (take_on && d.give && same_n) {
        r->mv.swap(const_cast<mrp::TieDraw&>(d).mv);
        r->col.swap(const_cast<mrp::TieDraw&>(d).col);
    } else {
        r->mv.assign(d.mv.begin(), d.mv.begin() + std::min<size_t>(d.mv.size(), size_t{d.t->nocc} * 8));
        r->col.assign(d.col.begin(), d.col.begin() + std::min<size_t>(d.col.size(), d.t->nocc));
        r->mv.resize(size_t{d.t->nocc} * 8);
        r->col.resize(d.t->nocc);
    }
    r->fill = d.fill && same_n && moby_worker_on();
    if (moby_worker_on()) moby_worker().add(r.get());
    else moby_finish(*r);  // (here, not on the GS stage's thread: a quarter of it on level 17)
    const uint32_t start = vu1::g_last_start | vu1::g_last_prog << 12;
    if (g_moby_batch_open) {  // (a moby's: gathered, handed on with the rest of it)
        g_moby_batch_q.insert(g_moby_batch_q.end(), {reinterpret_cast<uintptr_t>(r.release()), start});
        return;
    }
    alignas(16) uint64_t q[2] = {reinterpret_cast<uintptr_t>(r.release()), 0};
    g_gs_thread.gs_.put(Stage::kMobyPtr, q, 1, start);
}
// (mrp::g_moby_batch) a moby's records gathered, then handed on as one item: per record a quadword, its pointer and its start
bool moby_batch_on() {
    static const bool on = std::getenv("RAC2_MRP_MOBY_BATCH") == nullptr || std::atoi(std::getenv("RAC2_MRP_MOBY_BATCH")) != 0;
    return on;
}
void moby_batch(bool begin) {
    if (!g_moby_batch_q.empty()) {
        g_gs_thread.gs_.put(Stage::kMobyBatch, g_moby_batch_q.data(), static_cast<uint32_t>(g_moby_batch_q.size() / 2), 0);
        g_moby_batch_q.clear();
    }
    g_moby_batch_open = begin && moby_batch_on();
}
// (the MRP, mrp::g_tfrag_sink: the VU1 stage's thread) a tfrag start handed on as its record (docs/mrp-roadmap.md, phase 1): a
// quadword {start, base}, the image, the constants
// (RAC2_MRP_WORLD_TFRAG_SHADOW, testing: mrp/world_tfrag_direct.h) the records the walk made, compared with VU1's as they come: the
// quadwords the expansion reads (tfrag_touched), told apart by whether the walk's run wrote them; the VIF's state at a run's start
struct TfragShadow {
    mrp::TfragRecord r;
    uint8_t own[mrp::kTfragImageQw];
};
std::deque<TfragShadow> g_tf_shadow;
struct TfragShadowStats {
    uint64_t compared = 0, unmatched = 0, start_bad = 0, base_bad = 0, packets_bad = 0, reads_stale = 0, own_bad = 0, stale_bad = 0, consts_bad = 0;
    uint64_t begins = 0, begin_bad = 0, syncs = 0, sync_bad = 0, left = 0;
} g_tfs;
void tfrag_shadow_report() {
    const TfragShadowStats& t = g_tfs;
    std::fprintf(stderr, "[tfrag-shadow] %llu left to VU1; %llu records compared (%llu with none), start %llu / base %llu different, packets different %llu; reading quadwords "
                 "the run did not write %llu (different there %llu), different where it wrote %llu, constants %llu; VIF at %llu starts: %llu "
                 "different, syncs %llu: %llu different\n", (unsigned long long)t.left, (unsigned long long)t.compared, (unsigned long long)t.unmatched, (unsigned long long)t.start_bad,
                 (unsigned long long)t.base_bad, (unsigned long long)t.packets_bad, (unsigned long long)t.reads_stale, (unsigned long long)t.stale_bad,
                 (unsigned long long)t.own_bad, (unsigned long long)t.consts_bad, (unsigned long long)t.begins, (unsigned long long)t.begin_bad,
                 (unsigned long long)t.syncs, (unsigned long long)t.sync_bad);
}
bool tfrag_vif_same(const mrp::TfragVif& a, const mrp::TfragVif& b, char* why, size_t n) {
    const uint32_t* x = reinterpret_cast<const uint32_t*>(&a);
    const uint32_t* y = reinterpret_cast<const uint32_t*>(&b);
    static const char* const names[] = {"cl", "wl", "mode", "mask", "row0", "row1", "row2", "row3", "col0", "col1", "col2", "col3",
                                        "base", "ofst", "tops", "top", "itops", "itop", "dbf", "xtop"};
    size_t at = 0;
    bool same = true;
    for (size_t i = 0; i < sizeof(mrp::TfragVif) / 4; ++i)
        if (x[i] != y[i]) {
            same = false;
            if (at + 32 < n) at += static_cast<size_t>(std::snprintf(why + at, n - at, " %s %x/%x", names[i], x[i], y[i]));
        }
    return same;
}
void tfrag_shadow_compare(const mrp::TfragRecord& r) {
    TfragShadowStats& t = g_tfs;
    if (g_tf_shadow.empty()) {
        ++t.unmatched;
        return;
    }
    const TfragShadow m = std::move(g_tf_shadow.front());
    g_tf_shadow.pop_front();
    if (m.r.start == 0xfff) {  // (a start the walk left to VU1)
        ++t.left;
        return;
    }
    ++t.compared;
    const bool start_bad = m.r.start != r.start, base_bad = m.r.base != r.base;
    t.start_bad += start_bad, t.base_bad += base_bad;
    thread_local std::vector<mrp::TfragPacket> pa, pb;
    const bool ea = mrp::tfrag_expand(r, pa), eb = mrp::tfrag_expand(m.r, pb);
    bool same = ea == eb && pa.size() == pb.size();
    for (size_t i = 0; same && i < pa.size(); ++i) same = pa[i].q == pb[i].q;
    t.packets_bad += !same;
    uint8_t touched[0x400];
    mrp::tfrag_touched(r, touched);
    bool stale = false, stale_bad = false, own_bad = false, consts_bad = false;
    char where[256];
    size_t at = 0;
    for (uint32_t q = 0; q < mrp::kTfragImageQw; ++q) {
        if (touched[(r.base + q) & 0x3ff] == 0) continue;
        const bool differ = std::memcmp(&r.image[q * 4], &m.r.image[q * 4], 16) != 0;
        if (m.own[q] == 0) stale = true;
        if (differ) {
            (m.own[q] != 0 ? own_bad : stale_bad) = true;
            if (at + 16 < sizeof where) at += static_cast<size_t>(std::snprintf(where + at, sizeof where - at, " %03x%s", q, m.own[q] != 0 ? "" : "s"));
        }
    }
    for (uint32_t q = 0; q < mrp::kTfragConstQw; ++q)
        if (touched[0x290 + q] != 0 && std::memcmp(&r.consts[q * 4], &m.r.consts[q * 4], 16) != 0) consts_bad = true;
    t.reads_stale += stale, t.stale_bad += stale_bad, t.own_bad += own_bad, t.consts_bad += consts_bad;
    static int said = 0;
    if ((start_bad || base_bad || !same || own_bad || consts_bad) && said++ < 12)
        std::fprintf(stderr, "[tfrag-shadow] vsync %llu record %llu: start %03x/%03x base %03x/%03x, packets %s, constants %s, different at%s\n",
                     static_cast<unsigned long long>(kernel_vsyncs()), static_cast<unsigned long long>(t.compared), r.start, m.r.start, r.base,
                     m.r.base, same ? "same" : "different", consts_bad ? "different" : "same", where);
    if ((t.compared & (t.compared - 1)) == 0 && t.compared >= 1024) tfrag_shadow_report();
}

// (the walk's lean records, mrp/world_tfrag_direct.h) a record's image and constants as one run of quadwords, handed on as tfrag_put's
void tfrag_put_raw(uint32_t start, uint32_t base, const uint8_t* image_consts) {
    alignas(16) const uint32_t head[4] = {start, base, 0, 0};
    g_gs_thread.gs_.put(Stage::kTfrag, head, 1, start | vu1::g_last_prog << 12, image_consts, mrp::kTfragImageQw + mrp::kTfragConstQw);
}
void tfrag_put(const mrp::TfragRecord& r) {
    if (mrp::tfrag_direct_shadow()) tfrag_shadow_compare(r);
    alignas(16) const uint32_t head[4] = {r.start, r.base, 0, 0};
    thread_local std::vector<uint32_t> body;
    body.resize(sizeof r.image / 4 + sizeof r.consts / 4);
    std::memcpy(body.data(), r.image, sizeof r.image);
    std::memcpy(body.data() + sizeof r.image / 4, r.consts, sizeof r.consts);
    g_gs_thread.gs_.put(Stage::kTfrag, head, 1, vu1::g_last_start | vu1::g_last_prog << 12, body.data(), static_cast<uint32_t>(body.size() / 4));
}

// --- the world's chain (runtime/mrp/world_chain.h) ---------------------------------------------------------------------
// RAC2_MRP_WORLD_STATE_CHECK: the primitives' and records' hash per vsync (the GS stage's thread); with 2 the world's chain run
// as on a VU1 and a GS of its own: at its start the state outside it kept and the world's own (as its last run left it) put in, at
// its end the other way round
uint64_t g_wcheck_hash = 0xcbf29ce484222325ull, g_wcheck_prims = 0, g_wcheck_vsync = 0;
std::atomic<uint64_t> g_wcheck_runs{0};  // (the world's chain's runs the DMA's sink saw)
inline void wmix(const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) g_wcheck_hash = (g_wcheck_hash ^ b[i]) * 0x100000001b3ull;
}
void world_check_prim_body(const gs::Primitive& p) {
    ++g_wcheck_prims;
    wmix(&p.type, sizeof p.type);
    const gs::DrawState& st = p.st;
    // (RAC2_MRP_WORLD_STATE_ALPHA=1: ALPHA as the blend reads it -- its selectors, FIX only when C selects it)
    static const bool alpha_eff = std::getenv("RAC2_MRP_WORLD_STATE_ALPHA") != nullptr;
    const uint64_t alpha = alpha_eff ? (st.alpha & 0xff) | (((st.alpha >> 4) & 3) == 2 ? st.alpha & 0xff00000000ull : 0) : st.alpha;
    for (const uint64_t r : {st.prim, st.tex0, st.tex1, st.clamp, alpha, st.test, st.scissor, st.texa, st.fba, st.frame, st.zbuf, st.colclamp,
                             st.pabe, st.fogcol, st.dthe, st.miptbp1, st.xyoffset})
        wmix(&r, 8);
    for (const gs::Vertex& v : p.v) {
        const uint32_t c = v.r | v.g << 8 | v.b << 16 | static_cast<uint32_t>(v.a) << 24;
        const float f[7] = {v.x, v.y, v.q, v.s, v.t, v.u, v.v};
        wmix(f, sizeof f), wmix(&v.z, 4), wmix(&c, 4), wmix(&v.fog, 1);
    }
    if (p.type == 9 && gs::tie(p) != nullptr) {
        const mrp::TieDraw& d = *gs::tie(p);
        wmix(&d.m, sizeof d.m), wmix(&d.factor, 4), wmix(&d.fog, 4), wmix(&p.group, 4);
        if (d.t != nullptr) wmix(&d.t->hash, 8);
        // (RAC2_MRP_WORLD_STATE_SHRUB6=1: a 6-vertex shrub's vertex 3 colour left out -- the program reads it from outside the record,
        // memory the world off VU1 leaves otherwise: docs/mrp-world.md, "The world off VU1")
        static const bool shrub6 = std::getenv("RAC2_MRP_WORLD_STATE_SHRUB6") != nullptr;
        if (shrub6 && d.col.size() == 6 && d.t != nullptr && !d.t->moby) {
            uint32_t c[6];
            std::memcpy(c, d.col.data(), sizeof c);
            c[3] = 0;
            wmix(c, sizeof c);
        } else if (!d.col.empty()) wmix(d.col.data(), d.col.size() * 4);
        if (!d.mv.empty()) wmix(d.mv.data(), d.mv.size() * 4);
        wmix(&d.num, 4), wmix(&d.fog_adc, 4), wmix(&d.off, 16);
    }
    // (RAC2_MRP_WORLD_STATE_TFRAG=1: a tfrag's record by what it draws -- its packets as tfrag_expand makes them, the ST quadwords' w
    // left out -- not by its image's bytes, some of which (memory its unpacks leave as it was) no start reads)
    static const bool tfrag_drawn = std::getenv("RAC2_MRP_WORLD_STATE_TFRAG") != nullptr;
    if (p.type == 10 && gs::tfrag(p) != nullptr && tfrag_drawn) {
        thread_local std::vector<mrp::TfragPacket> pk;
        if (mrp::tfrag_expand(gs::tfrag(p)->r, pk))
            for (const mrp::TfragPacket& x : pk)
                for (size_t q = 0; q < x.part.size(); ++q) wmix(&x.q[q * 4], x.part[q] == 2 ? 12 : 16);
        wmix(&p.group, 4);
    } else if (p.type == 10 && gs::tfrag(p) != nullptr) {
        wmix(&gs::tfrag(p)->r.start, 4), wmix(&gs::tfrag(p)->r.base, 4), wmix(gs::tfrag(p)->r.image, sizeof gs::tfrag(p)->r.image), wmix(gs::tfrag(p)->r.consts, sizeof gs::tfrag(p)->r.consts);
        wmix(&p.group, 4);
    }
}
void world_check_prim(const gs::Primitive& p) {
    // (RAC2_MRP_WORLD_STATE_DUMP=<vsync>: that vsync's primitives one by one, each with its own hash)
    static const long dump = std::getenv("RAC2_MRP_WORLD_STATE_DUMP") != nullptr ? std::atol(std::getenv("RAC2_MRP_WORLD_STATE_DUMP")) : -1;
    if (static_cast<long>(g_wcheck_vsync + 1) == dump) {
        const uint64_t keep = g_wcheck_hash;
        g_wcheck_hash = 0xcbf29ce484222325ull;
        world_check_prim_body(p);
        --g_wcheck_prims;
        std::fprintf(stderr, "[world-dump] %llu type %d vu %d start %05x prog %s prim %llx tex0 %llx test %llx alpha %llx frame %llx zbuf %llx nv %zu hash %016llx\n",
                     static_cast<unsigned long long>(g_wcheck_prims), p.type, p.vu ? 1 : 0, p.vu_start, vu1::program_name(p.vu_start >> 12),
                     static_cast<unsigned long long>(p.st.prim), static_cast<unsigned long long>(p.st.tex0), static_cast<unsigned long long>(p.st.test),
                     static_cast<unsigned long long>(p.st.alpha), static_cast<unsigned long long>(p.st.frame), static_cast<unsigned long long>(p.st.zbuf),
                     p.v.size(), static_cast<unsigned long long>(g_wcheck_hash));
        std::fprintf(stderr, "[world-dump]   tex1 %llx clamp %llx scissor %llx texa %llx fba %llx colclamp %llx pabe %llx fogcol %llx dthe %llx miptbp1 %llx xyoffset %llx\n",
                     static_cast<unsigned long long>(p.st.tex1), static_cast<unsigned long long>(p.st.clamp), static_cast<unsigned long long>(p.st.scissor),
                     static_cast<unsigned long long>(p.st.texa), static_cast<unsigned long long>(p.st.fba), static_cast<unsigned long long>(p.st.colclamp),
                     static_cast<unsigned long long>(p.st.pabe), static_cast<unsigned long long>(p.st.fogcol), static_cast<unsigned long long>(p.st.dthe),
                     static_cast<unsigned long long>(p.st.miptbp1), static_cast<unsigned long long>(p.st.xyoffset));
        if (p.type == 10 && gs::tfrag(p) != nullptr) {  // (the record's quadwords, each its own hash's low 32 bits)
            const mrp::TfragRecord& r = gs::tfrag(p)->r;
            std::fprintf(stderr, "[world-dump]   tfrag start %x base %x image", r.start, r.base);
            const auto* q = reinterpret_cast<const uint8_t*>(r.image);
            for (size_t k = 0; k < sizeof r.image / 16; ++k) {
                uint32_t h = 2166136261u;
                for (int b = 0; b < 16; ++b) h = (h ^ q[k * 16 + b]) * 16777619u;
                std::fprintf(stderr, " %zx:%08x", k, h);
            }
            const auto* cq = reinterpret_cast<const uint32_t*>(r.consts);
            std::fprintf(stderr, " consts");
            for (size_t k = 0; k < sizeof r.consts / 4; ++k) std::fprintf(stderr, " %08x", cq[k]);
            std::fprintf(stderr, "\n");
        }
        if (p.type == 9 && gs::tie(p) != nullptr) {
            const mrp::TieDraw& d = *gs::tie(p);
            auto hh = [](const void* q, size_t n) {
                uint64_t h = 0xcbf29ce484222325ull;
                for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t*>(q)[i]) * 0x100000001b3ull;
                return h;
            };
            std::fprintf(stderr, "[world-dump]   rows %016llx factor %08x fog %08x tpl %016llx col %zu %016llx mv %zu %016llx num %08x fogadc %08x off %016llx\n",
                         static_cast<unsigned long long>(hh(&d.m, sizeof d.m)), d.factor, d.fog, static_cast<unsigned long long>(d.t != nullptr ? d.t->hash : 0),
                         d.col.size(), static_cast<unsigned long long>(hh(d.col.data(), d.col.size() * 4)), d.mv.size(),
                         static_cast<unsigned long long>(hh(d.mv.data(), d.mv.size() * 4)), d.num, d.fog_adc, static_cast<unsigned long long>(hh(&d.off, 16)));
        }
        g_wcheck_hash = keep;
    }
    world_check_prim_body(p);
}
uint64_t g_wcheck_regs_out[gs::Gs::kRegs], g_wcheck_regs_world[gs::Gs::kRegs];
bool g_wcheck_regs_have = false;
// (RAC2_MRP_WORLD_CHAIN=1) the GS registers the world's chain changed, written after it as its last values: the GS's state after
// the world as the world left it, so that the world's GS work can be moved off the replica (the mobys read ALPHA_1, TEX1_1,
// CLAMP_1, MIPTBP1_1 the shrubs leave: docs/mrp-world.md)
uint64_t g_wchain_start[gs::Gs::kRegs], g_wchain_end[gs::Gs::kRegs];
uint64_t g_wchain_forwarded = 0, g_wchain_ends = 0;  // (RAC2_MRP_STATS)
uint64_t g_wchain_regs_seen[2] = {};                  // (the registers ever forwarded, a bit each)
// (RAC2_MRP_WORLD_STATE_CHECK=3) the groups' drawing state the GS's against the world's own, field by field; the registers at the end
uint64_t g_wstate_groups = 0, g_wstate_bad = 0, g_wstate_regs_bad = 0;
void world_state_cmp(const gs::DrawState& a, const gs::DrawState& b, uint32_t type) {
    ++g_wstate_groups;
    const uint64_t x[17] = {a.prim, a.tex0, a.tex1, a.clamp, a.alpha, a.test, a.scissor, a.texa, a.fba, a.frame, a.zbuf, a.colclamp, a.pabe, a.fogcol, a.dthe, a.miptbp1, a.xyoffset};
    const uint64_t y[17] = {b.prim, b.tex0, b.tex1, b.clamp, b.alpha, b.test, b.scissor, b.texa, b.fba, b.frame, b.zbuf, b.colclamp, b.pabe, b.fogcol, b.dthe, b.miptbp1, b.xyoffset};
    static const char* const names[17] = {"prim", "tex0", "tex1", "clamp", "alpha", "test", "scissor", "texa", "fba", "frame", "zbuf", "colclamp", "pabe", "fogcol", "dthe", "miptbp1", "xyoffset"};
    for (int i = 0; i < 17; ++i)
        if (x[i] != y[i] && ++g_wstate_bad <= 16)
            std::fprintf(stderr, "[world-state] a group of type %u: %s %llx by the GS, %llx by the world's own registers\n", type, names[i],
                         static_cast<unsigned long long>(x[i]), static_cast<unsigned long long>(y[i]));
}
void world_state_group_hook(const mrp::TieDraw* tie, const mrp::TfragDraw* tfrag, uint32_t group, gs::DrawState& st) {
    mrp::world_state_group(tie, tfrag, group, st);
}
void world_gs_chain(gs::Gs& gs, bool begin) {
    if (begin) {
        gs.regs_get(g_wchain_start);
        mrp::world_state_begin(g_wchain_start);
        gs.set_world_hooks(mrp::world_state_gif, world_state_group_hook, mrp::world_state_check() == 3 ? world_state_cmp : nullptr);
        return;
    }
    gs.set_world_hooks(nullptr, nullptr, nullptr);
    gs.regs_get(g_wchain_end);
    gs.regs_set(g_wchain_start);  // (the GS's register file as before the world)
    ++g_wchain_ends;
    // the element after the world: the last values of what it changed -- the world's own registers' for the drawing state and the
    // context, the GS's for the vertices' (RGBAQ, ST, UV, XYZ*, FOG: the world's register file does not follow them)
    const uint64_t* w = mrp::world_state_regs();
    for (uint32_t r = 0; r < gs::Gs::kRegs; ++r) {
        const uint64_t v = mrp::world_state_follows(r) ? w[r] : g_wchain_end[r];
        if (mrp::world_state_check() == 3 && v != g_wchain_end[r] && ++g_wstate_regs_bad <= 16)
            std::fprintf(stderr, "[world-state] register %02x at the world's end: %llx by the GS, %llx by the world's own\n", r,
                         static_cast<unsigned long long>(g_wchain_end[r]), static_cast<unsigned long long>(v));
        if (v != g_wchain_start[r]) {
            g_wchain_start[r] = v;
            g_wchain_regs_seen[r >> 6] |= 1ull << (r & 63);
            ++g_wchain_forwarded;
        }
    }
    gs.regs_set(g_wchain_start);
}
void world_gs_mark(gs::Gs& gs, bool begin) {
    if (mrp::world_chain_mode() == 1) world_gs_chain(gs, begin);
    if (mrp::world_state_check() != 2) return;
    if (begin) {
        gs.regs_get(g_wcheck_regs_out);
        if (g_wcheck_regs_have) gs.regs_set(g_wcheck_regs_world);
    } else {
        gs.regs_get(g_wcheck_regs_world);
        g_wcheck_regs_have = true;
        gs.regs_set(g_wcheck_regs_out);
    }
}
vu1::Vu1 g_wcheck_vu_out, g_wcheck_vu_world;
bool g_wcheck_vu_have = false;
// (RAC2_MRP_WORLD_CHAIN=1) the world's VU1: the VIF1 data of the world's chain on it, and nothing else (as rac1-native's private
// VU1); it starts as VU1 was at the first world's chain. data_gen goes on rising across the two (the MRP's caches by it).
vu1::Vu1 g_world_vu;
bool g_world_vu_made = false;
// (testing) the world's VU1 at each run's end -- its data memory, registers, the VIF's state -- as a hash a line:
// RAC2_MRP_WORLD_VU_HASH=<file> writes them; RAC2_MRP_WORLD_VU_REF=<file> compares them with a run's file and stops at the first
// that differs (mrp/world_direct.h: the instances left out of VU1 must leave it as it was)
void world_vu_hash(const vu1::Vu1& vu) {
    static FILE* const out = std::getenv("RAC2_MRP_WORLD_VU_HASH") != nullptr ? std::fopen(std::getenv("RAC2_MRP_WORLD_VU_HASH"), "w") : nullptr;
    static FILE* const ref = std::getenv("RAC2_MRP_WORLD_VU_REF") != nullptr ? std::fopen(std::getenv("RAC2_MRP_WORLD_VU_REF"), "r") : nullptr;
    // (RAC2_MRP_WORLD_VU_DUMP=<run>:<file>: that run's world VU1 -- its data memory, then vf, vi, the VIF's state -- into the file)
    static const char* const dump = std::getenv("RAC2_MRP_WORLD_VU_DUMP");
    if (out == nullptr && ref == nullptr && dump == nullptr) return;
    static uint64_t run = 0;
    ++run;
    if (dump != nullptr && std::strtoull(dump, nullptr, 10) == run && std::strchr(dump, ':') != nullptr)
        if (FILE* f = std::fopen(std::strchr(dump, ':') + 1, "wb")) {
            std::fwrite(vu.st.mem.data(), 1, vu.st.mem.size(), f);
            std::fwrite(vu.st.vf.data(), 1, sizeof vu.st.vf, f);
            std::fwrite(vu.st.vi.data(), 1, sizeof vu.st.vi, f);
            const uint32_t vif[12] = {vu.cl, vu.wl, vu.mode, vu.mask, vu.base, vu.ofst, vu.tops, vu.top, vu.itops, vu.itop, vu.dbf ? 1u : 0u, vu.next_pc};
            std::fwrite(vif, 1, sizeof vif, f);
            std::fclose(f);
        }
    uint64_t h = 0xcbf29ce484222325ull;
    auto mix = [&](const void* p, size_t n) {
        for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 0x100000001b3ull;
    };
    mix(vu.st.mem.data(), vu.st.mem.size());
    const uint64_t hm = h;
    mix(vu.st.vf.data(), sizeof vu.st.vf), mix(vu.st.vi.data(), sizeof vu.st.vi), mix(&vu.st.acc, sizeof vu.st.acc), mix(&vu.st.xtop, 4);
    const uint32_t vif[12] = {vu.cl, vu.wl, vu.mode, vu.mask, vu.base, vu.ofst, vu.tops, vu.top, vu.itops, vu.itop, vu.dbf ? 1u : 0u, vu.next_pc};
    mix(vif, sizeof vif);
    if (out != nullptr) {
        std::fprintf(out, "%llu %016llx %016llx vsync %llu\n", static_cast<unsigned long long>(run), static_cast<unsigned long long>(hm),
                     static_cast<unsigned long long>(h), static_cast<unsigned long long>(kernel_vsyncs()));
        std::fflush(out);
    }
    if (ref != nullptr) {
        unsigned long long r = 0, a = 0, b = 0;
        char line[160];
        if (std::fgets(line, sizeof line, ref) == nullptr || std::sscanf(line, "%llu %llx %llx", &r, &a, &b) != 3) return;
        if (a != hm || b != h) {
            std::fprintf(stderr, "[world-vu] run %llu (vsync %llu): the world's VU1 differs from the reference's (%s): stopped\n",
                         static_cast<unsigned long long>(run), static_cast<unsigned long long>(kernel_vsyncs()), a != hm ? "memory" : "registers");
            for (uint32_t q = 0; q < 0x400; ++q) {
                (void)q;
            }
            std::fflush(stderr);
            std::_Exit(3);
        }
    }
}
void world_vu_chain(bool begin) {
    vu1::Vu1& vu = vu1::vu1_global();
    if (begin) {
        if (!g_world_vu_made) {
            g_world_vu = vu;
            g_world_vu_made = true;
        }
        // the data memory as VU1's: the tfrag program reads memory its records' unpacks leave as it was -- on VU1, what the
        // programs after the world in the frame before wrote (docs/mrp-world.md); its micro memory and registers the world's own
        std::memcpy(g_world_vu.st.mem.data(), vu.st.mem.data(), g_world_vu.st.mem.size());
        g_world_vu.st.data_gen = vu.st.data_gen + 1;
        vu1::set_vu1_instead(&g_world_vu);
    } else {
        vu1::set_vu1_instead(nullptr);
        world_vu_hash(g_world_vu);
        // (and back: the world's next run in the frame reads what its runs before wrote -- the tie and shrub passes come after
        // other chains; what follows the world does not read it, docs/mrp-world.md)
        std::memcpy(vu1::vu1_global().st.mem.data(), g_world_vu.st.mem.data(), g_world_vu.st.mem.size());
        vu1::vu1_global().st.data_gen = g_world_vu.st.data_gen + 1;
    }
}
void world_vu_mark(bool begin) {
    if (mrp::world_chain_mode() == 1) {
        world_vu_chain(begin);
        return;  // (the state check's =2 is the same thing done the other way: not both)
    }
    if (mrp::world_state_check() != 2) return;
    vu1::Vu1& vu = vu1::vu1_global();
    const uint32_t gen = vu.st.data_gen;
    if (begin) {
        g_wcheck_vu_out = vu;
        if (g_wcheck_vu_have) vu = g_wcheck_vu_world;
    } else {
        g_wcheck_vu_world = vu;
        g_wcheck_vu_have = true;
        vu = g_wcheck_vu_out;
    }
    vu.st.data_gen = gen + 1;  // (the MRP's caches of what VU1's memory holds: anew)
}

// (the GS stage's thread) the records whose primitives the drawing has not drawn yet: kept here until it has, then let go here, on the
// thread that made them -- their primitives hold them by plain pointers (Primitive::tie)
struct TieKept {
    uint64_t made;  // (the drawing's items made once its primitives were)
    TieDrawPtr d;
};
std::deque<TieKept> g_tie_kept;
void tie_keep(TieDrawPtr&& d) {
    if (!g_gs_thread.split()) return;  // (drawn as they were made)
    // (the drawing's count asked once in 256 records: it is written by the drawing's thread for each item, and asked for each record
    // it went back and forth between the two threads' caches -- 13 % of the drawing's thread on level 1)
    static uint32_t n = 0;
    if ((++n & 255) == 0) {
        const uint64_t done = g_gs_thread.draw_.done();
        while (!g_tie_kept.empty() && g_tie_kept.front().made <= done) g_tie_kept.pop_front();
    }
    g_tie_kept.push_back({g_gs_thread.draw_.made(), std::move(d)});
}

// (the GS stage's thread, mrp/template_life.h) templates let go: every record made with them came before, its primitives among the
// drawing's items made so far. Freed once those are done, as the records themselves
mrp::TemplateGrave g_tpl_grave;
void tpl_bury(std::unique_ptr<mrp::TieDead> dead) {
    if (!g_gs_thread.split()) return mrp::tie_free(std::move(dead));  // (drawn as they were made)
    g_tpl_grave.bury(g_gs_thread.draw_.made(), std::move(dead));
    g_tpl_grave.reap(g_gs_thread.draw_.done());
}
std::unique_ptr<mrp::TieDead> tpl_dead(const uint8_t* d) {
    uint64_t p;
    std::memcpy(&p, d, 8);
    return std::unique_ptr<mrp::TieDead>(reinterpret_cast<mrp::TieDead*>(static_cast<uintptr_t>(p)));
}

// (RAC2_MEM_STATS, the GS stage's thread) the images the primitives sampled that something still holds: the replica's caches (32 M texels
// by content, 32 M by TEX0, most of them the same images), the items above, the core. Which of them are the same picture again, and
// which were drawn since the line before, say whether a cache holds copies or what is not needed any more
struct MemImage {
    std::weak_ptr<const gs::TexImage> img;
    uint64_t texels = 0, colours = 0;  // hashes: of its size and texels, and of those without the alpha
    uint32_t drawn = 0;                // (g_mem_round at its last use)
};
std::unordered_map<const gs::TexImage*, MemImage> g_mem_images;
uint32_t g_mem_round = 1;
// (RAC2_MEM_STATS) a tfrag's record as its primitives hold it, counted: 5.5 KB each
std::atomic<size_t> g_tfrags_held{0};
struct TfragDrawCounted : mrp::TfragDraw {
    TfragDrawCounted() { g_tfrags_held.fetch_add(1, std::memory_order_relaxed); }
    ~TfragDrawCounted() { g_tfrags_held.fetch_sub(1, std::memory_order_relaxed); }
    TfragDrawCounted(const TfragDrawCounted&) = delete;
    TfragDrawCounted& operator=(const TfragDrawCounted&) = delete;
};
void mem_note_images(const gs::Primitive& p) {
    const auto note = [](const std::shared_ptr<const gs::TexImage>& t) {
        if (t == nullptr) return;
        MemImage& m = g_mem_images[t.get()];
        m.drawn = g_mem_round;
        if (!m.img.expired()) return;
        m.img = t;
        m.texels = m.colours = static_cast<uint64_t>(t->w) << 32 | static_cast<uint32_t>(t->h);
        for (const uint32_t c : t->px) {
            m.texels = (m.texels ^ c) * 0x9e3779b97f4a7c15ull, m.texels ^= m.texels >> 29;
            m.colours = (m.colours ^ (c & 0xffffff)) * 0x9e3779b97f4a7c15ull, m.colours ^= m.colours >> 29;
        }
    };
    note(p.tex);
    for (const auto& t : p.mip_tex) note(t);
}
void mem_tell_gs_stage() {
    struct Sum {
        size_t n = 0, bytes = 0;
        void add(size_t b) { ++n, bytes += b; }
    } all, copies, alphas, absent, idle;
    std::unordered_set<uint64_t> texels, colours;
    for (auto i = g_mem_images.begin(); i != g_mem_images.end();) {
        const auto t = i->second.img.lock();
        if (t == nullptr) {
            i = g_mem_images.erase(i);
            continue;
        }
        const MemImage& m = i->second;
        const size_t b = sizeof(gs::TexImage) + mem_of(t->px);
        all.add(b);
        if (!texels.insert(m.texels).second) copies.add(b);
        else if (!colours.insert(m.colours).second) alphas.add(b);
        if (t->absent) absent.add(b);
        if (m.drawn != g_mem_round) idle.add(b);
        ++i;
    }
    ++g_mem_round;
    mem_stats_tell("textures decoded by the replica, still held", all.n, all.bytes);
    mem_stats_part("textures decoded by the replica, still held: the same texels as another", copies.n, copies.bytes);
    mem_stats_part("textures decoded by the replica, still held: the same colours as another, the alpha not", alphas.n, alphas.bytes);
    mem_stats_part("textures decoded by the replica, still held: mip levels the game did not load, made up", absent.n, absent.bytes);
    mem_stats_part("textures decoded by the replica, still held: not drawn since the line before", idle.n, idle.bytes);
    g_gs_thread.draw_.tell();
    tie_draw_pool().tell("the world's records to be used again");
    size_t kept = 0;
    for (const TieKept& k : g_tie_kept) kept += sizeof(mrp::TieDraw) + mem_of(k.d->col) + mem_of(k.d->mv) + mem_of(k.d->batch) + mem_of(k.d->group_q);
    mem_stats_tell("the records waiting for the drawing", g_tie_kept.size(), kept);
    mem_stats_tell("the tfrags' records, drawn or not, still held", g_tfrags_held.load(), g_tfrags_held.load() * sizeof(TfragDrawCounted));
}

// (RAC2_MRP_TIE_BATCH, 1 by default with the world drawn natively: the world's records of one template one after another drawn as one
// batch -- gs::Gs::tie_draw_batch, a primitive per group for all of them --; 0 each as before. Not with the testing that reads each
// primitive: the world's state check)
bool tie_batch_on() {
    static const bool on = mrp::world_native_on() && mrp::world_state_check() == 0 &&
                           (std::getenv("RAC2_MRP_TIE_BATCH") == nullptr || std::atoi(std::getenv("RAC2_MRP_TIE_BATCH")) != 0);
    return on;
}
std::vector<TieDrawPtr> g_tie_batch;  // (the GS stage's thread: the batch being gathered)
uint32_t g_tie_batch_start = 0;
void tie_batch_flush(gs::Gs& gs) {
    if (g_tie_batch.empty()) return;
    std::unique_lock<std::mutex> lock(g_mem_mu, std::defer_lock);
    if (g_gs_thread.split()) {
        lock.lock();
        g_gs_lock = &lock;
    }
    const bool pass = g_pass_on.load(std::memory_order_relaxed);
    const uint64_t t = pass ? pass_now() : 0;
    mrp::TieDraw& first = *g_tie_batch.front();
    if (g_tie_batch.size() == 1) {
        gs.tie_draw(&first, g_tie_batch_start);
    } else {
        first.batch.clear();
        for (const TieDrawPtr& e : g_tie_batch) first.batch.push_back(e.get());
        gs.tie_draw_batch(&first, g_tie_batch_start);
    }
    if (pass) g_pass[std::min(g_tie_batch_start >> 12, vu1::kStatProgs - 1)].gs_ns += pass_now() - t;
    g_gs_lock = nullptr;
    for (TieDrawPtr& e : g_tie_batch) tie_keep(std::move(e));
    g_tie_batch.clear();
}

void gs_stage(Stage::Kind k, const uint8_t* d, uint32_t qwc, uint32_t start) {
    gs::Gs& gs = gs::gs_global();
    if (k != Stage::kTie && !g_tie_batch.empty()) tie_batch_flush(gs);
    if (k == Stage::kChainEnd) {  // (a VIF1 chain ended: vif1_chain)
        gs.gif_chain_end();
        return;
    }
    if (k == Stage::kTplDrop) return tpl_bury(tpl_dead(d));
    if (k == Stage::kWorld) {  // (the world's chain begins / ends: start 1 / 0)
        world_gs_mark(gs, start != 0);
        return;
    }
    if (k == Stage::kSky) {  // (the MRP's sky: its chain begins, its record a heap copy's pointer -- or ends, none)
        uint64_t m;
        std::memcpy(&m, d, 8);
        auto* f = reinterpret_cast<std::shared_ptr<const mrp::SkyFrame>*>(static_cast<uintptr_t>(m));
        gs.sky_mark(f != nullptr ? *f : nullptr);
        delete f;
        return;
    }
    if (k == Stage::kTfrag) {  // (its packets made from the record, then as the VU1's kicks)
        if (mrp::g_tfrag_gpu && gs.tie_ok()) {  // (the MRP's frame: its groups as primitives of type 10, their vertices the GPU's)
            static uint64_t serial = 0;
            auto in = std::make_shared<TfragDrawCounted>();
            uint32_t head[4];
            std::memcpy(head, d, 16);
            in->r.start = head[0];
            in->r.base = head[1];
            std::memcpy(in->r.image, d + 16, sizeof in->r.image);
            std::memcpy(in->r.consts, d + 16 + sizeof in->r.image, sizeof in->r.consts);
            in->serial = ++serial;
            if (mrp::tfrag_layout(in->r, in->l)) {
                std::unique_lock<std::mutex> lock(g_mem_mu, std::defer_lock);
                if (g_gs_thread.split()) {
                    lock.lock();
                    g_gs_lock = &lock;
                }
                const bool pass = g_pass_on.load(std::memory_order_relaxed);
                const uint64_t t = pass ? pass_now() : 0;
                gs.tfrag_draw(in, start);
                if (pass) g_pass[std::min(start >> 12, vu1::kStatProgs - 1)].gs_ns += pass_now() - t;
                g_gs_lock = nullptr;
                return;
            }
        }
        thread_local mrp::TfragRecord r;
        thread_local std::vector<mrp::TfragPacket> packets;
        uint32_t head[4];
        std::memcpy(head, d, 16);
        r.start = head[0];
        r.base = head[1];
        std::memcpy(r.image, d + 16, sizeof r.image);
        std::memcpy(r.consts, d + 16 + sizeof r.image, sizeof r.consts);
        if (!mrp::tfrag_expand(r, packets)) {
            static std::atomic<int> warned{0};
            if (warned++ < 4) std::fprintf(stderr, "[mrp-tfrag] start 0x%03x: its record could not be expanded (not drawn)\n", r.start);
            return;
        }
        for (const mrp::TfragPacket& p : packets)
            gs_stage(Stage::kVuKick, reinterpret_cast<const uint8_t*>(p.q.data()), static_cast<uint32_t>(p.q.size() / 4), start);
        return;
    }
    if (k == Stage::kHud) {
        gs.set_hud_side(start);
        return;
    }
    if (k == Stage::kFx) {  // (an effect producer's data begins, its kind; 0 ends: mrp/fx_native.h)
        gs.set_fx_kind(static_cast<uint8_t>(start));
        return;
    }
    if (k == Stage::kD2) {  // (a game call's 2D primitive in its packet's place, or ahead of it to be compared: mrp/d2_native.h)
        mrp::D2Quad q;
        std::memcpy(&q, d, sizeof q);
        mrp::chain_2d_quad(gs, q, start != 0);
        return;
    }
    if (k == Stage::kParticles) {  // (the particle program's batch, its primitives from the hand port's records: mrp/fx_particles.h)
        const bool check = (start & 0x80000000u) != 0;
        start &= 0x7fffffffu;
        std::unique_lock<std::mutex> lock(g_mem_mu, std::defer_lock);
        if (g_gs_thread.split()) {
            lock.lock();
            g_gs_lock = &lock;
        }
        const bool pass = g_pass_on.load(std::memory_order_relaxed);
        const uint64_t t = pass ? pass_now() : 0;
        mrp::chain_2d_particles(gs, reinterpret_cast<const mrp::FxParticle*>(d), qwc / static_cast<uint32_t>(sizeof(mrp::FxParticle) / 16), start, check);
        if (pass) g_pass[std::min(start >> 12, vu1::kStatProgs - 1)].gs_ns += pass_now() - t;
        g_gs_lock = nullptr;
        if (check) g_particles_kick_next = true;
        return;
    }
    if (k == Stage::kMobyBatch) {  // (a moby's records, moby_batch: each as kMobyPtr's, under one lock)
        const uint64_t* e = reinterpret_cast<const uint64_t*>(d);
        if (gs.tie_ok() && g_tie_prims) {
            std::unique_lock<std::mutex> lock(g_mem_mu, std::defer_lock);
            if (g_gs_thread.split()) {
                lock.lock();
                g_gs_lock = &lock;
            }
            const bool pass = g_pass_on.load(std::memory_order_relaxed);
            for (uint32_t i = 0; i < qwc; ++i) {
                TieDrawPtr in(reinterpret_cast<mrp::TieDraw*>(static_cast<uintptr_t>(e[2 * i])), TieDrawBack{&moby_draw_pool()});
                moby_ready(*in);
                const uint32_t st = static_cast<uint32_t>(e[2 * i + 1]);
                const uint64_t t = pass ? pass_now() : 0;
                gs.tie_draw(in.get(), st);
                if (pass) {
                    const uint64_t dt = pass_now() - t;
                    g_pass[std::min(st >> 12, vu1::kStatProgs - 1)].gs_ns += dt;
                    g_rec_moby.ns += dt, ++g_rec_moby.packets, g_rec_moby.qw += in->t->plan.groups.size();
                }
                tie_keep(std::move(in));
            }
            g_gs_lock = nullptr;
            return;
        }
        for (uint32_t i = 0; i < qwc; ++i) {  // (each on its own)
            alignas(16) const uint64_t q[2] = {e[2 * i], 0};
            gs_stage(Stage::kMobyPtr, reinterpret_cast<const uint8_t*>(q), 1, static_cast<uint32_t>(e[2 * i + 1]));
        }
        return;
    }
    if (k == Stage::kMobyPtr) {  // (moby_put's record, by its pointer)
        uint64_t p = 0;
        std::memcpy(&p, d, 8);
        TieDrawPtr in(reinterpret_cast<mrp::TieDraw*>(static_cast<uintptr_t>(p)), TieDrawBack{&moby_draw_pool()});
        moby_ready(*in);
        if (gs.tie_ok() && g_tie_prims) {  // (the template's strips as primitives of type 9; its plan made, or no record)
            std::unique_lock<std::mutex> lock(g_mem_mu, std::defer_lock);
            if (g_gs_thread.split()) {
                lock.lock();
                g_gs_lock = &lock;
            }
            const bool pass = g_pass_on.load(std::memory_order_relaxed);
            const uint64_t t = pass ? pass_now() : 0;
            gs.tie_draw(in.get(), start);
            if (pass) {
                const uint64_t dt = pass_now() - t;
                g_pass[std::min(start >> 12, vu1::kStatProgs - 1)].gs_ns += dt;
                g_rec_moby.ns += dt, ++g_rec_moby.packets, g_rec_moby.qw += in->t->plan.groups.size();
            }
            g_gs_lock = nullptr;
            tie_keep(std::move(in));
            return;
        }
        // (its packets made here, then as the VU1's kicks)
        thread_local std::vector<uint8_t> pkt;
        pkt.resize(in->t->skel.size());
        mrp::tie_expand(*in, pkt.data());
        uint32_t q = 0;
        for (const uint32_t n : in->t->packets) {
            gs_stage(Stage::kVuKick, pkt.data() + q * 16, n, start);
            q += n;
        }
        return;
    }
    if (k == Stage::kTie) {
        TieDrawPtr in = tie_get(d, qwc);
        if (tie_batch_on() && in->t->plan.ok && !in->t->moby && ((in->fog >> 15) & 1) == 0 && gs.tie_ok() && g_tie_prims) {
            if (!g_tie_batch.empty() && (g_tie_batch.front()->t != in->t || g_tie_batch_start != start || g_tie_batch.size() >= 256))
                tie_batch_flush(gs);
            g_tie_batch_start = start;
            g_tie_batch.push_back(std::move(in));
            return;
        }
        if (!g_tie_batch.empty()) tie_batch_flush(gs);
        if (in->t->plan.ok && gs.tie_ok() && g_tie_prims) {  // (the template's strips as primitives of type 9)
            std::unique_lock<std::mutex> lock(g_mem_mu, std::defer_lock);
            if (g_gs_thread.split()) {
                lock.lock();
                g_gs_lock = &lock;
            }
            const bool pass = g_pass_on.load(std::memory_order_relaxed);
            const uint64_t t = pass ? pass_now() : 0;
            gs.tie_draw(in.get(), start);
            if (pass) {
                const uint64_t dt = pass_now() - t;
                g_pass[std::min(start >> 12, vu1::kStatProgs - 1)].gs_ns += dt;
                g_rec_tie.ns += dt, ++g_rec_tie.packets, g_rec_tie.qw += in->t->plan.groups.size();
            }
            g_gs_lock = nullptr;
            tie_keep(std::move(in));
            return;
        }
        // (its packet made here, then as the VU1's kick)
        thread_local std::vector<uint8_t> pkt;
        pkt.resize(in->t->skel.size());
        mrp::tie_expand(*in, pkt.data());
        d = pkt.data();
        qwc = static_cast<uint32_t>(pkt.size() / 16);
        k = Stage::kVuKick;
    }
    if (k == Stage::kVsync) {
        if (static uint64_t calls = 0; mem_stats_due(calls)) mem_tell_gs_stage();
        if (mrp::world_state_check() != 0) {
            std::fprintf(stderr, "[world-check] vsync %llu: %llu primitives, hash %016llx (world runs %llu)\n", static_cast<unsigned long long>(++g_wcheck_vsync),
                         static_cast<unsigned long long>(g_wcheck_prims), static_cast<unsigned long long>(g_wcheck_hash),
                         static_cast<unsigned long long>(g_wcheck_runs.load()));
            g_wcheck_hash = 0xcbf29ce484222325ull;
            g_wcheck_prims = 0;
            if (mrp::world_state_check() == 3 && g_wcheck_vsync % 300 == 0)
                std::fprintf(stderr, "[world-state] vsync %llu: %llu groups, %llu fields different; registers different at the world's ends %llu; "
                             "forwarded %llu over %llu ends, registers %016llx %016llx\n", static_cast<unsigned long long>(g_wcheck_vsync),
                             static_cast<unsigned long long>(g_wstate_groups), static_cast<unsigned long long>(g_wstate_bad),
                             static_cast<unsigned long long>(g_wstate_regs_bad), static_cast<unsigned long long>(g_wchain_forwarded),
                             static_cast<unsigned long long>(g_wchain_ends), static_cast<unsigned long long>(g_wchain_regs_seen[1]),
                             static_cast<unsigned long long>(g_wchain_regs_seen[0]));
        }
        gs.squeeze_frame();
        list_end_frame();
        menu_content_end();
        mrp::chain_2d_vsync(gs);
        gs::Pcrtc c;
        std::memcpy(&c, d, sizeof c);
        if (g_gs_thread.split()) {
            upload_bytes_handed();
            DrawStage::Item& it = g_gs_thread.draw_.next_item();
            g_item = g_gs_thread.draw_.made();
            it.kind = DrawStage::kVsync;
            it.drop();
            it.a[0] = menu_scene_take();
            it.crtc = c;
            g_gs_thread.draw_.flush();
            g_gs_thread.draw_.trim();
        } else {
            draw_vsync(gs, c, menu_scene_take());
        }
    } else if (g_gs_thread.split()) {
        std::unique_lock<std::mutex> lock(g_mem_mu);
        g_gs_lock = &lock;
        const bool fx_check = k == Stage::kVuKick && g_particles_kick_next;
        if (fx_check) mrp::chain_2d_particles_kick(true);
        const bool pass = g_pass_on.load(std::memory_order_relaxed);
        const uint64_t t = pass ? pass_now() : 0;
        gs.gif_kicked(d, qwc, k == Stage::kVuKick, start);
        if (fx_check) {
            mrp::chain_2d_particles_kick(false);
            g_particles_kick_next = false;
        }
        if (pass) {
            const uint64_t dt = pass_now() - t;
            g_pass[k == Stage::kVuKick ? std::min(start >> 12, vu1::kStatProgs - 1) : 0].gs_ns += dt;
            if (k != Stage::kVuKick && qwc != 0) {
                // (its tags walked: an IMAGE tag anywhere makes it an upload; a SPRITE drawn by PACKED / A+D PRIM (6) a copy or 2D)
                bool image = false, sprite = false;
                for (uint32_t q = 0; q < qwc;) {
                    uint64_t tag, regs;
                    std::memcpy(&tag, d + q * 16, 8);
                    std::memcpy(&regs, d + q * 16 + 8, 8);
                    const uint32_t nloop = tag & 0x7fff, flg = (tag >> 58) & 3, nreg = ((tag >> 60) & 15) != 0 ? (tag >> 60) & 15 : 16;
                    if (flg == 2) image = true;
                    if (((tag >> 46) & 1) != 0 && ((tag >> 47) & 7) == 6) sprite = true;
                    if (flg == 0)
                        for (uint32_t i = 0; i < nloop * nreg && q + 1 + i < qwc; ++i)
                            if (((regs >> (4 * (i % nreg))) & 15) == 0xe) {
                                uint64_t ad[2];
                                std::memcpy(ad, d + (q + 1 + i) * 16, 16);
                                if ((ad[1] & 0xff) == 0 && (ad[0] & 7) == 6) sprite = true;
                            }
                    q += 1 + (flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop);
                }
                GifStat& g = image ? g_gif_image : gs.hud_side() != 0 ? g_gif_hud : sprite ? g_gif_sprite : g_gif_rest;
                g.ns += dt, ++g.packets, g.qw += qwc;
            }
        }
        g_gs_lock = nullptr;
    } else {
        const bool fx_check = k == Stage::kVuKick && g_particles_kick_next;
        if (fx_check) mrp::chain_2d_particles_kick(true);
        gs.gif_kicked(d, qwc, k == Stage::kVuKick, start);
        if (fx_check) {
            mrp::chain_2d_particles_kick(false);
            g_particles_kick_next = false;
        }
    }
}
// (mrp/world_direct.h world_tie_b_learn; the VU1 stage's thread) VU1 as world_tie_chain_a's first block found it -- its program and
// constants loaded -- and a class learnt on a copy of it: the class part's codes (its unpacks, the class start: chain a's program's
// generated port), then the template the instance draw would find (mrp::g_tie_learn), known under the walk's key from then on
vu1::Vu1& tie_learn_base() {
    static vu1::Vu1* const b = new vu1::Vu1();
    return *b;
}
bool g_tie_learn_ok = false;
struct TieLearnStats {
    uint64_t tries = 0, learnt = 0, no_base = 0, not_a = 0, no_template = 0, same = 0, differ = 0;
} g_tls;
void tie_learn_report() {
    if (g_tls.tries != 0)
        std::fprintf(stderr, "[world-direct] chain b classes: %llu tries, %llu learnt; not learnt: %llu no copy of VU1, %llu not chain a's program, "
                     "%llu no template; checked against chain a's (RAC2_MRP_TIE_B_LEARN=2): %llu the same, %llu different\n", (unsigned long long)g_tls.tries,
                     (unsigned long long)g_tls.learnt, (unsigned long long)g_tls.no_base, (unsigned long long)g_tls.not_a, (unsigned long long)g_tls.no_template,
                     (unsigned long long)g_tls.same, (unsigned long long)g_tls.differ);
}
void tie_learn(uint64_t key, const uint8_t* vif, uint32_t bytes) {
    if (g_tls.tries++ == 0) std::atexit(tie_learn_report);
    if (!g_tie_learn_ok || mrp::g_tie_learn == nullptr) {
        ++g_tls.no_base;
        return;
    }
    // (chain a's program, 884397c4944830c3, in the copy's micro memory: its port's range 0x000..0x096, as registered)
    if (vu1::code_hash(tie_learn_base().micro.data(), 151) != 0xe69a22593ba80e82ull) {
        ++g_tls.not_a;
        return;
    }
    static vu1::Vu1* const w = new vu1::Vu1();
    *w = tie_learn_base();
    const vu1::KickSink none = [](const uint8_t*, uint32_t) {};
    const uint32_t start0 = vu1::g_last_start, prog0 = vu1::g_last_prog;
    uint32_t prog = 0;
    for (uint32_t at = 0; at + 4 <= bytes;) {
        uint32_t code;
        std::memcpy(&code, vif + at, 4);
        at += 4;
        const uint32_t n = vu1::vif_data_bytes(*w, code);
        if (at + n > bytes) break;
        const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
        if ((cmd == 0x14 || cmd == 0x15) && imm == 4) {  // (start 0x004: [E] NOP after a jump out of the port's range -- the VIF's part only)
            ++w->st.data_gen;
            w->top = w->tops;
            w->itop = w->itops;
            w->dbf = !w->dbf;
            w->tops = (w->base + (w->dbf ? w->ofst : 0)) & 0x3ff;
            w->st.xtop = w->top;
            w->next_pc = imm;
        } else {
            if (cmd == 0x14 || cmd == 0x15 || cmd == 0x17) prog = 0;  // (any other start but the class start's: nothing learnt)
            vu1::vif1_command(*w, code, vif + at, none);
            if ((cmd == 0x14 || cmd == 0x15) && (imm == 6 || imm == 8)) prog = vu1::g_last_prog;
        }
        at += n;
    }
    vu1::g_last_start = start0, vu1::g_last_prog = prog0;
    if (prog == 0 || vu1::program_hash(prog) != 0xe69a22593ba80e82ull) {  // (the class start not chain a's program's: nothing learnt)
        ++g_tls.not_a;
        return;
    }
    const mrp::TieTemplate* t = mrp::g_tie_learn(w->st);
    if (const mrp::TieTemplate* had = mrp::world_tie_b_learn_mode() == 2 ? mrp::world_direct_known(key) : nullptr) {
        ++(t == had ? g_tls.same : g_tls.differ);
        if (t != had && g_tls.differ <= 4)
            std::fprintf(stderr, "[world-direct] chain b class %016llx: the template learnt (%zu vertices) not chain a's (%zu)\n", (unsigned long long)key,
                         t != nullptr ? t->verts.size() : 0, had->verts.size());
        return;
    }
    if (t == nullptr) {
        ++g_tls.no_template;
        return;
    }
    ++g_tls.learnt;
    const uint64_t pending = mrp::world_direct_pending_key();
    mrp::world_direct_set_pending(key);
    mrp::world_direct_learn(t, prog << 12);
    mrp::world_direct_set_pending(pending);
}
// (the VU1 stage's thread) the templates let go forgotten here, then handed on behind the records made with them
void tpl_vu(std::unique_ptr<mrp::TieDead> dead) {
    mrp::tie_vu_forget(*dead);
    if (dead->empty()) return;
    if (!g_moby_batch_q.empty()) moby_batch(g_moby_batch_open);  // (a moby's records gathered: they go first)
    if (!g_gs_thread.on()) return tpl_bury(std::move(dead));
    alignas(16) const uint64_t q[2] = {reinterpret_cast<uintptr_t>(dead.release()), 0};
    g_gs_thread.gs_.put(Stage::kTplDrop, q, 1, 0);
}
// (the game's thread, at a VIF1 chain's end) the templates not drawn for a while let go: mrp/template_life.h
void tpl_retire() {
    if (!mrp::world_direct_between()) return;
    static uint64_t at = ~0ull;  // (once a vsync)
    if (at == kernel_vsyncs()) return;
    at = kernel_vsyncs();
    std::unique_ptr<mrp::TieDead> dead = mrp::tie_retire();
    if (dead == nullptr) return;
    mrp::world_direct_forget(*dead);
    if (!g_gs_thread.vu()) return tpl_vu(std::move(dead));
    alignas(16) const uint64_t q[2] = {reinterpret_cast<uintptr_t>(dead.release()), 0};
    g_gs_thread.put(Stage::kTplDrop, q, 1, 0);
}
void vu_stage(Stage::Kind k, const uint8_t* d, uint32_t qwc, uint32_t start) {
    if (k == Stage::kTplDrop) return tpl_vu(tpl_dead(d));
    if (k == Stage::kWorld) world_vu_mark(start != 0);  // (and on to the GS stage, below)
    if (k == Stage::kTfragBegin) {  // (mrp/world_tfrag_direct.h: a run of the walk's tfrag records begins)
        mrp::TfragVif v;
        std::memcpy(&v, d, sizeof v);
        const vu1::Vu1& vu = vu1::vu1_global();
        ++g_tfs.begins;
        if (vu.mode != v.mode) {  // (the walk takes the tfrag chain's first unpacks with no row added, as the game does)
            ++g_tfs.begin_bad;
            static int said = 0;
            if (said++ < 8) std::fprintf(stderr, "[tfrag-direct] vsync %llu: a run begins with VU1's STMOD %u (the walk's %u)\n",
                                         static_cast<unsigned long long>(kernel_vsyncs()), vu.mode, v.mode);
        }
        if (start != 0) {
            if (!g_tf_shadow.empty()) g_tfs.unmatched += g_tf_shadow.size();
            g_tf_shadow.clear();
        }
        return;
    }
    if (k == Stage::kTfragSync) {  // (mrp/world_tfrag_direct.h: what the walk's records wrote and set: applied, or compared)
        mrp::TfragSync sy;
        std::memcpy(&sy, d, sizeof sy);
        const uint32_t* q = reinterpret_cast<const uint32_t*>(d + sizeof sy);
        const uint32_t* data = q + (sy.nq + 3) / 4 * 4;
        vu1::Vu1& vu = vu1::vu1_global();
        if (start != 0) {  // (the shadow: VU1 has done it all itself)
            ++g_tfs.syncs;
            mrp::TfragVif real;
            mrp::tfrag_vif_of(vu, real);
            mrp::TfragVif want = real;
            thread_local vu1::Vu1 tmp;
            mrp::tfrag_vif_to(real, ~0u, tmp);
            mrp::tfrag_vif_to(sy.vif, sy.set, tmp);
            mrp::tfrag_vif_of(tmp, want);
            char why[256] = "";
            bool same = tfrag_vif_same(want, real, why, sizeof why);
            if ((sy.set & mrp::kTfragSetStart) != 0 && sy.next_pc != vu.next_pc) same = false;
            uint32_t bad = 0;
            size_t at = std::strlen(why);
            for (uint32_t i = 0; i < sy.nq; ++i)
                if (std::memcmp(&vu.st.mem[(q[i] & 0x3ff) * 16], data + i * 4, 16) != 0) {
                    ++bad;
                    if (at + 12 < sizeof why) at += static_cast<size_t>(std::snprintf(why + at, sizeof why - at, " @%03x", q[i] & 0x3ff));
                }
            if (!same || bad != 0) {
                ++g_tfs.sync_bad;
                static int said = 0;
                if (said++ < 12)
                    std::fprintf(stderr, "[tfrag-shadow] vsync %llu: a sync of %u quadwords: %u different from VU1's; the VIF (walk / VU1):%s\n",
                                 static_cast<unsigned long long>(kernel_vsyncs()), sy.nq, bad, why);
            }
            return;
        }
        for (uint32_t i = 0; i < sy.nq; ++i) std::memcpy(&vu.st.mem[(q[i] & 0x3ff) * 16], data + i * 4, 16);
        mrp::tfrag_vif_to(sy.vif, sy.set, vu);
        if ((sy.set & mrp::kTfragSetStart) != 0) {
            vu.next_pc = sy.next_pc;
            vu.st.clipflag = 0;  // (as the tfrag program's starts leave it: the clipping program, next in the chain, reads it)
        }
        vu.st.data_gen += sy.gen;
        return;
    }
    if (k == Stage::kTfragRaw) {  // (mrp/world_tfrag_direct.h, tfrag_stage_on: a tag of the lean walk's, unpacked here; its records)
        mrp::tfrag_stage_tag(d, qwc, start != 0, [](uint32_t s, uint32_t base, const uint8_t* mem) {
            if (base == mrp::kTfragImageQw) {  // (the image's half right before the constants: one piece)
                tfrag_put_raw(s, base, mem + base * 16);
                return;
            }
            thread_local std::vector<uint8_t> rec;
            rec.resize(static_cast<size_t>(mrp::kTfragImageQw + mrp::kTfragConstQw) * 16);
            std::memcpy(rec.data(), mem + base * 16, mrp::kTfragImageQw * 16);
            std::memcpy(rec.data() + mrp::kTfragImageQw * 16, mem + 0x290 * 16, mrp::kTfragConstQw * 16);
            tfrag_put_raw(s, base, rec.data());
        });
        return;
    }
    if (k == Stage::kTfragRec) {  // (mrp/world_tfrag_direct.h: a record the walk made)
        if ((start >> 30) == 1) {  // (lean: its image, then its constants; the start and the base in `start`)
            tfrag_put_raw(start & 0xfff, (start >> 12) & 0x3ff, d);
            return;
        }
        TfragShadow m;
        uint32_t head[4];
        std::memcpy(head, d, 16);
        m.r.start = head[0];
        m.r.base = head[1];
        std::memcpy(m.r.image, d + 16, sizeof m.r.image);
        std::memcpy(m.r.consts, d + 16 + sizeof m.r.image, sizeof m.r.consts);
        if (start != 0) {
            std::memcpy(m.own, d + 16 + sizeof m.r.image + sizeof m.r.consts, sizeof m.own);
            g_tf_shadow.push_back(std::move(m));
            return;
        }
        tfrag_put(m.r);
        return;
    }
    if (k == Stage::kShrubSkip) {  // (mrp/world_direct.h: shrub batches whose records the chain made, left out of VU1: their counts)
        if (mrp::g_shrub_skip != nullptr) mrp::g_shrub_skip(vu1::vu1_global(), reinterpret_cast<const uint32_t*>(d), start);
        return;
    }
    if (k == Stage::kMobyDirect) {  // (mrp/moby_direct.h: a moby straight from the chain, its records made by the VU1 stage)
        if (mrp::g_moby_direct_run != nullptr) mrp::g_moby_direct_run(vu1::vu1_global(), d, qwc);
        return;
    }
    if (k == Stage::kTieSkip) {  // (mrp/world_direct.h: tie instances whose records the chain made, left out of VU1)
        if (mrp::g_tie_skip != nullptr) mrp::g_tie_skip(vu1::vu1_global(), start);
        return;
    }
    if (k == Stage::kShadow || k == Stage::kShadowMark) {  // (RAC2_MRP_WORLD_SHADOW: kept to be compared in tie_put)
        if (k == Stage::kShadowMark) {
            if (!g_shadow.empty() && g_shadow_left++ < 10)
                std::fprintf(stderr, "[world-shadow] %zu records made from the chain had no record of the VU1's\n", g_shadow.size());
            g_shadow.clear();
            return;
        }
        std::vector<uint8_t> r(d, d + static_cast<size_t>(qwc) * 16);
        if ((start >> 31) != 0) {  // (a shrub's: its fog)
            uint32_t w;
            std::memcpy(&w, r.data() + 12, 4);
            w = mrp::world_direct_shrub_fog(vu1::vu1_global().st, w);
            std::memcpy(r.data() + 12, &w, 4);
        }
        g_shadow.push_back(std::move(r));
        return;
    }
    if (k == Stage::kShrubRaw) {  // (mrp/world_direct.h: a shrub's record from the chain, its fog worked out with the pass's constants)
        thread_local std::vector<uint8_t> r;
        r.assign(d, d + static_cast<size_t>(qwc) * 16);
        uint32_t w;
        std::memcpy(&w, r.data() + 12, 4);
        w = mrp::world_direct_shrub_fog(vu1::vu1_global().st, w);
        std::memcpy(r.data() + 12, &w, 4);
        g_gs_thread.gs_.put(Stage::kTie, r.data(), qwc, start);
        return;
    }
    if (k == Stage::kTieSnap) {  // (mrp/world_direct.h world_tie_b_learn: chain a's first block, VU1 chain a's)
        tie_learn_base() = vu1::vu1_global();
        g_tie_learn_ok = true;
        return;
    }
    if (k == Stage::kTieLearn) {  // (the same: a chain b class learnt from its class part, replayed on that copy)
        uint64_t key;
        std::memcpy(&key, d, 8);
        tie_learn(key, d + 16, start);
        return;
    }
    if (k == Stage::kWorldKey) {  // (mrp/world_direct.h: the class whose template the next tie record shows; 0 none)
        uint64_t key;
        std::memcpy(&key, d, 8);
        mrp::world_direct_set_pending(key);
        return;
    }
    // (a HUD side marker goes on in its place: rc::hud_side_at)
    if (k == Stage::kMobyMark) {  // (the MRP's native mobys: the moby program's next starts are this moby's parts)
        uint64_t m;
        std::memcpy(&m, d, 8);
        mrp::moby_native_mark(reinterpret_cast<mrp::MobyNativeMoby*>(static_cast<uintptr_t>(m)));
        return;
    }
    if (k == Stage::kVsync)
        if (static uint64_t calls = 0; mem_stats_due(calls)) moby_draw_pool().tell("the mobys' records to be used again");
    if (k == Stage::kVif1) gs::gs_global().vif1_packet(d, qwc * 16);
    else if (k == Stage::kVif1Ref) ref_read(d);
    else g_gs_thread.gs_.put(k, d, qwc, start);  // (path 3, the vsync: on, in their order)
}
void GsThreads::start(bool vu_stage_on, bool draw_stage_on) {
    on_ = true;
    vu_on_ = vu_stage_on;
    draw_on_ = draw_stage_on;
    if (draw_on_) {
        g_backend->set_memory_lock(&g_mem_mu);
        draw_.start();
        gs_.after_batch = [] { g_gs_thread.draw_.flush(); };
    }
    const bool mrp_frame = mrp::chain_2d_mode() != 0 || [] {
        const char* r = std::getenv("RAC2_RENDERER");
        return r != nullptr && std::string(r) == "mrp";
    }();
    if (mrp_frame) {  // (the GS lane and its stage named after the MRP reader: RAC_PROF_RENAME)
        prof::rename_lane(prof::kLaneGs, "MRP reader");
        prof::rename_stage(prof::kGsReplica, "MRP reader: GIF data, uploads, records");
    }
    gs_.last = !draw_on_;
    gs_.start(gs_stage, prof::kGsReplica, mrp_frame ? "MRP reader" : "GS replica");
    if (vu_on_) {
        vu_.next = &gs_;
        vu_.start(vu_stage, prof::kVuStage, "VU1 stage");
    }
}

// VIF1: a chain's tag with CHCR.TTE hands its upper 8 bytes (two VIF codes) before its data; gs_emu reads them as one stream
uint8_t g_tag[16];
bool g_tag_pending = false;

// (RAC2_VIF1_REF_PTR, 1 by default on Linux and macOS; 0 every piece copied as before) The VIF1 chain's REF data -- the levels' models,
// three quarters of the 1.2 MB a vsync Stage::put copied for the VU1 stage on the game's thread -- handed on by their address, not
// copied, when the memory they lie in is known not to change until the VU1 stage has read them: the pages a REF reads are made
// read-only (the first time copied as before); while a page stays read-only nothing has written it, and a piece all of whose pages are
// read-only goes by its address (kVif1Ref, its tag beside it). A write into such a page faults: the handler waits until the VU1 stage
// has read every piece handed on from it (the game's thread first hands on what it gathered), then makes the page writable for good --
// written pages are copied from then on, the game's per-frame buffers among them. At each change of the overlay (a level's code
// loaded) the stage is drained and every page made writable and unknown again. Only whole pages inside EE memory; the scratchpad and
// the chain's own data (CNT, NEXT) are copied as before. RAC2_VIF1_REF_CHECK=1: each piece's bytes hashed when handed on and when
// read, compared (every 600 vsyncs the counts); docs/mrp-performance.md, "The VIF1 chain's REF data by address (round 8)".
#ifdef RAC2_VIF1_REF_PTR_OK
bool ref_ptr_on() {
    static const bool on = std::getenv("RAC2_VIF1_REF_PTR") == nullptr || std::atoi(std::getenv("RAC2_VIF1_REF_PTR")) != 0;
    return on;
}
#else
bool ref_ptr_on() { return false; }
#endif
bool ref_check_on() {
    static const bool on = std::getenv("RAC2_VIF1_REF_CHECK") != nullptr && std::atoi(std::getenv("RAC2_VIF1_REF_CHECK")) != 0;
    return on;
}
uint64_t ref_hash(const uint8_t* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i + 8 <= n; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
        h = (h ^ w) * 0x100000001b3ull;
        h ^= h >> 29;
    }
    return h;
}
constexpr uint32_t kRefMinQw = 16;  // (a smaller piece copied: its bookkeeping would cost about as much)
enum : uint8_t { kPageUnknown = 0, kPageRead = 1, kPageWritten = 2 };
struct RefPages {
    uintptr_t base = 0;  // (the first whole page inside EE memory)
    size_t page = 4096, n = 0;
    std::atomic<uint8_t>* state = nullptr;
    std::atomic<uint64_t>* last = nullptr;  // (per page: the last piece handed on by address that reads it)
    std::atomic<uint64_t> seq{0}, done{0};  // (pieces handed on by address; read by the VU1 stage)
    std::atomic<bool> releasing{false};
    const char* overlay = nullptr;
    uint64_t pieces = 0, bytes = 0, copied = 0, faults = 0, protects = 0, bad = 0, checked = 0;
#ifdef RAC2_VIF1_REF_PTR_OK
    pthread_t producer{};
    struct sigaction old_segv {}, old_bus {};
#endif
};
RefPages g_ref;

#ifdef RAC2_VIF1_REF_PTR_OK
void ref_fault(int sig, siginfo_t* si, void* uc) {
    RefPages& r = g_ref;
    const uintptr_t a = reinterpret_cast<uintptr_t>(si->si_addr);
    if (r.state != nullptr && a >= r.base && a < r.base + r.n * r.page) {
        const size_t p = (a - r.base) / r.page;
        if (r.state[p].load(std::memory_order_acquire) == kPageRead) {
            // (the pieces read from it read first: the game's thread hands on what it gathered, the VU1 stage reads up to the last)
            if (!r.releasing.load(std::memory_order_acquire)) {
                if (pthread_equal(pthread_self(), r.producer)) g_gs_thread.vu_.flush();
                const uint64_t want = r.last[p].load(std::memory_order_acquire);
                while (r.done.load(std::memory_order_acquire) < want) {
                    const timespec ts{0, 20000};
                    nanosleep(&ts, nullptr);
                }
            }
            r.state[p].store(kPageWritten, std::memory_order_release);
            mprotect(reinterpret_cast<void*>(r.base + p * r.page), r.page, PROT_READ | PROT_WRITE);
            ++r.faults;
            return;
        }
        if (r.state[p].load(std::memory_order_acquire) != kPageRead && r.releasing.load(std::memory_order_acquire)) return;  // (made writable meanwhile)
    }
    const struct sigaction& o = sig == SIGBUS ? r.old_bus : r.old_segv;
    if ((o.sa_flags & SA_SIGINFO) != 0 && o.sa_sigaction != nullptr) {
        o.sa_sigaction(sig, si, uc);
    } else if (o.sa_handler != SIG_DFL && o.sa_handler != SIG_IGN && o.sa_handler != nullptr) {
        o.sa_handler(sig);
    } else {  // (not ours: as it would have been, the fault again with no handler)
        signal(sig, SIG_DFL);
    }
}
void ref_init() {
    RefPages& r = g_ref;
    r.page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    const uintptr_t lo = reinterpret_cast<uintptr_t>(ee_detail::g_ram), hi = lo + 0x2000000;
    r.base = (lo + r.page - 1) / r.page * r.page;
    r.n = (hi - r.base) / r.page;
    r.state = new std::atomic<uint8_t>[r.n];
    r.last = new std::atomic<uint64_t>[r.n];
    for (size_t i = 0; i < r.n; ++i) r.state[i].store(kPageUnknown), r.last[i].store(0);
    r.producer = pthread_self();
    r.overlay = rc::overlay_name();
    struct sigaction sa {};
    sa.sa_sigaction = ref_fault;
    sa.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK;  // (a stack overflow comes here first, then to the crash report's)
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, &r.old_segv);
    sigaction(SIGBUS, &sa, &r.old_bus);
}
#endif
// every page writable and unknown again (a level change; the end), the pieces handed on read first
void ref_pages_release() {
#ifdef RAC2_VIF1_REF_PTR_OK
    RefPages& r = g_ref;
    if (r.state == nullptr) return;
    r.releasing.store(true, std::memory_order_release);
    g_gs_thread.vu_.flush();
    const uint64_t want = r.seq.load(std::memory_order_acquire);
    while (r.done.load(std::memory_order_acquire) < want && g_gs_thread.vu()) std::this_thread::sleep_for(std::chrono::microseconds(20));
    mprotect(reinterpret_cast<void*>(r.base), r.n * r.page, PROT_READ | PROT_WRITE);
    for (size_t i = 0; i < r.n; ++i) r.state[i].store(kPageUnknown, std::memory_order_relaxed), r.last[i].store(0, std::memory_order_relaxed);
    r.releasing.store(false, std::memory_order_release);
#endif
}
// (the game's thread) a REF piece's data: true when handed on by address (its pages read-only, untouched since); its unknown pages made
// read-only for the next time
bool ref_by_address(const uint8_t* data, uint32_t qwc) {
#ifdef RAC2_VIF1_REF_PTR_OK
    RefPages& r = g_ref;
    if (r.state == nullptr) ref_init();
    if (rc::overlay_name() != r.overlay) {  // (another level's code: everything unknown again)
        ref_pages_release();
        r.overlay = rc::overlay_name();
    }
    const uintptr_t a = reinterpret_cast<uintptr_t>(data), e = a + static_cast<uintptr_t>(qwc) * 16;
    if (a < r.base || e > r.base + r.n * r.page) return false;
    const size_t p0 = (a - r.base) / r.page, p1 = (e - 1 - r.base) / r.page;
    bool all = true;
    for (size_t p = p0; p <= p1; ++p) {
        const uint8_t st = r.state[p].load(std::memory_order_relaxed);
        if (st == kPageWritten) return false;
        if (st == kPageUnknown) all = false;
    }
    if (!all) {  // (the unknown ones read-only from now: this time copied)
        for (size_t p = p0; p <= p1; ++p) {
            if (r.state[p].load(std::memory_order_relaxed) != kPageUnknown) continue;
            r.state[p].store(kPageRead, std::memory_order_release);
            mprotect(reinterpret_cast<void*>(r.base + p * r.page), r.page, PROT_READ);
            ++r.protects;
        }
        return false;
    }
    static uint64_t said_at = 0;  // (RAC2_VIF1_REF_CHECK: the counts every 600 vsyncs)
    if (ref_check_on() && kernel_vsyncs() >= said_at + 600) {
        said_at = kernel_vsyncs();
        std::fprintf(stderr, "[vif1-ref] vsync %llu: %llu pieces by address (%llu KiB), %llu copied; pages made read-only %llu, written after %llu; "
                     "%llu pieces read and compared, %llu changed\n", static_cast<unsigned long long>(said_at), static_cast<unsigned long long>(r.pieces),
                     static_cast<unsigned long long>(r.bytes >> 10), static_cast<unsigned long long>(r.copied), static_cast<unsigned long long>(r.protects),
                     static_cast<unsigned long long>(r.faults), static_cast<unsigned long long>(r.checked), static_cast<unsigned long long>(r.bad));
    }
    const uint64_t seq = r.seq.load(std::memory_order_relaxed) + 1;
    for (size_t p = p0; p <= p1; ++p) r.last[p].store(seq, std::memory_order_release);
    r.seq.store(seq, std::memory_order_release);
    uint64_t q[4] = {static_cast<uint64_t>(reinterpret_cast<uintptr_t>(data)), qwc, seq, ref_check_on() ? ref_hash(data, static_cast<size_t>(qwc) * 16) : 0};
    g_gs_thread.put(Stage::kVif1Ref, q, 2, 0, g_tag, 1);
    ++r.pieces, r.bytes += static_cast<uint64_t>(qwc) * 16;
    return true;
#else
    (void)data, (void)qwc;
    return false;
#endif
}
// (the VU1 stage) a piece handed on by address: its tag's codes and its data read, as kVif1's
void ref_read(const uint8_t* d) {
    uint64_t q[4];
    std::memcpy(q, d, 32);
    const uint8_t* data = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(q[0]));
    const uint32_t qwc = static_cast<uint32_t>(q[1]);
    if (ref_check_on()) {
        ++g_ref.checked;
        if (ref_hash(data, static_cast<size_t>(qwc) * 16) != q[3] && ++g_ref.bad <= 8)
            std::fprintf(stderr, "[vif1-ref] piece %llu (ee %08llx, %u qw): its bytes changed between handed on and read\n", static_cast<unsigned long long>(q[2]),
                         static_cast<unsigned long long>(data - ee_detail::g_ram), qwc);
    }
    gs::Gs& gs = gs::gs_global();
    if (!gs.vif1_packet_split(d + 32, data, qwc * 16)) {  // (the tag's code at 8 has data: put together)
        thread_local std::vector<uint8_t> b;
        b.assign(d + 32, d + 48);
        b.insert(b.end(), data, data + static_cast<size_t>(qwc) * 16);
        gs.vif1_packet(b.data(), static_cast<uint32_t>(b.size()));
    }
    g_ref.done.store(q[2], std::memory_order_release);
}
std::vector<uint8_t> g_buf;

// The HUD's side elements (rc::hud_side_at): the side of the data the DMA hands on, told to the GS replica when it
// changes, in the data's order (through the stages)
uint32_t g_hud_side_sent = 0;
void hud_mark(const uint8_t* data) {
    const uint8_t* ram = ee_detail::g_ram;
    uint32_t side = data >= ram && data < ram + 0x4000000 ? hud_mark_at(static_cast<uint32_t>(data - ram)) : 0;
    if (side == 0 && hw_dma_tag() != 0) side = hud_mark_at(hw_dma_tag() & 0x03ffffffu);  // (a ref's data: by its tag)
    if (side == g_hud_side_sent) return;
    g_hud_side_sent = side;
    if (g_gs_thread.on()) g_gs_thread.put(Stage::kHud, nullptr, 0, side);
    else gs::gs_global().set_hud_side(side);
}

// (the MRP's effects, mrp/fx_native.h) the producer of the data the DMA hands on, told to the GS replica when it changes, in the data's
// order (through the stages)
uint8_t g_fx_sent = 0;
void fx_mark(const uint8_t* data) {
    if (!mrp::fx_marks_on()) return;
    const uint8_t* ram = ee_detail::g_ram;
    uint8_t kind = data >= ram && data < ram + 0x4000000 ? mrp::fx_at(static_cast<uint32_t>(data - ram)) : 0;
    if (kind == 0 && hw_dma_tag() != 0) kind = mrp::fx_at(hw_dma_tag() & 0x03ffffffu);  // (a ref's data: by its tag)
    if (kind == g_fx_sent) return;
    g_fx_sent = kind;
    if (g_gs_thread.on()) g_gs_thread.put(Stage::kFx, nullptr, 0, kind);
    else gs::gs_global().set_fx_kind(kind);
}

// (the MRP's 2D from the game's calls, mrp/d2_native.h) a transfer whose data a call's primitive was noted for -- a DMA tag's DIRECT of
// the call's packet, nothing else in the tag's codes --: the primitive handed on in its place (true: the data not sent), or ahead of
// it for the check
bool d2_mark(const uint8_t* data, uint32_t qwc) {
    if (mrp::d2_mode() == 0 || !g_tag_pending || qwc == 0) return false;
    const uint8_t* ram = ee_detail::g_ram;
    if (data < ram || data >= ram + 0x4000000) return false;
    uint32_t c0, c1;
    std::memcpy(&c0, g_tag + 8, 4);
    std::memcpy(&c1, g_tag + 12, 4);
    if (c0 != 0 || ((c1 >> 24) & 0x7f) != 0x50 || (c1 & 0xffff) != qwc) return false;
    const mrp::D2Quad* q = mrp::d2_at(static_cast<uint32_t>(data - ram), qwc);
    if (q == nullptr) return false;
    const bool check = mrp::d2_mode() == 2;
    static_assert(sizeof(mrp::D2Quad) % 16 == 0);
    if (g_gs_thread.on()) g_gs_thread.put(Stage::kD2, q, sizeof(mrp::D2Quad) / 16, check ? 1u : 0u);
    else mrp::chain_2d_quad(gs::gs_global(), *q, check);
    if (check) return false;
    mrp::d2_sent();
    g_tag_pending = false;
    return true;
}

// (the MRP's native mobys, runtime/mrp/moby_native.h) the data of a moby's chain, the first sent: its mark ahead of it, to the VU1
// stage (or VU1 itself, on this thread)
void moby_mark(const uint8_t* data, uint32_t qwc) {
    if (mrp::g_moby_native_at == nullptr) return;
    const uint8_t* ram = ee_detail::g_ram;
    mrp::MobyNativeMoby* m = data >= ram && data < ram + 0x4000000 ? mrp::moby_native_at(static_cast<uint32_t>(data - ram)) : nullptr;
    if (m == nullptr && hw_dma_tag() != 0) m = mrp::moby_native_at(hw_dma_tag() & 0x03ffffffu);  // (a ref's data: by its tag)
    if (m == nullptr) return;
    // (the VIF codes ahead of the moby's first data -- the tag's two, then the data's own up to the first that carries data --: an
    // MSCAL there is the moby before's last start)
    if (g_tag_pending) {
        const uint32_t nw = 2 + qwc * 4;
        auto word = [&](uint32_t i) {
            uint32_t w;
            std::memcpy(&w, i < 2 ? g_tag + 8 + 4 * i : data + 4 * (i - 2), 4);
            return w;
        };
        for (uint32_t i = 0; i < nw;) {
            const uint32_t code = word(i), cmd = (code >> 24) & 0x7f;
            if (cmd == 0x14 || cmd == 0x15 || cmd == 0x17) ++m->starts_before;
            if (cmd >= 0x60 || cmd == 0x50 || cmd == 0x51 || cmd == 0x4a) break;  // (UNPACK, DIRECT, MPG: data follows)
            i += cmd == 0x20 ? 2 : (cmd == 0x30 || cmd == 0x31) ? 5 : 1;
        }
    }
    if (g_gs_thread.vu()) {
        alignas(16) uint64_t q[2] = {reinterpret_cast<uintptr_t>(m), 0};
        g_gs_thread.put(Stage::kMobyMark, q, 1, 0);
    } else {
        mrp::moby_native_mark(m);
    }
}

// (the DMA's sink) the VIF1 data enters or leaves the world's chain: a mark through the stages, in the data's order
bool g_in_world = false;
void world_mark(bool world) {
    if (world == g_in_world) return;
    g_in_world = world;
    static const bool log = std::getenv("RAC2_MRP_WORLD_MARK_LOG") != nullptr;  // (testing: each change, its vsync and tag)
    if (log) std::fprintf(stderr, "[world-mark] %d vsync %llu tag %08x\n", world ? 1 : 0, static_cast<unsigned long long>(kernel_vsyncs()), hw_dma_tag());
    if (mrp::world_state_check() == 0 && mrp::world_chain_mode() == 0) return;
    if (world) ++g_wcheck_runs;
    if (g_gs_thread.vu()) {
        g_gs_thread.put(Stage::kWorld, nullptr, 0, world ? 1 : 0);
    } else {
        world_vu_mark(world);
        if (g_gs_thread.on()) g_gs_thread.put(Stage::kWorld, nullptr, 0, world ? 1 : 0);
        else world_gs_mark(gs::gs_global(), world);
    }
}

// (the DMA's sink, the MRP's sky: mrp/sky_native.h) the VIF1 data enters or leaves the sky's chain: a mark through the stages with its
// record, in the data's order
const mrp::SkyFrame* g_sky_sent = nullptr;
void sky_mark() {
    if (!mrp::sky_native_on()) return;
    std::shared_ptr<const mrp::SkyFrame> f = hw_dma_tag() != 0 ? mrp::sky_at(hw_dma_tag() & 0x03ffffffu) : nullptr;
    if (f.get() == g_sky_sent) return;
    if (g_sky_sent != nullptr && f == nullptr) mrp::sky_done(g_sky_sent);
    g_sky_sent = f.get();
    if (g_gs_thread.on()) {
        alignas(16) uint64_t q[2] = {reinterpret_cast<uintptr_t>(f != nullptr ? new std::shared_ptr<const mrp::SkyFrame>(f) : nullptr), 0};
        g_gs_thread.put(Stage::kSky, q, 1, 0);
    } else {
        gs::gs_global().sky_mark(f);
    }
}

// (the game's thread, mrp/world_direct.h) a tie instance's record made from the chain: into the VU1 stage's queue, in the data's
// order, inside the world's marks -- as tie_put's from the VU1 stage
// (RAC2_MRP_WALK_FAST, 1 by default; 0: as before) the record written straight into the stage's batch: no colour vector filled
// with zeros, copied and copied again (docs/mrp-world.md, "The world's walk on the game's thread")
void direct_rec_open(Stage::Kind kind, const mrp::TieTemplate* t, uint32_t start, const uint32_t rec[24], const uint8_t* col, uint32_t ncol) {
    const uint32_t nq = (ncol + 3) / 4;
    uint8_t* d = g_gs_thread.put_open(kind, 5 + nq, start);
    const uint64_t tp = reinterpret_cast<uintptr_t>(t);
    uint32_t head[2] = {static_cast<uint32_t>(tp), static_cast<uint32_t>(tp >> 32)};
    std::memcpy(d, head, 8);
    std::memcpy(d + 8, rec, 18 * 4);
    std::memset(d + 80 + static_cast<size_t>(ncol) * 4, 0, static_cast<size_t>(nq * 4 - ncol) * 4);
    std::memcpy(d + 80, col, static_cast<size_t>(ncol) * 4);
}
void direct_tie(const mrp::TieTemplate* t, uint32_t start, const uint32_t rec[24], const uint8_t* col, uint32_t ncol) {
    world_mark(true);
    if (mrp::world_walk_fast()) return direct_rec_open(Stage::kTie, t, start, rec, col, ncol);
    alignas(16) uint32_t head[20];
    const uint64_t tp = reinterpret_cast<uintptr_t>(t);
    head[0] = static_cast<uint32_t>(tp);
    head[1] = static_cast<uint32_t>(tp >> 32);
    std::memcpy(&head[2], rec, 18 * 4);
    thread_local std::vector<uint32_t> c;
    c.assign((ncol + 3) / 4 * 4, 0);
    std::memcpy(c.data(), col, static_cast<size_t>(ncol) * 4);
    g_gs_thread.put(Stage::kTie, head, 5, start, c.data(), static_cast<uint32_t>(c.size() / 4));
}
void direct_shrub(const mrp::TieTemplate* t, uint32_t start, const uint32_t rec[24], const uint8_t* col, uint32_t ncol) {
    world_mark(true);
    if (mrp::world_walk_fast()) return direct_rec_open(Stage::kShrubRaw, t, start, rec, col, ncol);
    alignas(16) uint32_t head[20];
    const uint64_t tp = reinterpret_cast<uintptr_t>(t);
    head[0] = static_cast<uint32_t>(tp);
    head[1] = static_cast<uint32_t>(tp >> 32);
    std::memcpy(&head[2], rec, 18 * 4);
    thread_local std::vector<uint32_t> c;
    c.assign((ncol + 3) / 4 * 4, 0);
    std::memcpy(c.data(), col, static_cast<size_t>(ncol) * 4);
    g_gs_thread.put(Stage::kShrubRaw, head, 5, start, c.data(), static_cast<uint32_t>(c.size() / 4));
}
void direct_shadow(bool shrub, const mrp::TieTemplate* t, uint32_t start, const uint32_t rec[24], const uint8_t* col, uint32_t ncol) {
    alignas(16) uint32_t head[20];
    const uint64_t tp = reinterpret_cast<uintptr_t>(t);
    head[0] = static_cast<uint32_t>(tp);
    head[1] = static_cast<uint32_t>(tp >> 32);
    std::memcpy(&head[2], rec, 18 * 4);
    thread_local std::vector<uint32_t> c;
    c.assign((ncol + 3) / 4 * 4, 0);
    std::memcpy(c.data(), col, static_cast<size_t>(ncol) * 4);
    g_gs_thread.put(Stage::kShadow, head, 5, (start & 0x7fffffffu) | (shrub ? 0x80000000u : 0u), c.data(), static_cast<uint32_t>(c.size() / 4));
}
void direct_shrub_skip(const uint32_t* counts, uint32_t n) {
    thread_local std::vector<uint32_t> q;
    q.assign((n + 3) / 4 * 4, 0);
    std::memcpy(q.data(), counts, n * 4u);
    g_gs_thread.put(Stage::kShrubSkip, q.data(), static_cast<uint32_t>(q.size() / 4), n);
}
void direct_tie_skip(uint32_t n) { g_gs_thread.put(Stage::kTieSkip, nullptr, 0, n); }
// (the game's thread, mrp/world_tfrag_direct.h) the walk's tfrag runs: their VIF state, their records, what they wrote
void direct_tfrag_begin(const mrp::TfragVif& v) {
    world_mark(true);
    static_assert(sizeof(mrp::TfragVif) == 80);
    alignas(16) uint32_t q[20] = {};
    std::memcpy(q, &v, sizeof v);
    g_gs_thread.put(Stage::kTfragBegin, q, 5, mrp::tfrag_direct_shadow() ? 1 : 0);
}
void direct_tfrag_record_raw(uint32_t start, uint32_t base, const uint8_t* mem) {
    world_mark(true);
    g_gs_thread.put(Stage::kTfragRec, mem + base * 16, mrp::kTfragImageQw, 1u << 30 | (base & 0x3ff) << 12 | (start & 0xfff), mem + 0x290 * 16,
                    mrp::kTfragConstQw);
}
void direct_tfrag_raw(const mrp::TfragVif& v, uint32_t how, const uint8_t* p, uint32_t n) {
    if (how == 2) world_mark(true);  // (as record_raw's)
    uint8_t* d = g_gs_thread.put_open(Stage::kTfragRaw, 5 + n / 16, how == 1 ? 1 : 0);
    std::memcpy(d, &v, sizeof v);
    std::memcpy(d + sizeof v, p, n);
}
void direct_tfrag_record(const mrp::TfragRecord& r, const uint8_t* own, bool shadow) {
    world_mark(true);
    alignas(16) const uint32_t head[4] = {r.start, r.base, 0, 0};
    thread_local std::vector<uint32_t> body;
    constexpr size_t kOwnWords = (mrp::kTfragImageQw + 15) / 16 * 4;
    body.resize(sizeof r.image / 4 + sizeof r.consts / 4 + (shadow ? kOwnWords : 0));
    std::memcpy(body.data(), r.image, sizeof r.image);
    std::memcpy(body.data() + sizeof r.image / 4, r.consts, sizeof r.consts);
    if (shadow) std::memcpy(body.data() + sizeof r.image / 4 + sizeof r.consts / 4, own, mrp::kTfragImageQw);
    g_gs_thread.put(Stage::kTfragRec, head, 1, shadow ? 1 : 0, body.data(), static_cast<uint32_t>(body.size() / 4));
}
void direct_tfrag_sync(const mrp::TfragSync& s, const uint32_t* q, bool shadow) {
    world_mark(true);
    static_assert(sizeof(mrp::TfragSync) == 96);
    thread_local std::vector<uint32_t> body;
    body.assign(24, 0);
    std::memcpy(body.data(), &s, sizeof s);
    if (q != nullptr) body.insert(body.end(), q, q + (s.nq + 3) / 4 * 4 + static_cast<size_t>(s.nq) * 4);
    g_gs_thread.put(Stage::kTfragSync, body.data(), static_cast<uint32_t>(body.size() / 4), shadow ? 1 : 0);
}
// (mrp/moby_direct.h) a moby straight from the chain, to the VU1 stage in the chain's place
void moby_direct_put(const void* item, uint32_t qwc) { g_gs_thread.put(Stage::kMobyDirect, item, qwc, 0); }
// the DMAC's walk of the VIF1 chain: the mobys straight from the chain, then the world's instances
uint32_t vif1_chain(uint32_t tadr) {
    // (RAC2_GIF_CHAIN_END, 1 by default; 0: as before) the chain's end, in the data's order: Gs::gif_chain_end
    static const bool chain_end = std::getenv("RAC2_GIF_CHAIN_END") == nullptr || std::atoi(std::getenv("RAC2_GIF_CHAIN_END")) != 0;
    if (tadr == kDmaChainEnd && chain_end) {
        if (g_gs_thread.on()) g_gs_thread.put(Stage::kChainEnd, nullptr, 0, 0);
        else gs::gs_global().gif_chain_end();
    }
    const uint32_t moby = mrp::moby_direct_chain(tadr);
    const uint32_t on = moby != tadr ? moby : mrp::world_direct_chain(tadr);
    if (tadr == kDmaChainEnd) tpl_retire();
    return on;
}
void direct_shadow_mark() { g_gs_thread.put(Stage::kShadowMark, nullptr, 0, 0); }
void direct_key(uint64_t key) {
    alignas(16) uint64_t q[2] = {key, 0};
    g_gs_thread.put(Stage::kWorldKey, q, 1, 0);
}
void direct_tie_snap() { g_gs_thread.put(Stage::kTieSnap, nullptr, 0, 0); }
void direct_tie_learn(uint64_t key, const uint8_t* vif, uint32_t bytes) {
    thread_local std::vector<uint8_t> b;
    b.assign(16 + (bytes + 15) / 16 * 16, 0);
    std::memcpy(b.data(), &key, 8);
    std::memcpy(b.data() + 16, vif, bytes);
    g_gs_thread.put(Stage::kTieLearn, b.data(), static_cast<uint32_t>(b.size() / 16), bytes);
}

// (testing, RAC2_VIF1_STATS=<vsyncs>) the VIF1 data the VU1 stage is handed (Stage::put's copies) by the chain tag's id and by where
// they lie, quadwords a vsync, printed every <vsyncs> vsyncs
void vif1_stats(const uint8_t* data, uint32_t qwc, long every) {
    static uint64_t by_id[9], by_at[4], pieces = 0, from = kernel_vsyncs();
    const uint32_t t = hw_dma_tag();
    const uint8_t* ram = ee_detail::g_ram;
    uint32_t w = 0;
    if (t != 0 && (t & 0x80000000u) == 0) std::memcpy(&w, ram + (t & 0x03fffff0u), 4);
    const uint32_t id = t != 0 && (t & 0x80000000u) == 0 ? (w >> 28) & 7 : 8;
    by_id[id] += qwc;
    const uint64_t at = data >= ram && data < ram + 0x4000000 ? static_cast<uint64_t>(data - ram) : ~0ull;
    by_at[at == ~0ull ? 3 : at < 0x100000 ? 0 : at < 0x1000000 ? 1 : 2] += qwc;
    ++pieces;
    const uint64_t vs = kernel_vsyncs();
    if (vs >= from + static_cast<uint64_t>(every)) {
        const double n = static_cast<double>(vs - from);
        std::fprintf(stderr, "[vif1] vsync %llu: %.0f pieces, KiB a vsync: refe %.0f cnt %.0f next %.0f ref %.0f refs %.0f call %.0f ret %.0f end %.0f "
                     "untagged %.0f; below 1M %.0f, below 16M %.0f, above %.0f, outside %.0f\n",
                     static_cast<unsigned long long>(vs), pieces / n, by_id[0] / n / 64, by_id[1] / n / 64, by_id[2] / n / 64, by_id[3] / n / 64,
                     by_id[4] / n / 64, by_id[5] / n / 64, by_id[6] / n / 64, by_id[7] / n / 64, by_id[8] / n / 64, by_at[0] / n / 64,
                     by_at[1] / n / 64, by_at[2] / n / 64, by_at[3] / n / 64);
        std::memset(by_id, 0, sizeof by_id);
        std::memset(by_at, 0, sizeof by_at);
        pieces = 0;
        from = vs;
    }
}

void vif1_sink(const uint8_t* data, uint32_t qwc, bool tag) {
    gs::Gs& gs = gs::gs_global();
    world_mark(hw_dma_tag() != 0 && mrp::world_chain_at(hw_dma_tag() & 0x03ffffffu));
    sky_mark();
    if (gs::g_xfer_trace && !tag && qwc >= 64) {
        const uint8_t* ram = ee_detail::g_ram;
        std::fprintf(stderr, "[vif1] data ee %08llx qwc %u\n",
                     static_cast<unsigned long long>(data >= ram && data < ram + 0x4000000 ? data - ram : 0xffffffffull), qwc);
    }
    if (tag) {
        std::memset(g_tag, 0, 8);
        std::memcpy(g_tag + 8, data, 8);
        g_tag_pending = true;
        return;
    }
    hud_mark(data);
    fx_mark(data);
    moby_mark(data, qwc);
    if (d2_mark(data, qwc)) return;
    if (g_gs_thread.vu()) {  // (the VU1 stage: the tag's codes and the data as one packet)
        static const long stats_every = std::getenv("RAC2_VIF1_STATS") != nullptr ? std::atol(std::getenv("RAC2_VIF1_STATS")) : 0;
        if (stats_every > 0) vif1_stats(data, qwc, stats_every);
        if (g_tag_pending && qwc >= kRefMinQw && ref_ptr_on() && hw_dma_tag() != 0 && (hw_dma_tag() & 0x80000000u) == 0) {
            uint32_t w;  // (a REF / REFS tag's data: elsewhere than the chain)
            std::memcpy(&w, ee_detail::g_ram + (hw_dma_tag() & 0x03fffff0u), 4);
            const uint32_t id = (w >> 28) & 7;
            if ((id == 3 || id == 4) && ref_by_address(data, qwc)) {
                g_tag_pending = false;
                return;
            }
            if (id == 3 || id == 4) ++g_ref.copied;
        }
        if (g_tag_pending) g_gs_thread.put(Stage::kVif1, g_tag, 1, 0, data, qwc);
        else if (qwc != 0) g_gs_thread.put(Stage::kVif1, data, qwc, 0);
        g_tag_pending = false;
        return;
    }
    if (g_tag_pending) {
        g_tag_pending = false;
        g_buf.assign(g_tag, g_tag + 16);
        if (qwc != 0) g_buf.insert(g_buf.end(), data, data + qwc * 16);
        gs.vif1_packet(g_buf.data(), static_cast<uint32_t>(g_buf.size()));
    } else if (qwc != 0) {
        gs.vif1_packet(data, qwc * 16);
    }
}

// VIF0: the same tag handling, the codes to VU0
uint8_t g_tag0[16];
bool g_tag0_pending = false;
std::vector<uint8_t> g_buf0;
void vif0_sink(const uint8_t* data, uint32_t qwc, bool tag) {
    if (tag) {
        std::memset(g_tag0, 0, 8);
        std::memcpy(g_tag0 + 8, data, 8);
        g_tag0_pending = true;
        return;
    }
    if (g_tag0_pending) {
        g_tag0_pending = false;
        g_buf0.assign(g_tag0 + 8, g_tag0 + 16);
        if (qwc != 0) g_buf0.insert(g_buf0.end(), data, data + qwc * 16);
        vu0::vif0_packet(g_buf0.data(), static_cast<uint32_t>(g_buf0.size()));
    } else if (qwc != 0) {
        vu0::vif0_packet(data, qwc * 16);
    }
}

void gif_sink(const uint8_t* data, uint32_t qwc, bool tag) {
    if (tag || qwc == 0) return;
    hud_mark(data);
    fx_mark(data);
    if (g_gs_thread.on()) g_gs_thread.put(Stage::kGif, data, qwc, 0);
    else gs::gs_global().gif(data, qwc);
}

}  // namespace

// (host) The game's last primitive over its finished picture is a black line down the first of its 512 columns, which a TV's edge
// hid: in the MRP's picture most of a black strip at the left (5 pixels of 2560, 2 without it), so it is not drawn there. RAC2_EDGE_LINE=1: drawn.
static bool edge_line(const gs::Primitive& p) {
    static const bool skip = [] {
        const char *r = std::getenv("RAC2_RENDERER"), *e = std::getenv("RAC2_EDGE_LINE");
        return r != nullptr && std::strcmp(r, "mrp") == 0 && (e == nullptr || std::atoi(e) == 0);
    }();
    if (!skip || p.type != 1 || p.tex != nullptr || p.v.size() != 2) return false;
    const gs::Vertex &a = p.v[0], &b = p.v[1];
    // (its coordinates a fraction of a pixel below 0)
    return std::abs(a.x) < 1 && std::abs(b.x) < 1 && std::abs(a.y) < 1 && b.y >= 400 && (a.r | a.g | a.b | b.r | b.g | b.b) == 0;
}

// RAC2_PRIM_DUMP=<vsync>[:<last>:<step>]: the vsyncs whose primitives are printed (testing)
static bool prim_dump_at(uint64_t vs) {
    static long a = -1, b = -1, step = 1;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        if (const char* e = std::getenv("RAC2_PRIM_DUMP")) {
            if (std::sscanf(e, "%ld:%ld:%ld", &a, &b, &step) < 3) b = a, step = 1;
            step = std::max(1L, step);
        }
    }
    return a >= 0 && vs >= static_cast<uint64_t>(a) && vs <= static_cast<uint64_t>(b) && (vs - a) % step == 0;
}
static bool prim_dump_now() { return prim_dump_at(kernel_vsyncs()); }

// (the GS stage's thread) a transfer waits until the drawing is idle
void xfer_wait_idle() {
    RAC_PROF_ZONE(kGsXferWait);
    const auto t0 = std::chrono::steady_clock::now();
    gs_unlocked([] { g_gs_thread.draw_.wait_idle(); });
    drawing_idle();
    g_xfer_waits.fetch_add(1, std::memory_order_relaxed);
    g_xfer_wait_ns.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()),
                             std::memory_order_relaxed);
}

// (the GS stage's thread) a transfer waits until item n is done
void xfer_wait_item(uint64_t n) {
    const auto t0 = std::chrono::steady_clock::now();
    gs_unlocked([n] { g_gs_thread.draw_.wait_item(n); });
    drawing_done(g_gs_thread.draw_.done());
    g_xfer_waits.fetch_add(1, std::memory_order_relaxed);
    g_xfer_wait_ns.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()),
                             std::memory_order_relaxed);
}

void gpu_install() {
    mem_stats_caches(mrp::moby_mrp_mem);
    mem_stats_caches(mrp::moby_direct_mem);
    mem_stats_caches(mrp::world_direct_mem);
    vu1::g_interpreter_fallback = true;  // (the generated ports, tools/codegen/gen_vu1.py; other code on the VU interpreter)
    gs::Gs& gs = gs::gs_global();
    // (consecutive triangles of one state as one primitive: GsCore::draw takes them; RAC2_GS_RUNS=0 one at a time)
    if (std::getenv("RAC2_RACE_CHECK") != nullptr) gs::g_race_check = race_check;
    static const char* runs_env = std::getenv("RAC2_GS_RUNS");
    gs.set_batch_runs(g_backend != nullptr && (runs_env == nullptr || std::strcmp(runs_env, "0") != 0));
    gs::set_menu_observer(menu_content_draw);
    auto dispatch = [&gs](gs::Primitive& p, bool host_font) {
        if (g_gs_thread.split()) {  // (the drawing's thread: a copy, its textures' decodes stamped)
            upload_bytes_handed();
            DrawStage::Item& it = g_gs_thread.draw_.next_item();
            g_item = g_gs_thread.draw_.made();
            it.kind = DrawStage::kPrim;
            it.writes = g_backend->memory_writes();
            if (p.type <= 6 || p.type == 9 || p.type == 10) note_target(p);
            it.reread = !host_font && note_reread(p);
            // (moved, not copied: the item's old vertex storage handed back to the GS for its next kick)
            const size_t before = it.storage();
            std::vector<gs::Vertex> spare = std::move(it.p.v);
            it.p = std::move(p);
            p.v = std::move(spare);
            g_gs_thread.draw_.count(before, it.storage());
            if (mem_stats_on()) mem_note_images(it.p);
            g_gs_thread.draw_.commit();
        } else if (g_backend != nullptr) {
            g_backend->draw(gs, p);
        } else {
            gs::raster(gs, p);
        }
    };
    auto submit = [&gs, dispatch](gs::Primitive& p) {
        g_prims += p.type == 3 && p.v.size() > 3 ? p.v.size() / 3 : 1;
        if (mrp::world_state_check() != 0) world_check_prim(p);
        if (g_stats_on) {
            Stat& st = g_stats[static_cast<uint32_t>(p.st.frame & 0x3fffffffu)];
            ++st.n;
            st.vu += p.vu;
            st.tex += p.tex != nullptr;
        }
        if (prim_dump_now()) {  // (testing) one vsync's primitives
            std::fprintf(stderr, "[prim] vs %llu type", (unsigned long long)kernel_vsyncs());
            std::fprintf(stderr, " %d prim %llx tex1 %llx fogcol %llx frame %llx tex0 %llx alpha %llx test %llx vu %d zbuf %llx", p.type,
                         (unsigned long long)p.st.prim, (unsigned long long)p.st.tex1, (unsigned long long)p.st.fogcol,
                         (unsigned long long)p.st.frame, p.tex ? (unsigned long long)p.st.tex0 : 0ull,
                         (unsigned long long)p.st.alpha, (unsigned long long)p.st.test, p.vu ? 1 : 0, (unsigned long long)p.st.zbuf);
            if (p.vu) std::fprintf(stderr, " mp %x", vu1::g_last_start);
            if (p.vu && p.type == 3 && p.v.size() == 3) {  // (testing, RAC2_VU1_BADCAP: a triangle with an edge across more than 2500 pixels)
                static int saved = 0;
                float e = 0;
                for (int i = 0; i < 3; ++i) e = std::max(e, std::abs(p.v[i].x - p.v[(i + 1) % 3].x) + std::abs(p.v[i].y - p.v[(i + 1) % 3].y));
                char path[64];
                std::snprintf(path, sizeof path, "badcap_%d.bin", saved);
                if (e > 2500 && saved < 8 && vu1::badcap_save(path)) {
                    ++saved;
                    std::fprintf(stderr, " [badcap %s]", path);
                }
            }
            for (const gs::Vertex& v : p.v)
                std::fprintf(stderr, " (%.0f,%.0f z %x rgba %02x%02x%02x%02x f %d uv %.0f,%.0f st %.2f,%.2f q %.3g)", v.x, v.y, v.z, v.r, v.g, v.b, v.a, v.fog, v.u, v.v, v.s, v.t, v.q);
            std::fprintf(stderr, "\n");
        }
        if (edge_line(p)) return;
        // The menu observers need the original glyph UVs. Replace only
        // after their work, and keep the host atlas out of GS re-decodes.
        std::optional<gs::Primitive> bitmap;
        const bool host_font = font_packet(gs, p, bitmap);
        if (bitmap) dispatch(*bitmap, false);
        dispatch(p, host_font);
    };
    gs.set_primitive_sink([submit](gs::Primitive& p) {
        if (!p.vu && p.type == 3 && (p.st.frame & 0x3f01ff) == 0x800f4 && list_active.load(std::memory_order_relaxed)) {
            gs::Primitive panel;
            switch (list_packet(p, panel)) {
            case ListPacket::Consume: return;
            case ListPacket::Draw: submit(panel); break;
            case ListPacket::Pass: break;
            }
        }
        submit(p);
    });
    mrp::chain_2d_install(gs);  // (the MRP's 2D: its own reader of the GIF data, mrp/chain_2d.h)
    if (g_backend != nullptr) {
        // (the drawing on its own thread: handed on, then waited for -- the local memory is read / written next)
        gs::set_store_image_hook([](uint32_t bp, uint32_t bw, uint32_t psm) {
            if (!g_gs_thread.split()) {
                g_backend->store(gs::gs_global(), bp, bw, psm);
                return;
            }
            upload_bytes_handed();
            // (a read of memory no target holds -- the depth the lens flares test, each frame --: the drawing writes nothing there, so
            // neither it nor the GPU is waited for; the game's read of it then waits for this thread alone, link.read below. It
            // waited for the drawing, the GPU too, each frame: 13 % of the game's thread on level 7)
            const uint64_t pos = gs::gs_global().reg(0x51), trx = gs::gs_global().reg(0x52);
            const auto [lo, hi] = gs::transfer_bytes(bp, bw, psm, static_cast<uint32_t>(pos & 0x7ff), static_cast<uint32_t>((pos >> 16) & 0x7ff),
                                                     static_cast<uint32_t>(trx & 0xfff), static_cast<uint32_t>((trx >> 32) & 0xfff));
            if (!in_target(lo, hi) && !g_download && hazard_item(g_dl_rows, lo, hi) == 0) {
                g_store_drawn.store(false, std::memory_order_release);
                return;
            }
            g_store_drawn.store(true, std::memory_order_release);
            DrawStage::Item& it = g_gs_thread.draw_.next_item();
            it.kind = DrawStage::kStore;
            it.drop();
            it.a[0] = bp, it.a[1] = bw, it.a[2] = psm;
            g_gs_thread.draw_.flush();
            xfer_wait_idle();
        });
        gs::set_upload_hook([](uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
            upload_bytes_handed();  // (the one before, if its data stopped short)
            const auto [mlo, mhi] = gs::transfer_bytes(bp, bw, psm, x, y, w, h);
            if (!g_gs_thread.split()) {
                g_backend->upload(gs::gs_global(), bp, bw, psm, x, y, w, h);
                g_upload_open = {true, {bp, bw, psm, x, y, w, h}, mlo, mhi};
                return;
            }
            const MemRange m = {mlo, mhi};
            const bool target = in_target(m.lo, m.hi);
            // (RAC2_RACE_CHECK) the transfer numbered, its pages marked on the way out: after a wait, nothing handed on reads them
            struct RaceMark {
                uint64_t q = 0;
                uint32_t a[7], lo, hi;
                ~RaceMark() {
                    if (q == 0) return;
                    for (uint32_t pg = lo / 8192; pg < std::min(512u, (hi + 8191) / 8192); ++pg) {
                        g_page_seq[pg].store(q, std::memory_order_relaxed);
                        std::memcpy(g_page_xfer[pg], a, sizeof a);
                    }
                }
            } race_mark{0, {bp, bw, psm, x, y, w, h}, mlo, mhi};
            if (gs::g_race_check != nullptr) race_mark.q = g_xfer_seq.fetch_add(1, std::memory_order_relaxed) + 1;
            for (Target& t : g_targets) {  // (its rows are the memory's again: no longer drawn, as the backend counts them)
                if (t.dhi <= t.dlo || m.hi <= t.dlo || m.lo >= t.dhi || m.hi <= t.lo || m.lo >= t.hi) continue;
                // (whole rows of pages, as the backend marks and reloads them: VkGs::upload, apply_pending -- level 22's textures
                // end inside a row its copy of the frame was drawn into, and that row's last bytes kept them "drawn")
                const uint32_t rb = std::max(1u, t.fbw) * 8192;
                const uint32_t lo = t.lo + (std::max(m.lo, t.lo) - t.lo) / rb * rb;
                const uint32_t hi = std::min(t.hi, t.lo + (std::min(m.hi, t.hi) - t.lo + rb - 1) / rb * rb);
                if (lo <= t.dlo && hi >= t.dhi) t.dlo = t.dhi = 0;
                else if (lo <= t.dlo) t.dlo = hi;
                else if (hi >= t.dhi) t.dhi = lo;
                ++g_gen;
            }
            // (testing, RAC2_WAIT_ALL) 1: every transfer waits for the drawing; 2: those into a target; 3: the others
            static const int wait_all = std::getenv("RAC2_WAIT_ALL") != nullptr ? std::atoi(std::getenv("RAC2_WAIT_ALL")) : 0;
            // (the drawing done up to some item: the marks before it forgotten; all of it: in step with the backend again)
            DrawStage& ds = g_gs_thread.draw_;
            if (const uint64_t done = ds.done(); done == ds.made()) drawing_idle();
            else drawing_done(done);
            const bool wait_idle = wait_all == 1 || (wait_all == 2 && target) || (wait_all == 3 && !target);
            // the last item handed on that may still read or write the memory rewritten: the transfer waits for it alone
            uint64_t need = hazard_item(g_reread, m.lo, m.hi);
            if (target) {
                if (g_download) need = std::max(need, g_download_item);
                need = std::max(need, hazard_item(g_dl_rows, m.lo, m.hi));
            }
            const bool wait = wait_idle || need > ds.done();
            // (testing, RAC2_XFER_WAIT_LOG=<n>) the first n transfers that wait: what they write and why
            static long wait_log = std::getenv("RAC2_XFER_WAIT_LOG") != nullptr ? std::atol(std::getenv("RAC2_XFER_WAIT_LOG")) : 0;
            if (wait && wait_log > 0) {
                --wait_log;
                std::fprintf(stderr, "[xfer-wait] bp %x bw %u psm %x at %u,%u %ux%u (bytes %x..%x)%s; item %llu (done %llu, made %llu), reread %d\n", bp, bw,
                             psm, x, y, w, h, m.lo, m.hi, target ? " into a target" : "", static_cast<unsigned long long>(need),
                             static_cast<unsigned long long>(ds.done()), static_cast<unsigned long long>(ds.made()),
                             hazard_item(g_reread, m.lo, m.hi) == need ? 1 : 0);
                std::fprintf(stderr, "[xfer-wait]   reread item %llu, download %d (item %llu), dl rows item %llu\n",
                             static_cast<unsigned long long>(hazard_item(g_reread, m.lo, m.hi)), g_download ? 1 : 0,
                             static_cast<unsigned long long>(g_download_item), static_cast<unsigned long long>(hazard_item(g_dl_rows, m.lo, m.hi)));
                for (const Target& t : g_targets)
                    if (t.lo < m.hi && t.hi > m.lo)
                        std::fprintf(stderr, "[xfer-wait]   target %06x..%06x fbw %u psm %x, drawn %06x..%06x\n", t.lo, t.hi, t.fbw, t.psm, t.dlo, t.dhi);
            }
            if (wait_idle) xfer_wait_idle();
            else if (wait) xfer_wait_item(need);
            // (into a target: handed on once its data are written, with its bytes -- upload_bytes_handed)
            if (target) g_upload_open = {true, {bp, bw, psm, x, y, w, h}, mlo, mhi};
        });
        gs::set_upload_done_hook([] { upload_bytes_handed(); });
        gs::set_tex_frame_hook(tex_frame);
    }
    HwGsLink link;
    link.finish_count = [] {
        g_gs_thread.drain();
        return gs::gs_global().finish_count();
    };
    link.read_pending = [] {
        g_gs_thread.drain(g_store_drawn.load(std::memory_order_acquire));
        return gs::gs_global().image_read_pending();
    };
    link.read = [](uint8_t* dst, uint32_t qwc) {
        g_gs_thread.drain(g_store_drawn.load(std::memory_order_acquire));
        std::lock_guard<std::mutex> lock(g_mem_mu);  // (the drawing may be writing other rows of the memory meanwhile)
        return gs::gs_global().read_image(dst, qwc);
    };
    hw_set_gs_link(link);
    hw_set_dma_sink(0, vif0_sink);
    hw_set_dma_sink(1, vif1_sink);
    hw_set_dma_sink(2, gif_sink);
    // the GS threads: with a GPU backend, unless a testing switch reads the primitives on the game thread
    const char* t = std::getenv("RAC2_GS_THREAD");
    if (g_backend != nullptr && (t == nullptr || std::atoi(t) != 0) && !g_stats_on && std::getenv("RAC2_PRIM_DUMP") == nullptr) {
        gs.set_gif_out([](const uint8_t* p, uint32_t qwc, bool vu, uint32_t start) {
            // (from the VU1 stage's thread, or the game thread's without it: the GS stage's one producer either way)
            g_gs_thread.gs_.put(vu ? Stage::kVuKick : Stage::kGif, p, qwc, start);
        });
        // (RAC2_VU1_HAND_VERIFY: the hand ports checked against the generated ones' kicks, none handed on as records)
        if ((mrp::tie_mode() == 1 || mrp::shrub_mode() == 1) && std::getenv("RAC2_VU1_HAND_VERIFY") == nullptr) mrp::g_tie_sink = tie_put;
        if (mrp::tfrag_mode() == 1 && std::getenv("RAC2_VU1_HAND_VERIFY") == nullptr) mrp::g_tfrag_sink = tfrag_put;
        if (mrp::fx_particles_mode() != 0 && std::getenv("RAC2_VU1_HAND_VERIFY") == nullptr) mrp::g_particle_sink = particles_put;
        if ((mrp::moby_draw_mode() == 1 || mrp::moby_draw_mode() == 3) && std::getenv("RAC2_VU1_HAND_VERIFY") == nullptr) mrp::g_moby_sink = moby_put, mrp::g_moby_batch = moby_batch, mrp::g_moby_fill_later = true;
        mrp::asset_check_start();  // (testing, RAC2_MRP_ASSET_CHECK)
        hw_set_vif1_chain_hook(vif1_chain);  // (the mobys' and the world's instances straight from the chain: mrp/moby_direct.h, world_direct.h)
        const char* dt = std::getenv("RAC2_DRAW_THREAD");
        g_gs_thread.start(std::atoi(t != nullptr ? t : "2") >= 2, dt == nullptr || std::atoi(dt) != 0);
        if (g_gs_thread.vu() && mrp::g_moby_sink != nullptr && mrp::moby_native_on() && mrp::moby_direct_on())
            mrp::moby_direct_install_put(moby_direct_put);
        if (g_gs_thread.vu() && mrp::world_direct_mode() != 0) {  // (the world's instances straight from the chain: mrp/world_direct.h)
            mrp::WorldDirectLink wl;
            wl.tie = direct_tie;
            wl.key = direct_key;
            wl.shrub = direct_shrub;
            wl.shadow = direct_shadow;
            wl.shadow_mark = direct_shadow_mark;
            wl.tie_skip = direct_tie_skip;
            wl.shrub_skip = direct_shrub_skip;
            wl.tie_snap = direct_tie_snap;
            wl.tie_learn = direct_tie_learn;
            mrp::world_direct_install(wl);
            mrp::TfragDirectLink tl;
            tl.begin = direct_tfrag_begin;
            tl.record = direct_tfrag_record;
            tl.sync = direct_tfrag_sync;
            tl.record_raw = direct_tfrag_record_raw;
            tl.raw = direct_tfrag_raw;
            mrp::tfrag_direct_install(tl);
            if (mrp::tfrag_direct_shadow()) std::atexit(tfrag_shadow_report);
        }
        std::atexit(gpu_stop);
    }
}

// (RAC2_PASS_STATS) the time per VU1 program, per vsync, its heaviest first
void pass_report() {
    if (g_pass_vsyncs == 0) return;
    struct Row {
        uint32_t prog;
        double vu, gs, draw;
    };
    std::vector<Row> rows;
    const double per = 1e-6 / static_cast<double>(g_pass_vsyncs);  // (ms per vsync)
    double tvu = 0, tgs = 0, tdr = 0;
    for (uint32_t i = 0; i < vu1::kStatProgs; ++i) {
        const PassStat& ps = g_pass[i];
        const double vu = static_cast<double>(vu1::g_prog_ns[i]) * per, gs = static_cast<double>(ps.gs_ns) * per, dr = static_cast<double>(ps.draw_ns) * per;
        if (vu + gs + dr == 0 && ps.prims == 0) continue;
        rows.push_back({i, vu, gs, dr});
        tvu += vu, tgs += gs, tdr += dr;
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.gs + a.draw > b.gs + b.draw; });
    std::fprintf(stderr, "[pass] %llu vsyncs; ms per vsync: VU1 %.2f, %s %.2f, drawing %.2f\n", (unsigned long long)g_pass_vsyncs, tvu, prof::lane_name(prof::kLaneGs), tgs, tdr);
    for (const auto& [name, g] : {std::pair<const char*, const GifStat&>{"textures (IMAGE)", g_gif_image}, {"HUD elements", g_gif_hud},
                                   {"sprites (copies, 2D)", g_gif_sprite}, {"the rest", g_gif_rest}})
        std::fprintf(stderr, "[pass] EE GIF path, %-16s GS %.2f ms, %.0f packets, %.0f quadwords a vsync\n", name,
                     static_cast<double>(g.ns) * per, static_cast<double>(g.packets) / g_pass_vsyncs, static_cast<double>(g.qw) / g_pass_vsyncs);
    for (const auto& [name, g] : {std::pair<const char*, const GifStat&>{"mobys", g_rec_moby}, {"ties and shrubs", g_rec_tie}})
        std::fprintf(stderr, "[pass] records, %-15s GS %.2f ms, %.0f records, %.0f groups a vsync\n", name, static_cast<double>(g.ns) * per,
                     static_cast<double>(g.packets) / g_pass_vsyncs, static_cast<double>(g.qw) / g_pass_vsyncs);
    for (const auto& [name, g] : {std::pair<const char*, const GifStat&>{"mobys", g_draw_moby}, {"ties and shrubs", g_draw_tie}})
        std::fprintf(stderr, "[pass] records, %-15s drawing %.2f ms, %.0f primitives a vsync\n", name, static_cast<double>(g.ns) * per,
                     static_cast<double>(g.packets) / g_pass_vsyncs);
    std::fprintf(stderr, "[pass] %-28s %7s %7s %7s %9s %11s %8s\n", "program", "VU1", "GS", "draw", "prims/vs", "pixels/vs", "runs/vs");
    for (const Row& r : rows) {
        const PassStat& ps = g_pass[r.prog];
        std::fprintf(stderr, "[pass] %-28s %7.2f %7.2f %7.2f %9.0f %11.0f %8.1f\n", vu1::program_name(r.prog), r.vu, r.gs, r.draw,
                     static_cast<double>(ps.prims) / g_pass_vsyncs, static_cast<double>(ps.pixels) / g_pass_vsyncs,
                     static_cast<double>(vu1::g_prog_runs[r.prog]) / g_pass_vsyncs);
    }
}

void gpu_stop() {
    g_gs_thread.stop();
    gs::set_menu_observer(nullptr);
    list_end_frame();
    list_publish(nullptr);
    menu_content_stop();
    mrp::g_tie_sink = nullptr;
    mrp::g_particle_sink = nullptr;
    mrp::g_tfrag_sink = nullptr;
    mrp::g_moby_sink = nullptr;
    mrp::g_moby_batch = nullptr;
    gs::gs_global().set_gif_out(nullptr);
    if (g_pass_on.exchange(false)) pass_report();
    mrp::moby_native_report();
}

void gpu_drain() { g_gs_thread.drain(false); }

uint64_t gpu_primitives() { return g_prims; }

uint64_t gpu_vsyncs_published() { return g_published.load(std::memory_order_acquire); }

void gpu_set_backend(gs::Backend* backend) { g_backend = backend; }

bool gpu_vsync_drawn_async(void (*fn)(void*), void* arg) {
    if (!g_gs_thread.on() || gs_depth() < 2) return false;
    g_drawn_arg.store(arg, std::memory_order_release);
    g_drawn_fn.store(fn, std::memory_order_release);
    return true;
}
bool gpu_vsync(std::vector<uint32_t>& rgba, int& w, int& h) {
    gs::Pcrtc c;
    c.pmode = hw_gs_priv(0x00);
    c.smode2 = hw_gs_priv(0x20);
    c.dispfb1 = hw_gs_priv(0x70);
    c.display1 = hw_gs_priv(0x80);
    c.dispfb2 = hw_gs_priv(0x90);
    c.display2 = hw_gs_priv(0xa0);
    c.bgcolor = hw_gs_priv(0xe0);
    bool on = false;
    mrp::sky_vsync();
    mrp::world_chain_vsync();
    mrp::fx_vsync();
    mrp::d2_vsync();
    mem_stats_vsync(kernel_vsyncs());
    if (!g_gs_thread.on()) {
        gs::gs_global().squeeze_frame();
        list_end_frame();
        menu_content_end();
    }
    if (g_gs_thread.on()) g_gs_thread.vsync(c);
    else if (g_backend != nullptr) draw_vsync(gs::gs_global(), c, menu_scene_take());
    else {
        on = gs::read_display(gs::gs_global(), c, rgba, w, h);
        if (const auto capture = menu_scene_take(); capture && on) {
            rac::gs::TexImage image;
            image.w = w;
            image.h = h;
            image.px = rgba;
            menu_scene_publish(capture, std::move(image));
        }
    }
    gs::g_xfer_trace = prim_dump_at(kernel_vsyncs() + 1);
    static const char* dir = std::getenv("RAC2_DUMP_FRAMES");
    static const int every = std::getenv("RAC2_DUMP_EVERY") != nullptr ? std::max(1, std::atoi(std::getenv("RAC2_DUMP_EVERY"))) : 60;
    const uint64_t vs = kernel_vsyncs();
    if (g_pass_from >= 0 && vs >= static_cast<uint64_t>(g_pass_from)) {
        if (!g_pass_on.exchange(true)) {
            std::fill(std::begin(vu1::g_prog_ns), std::end(vu1::g_prog_ns), 0);
            std::fill(std::begin(vu1::g_prog_runs), std::end(vu1::g_prog_runs), 0);
        }
        ++g_pass_vsyncs;
    }
    if (g_stats_on && vs % 60 == 0) {
        std::fprintf(stderr, "[gpu] vsync %llu:", static_cast<unsigned long long>(vs));
        for (const auto& [frame, st] : g_stats)
            std::fprintf(stderr, " frame %08x: %llu (vu %llu, tex %llu)", frame, (unsigned long long)st.n, (unsigned long long)st.vu, (unsigned long long)st.tex);
        std::fprintf(stderr, "\n");
    }
    g_stats.clear();
    if (dir != nullptr && vs % static_cast<uint64_t>(every) == 0) {
        if (g_backend != nullptr) {  // (the GPU's frames read back into the local memory first)
            g_gs_thread.drain();
            g_backend->sync_all(gs::gs_global());
            on = gs::read_display(gs::gs_global(), c, rgba, w, h);
        }
        std::fprintf(stderr, "[gpu] vsync %llu: %llu primitives; pmode %llx smode2 %llx dispfb1 %llx display1 %llx dispfb2 %llx display2 %llx\n",
                     static_cast<unsigned long long>(vs), static_cast<unsigned long long>(g_prims), (unsigned long long)c.pmode,
                     (unsigned long long)c.smode2, (unsigned long long)c.dispfb1, (unsigned long long)c.display1, (unsigned long long)c.dispfb2,
                     (unsigned long long)c.display2);
        if (on) {
            const std::string path = std::string(dir) + "/frame_" + std::to_string(vs) + ".ppm";
            if (FILE* f = std::fopen(path.c_str(), "wb")) {
                std::fprintf(f, "P6\n%d %d\n255\n", w, h);
                for (uint32_t px : rgba) {
                    const unsigned char rgb[3] = {static_cast<unsigned char>(px), static_cast<unsigned char>(px >> 8), static_cast<unsigned char>(px >> 16)};
                    std::fwrite(rgb, 1, 3, f);
                }
                std::fclose(f);
            }
        }
    }
    return on;
}

}  // namespace rac2::rc
