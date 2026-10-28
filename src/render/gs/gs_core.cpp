// The GS on the GPU's core (gs_device.h): the replica's primitives drawn into images that stand for the frames of the GS's
// local memory, with the semantics of runtime/gs/gs_raster.cpp (the reference) where the GPU can follow them. The device
// (one per graphics API) records what this decides.
//   - A frame (FRAME's FBP / FBW) is a render target: an RGBA8 image FBW x 64 pixels wide, kRtRows high, times the
//     scale; its rows in use (the drawn ones) give the local memory it covers. A ZBUF base is a D32 image (Z / 2^32).
//   - A texture inside a render target (render to texture, the frame read back by a sprite) is read from a copy of the
//     target's image; any other texture is the replica's decode (Gs::texture_at_kick), uploaded once per decode.
//   - The local memory is kept in step: an upload into a target's memory is drawn into its image before the next use, a
//     read of a target's memory (the GS -> EE transfer, a texture of another format) first downloads the image.
//   - The blend equation: the shader computes the source half (A / B / D's Cs terms, C known: As or FIX), the fixed
//     function the destination half (C from SRC1's alpha, the blend constant or the destination alpha).
// Left out: DATE and C = Ad on non-CT32 frames (C = Ad approximated there), COLCLAMP off, FBMSK bits other than whole bytes, the 16-bit
// formats' precision. Without the target's pixel read (GsCaps::fetch): DATE, C = Ad.
//   - AFAIL's two halves: each drawn for the whole batch, the batch broken where its primitives cover a pixel twice (see cover);
//     a primitive whose alpha (the vertices', the texture's) passes or fails the test throughout is one half only.
#include "render/gs/gs_core.h"

#include "profiler/host_profiler.h"

#include <runtime/gs/gs_raster.h>
#include <runtime/mrp/tie_mrp.h>

#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>

namespace rac2::render {
namespace {

constexpr int kSlots = kGsSlots;
constexpr int kPresent = 3;             // the published pictures' ring
constexpr std::uint32_t kRtRows = 1024;  // a render target's rows (GS pixels)
constexpr int kMaxScale = 5;            // the resolution's largest multiple (5: 3200 x 2240, 4K's rows covered)
constexpr std::uint64_t kChunk = 4u << 20;
enum : std::uint32_t { CT32 = 0, CT24 = 1, CT16 = 2, CT16S = 0xa, Z32 = 0x30, Z24 = 0x31, Z16 = 0x32, Z16S = 0x3a };

std::uint32_t bits(std::uint64_t v, int lo, int n) { return static_cast<std::uint32_t>((v >> lo) & ((1ull << n) - 1)); }
bool is32(std::uint32_t psm) { return psm == CT32 || psm == CT24 || psm == Z32 || psm == Z24; }
bool is16(std::uint32_t psm) { return psm == CT16 || psm == CT16S || psm == Z16 || psm == Z16S; }

// A frame of the local memory held by the GPU
struct Rt {
    std::uint32_t fbp = 0;  // block
    std::uint32_t fbw = 0;  // x 64 pixels
    std::uint32_t psm = 0;
    std::uint32_t rows = 0;  // in use (a whole number of pages)
    GsImage* color = nullptr;
    GsImage* copy = nullptr;
    bool copy_valid = false;  // `copy` holds what `color` does, but in the `dirty` rectangles
    std::vector<std::array<int, 4>> dirty;  // drawn since the copy: x0, y0, x1, y1 (GS pixels, exclusive ends)
    void add_dirty(int x0, int y0, int x1, int y1) {
        if (!copy_valid) return;
        for (auto& d : dirty) {
            if (x0 >= d[0] && y0 >= d[1] && x1 <= d[2] && y1 <= d[3]) return;  // inside one already
            // (a neighbour of the same height / width: one rectangle -- the strips of a full-screen pass)
            if (y0 == d[1] && y1 == d[3] && x0 <= d[2] && x1 >= d[0]) { d[0] = std::min(d[0], x0); d[2] = std::max(d[2], x1); return; }
            if (x0 == d[0] && x1 == d[2] && y0 <= d[3] && y1 >= d[1]) { d[1] = std::min(d[1], y0); d[3] = std::max(d[3], y1); return; }
        }
        if (dirty.size() >= 32) {  // too many: their bounding box
            std::array<int, 4> b = {x0, y0, x1, y1};
            for (auto& d : dirty) b = {std::min(b[0], d[0]), std::min(b[1], d[1]), std::max(b[2], d[2]), std::max(b[3], d[3])};
            dirty.assign(1, b);
            return;
        }
        dirty.push_back({x0, y0, x1, y1});
    }
    bool dirty_in(int x0, int y0, int x1, int y1) const {
        for (const auto& d : dirty)
            if (x0 < d[2] && x1 > d[0] && y0 < d[3] && y1 > d[1]) return true;
        return false;
    }
    bool gpu_dirty = false;   // drawn since the local memory last got its pixels
    std::uint32_t gd_lo = 0, gd_hi = 0;  // the rows drawn since then (gpu_dirty: gd_hi > gd_lo)
    std::uint32_t pend_lo = 0, pend_hi = 0;  // rows whose pixels the local memory holds newer (an upload)
    std::uint32_t page_rows() const { return is16(psm) ? 64 : 32; }
    std::uint32_t lo() const { return fbp * 256; }
    std::uint32_t hi() const { return fbp * 256 + rows / page_rows() * std::max(1u, fbw) * 8192; }
};

struct TexEntry {
    GsImage* img = nullptr;
    std::uint64_t last = 0;  // the serial of the last submission that used it
    bool dead = false;       // replaced by a newer decode: freed once the GPU is done with it
};

class GsCore final : public GsRenderer {
public:
    explicit GsCore(std::unique_ptr<GsDevice> dev) : dev_(std::move(dev)) {}
    ~GsCore() override;
    bool init(std::string& error);

    void draw(gs::Gs& gs, const gs::Primitive& p) override;
    void upload(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w,
                std::uint32_t h) override;
    void store(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm) override;
    void sync_all(gs::Gs& gs) override {
        for (auto& rt : rts_)
            if (rt->gpu_dirty) download(gs, *rt);
    }
    void vsync(gs::Gs& gs, const gs::Pcrtc& crtc) override;
    bool picture(GpuPicture& out) override;
    void set_scale(int n) override { want_scale_.store(std::clamp(n, 1, kMaxScale)); }
    void set_memory_lock(std::mutex* m) override { mem_mu_ = m; }
    std::uint32_t memory_writes() const override { return mem_writes_.load(std::memory_order_acquire); }
    void pending_uploads(std::vector<std::pair<std::uint32_t, std::uint32_t>>& out) const override {
        out.clear();
        for (const auto& r : rts_) {
            const std::uint32_t y1 = std::min(r->pend_hi, r->rows);
            if (y1 <= r->pend_lo) continue;
            const std::uint32_t row_bytes = std::max(1u, r->fbw) * 8192, pr = r->page_rows();
            out.emplace_back(r->lo() + r->pend_lo / pr * row_bytes, r->lo() + (y1 + pr - 1) / pr * row_bytes);
        }
    }

private:
    struct Slot {
        bool submitted = false;
        std::uint64_t serial = 0;
        std::vector<GsBuffer*> verts, stage;
        std::size_t vi = 0, si = 0;
        std::uint64_t voff = 0, soff = 0;
        std::vector<GsImage*> trash;
        // (the MRP's ties) the instances' records drawn from this slot (tie.vert's), the last written; (testing) the check buffer
        // and the vertices expected there
        GsBuffer* tie_inst = nullptr;
        GsBuffer* tie_chk = nullptr;
        std::uint64_t tie_off = 0;
        std::uint64_t tie_serial = 0;
        std::uint32_t tie_index = 0;
        std::vector<gs::Vertex> tie_expect;
    };
    struct Present {
        GsImage* img = nullptr;
    };

    void destroy_image(GsImage*& im) {
        if (im != nullptr) dev_->destroy(im);
        im = nullptr;
    }
    void destroy_buffer(GsBuffer*& b) {
        if (b != nullptr) dev_->destroy(b);
        b = nullptr;
    }
    void trash(GsImage*& im);

    void begin_slot();
    void submit_slot();
    void flush_wait();
    // `bytes` of staging memory in the current slot (its buffer and offset)
    std::uint8_t* stage(std::uint64_t bytes, GsBuffer*& buf, std::uint64_t& off);

    Rt* rt_at(std::uint32_t addr);
    bool t8_inside(const Rt& rt, std::uint32_t tbp, std::uint32_t tbw, int tw, int th) const;
    bool tex_drawn(gs::Gs& gs, Rt& rt, std::uint32_t tbp, std::uint32_t tbw, std::uint32_t tpsm, int tw, int th);
    Rt* target(gs::Gs& gs, std::uint32_t fbp, std::uint32_t fbw, std::uint32_t psm, std::uint32_t rows);
    void drop_rt(gs::Gs& gs, std::size_t i);
    GsImage* depth_for(std::uint32_t zbp, std::uint32_t w, std::uint32_t h);
    void apply_pending(gs::Gs& gs, Rt& rt);
    void refresh_copy(gs::Gs& gs, Rt& rt, int x0, int y0, int x1, int y1);
    void download(gs::Gs& gs, Rt& rt, std::uint32_t y0 = 0, std::uint32_t y1 = 0xffffffffu);  // rows [y0, y1): whole pages
    GsImage* texture(const gs::TexImage& t);
    GsImage* mip_atlas(const gs::Primitive& p, std::uint32_t& w, std::uint32_t& h);
    GsImage* new_texture(std::uint64_t key, std::uint32_t w, std::uint32_t h, const std::uint32_t* px);

    void set_target(Rt* rt, GsImage* depth);
    void ensure_rendering();
    void end_rendering();
    void flush_batch();
    bool cover(int type, const gs::Vertex* pv, std::size_t nv, int cx0, int cy0, int cx1, int cy1, int zmode, bool mark);
    void draw_split(gs::Gs& gs, const gs::Primitive& p);
    // (testing, RAC2_RACE_CHECK) a target's rows / a texture's bytes (and CLUT) handed to gs::g_race_check
    static void race_rows(const Rt& rt, std::uint32_t y0, std::uint32_t y1, bool write, const char* what) {
        const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
        gs::g_race_check(rt.lo() + y0 / pr * row_bytes, rt.lo() + (y1 + pr - 1) / pr * row_bytes, write, what);
    }
    static void race_tex(std::uint64_t tex0, const char* what) {
        const std::uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6), tpsm = bits(tex0, 20, 6);
        const std::uint32_t tw = 1u << std::min(10u, bits(tex0, 26, 4)), th = 1u << std::min(10u, bits(tex0, 30, 4));
        const std::uint32_t bpp8 = tpsm <= 0x01 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c ? 8 : tpsm == 0x13 ? 2 : tpsm == 0x14 ? 1 : 4;
        const std::uint32_t lo = tbp * 256;
        gs::g_race_check(lo, lo + std::max(tbw * 64, tw) * th * bpp8 / 2 + 8192, false, what);
        if (tpsm == 0x13 || tpsm == 0x14 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c)
            gs::g_race_check(bits(tex0, 37, 14) * 256, bits(tex0, 37, 14) * 256 + 1024, false, "redecode clut");
    }
    // (the MRP's ties) a primitive of type 9 drawn from its triangles made here; the template's vertices in tie_tpl_ (its first
    // quadword, UINT32_MAX: no room); the instance's record in the slot's buffer (UINT32_MAX: no room)
    void draw_tie_cpu(gs::Gs& gs, const gs::Primitive& p);
    std::uint32_t tie_base(const mrp::TieTemplate& t);
    std::uint32_t tie_record(const mrp::TieDraw& d, std::uint32_t base);
    void tie_check(Slot& s);
    bool tie_gpu_ = false;
    const bool tie_verify_ = std::getenv("RAC2_MRP_TIE_VERIFY") != nullptr;  // (testing: the shader's vertices against the CPU's)
    GsBuffer* tie_tpl_ = nullptr;
    std::uint64_t tie_tpl_off_ = 0;
    std::unordered_map<const void*, std::uint32_t> tie_bases_;
    std::uint64_t st_tie_why_[4] = {};  // (the type 9 primitives made triangles here: texture from a target, no room, cover, no record)
    std::uint64_t st_tie_cov_ = 0;  // (of those by tie.vert: with the coverage)
    std::uint64_t st_tie_gpu_ = 0, st_tie_cpu_ = 0, st_tie_checked_ = 0, st_tie_bad_ = 0;
    gs::Primitive one_;  // (draw_split: one triangle of a run)
    // (the last check's row spans, when it found no pixel covered: the mark that follows it in draw takes them)
    struct CovSpan {
        int y, xs, xe;
        double zr, zx;
    };
    std::vector<CovSpan> cov_spans_;
    bool cov_spans_ok_ = false;
    int cov_spans_y0_ = 0, cov_spans_y1_ = -1;
    std::uint32_t alpha_range(const gs::TexImage& t);
    void record(const GsDrawKey& k, const GsBuffer* buf, std::uint32_t first, std::uint32_t count);
    GsVertex* add(const GsDrawKey& k1, const GsDrawKey* k2, std::uint32_t n) { return static_cast<GsVertex*>(add_units(k1, k2, n, sizeof(GsVertex))); }
    // n vertices of `unit` bytes each (a GsVertex, or a tie's reference: tie_unit())
    void* add_units(const GsDrawKey& k1, const GsDrawKey* k2, std::uint32_t n, std::uint32_t unit);
    std::uint32_t tie_unit() const { return tie_verify_ ? 12u : 8u; }
    Present* present_target(std::uint32_t w, std::uint32_t h);
    void publish(Present* p, std::uint32_t w, std::uint32_t h);

    std::unique_ptr<GsDevice> dev_;
    GsCaps caps_;
    const char* tag_ = "gs";
    int scale_ = 1;
    // (the drawing on its own thread) the local memory's lock (rc_gpu.cpp), held around what reads or writes it here
    std::mutex* mem_mu_ = nullptr;
    std::atomic<std::uint32_t> mem_writes_{0};
    struct MemLock {
        std::mutex* m;
        explicit MemLock(std::mutex* mu) : m(mu) { if (m != nullptr) m->lock(); }
        ~MemLock() { if (m != nullptr) m->unlock(); }
        MemLock(const MemLock&) = delete;
        MemLock& operator=(const MemLock&) = delete;
    };
    std::atomic<int> want_scale_{0};  // (set_scale's, for the next vsync: 0 none)
    void rescale(gs::Gs& gs, int n);

    // (the last texture looked up: the next primitive's mostly; until reclaim_textures frees it)
    std::uint64_t tex_last_id_ = 0;
    TexEntry* tex_last_ = nullptr;
    GsImage* dummy_ = nullptr;

    std::array<Slot, kSlots> slots_{};
    int slot_i_ = 0;
    std::uint64_t serial_ = 0, completed_ = 0;

    std::vector<std::unique_ptr<Rt>> rts_;
    std::map<std::uint32_t, GsImage*> depths_;
    std::unordered_map<std::uint64_t, TexEntry> texs_;
    std::vector<std::uint64_t> dead_;                                  // texs_ entries replaced, not yet freed
    std::unordered_map<std::uint32_t, std::vector<GsImage*>> tex_pool_;  // freed texture images by size, for reuse
    std::size_t tex_pooled_ = 0;
    void reclaim_textures(bool all_old);
    void free_texture(GsImage*& im);
    GsBuffer* readback_ = nullptr;

    Rt* cur_rt_ = nullptr;
    GsImage* cur_depth_ = nullptr;
    bool rendering_ = false;
    // the batch: primitives with the same state, drawn with one call (two: AFAIL's other half)
    bool batch_open_ = false;
    GsDrawKey bk1_{}, bk2_{};
    bool b_two_ = false;
    const bool two_exact_ = std::getenv("RAC2_TWO_EXACT") != nullptr;  // (testing: AFAIL's halves primitive by primitive)
    // the pixels the batch's primitives cover (AFAIL's halves: see cover), a bit each, kCovWords words a row; its rows marked
    static constexpr std::uint32_t kCovWords = 32;
    std::vector<std::uint64_t> cov_ = std::vector<std::uint64_t>(kCovWords * kRtRows);
    std::vector<double> cov_z_ = std::vector<double>(kCovWords * 64 * kRtRows);  // (a covered pixel's: the frontmost Z)
    int cov_y0_ = INT32_MAX, cov_y1_ = -1;
    std::uint64_t st_two_breaks_ = 0, st_two_one_ = 0;
    std::unordered_map<std::uint64_t, std::uint32_t> arange_;  // a decode's (TexImage id) alpha: lowest | highest << 8
    GsBuffer* b_buf_ = nullptr;
    std::uint32_t b_first_ = 0, b_count_ = 0, b_unit_ = 0;
    std::vector<std::array<std::uint32_t, 256>> pals_;  // the CLUTs this slot pushes
    std::array<std::uint32_t, 256> t8_pal_{};                 // the last T8 CLUT read (draw), for its key:
    std::array<std::uint64_t, 3> t8_pal_key_ = {~0ull, 0, 0};  // the local memory's generation, CBP / CPSM, TEXA
    bool pal_ok_ = false;  // a CLUT can be pushed

    std::vector<std::unique_ptr<Present>> present_;  // the ring (and older sizes' images, never freed: few)
    std::array<Present*, kPresent> ring_{};
    std::uint32_t ring_w_ = 0, ring_h_ = 0;
    int ring_next_ = 0;
    std::mutex pic_m_;
    GpuPicture latest_{};

    // stats (RAC2_GPU_STATS; RAC2_CORE_STATS: these only, the GS stages' threads kept)
    bool stats_ = std::getenv("RAC2_GPU_STATS") != nullptr || std::getenv("RAC2_CORE_STATS") != nullptr;
    bool no_rt16_ = std::getenv("RAC2_NO_RT16_TEX") != nullptr;  // (testing) 16-bit textures inside 16-bit frames downloaded
    std::uint64_t st_fence_us_ = 0, st_lock_us_ = 0;  // (stats) the game thread's waits on the GPU
    std::uint64_t st_break_[9] = {};
    std::uint64_t st_prims_ = 0, st_draws_ = 0, st_tex_up_ = 0, st_copies_ = 0, st_fetches_ = 0, st_t8_ = 0, st_downloads_ = 0, st_rows_up_ = 0;
    std::uint64_t vsyncs_ = 0;
    bool warned_ad_ = false, warned_date_ = false;
};

GsCore::~GsCore() {
    if (dev_ == nullptr) return;
    dev_->wait_idle();
    for (Slot& s : slots_) {
        destroy_buffer(s.tie_inst);
        destroy_buffer(s.tie_chk);
        for (GsBuffer*& b : s.verts) destroy_buffer(b);
        for (GsBuffer*& b : s.stage) destroy_buffer(b);
        for (GsImage*& im : s.trash) destroy_image(im);
    }
    for (auto& rt : rts_) {
        destroy_image(rt->color);
        destroy_image(rt->copy);
    }
    for (auto& [k, im] : depths_) destroy_image(im);
    for (auto& [k, t] : texs_) destroy_image(t.img);
    for (auto& [k, v] : tex_pool_)
        for (GsImage*& im : v) destroy_image(im);
    for (auto& p : present_) destroy_image(p->img);
    destroy_image(dummy_);
    destroy_buffer(readback_);
    destroy_buffer(tie_tpl_);
}

// A texture image the GPU is done with: kept for the next texture of its size (up to a limit), or destroyed.
void GsCore::free_texture(GsImage*& im) {
    if (tex_pooled_ < 512 && im != nullptr) {
        tex_pool_[im->w << 16 | im->h].push_back(im);
        ++tex_pooled_;
        im = nullptr;
    } else {
        destroy_image(im);
    }
}

// The replaced textures the GPU is done with freed; with `all_old`, also those unused for a while.
void GsCore::reclaim_textures(bool all_old) {
    std::size_t keep = 0;
    for (std::uint64_t id : dead_) {
        auto it = texs_.find(id);
        if (it == texs_.end() || !it->second.dead) continue;
        if (it->second.last <= completed_) {
            free_texture(it->second.img);
            tex_last_ = nullptr;
            texs_.erase(it);
        } else {
            dead_[keep++] = id;
        }
    }
    dead_.resize(keep);
    if (!all_old) return;
    for (auto it = texs_.begin(); it != texs_.end();) {
        if (!it->second.dead && it->second.last + 240 < serial_ && it->second.last <= completed_) {
            free_texture(it->second.img);
            tex_last_ = nullptr;
            it = texs_.erase(it);
        } else {
            ++it;
        }
    }
}

// (destroyed when the current slot's commands are done)
void GsCore::trash(GsImage*& im) {
    if (im != nullptr) slots_[slot_i_].trash.push_back(im);
    im = nullptr;
}

bool GsCore::init(std::string& error) {
    if (const char* s = std::getenv("RAC2_SCALE")) scale_ = std::clamp(std::atoi(s), 1, kMaxScale);
    // (the MRP's ties) tie.vert, its buffers; RAC2_MRP_TIE_GPU=0: their triangles made here
    const char* e = std::getenv("RAC2_MRP_TIE_GPU");
    tie_gpu_ = e == nullptr || std::atoi(e) != 0;
    if (!dev_->init(tie_gpu_, tie_verify_, error)) return false;
    caps_ = dev_->caps();
    tag_ = dev_->tag();
    pal_ok_ = caps_.palette;
    {
        if (tie_gpu_ && (!caps_.tie || (tie_tpl_ = dev_->make_buffer(GsBufferKind::Storage, 32ull << 20)) == nullptr)) tie_gpu_ = false;
        for (int i = 0; i < kSlots && tie_gpu_; ++i) {
            Slot& s = slots_[i];
            // (the moby chunks' records, RAC2_MRP_MOBY_DRAW=1 or 3: room for them too)
            s.tie_inst = dev_->make_buffer(GsBufferKind::Storage,
                                         (mrp::moby_draw_mode() == 1 || mrp::moby_draw_mode() == 3 ? 24ull : 8ull) << 20);
            s.tie_chk = dev_->make_buffer(GsBufferKind::Storage, tie_verify_ ? (64ull << 20) : 256);
            if (s.tie_inst == nullptr || s.tie_chk == nullptr || !dev_->set_tie_buffers(i, tie_tpl_, s.tie_inst, s.tie_chk)) tie_gpu_ = false;
        }
        dev_->use_tie(tie_gpu_);
        std::fprintf(stderr, "[%s] the ties' vertices: %s%s\n", tag_, tie_gpu_ ? "the GPU's (tie.vert)" : "made on the CPU",
                     tie_gpu_ && tie_verify_ ? ", checked" : "");
    }
    readback_ = dev_->make_buffer(GsBufferKind::Readback, 64ull * 63 * kRtRows * 4);  // (the widest frame: FBW 63)
    if (readback_ == nullptr) {
        error = "GS: the readback buffer";
        return false;
    }
    dummy_ = dev_->make_image(GsImageKind::Texture, 1, 1);
    if (dummy_ == nullptr) {
        error = "GS: the dummy texture";
        return false;
    }
    begin_slot();
    dev_->clear_texture(dummy_);
    std::fprintf(stderr, "[%s] the GS on the GPU, scale %d\n", tag_, scale_);
    return true;
}

// ---- command buffers ----

void GsCore::begin_slot() {
    Slot& s = slots_[slot_i_];
    if (s.submitted) {
        const auto t0 = std::chrono::steady_clock::now();
        {
            RAC2_PROF_ZONE(kDrawFenceWait);
            dev_->wait_slot(slot_i_);
        }
        st_fence_us_ += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
        s.submitted = false;
        completed_ = std::max(completed_, s.serial);
    }
    for (GsImage*& im : s.trash) destroy_image(im);
    s.trash.clear();
    if (tie_verify_) tie_check(s);
    s.tie_off = 0;
    s.tie_serial = 0;
    dev_->begin_slot(slot_i_);
    s.vi = s.si = 0;
    s.voff = s.soff = 0;
    s.serial = ++serial_;
    pals_.clear();
}

void GsCore::submit_slot() {
    flush_batch();
    end_rendering();
    st_lock_us_ += dev_->submit_slot(slot_i_);
    slots_[slot_i_].submitted = true;
}

// Everything recorded so far done on the GPU; the same slot begun again.
void GsCore::flush_wait() {
    submit_slot();
    begin_slot();
}

std::uint8_t* GsCore::stage(std::uint64_t bytes, GsBuffer*& buf, std::uint64_t& off) {
    Slot& s = slots_[slot_i_];
    bytes = (bytes + 15) & ~std::uint64_t{15};
    while (s.si < s.stage.size() && s.soff + bytes > s.stage[s.si]->size) {
        ++s.si;
        s.soff = 0;
    }
    if (s.si == s.stage.size()) {
        GsBuffer* b = dev_->make_buffer(GsBufferKind::Staging, std::max(kChunk * 4, bytes));
        if (b == nullptr) return nullptr;
        s.stage.push_back(b);
        s.soff = 0;
    }
    buf = s.stage[s.si];
    off = s.soff;
    s.soff += bytes;
    return s.stage[s.si]->ptr + off;
}

// ---- render targets ----

// A T8 texture's pages all inside the target's rows (rows past it are other memory)
bool GsCore::t8_inside(const Rt& rt, std::uint32_t tbp, std::uint32_t tbw, int tw, int th) const {
    const std::uint32_t rel = tbp - rt.fbp, ppr8 = std::max(1u, tbw / 2), fbw = std::max(1u, rt.fbw), page_h = rt.page_rows();
    const std::uint32_t pages = ((static_cast<std::uint32_t>(th) + 63) / 64 - 1) * ppr8 + (static_cast<std::uint32_t>(tw) + 127) / 128;
    const std::uint32_t last = (rel * 256 + pages * 8192 - 1) / 8192;
    return (last / fbw + 1) * page_h <= rt.rows;
}

// A texture inside a target holds the GPU's drawing in some of its rows (the uploads marked there read first): else the
// local memory has it all, and the replica's decode is the texture (no copy of the target, no memory read here)
bool GsCore::tex_drawn(gs::Gs& gs, Rt& rt, std::uint32_t tbp, std::uint32_t tbw, std::uint32_t tpsm, int tw, int th) {
    const bool t32 = tpsm == CT32 || tpsm == CT24 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c || tpsm == 0x30 || tpsm == 0x31;
    const bool t16 = tpsm == CT16 || tpsm == CT16S || tpsm == Z16 || tpsm == Z16S;
    const std::uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
    const std::uint32_t ppr = std::max(1u, tbw * 64 / pw);
    const std::uint32_t lo = tbp * 256 - rt.lo();
    const std::uint32_t hi = lo + ((static_cast<std::uint32_t>(th) + ph - 1) / ph - 1) * ppr * 8192 +
                             std::max(ppr, (static_cast<std::uint32_t>(tw) + pw - 1) / pw) * 8192;
    const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
    const std::uint32_t y0 = lo / row_bytes * pr, y1 = (hi + row_bytes - 1) / row_bytes * pr;
    if (rt.pend_hi > rt.pend_lo && y0 < rt.pend_hi && y1 > rt.pend_lo) {
        flush_batch();
        end_rendering();
        apply_pending(gs, rt);
    }
    return rt.gpu_dirty && y0 < rt.gd_hi && y1 > rt.gd_lo;
}

Rt* GsCore::rt_at(std::uint32_t addr) {
    for (auto& rt : rts_)
        if (rt->rows != 0 && addr >= rt->lo() && addr < rt->hi()) return rt.get();
    return nullptr;
}

void GsCore::drop_rt(gs::Gs& gs, std::size_t i) {
    Rt& rt = *rts_[i];
    if (rt.gpu_dirty) download(gs, rt);
    if (cur_rt_ == &rt) {
        flush_batch();
        end_rendering();
        cur_rt_ = nullptr;
    }
    trash(rt.color);
    trash(rt.copy);
    rts_.erase(rts_.begin() + static_cast<long>(i));
}

Rt* GsCore::target(gs::Gs& gs, std::uint32_t fbp, std::uint32_t fbw, std::uint32_t psm, std::uint32_t rows) {
    Rt* rt = nullptr;
    for (std::size_t i = 0; i < rts_.size(); ++i) {
        Rt& r = *rts_[i];
        if (r.fbp != fbp) continue;
        if (r.fbw == fbw && is16(r.psm) == is16(psm)) {
            rt = &r;
        } else {  // the same memory as another frame: its pixels to the local memory, the new target takes them from there
            drop_rt(gs, i);
        }
        break;
    }
    const std::uint32_t pr = is16(psm) ? 64 : 32;
    rows = std::min(kRtRows, (rows + pr - 1) / pr * pr);
    if (rt == nullptr) {
        auto n = std::make_unique<Rt>();
        n->fbp = fbp;
        n->fbw = fbw;
        n->psm = psm;
        const std::uint32_t w = fbw * 64 * static_cast<std::uint32_t>(scale_), h = kRtRows * static_cast<std::uint32_t>(scale_);
        n->color = dev_->make_image(GsImageKind::Target, w, h);
        n->copy = n->color != nullptr ? dev_->make_image(GsImageKind::Copy, w, h) : nullptr;
        if (n->color == nullptr || n->copy == nullptr) {
            std::fprintf(stderr, "[%s] a render target could not be made\n", tag_);
            destroy_image(n->color);
            destroy_image(n->copy);
            return nullptr;
        }
        std::fprintf(stderr, "[%s] render target: block %x, %u pixels wide, psm %x\n", tag_, fbp, fbw * 64, psm);
        rts_.push_back(std::move(n));
        rt = rts_.back().get();
    }
    if (is32(psm) && is32(rt->psm)) rt->psm = psm;  // (CT24 / CT32: the same image)
    if (rows > rt->rows) {
        // the new rows: as the local memory holds them; another target in their memory goes there first
        const std::uint32_t old = rt->rows;
        const std::uint32_t lo = rt->fbp * 256 + old / pr * std::max(1u, fbw) * 8192, hi = rt->fbp * 256 + rows / pr * std::max(1u, fbw) * 8192;
        for (std::size_t i = 0; i < rts_.size();) {
            Rt& o = *rts_[i];
            if (&o != rt && o.rows != 0 && o.lo() < hi && o.hi() > lo) {
                drop_rt(gs, i);
                continue;
            }
            ++i;
        }
        if (cur_rt_ == rt) {
            flush_batch();
            end_rendering();
        }
        rt->rows = rows;
        rt->pend_lo = rt->pend_hi > rt->pend_lo ? std::min(rt->pend_lo, old) : old;
        rt->pend_hi = rows;
    }
    return rt;
}

GsImage* GsCore::depth_for(std::uint32_t zbp, std::uint32_t w, std::uint32_t h) {
    GsImage*& d = depths_[zbp];
    if (d != nullptr && d->w >= w && d->h >= h) return d;
    if (d != nullptr) {
        if (cur_depth_ == d) {
            flush_batch();
            end_rendering();
            cur_depth_ = nullptr;
        }
        trash(d);
    }
    d = dev_->make_image(GsImageKind::Depth, w, h);
    if (d == nullptr) {
        std::fprintf(stderr, "[%s] a depth buffer could not be made\n", tag_);
        depths_.erase(zbp);
        return nullptr;
    }
    flush_batch();
    end_rendering();
    dev_->clear_depth(d);
    return d;
}

// The rows the local memory holds newer drawn into the target's image (outside a rendering).
void GsCore::apply_pending(gs::Gs& gs, Rt& rt) {
    if (rt.pend_hi <= rt.pend_lo) return;
    const std::uint32_t y0 = rt.pend_lo, y1 = std::min(rt.pend_hi, rt.rows);
    rt.pend_lo = rt.pend_hi = 0;
    if (y1 <= y0) return;
    // (those rows the memory's from here on, on the GPU too: no longer drawn rows the memory lacks)
    if (rt.gpu_dirty && y0 < rt.gd_hi && y1 > rt.gd_lo) {
        if (y0 <= rt.gd_lo && y1 >= rt.gd_hi) rt.gpu_dirty = false;
        else if (y0 <= rt.gd_lo) rt.gd_lo = y1;
        else if (y1 >= rt.gd_hi) rt.gd_hi = y0;
    }
    const std::uint32_t w = rt.fbw * 64, h = y1 - y0;
    if (gs::g_race_check != nullptr) race_rows(rt, y0, y1, false, "apply_pending");
    GsBuffer* buf;
    std::uint64_t off;
    auto* px = reinterpret_cast<std::uint32_t*>(stage(static_cast<std::uint64_t>(w) * h * 4, buf, off));
    if (px == nullptr) return;
    // (no lock: the local memory changes with the drawing idle, by the drawing itself, or by a transfer into a target's
    // rows, which marks them pending again behind this: rc_gpu.cpp, the upload hook)
    std::vector<std::uint32_t> half(is16(rt.psm) ? w : 0);  // (16-bit pixels read here, not back from the staging memory)
    for (std::uint32_t y = 0; y < h; ++y) {
        // (a 24-bit frame: its alpha the memory's upper byte, which the GS never draws -- a T8 texture inside the frame reads it)
        std::uint32_t* row = px + static_cast<std::size_t>(y) * w;
        if (!is16(rt.psm)) {
            gs.read_row(rt.psm == CT24 ? CT32 : rt.psm, rt.fbp, rt.fbw, y0 + y, 0, w, row);
            continue;
        }
        gs.read_row(rt.psm, rt.fbp, rt.fbw, y0 + y, 0, w, half.data());
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint32_t v = half[x];
            row[x] = ((v & 0x1f) << 3) | (((v >> 5) & 0x1f) << 11) | (((v >> 10) & 0x1f) << 19) | ((v & 0x8000) ? 0x80000000u : 0u);
        }
    }
    st_rows_up_ += h;
    dev_->upload_rows(rt.color, rt.copy, buf, off, w, y0, y1, scale_);
    rt.copy_valid = false;
}

// The target's copy (the image its textures sample) brought up to date where the rectangle (x0, y0, x1, y1) a primitive samples
// needs it: only what was drawn since the last copy is copied.
void GsCore::refresh_copy(gs::Gs& gs, Rt& rt, int x0, int y0, int x1, int y1) {
    const bool pending = rt.pend_hi > rt.pend_lo;
    if (rt.copy_valid && !pending && !rt.dirty_in(x0, y0, x1, y1)) return;
    flush_batch();
    end_rendering();
    apply_pending(gs, rt);
    std::vector<GsRect> regions;
    const int sc = scale_, W = static_cast<int>(rt.color->w), H = static_cast<int>(std::min(rt.color->h, rt.rows * static_cast<std::uint32_t>(sc)));
    auto add = [&](int ax0, int ay0, int ax1, int ay1) {
        ax0 = std::max(0, ax0 * sc);
        ay0 = std::max(0, ay0 * sc);
        ax1 = std::min(W, ax1 * sc);
        ay1 = std::min(H, ay1 * sc);
        if (ax1 <= ax0 || ay1 <= ay0) return;
        regions.push_back({ax0, ay0, static_cast<std::uint32_t>(ax1 - ax0), static_cast<std::uint32_t>(ay1 - ay0)});
    };
    if (!rt.copy_valid) add(0, 0, W, H);
    else
        for (const auto& d : rt.dirty) add(d[0], d[1], d[2], d[3]);
    dev_->copy_regions(rt.color, rt.copy, regions);
    rt.copy_valid = true;
    rt.dirty.clear();
    ++st_copies_;
}

// The target's pixels into the local memory (waits for the GPU).
void GsCore::download(gs::Gs& gs, Rt& rt, std::uint32_t y0, std::uint32_t y1) {
    flush_batch();
    end_rendering();
    apply_pending(gs, rt);
    const std::uint32_t prow = rt.page_rows();
    y0 = y0 / prow * prow;
    y1 = std::min(rt.rows, (std::min(y1, rt.rows) + prow - 1) / prow * prow);
    if (rt.gpu_dirty && (y1 <= rt.gd_lo || y0 >= rt.gd_hi)) return;  // (rows the GPU did not draw: the memory has them)
    const bool whole = y0 <= rt.gd_lo && y1 >= rt.gd_hi;
    const std::uint32_t w = rt.fbw * 64, h = y1 > y0 ? y1 - y0 : 0;
    if (w == 0 || h == 0) return;
    dev_->read_rows(rt.color, rt.copy, w, y0, y1, scale_, readback_);
    if (scale_ != 1) rt.copy_valid = false;  // (the copy took the scaled-down rows)
    flush_wait();
    const auto* px = reinterpret_cast<const std::uint32_t*>(readback_->ptr);
    MemLock lock(mem_mu_);
    mem_writes_.fetch_add(1, std::memory_order_acq_rel);
    if (gs::g_race_check != nullptr) race_rows(rt, y0, y1, true, "download");
    if (is32(rt.psm)) {
        std::vector<std::uint32_t> out(px, px + static_cast<std::size_t>(w) * h);
        if (rt.psm == CT24 || rt.psm == Z24) {  // (the upper byte the frame does not write: the memory's)
            std::vector<std::uint32_t> mem(w);
            for (std::uint32_t y = 0; y < h; ++y) {
                gs.read_row(CT32, rt.fbp, rt.fbw, y0 + y, 0, w, mem.data());
                std::uint32_t* row = out.data() + static_cast<std::size_t>(y) * w;
                for (std::uint32_t x = 0; x < w; ++x) row[x] = (row[x] & 0xffffffu) | (mem[x] & 0xff000000u);
            }
        }
        gs.write_ct32_rect(rt.fbp + y0 / 32 * std::max(1u, rt.fbw) * 32, rt.fbw, w, h, out.data());
    } else {
        for (std::uint32_t y = 0; y < h; ++y)
            for (std::uint32_t x = 0; x < w; ++x) {
                const std::uint32_t c = px[static_cast<std::size_t>(y) * w + x];
                const std::uint32_t v = ((c & 0xff) >> 3) | (((c >> 8) & 0xff) >> 3 << 5) | (((c >> 16) & 0xff) >> 3 << 10) |
                                        ((c & 0x80000000u) ? 0x8000u : 0u);
                gs.write_pixel(rt.psm, rt.fbp, rt.fbw, x, y0 + y, v);
            }
    }
    if (whole) rt.gpu_dirty = false;
    else if (y0 <= rt.gd_lo) rt.gd_lo = y1;  // (the drawn rows left: still one range)
    else if (y1 >= rt.gd_hi) rt.gd_hi = y0;
    ++st_downloads_;
}

GsImage* GsCore::texture(const gs::TexImage& t) {
    if (tex_last_ != nullptr && tex_last_id_ == t.id) {
        tex_last_->last = serial_;
        tex_last_->dead = false;
        return tex_last_->img;
    }
    auto it = texs_.find(t.id);
    if (it != texs_.end()) {
        it->second.last = serial_;
        it->second.dead = false;  // (a decode replaced, then taken again by its content: kept; dead_ skips it)
        tex_last_id_ = t.id;
        tex_last_ = &it->second;
        return it->second.img;
    }
    if (t.w <= 0 || t.h <= 0 || t.px.size() < static_cast<std::size_t>(t.w) * t.h) return nullptr;
    if (t.prev != 0) {  // the decode it replaces is dead
        auto p = texs_.find(t.prev);
        if (p != texs_.end() && !p->second.dead) {
            p->second.dead = true;
            dead_.push_back(t.prev);
        }
    }
    return new_texture(t.id, static_cast<std::uint32_t>(t.w), static_cast<std::uint32_t>(t.h), t.px.data());
}

// A texture image under `key` in texs_, `w` x `h` RGBA8 pixels uploaded
GsImage* GsCore::new_texture(std::uint64_t key, std::uint32_t w, std::uint32_t h, const std::uint32_t* px) {
    TexEntry e;
    const std::uint32_t size_key = w << 16 | h;
    auto pooled = tex_pool_.find(size_key);
    if (pooled != tex_pool_.end() && !pooled->second.empty()) {
        e.img = pooled->second.back();
        pooled->second.pop_back();
        --tex_pooled_;
    } else {
        for (int attempt = 0; attempt < 2 && e.img == nullptr; ++attempt) {
            if (attempt == 1) reclaim_textures(true);  // (out of descriptors or memory: free what the GPU is done with)
            e.img = dev_->make_image(GsImageKind::Texture, w, h);
        }
        if (e.img == nullptr) return nullptr;
    }
    const std::uint64_t bytes = static_cast<std::uint64_t>(w) * h * 4;
    GsBuffer* buf;
    std::uint64_t off;
    std::uint8_t* dst = stage(bytes, buf, off);
    if (dst == nullptr) {
        free_texture(e.img);
        return nullptr;
    }
    std::memcpy(dst, px, bytes);
    dev_->upload_texture(e.img, buf, off);
    e.last = serial_;
    ++st_tex_up_;
    return texs_.emplace(key, e).first->second.img;
}

// A mipmapped primitive's levels in one image: the first (mip_lo's) at the left, the next ones to its right, stacked
// (gs_main.glsl's texel_mip). Keyed by the levels' decodes; replaced ones age out (reclaim_textures).
GsImage* GsCore::mip_atlas(const gs::Primitive& p, std::uint32_t& w, std::uint32_t& h) {
    const gs::TexImage& t0 = *p.tex;
    std::uint64_t key = t0.id;
    for (int i = 0; i < p.mip_n; ++i) {
        if (!p.mip_tex[i]) return nullptr;
        key = key * 0x9e3779b97f4a7c15ull + p.mip_tex[i]->id;
    }
    key |= 1ull << 63;
    const std::uint32_t bw = static_cast<std::uint32_t>(t0.w), bh = static_cast<std::uint32_t>(t0.h);
    std::uint32_t right = 0, col = 0;
    for (int i = 1; i <= p.mip_n; ++i) {
        right = std::max(right, std::max(bw >> i, 1u));
        col += std::max(bh >> i, 1u);
    }
    w = bw + right;
    h = std::max(bh, col);
    auto it = texs_.find(key);
    if (it != texs_.end()) {
        it->second.last = serial_;
        return it->second.img;
    }
    std::vector<std::uint32_t> px(static_cast<std::size_t>(w) * h, 0);
    auto put = [&](const gs::TexImage& t, std::uint32_t x0, std::uint32_t y0, std::uint32_t lw, std::uint32_t lh) {
        if (t.px.size() < static_cast<std::size_t>(t.w) * t.h) return;
        for (std::uint32_t y = 0; y < lh && y < static_cast<std::uint32_t>(t.h); ++y)
            std::memcpy(&px[static_cast<std::size_t>(y0 + y) * w + x0], &t.px[static_cast<std::size_t>(y) * t.w], std::min<std::uint32_t>(lw, t.w) * 4);
    };
    put(t0, 0, 0, bw, bh);
    std::uint32_t y = 0;
    for (int i = 1; i <= p.mip_n; ++i) {
        const std::uint32_t lw = std::max(bw >> i, 1u), lh = std::max(bh >> i, 1u);
        put(*p.mip_tex[i - 1], bw, y, lw, lh);
        y += lh;
    }
    return new_texture(key, w, h, px.data());
}

// ---- drawing ----

void GsCore::set_target(Rt* rt, GsImage* depth) {
    if (rt == cur_rt_ && depth == cur_depth_) return;
    flush_batch();
    end_rendering();
    cur_rt_ = rt;
    cur_depth_ = depth;
}

void GsCore::end_rendering() {
    if (!rendering_) return;
    dev_->end_rendering();
    rendering_ = false;
}

void GsCore::ensure_rendering() {
    if (rendering_ || cur_rt_ == nullptr || cur_depth_ == nullptr) return;
    dev_->begin_rendering(cur_rt_->color, cur_depth_);
    rendering_ = true;
}

void GsCore::record(const GsDrawKey& k, const GsBuffer* buf, std::uint32_t first, std::uint32_t count) {
    ensure_rendering();
    if (!rendering_) return;
    const std::uint32_t* pal = (k.pad >> 2) != 0 ? pals_[(k.pad >> 2) - 1].data() : nullptr;
    if (dev_->draw(k, buf, first, count, pal)) ++st_draws_;
}

void GsCore::flush_batch() {
    if (cov_y1_ >= cov_y0_) {
        std::fill(cov_.begin() + static_cast<std::ptrdiff_t>(cov_y0_) * kCovWords, cov_.begin() + static_cast<std::ptrdiff_t>(cov_y1_ + 1) * kCovWords, 0ull);
        cov_y0_ = INT32_MAX;
        cov_y1_ = -1;
    }
    if (!batch_open_) return;
    batch_open_ = false;
    if (b_count_ == 0) return;
    record(bk1_, b_buf_, b_first_, b_count_);
    if (b_two_) record(bk2_, b_buf_, b_first_, b_count_);
}

// AFAIL's two halves are drawn one after the other for the whole batch: exact while its primitives cover no pixel twice (on the
// GS a pixel failing the test writes no Z, and a later primitive behind it still draws over it). The primitive's pixels (the
// software raster's: centres on whole pixels, the top-left rule, the GS's 1/16 pixel steps) are checked against the batch's
// (mark false: true when one was covered already) or marked (mark true).
bool GsCore::cover(int type, const gs::Vertex* pv, std::size_t nv, int cx0, int cy0, int cx1, int cy1, int zmode, bool mark) {
    cx0 = std::max(cx0, 0);
    cy0 = std::max(cy0, 0);
    cx1 = std::min(cx1, static_cast<int>(kCovWords * 64) - 1);
    cy1 = std::min(cy1, static_cast<int>(kRtRows) - 1);
    // zmode: 0 any pixel covered twice counts; 1 (ZTST GEQUAL) / 2 (GREATER): only where the new primitive is behind -- in front,
    // the depth test rejects the failing half's pixels drawn after it, as the GS's order would have it drawn over them
    // a row's span [xs, xe] of a primitive whose Z is zr + zx x: checked (true: a pixel covered already, behind for zmode 1 / 2) or marked
    auto span = [&](int y, int xs, int xe, double zr, double zx) {
        std::uint64_t* row = &cov_[static_cast<std::size_t>(y) * kCovWords];
        const std::size_t zrow = static_cast<std::size_t>(y) * kCovWords * 64;
        for (int wi = xs >> 6; wi <= (xe >> 6); ++wi) {
            const int a = std::max(xs, wi * 64), b = std::min(xe, wi * 64 + 63);
            const std::uint64_t m = (b - a) == 63 ? ~0ull : (((1ull << (b - a + 1)) - 1) << (a & 63));
            std::uint64_t& w = row[wi];
            if (!mark) {
                std::uint64_t hit = w & m;
                if (hit == 0) continue;
                if (zmode == 0) return true;
                while (hit != 0) {
                    const int x = wi * 64 + __builtin_ctzll(hit);
                    hit &= hit - 1;
                    const double z = zr + zx * static_cast<double>(x);
                    const double cz = cov_z_[zrow + static_cast<std::size_t>(x)];
                    if (zmode == 1 ? z < cz : z <= cz) return true;
                }
            } else {
                // (Z kept only for zmode 1 / 2: a batch's primitives share its key, so its zmode -- a new key empties the coverage)
                if (zmode != 0)
                    for (int x = a; x <= b; ++x) {
                        const double z = zr + zx * static_cast<double>(x);
                        double& cz = cov_z_[zrow + static_cast<std::size_t>(x)];
                        cz = (w >> (x & 63) & 1) != 0 ? std::max(cz, z) : z;
                    }
                w |= m;
            }
        }
        return false;
    };
    if (mark && cov_spans_ok_) {
        cov_spans_ok_ = false;
        for (const CovSpan& c : cov_spans_) span(c.y, c.xs, c.xe, c.zr, c.zx);
        if (cov_spans_y0_ <= cov_spans_y1_) {
            cov_y0_ = std::min(cov_y0_, cov_spans_y0_);
            cov_y1_ = std::max(cov_y1_, cov_spans_y1_);
        }
        return false;
    }
    cov_spans_ok_ = false;
    cov_spans_.clear();
    auto row = [&](int y, int xs, int xe, double zr, double zx) {
        if (!mark) cov_spans_.push_back({y, xs, xe, zr, zx});
        return span(y, xs, xe, zr, zx);
    };
    auto fix = [](float f) { return static_cast<std::int64_t>(std::lround(f * 16.0f)); };
    int x0, y0, x1, y1;
    if (type >= 3 && type <= 5) {
        const std::int64_t X[3] = {fix(pv[0].x), fix(pv[1].x), fix(pv[2].x)}, Y[3] = {fix(pv[0].y), fix(pv[1].y), fix(pv[2].y)};
        const std::int64_t area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
        if (area == 0) return false;
        x0 = std::max(cx0, static_cast<int>((std::min({X[0], X[1], X[2]}) + 15) >> 4));
        x1 = std::min(cx1, static_cast<int>((std::max({X[0], X[1], X[2]}) + 15) >> 4) - 1);
        y0 = std::max(cy0, static_cast<int>((std::min({Y[0], Y[1], Y[2]}) + 15) >> 4));
        y1 = std::min(cy1, static_cast<int>((std::max({Y[0], Y[1], Y[2]}) + 15) >> 4) - 1);
        // edge i -> j (oriented for a positive area): w = dx * (py - ay) - dy * (px - ax) > 0 inside; 0 only on a top or left edge
        std::int64_t edx[3], edy[3];
        bool tl[3];
        const int ei[3] = {1, 2, 0}, ej[3] = {2, 0, 1};
        for (int e = 0; e < 3; ++e) {
            edx[e] = X[ej[e]] - X[ei[e]];
            edy[e] = Y[ej[e]] - Y[ei[e]];
            if (area < 0) edx[e] = -edx[e], edy[e] = -edy[e];
            tl[e] = edy[e] < 0 || (edy[e] == 0 && edx[e] > 0);
        }
        // Z: a plane in the pixels
        const double z0 = static_cast<double>(pv[0].z), dz1 = static_cast<double>(pv[1].z) - z0, dz2 = static_cast<double>(pv[2].z) - z0;
        const double ar = static_cast<double>(area);
        const double zx = (dz1 * static_cast<double>(Y[2] - Y[0]) - dz2 * static_cast<double>(Y[1] - Y[0])) / ar * 16.0;
        const double zy = (dz2 * static_cast<double>(X[1] - X[0]) - dz1 * static_cast<double>(X[2] - X[0])) / ar * 16.0;
        // a row's pixels inside: each edge bounds x (w is linear in x), the span the three bounds leave
        auto fdiv = [](std::int64_t a, std::int64_t b) {  // floor(a / b), b > 0
            const std::int64_t q = a / b;
            return (a % b != 0 && a < 0) ? q - 1 : q;
        };
        for (int y = y0; y <= y1; ++y) {
            const std::int64_t py = static_cast<std::int64_t>(y) * 16;
            std::int64_t xs = x0, xe = x1;
            for (int e = 0; e < 3 && xs <= xe; ++e) {
                // w(x) = A - B x, A = edx (py - ay) + edy ax, B = 16 edy
                const std::int64_t A = edx[e] * (py - Y[ei[e]]) + edy[e] * X[ei[e]], B = 16 * edy[e];
                if (B == 0) {
                    if (!(A > 0 || (A == 0 && tl[e]))) xe = xs - 1;
                } else if (B > 0) {  // x < A / B (x <= on a top-left edge)
                    xe = std::min(xe, tl[e] ? fdiv(A, B) : fdiv(A - 1, B));
                } else {  // x > -A / -B (x >= on a top-left edge)
                    const std::int64_t nb = -B, na = -A;
                    xs = std::max(xs, tl[e] ? -fdiv(-na, nb) : fdiv(na, nb) + 1);
                }
            }
            if (xs > xe) continue;
            if (row(y, static_cast<int>(xs), static_cast<int>(xe), z0 + zy * (static_cast<double>(y) - static_cast<double>(Y[0]) / 16.0) - zx * static_cast<double>(X[0]) / 16.0, zx))
                return true;
        }
    } else {
        const float xa = std::min(pv[0].x, pv[nv - 1].x), xb = std::max(pv[0].x, pv[nv - 1].x);
        const float ya = std::min(pv[0].y, pv[nv - 1].y), yb = std::max(pv[0].y, pv[nv - 1].y);
        const bool spr = type == 6;  // (lines and points: their box, a pixel wider)
        x0 = std::max(cx0, static_cast<int>(spr ? std::ceil(xa) : std::floor(xa)));
        x1 = std::min(cx1, static_cast<int>(std::ceil(xb)) - (spr ? 1 : 0));
        y0 = std::max(cy0, static_cast<int>(spr ? std::ceil(ya) : std::floor(ya)));
        y1 = std::min(cy1, static_cast<int>(std::ceil(yb)) - (spr ? 1 : 0));
        const double z = spr ? static_cast<double>(pv[nv - 1].z) : 0.0;
        if (!spr) zmode = 0;
        if (x0 <= x1)
            for (int y = y0; y <= y1; ++y)
                if (row(y, x0, x1, z, 0.0)) return true;
    }
    if (!mark) {
        cov_spans_ok_ = true;
        cov_spans_y0_ = y0;
        cov_spans_y1_ = y1;
    }
    if (mark && y0 <= y1) {
        cov_y0_ = std::min(cov_y0_, y0);
        cov_y1_ = std::max(cov_y1_, y1);
    }
    return false;
}

// A texture's alpha: its lowest | highest << 8
std::uint32_t GsCore::alpha_range(const gs::TexImage& t) {
    auto it = arange_.find(t.id);
    if (it != arange_.end()) return it->second;
    if (arange_.size() >= 16384) arange_.clear();
    std::uint32_t lo = 255, hi = 0;
    for (const std::uint32_t c : t.px) {
        lo = std::min(lo, c >> 24);
        hi = std::max(hi, c >> 24);
    }
    if (t.px.empty()) lo = 0, hi = 255;
    return arange_[t.id] = lo | hi << 8;
}

// Room for `n` vertices of a primitive drawn with `k1` (and `k2`: AFAIL's other half), in the batch.
void* GsCore::add_units(const GsDrawKey& k1, const GsDrawKey* k2, std::uint32_t n, std::uint32_t unit) {
    Slot& s = slots_[slot_i_];
    const std::uint64_t bytes = static_cast<std::uint64_t>(n) * unit;
    const bool same = batch_open_ && b_unit_ == unit && std::memcmp(&bk1_, &k1, sizeof(GsDrawKey)) == 0 && b_two_ == (k2 != nullptr) &&
                      (k2 == nullptr || (std::memcmp(&bk2_, k2, sizeof(GsDrawKey)) == 0 && !two_exact_));
    // (a new batch starts at a multiple of its unit: its first vertex)
    const std::uint64_t start = same ? s.voff : (s.voff + unit - 1) / unit * unit;
    const bool room = s.vi < s.verts.size() && start + bytes <= s.verts[s.vi]->size;
    if (!same || !room) {
        if (stats_ && batch_open_) {  // (testing: what broke the batch)
            const GsPush& a = bk1_.push;
            const GsPush& b = k1.push;
            if (!room) ++st_break_[0];
            else if (bk1_.pipe != k1.pipe) ++st_break_[1];
            else if (bk1_.tex != k1.tex) ++st_break_[2];
            else if (std::memcmp(a.tsize, b.tsize, sizeof a.tsize) != 0 || std::memcmp(a.toff, b.toff, sizeof a.toff) != 0) ++st_break_[3];
            else if (std::memcmp(a.region, b.region, sizeof a.region) != 0) ++st_break_[4];
            else if (a.flags != b.flags) ++st_break_[5];
            else if (a.fogcol != b.fogcol || a.blend != b.blend || a.texa != b.texa || std::memcmp(a.target, b.target, sizeof a.target) != 0) ++st_break_[6];
            else if (std::memcmp(&bk1_.sc, &k1.sc, sizeof(GsRect)) != 0) ++st_break_[7];
            else ++st_break_[8];
        }
        flush_batch();
        if (!room) {
            if (s.vi < s.verts.size()) ++s.vi;
            s.voff = 0;
            if (s.vi == s.verts.size()) {
                GsBuffer* b = dev_->make_buffer(GsBufferKind::Vertex, kChunk);
                if (b == nullptr) return nullptr;
                s.verts.push_back(b);
            }
        }
        batch_open_ = true;
        bk1_ = k1;
        b_two_ = k2 != nullptr;
        if (k2 != nullptr) bk2_ = *k2;
        b_buf_ = s.verts[s.vi];
        b_unit_ = unit;
        s.voff = (s.voff + unit - 1) / unit * unit;
        b_first_ = static_cast<std::uint32_t>(s.voff / unit);
        b_count_ = 0;
    }
    auto* v = s.verts[s.vi]->ptr + s.voff;
    s.voff += bytes;
    b_count_ += n;
    return v;
}

void GsCore::draw_tie_cpu(gs::Gs& gs, const gs::Primitive& p) {
    thread_local gs::Primitive t;
    t.type = 3;
    t.st = p.st;
    t.tex = p.tex;
    t.mip_lo = p.mip_lo;
    t.mip_n = p.mip_n;
    for (int l = 0; l < 3; ++l) {
        t.mip_tex0[l] = p.mip_tex0[l];
        t.mip_tex[l] = p.mip_tex[l];
    }
    t.vu = p.vu;
    t.moby = p.moby;
    t.wide = p.wide;
    t.sub = p.sub;
    t.vu_start = p.vu_start;
    t.fx = p.fx;
    t.fx_id = p.fx_id;
    mrp::tie_triangles(*p.tie, p.tie_group, p.st.xyoffset, bits(p.st.prim, 3, 1) == 0, t.v);
    ++st_tie_cpu_;
    if (!t.v.empty()) draw(gs, t);
    t.tex.reset();
    for (auto& m : t.mip_tex) m.reset();
}

std::uint32_t GsCore::tie_base(const mrp::TieTemplate& t) {
    if (t.moby) return 0;  // (a moby chunk's vertices: its record's)
    auto it = tie_bases_.find(&t);
    if (it != tie_bases_.end()) return it->second;
    const std::uint64_t bytes = t.verts.size() * 48;
    if (tie_tpl_off_ + bytes > tie_tpl_->size) return UINT32_MAX;
    // (the operands: no denormals, no infinities; the position's w: 1 when it morphs)
    auto* q = reinterpret_cast<std::uint32_t*>(tie_tpl_->ptr + tie_tpl_off_);
    auto op = [](std::uint32_t u) {
        const std::uint32_t e = u & 0x7f800000u;
        return e == 0 ? (u & 0x80000000u) : e == 0x7f800000u ? ((u & 0x80000000u) | 0x7f7fffffu) : u;
    };
    for (const mrp::TieVertex& v : t.verts) {
        for (int c = 0; c < 3; ++c) q[c] = op(v.pos[c]);
        q[3] = v.morph;
        for (int c = 0; c < 3; ++c) q[4 + c] = op(v.delta[c]);
        q[7] = 0;
        for (int c = 0; c < 3; ++c) q[8 + c] = op(v.stq[c]);
        q[11] = 0;
        q += 12;
    }
    const std::uint32_t base = static_cast<std::uint32_t>(tie_tpl_off_ / 16);
    tie_tpl_off_ += bytes;
    tie_bases_.emplace(&t, base);
    return base;
}

std::uint32_t GsCore::tie_record(const mrp::TieDraw& d, std::uint32_t base) {
    Slot& s = slots_[slot_i_];
    if (s.tie_serial == d.serial) return s.tie_index;
    if (d.t->moby) {  // (rows, header, offset, ADC's fog, then two quadwords per occurrence, then the colours; lit: the light rows, the
                      // entries)
        const std::size_t n = d.t->nocc;
        const bool lit = d.lit != nullptr && caps_.moby_light;
        const std::size_t ne = lit ? d.lit->nrm.size() / 4 : 0;
        const std::uint64_t bytes = (7 + 2 * n + (n + 3) / 4 + (lit ? 8 + ne : 0)) * 16;
        if (s.tie_off + bytes > s.tie_inst->size || d.mv.size() < n * 8 || d.col.size() < n) return UINT32_MAX;
        const std::vector<std::uint32_t>& col = lit ? d.col : mrp::tie_col(d);
        std::uint8_t* q = s.tie_inst->ptr + s.tie_off;
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q), d.m.r0);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 16), d.m.r1);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 32), d.m.r2);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 48), d.m.r3c);
        const std::uint32_t index = static_cast<std::uint32_t>(s.tie_off / 16);
        const std::uint32_t lq = static_cast<std::uint32_t>(index + 7 + 2 * n + (n + 3) / 4);  // (lit: the light rows' quadword)
        const std::uint32_t h[8] = {d.num, d.fog, 0x80000000u | (lit ? 0x40000000u : 0u), static_cast<std::uint32_t>((index + 7 + 2 * n) * 4),
                                    d.fog_adc, lit ? lq : 0, 0, 0};
        std::memcpy(q + 64, h, 16);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 80), d.off);
        std::memcpy(q + 96, h + 4, 16);
        std::memcpy(q + 112, d.mv.data(), n * 32);
        std::memcpy(q + 112 + n * 32, col.data(), n * 4);
        if (lit) {
            std::uint8_t* l = s.tie_inst->ptr + static_cast<std::uint64_t>(lq) * 16;
            std::memcpy(l, d.lit->light, 128);
            std::memcpy(l + 128, d.lit->nrm.data(), ne * 16);
        }
        s.tie_off += bytes;
        s.tie_serial = d.serial;
        s.tie_index = index;
        return index;
    }
    const std::uint64_t bytes = (5 + (d.col.size() + 3) / 4) * 16;
    if (s.tie_off + bytes > s.tie_inst->size) return UINT32_MAX;
    std::uint8_t* q = s.tie_inst->ptr + s.tie_off;
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q), d.m.r0);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 16), d.m.r1);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 32), d.m.r2);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 48), d.m.r3c);
    const std::uint32_t index = static_cast<std::uint32_t>(s.tie_off / 16);
    const std::uint32_t h[4] = {d.factor, d.fog, base, (index + 5) * 4};
    std::memcpy(q + 64, h, 16);
    std::memcpy(q + 80, d.col.data(), d.col.size() * 4);
    s.tie_off += bytes;
    s.tie_serial = d.serial;
    s.tie_index = index;
    return index;
}

// (testing, RAC2_MRP_TIE_VERIFY=1) the slot's tie vertices as tie.vert worked them out against those expected (the GPU done)
void GsCore::tie_check(Slot& s) {
    const auto* c = reinterpret_cast<const std::uint32_t*>(s.tie_chk->ptr);
    for (std::size_t i = 0; i < s.tie_expect.size(); ++i) {
        const gs::Vertex& v = s.tie_expect[i];
        const std::uint32_t* g = c + i * 8;
        std::uint32_t xb, yb, sb, tb, qb;
        std::memcpy(&xb, &v.x, 4);
        std::memcpy(&yb, &v.y, 4);
        std::memcpy(&sb, &v.s, 4);
        std::memcpy(&tb, &v.t, 4);
        std::memcpy(&qb, &v.q, 4);
        const std::uint32_t col = v.r | v.g << 8 | v.b << 16 | static_cast<std::uint32_t>(v.a) << 24;
        const bool same = g[0] == xb && g[1] == yb && g[2] == v.z && g[3] == v.fog && g[4] == sb && g[5] == tb && g[6] == qb && g[7] == col;
        ++st_tie_checked_;
        if (!same) {
            if (st_tie_bad_ < 20)
                std::fprintf(stderr, "[mrp-tie] vertex differs: gpu %08x %08x %06x %02x st %08x %08x %08x col %08x; cpu %08x %08x %06x %02x st %08x %08x %08x col %08x\n",
                             g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7], xb, yb, v.z, v.fog, sb, tb, qb, col);
            ++st_tie_bad_;
        }
    }
    if (!s.tie_expect.empty()) {
        static std::uint64_t next = 1;
        if (st_tie_checked_ >= next) {
            std::fprintf(stderr, "[mrp-tie] %llu vertices checked, %llu different\n", static_cast<unsigned long long>(st_tie_checked_),
                         static_cast<unsigned long long>(st_tie_bad_));
            next = st_tie_checked_ * 2;
        }
    }
    s.tie_expect.clear();
}

void GsCore::draw(gs::Gs& gs, const gs::Primitive& p) {
    const bool tie = p.type == 9;
    if (tie) {  // (a tie's strips, the MRP: tie.vert works their vertices out; or their triangles made here)
        if (p.tie == nullptr) return;
        // (a texture inside the target it draws into: its triangles made here -- each sees what the ones before it drew, even
        // while the texels are still clean: the first triangles dirty them. Inside another target: as a run's, the copy all of
        // the texture -- its vertices not known here --, or found by the shader in the frame's copy, or decoded again: exact)
        bool from_rt = false;
        if (tie_gpu_ && bits(p.st.prim, 4, 1) != 0) {
            const Rt* src = rt_at(bits(p.st.tex0, 0, 14) * 256);
            from_rt = src != nullptr && src->fbp == bits(p.st.frame, 0, 9) * 32;
        }
        if (!tie_gpu_ || from_rt || tie_base(*p.tie->t) == UINT32_MAX) {
            ++st_tie_why_[tie_gpu_ && !from_rt ? 1 : 0];
            draw_tie_cpu(gs, p);
            return;
        }
    } else if (p.type > 6 || p.v.empty()) {
        return;
    }
    const gs::DrawState& s = p.st;
    const std::uint32_t fbp = bits(s.frame, 0, 9) * 32, fbw = bits(s.frame, 16, 6), fpsm = bits(s.frame, 24, 6);
    const std::uint32_t fbmsk = bits(s.frame, 32, 32);
    if (fbw == 0 || !(is32(fpsm) || is16(fpsm))) return;
    const bool tme_reg = bits(s.prim, 4, 1) != 0;
    if (tme_reg && p.tex == nullptr) return;
    const std::size_t need = p.type == 0 ? 1 : (p.type == 1 || p.type == 2 || p.type == 6) ? 2 : 3;
    if (p.v.size() < need && !tie) return;
    // a run of triangles of one state (Gs::set_batch_runs): drawn as one, except a texture from a target (the texels its
    // vertices sample decide the copy) -- one by one
    const bool run = p.type == 3 && p.v.size() > 3;
    if (run && tme_reg && rt_at(bits(s.tex0, 0, 14) * 256) != nullptr) {
        draw_split(gs, p);
        return;
    }
    ++st_prims_;

    // the pixels it may touch: its box inside the scissor (a run: its triangles' with finite coordinates)
    const int sx0 = static_cast<int>(bits(s.scissor, 0, 11)), sx1 = static_cast<int>(bits(s.scissor, 16, 11));
    const int sy0 = static_cast<int>(bits(s.scissor, 32, 11)), sy1 = static_cast<int>(bits(s.scissor, 48, 11));
    auto finite = [](const gs::Vertex* v, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i)
            if (!std::isfinite(v[i].x) || !std::isfinite(v[i].y)) return false;
        return true;
    };
    float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
    if (tie) {  // (anywhere inside the scissor)
        minx = static_cast<float>(sx0), maxx = static_cast<float>(sx1), miny = static_cast<float>(sy0), maxy = static_cast<float>(sy1);
    }
    for (std::size_t t = 0; t + need <= p.v.size(); t += need) {
        if (!finite(&p.v[t], need)) continue;
        for (std::size_t i = t; i < t + need; ++i) {
            minx = std::min(minx, p.v[i].x);
            maxx = std::max(maxx, p.v[i].x);
            miny = std::min(miny, p.v[i].y);
            maxy = std::max(maxy, p.v[i].y);
        }
        if (!run) break;
    }
    if (!(minx <= maxx && miny <= maxy)) return;
    const int bx0 = std::max({sx0, 0, static_cast<int>(std::floor(minx))}), bx1 = std::min({sx1, static_cast<int>(fbw * 64) - 1, static_cast<int>(std::ceil(maxx))});
    const int by0 = std::max({sy0, 0, static_cast<int>(std::floor(miny))}), by1 = std::min({sy1, static_cast<int>(kRtRows) - 1, static_cast<int>(std::ceil(maxy))});
    if (bx0 > bx1 || by0 > by1) return;

    Rt* rt = target(gs, fbp, fbw, fpsm, static_cast<std::uint32_t>(by1) + 1);
    if (rt == nullptr) return;
    const std::uint32_t zbp = bits(s.zbuf, 0, 9) * 32, zpsm = bits(s.zbuf, 24, 4);
    const bool zmsk = bits(s.zbuf, 32, 1) != 0;

    GsDrawKey k;
    std::memset(&k, 0, sizeof k);
    GsPush& pu = k.push;
    pu.target[0] = 2.0f / static_cast<float>(fbw * 64);
    pu.target[1] = 2.0f / static_cast<float>(kRtRows);
    pu.target[2] = zpsm == 0 ? 4294967295.0f : zpsm == 1 ? 16777215.0f : 65535.0f;
    k.tex = dummy_;

    // the texture
    std::shared_ptr<const gs::TexImage> redecoded;
    bool fetch = false;  // read from the target being drawn, pixel by pixel
    const gs::TexImage* arange_img = nullptr;  // the texture whose alpha bounds the fragments' (a decode; mipmapped: its levels too)
    bool arange_mip = false;
    if (tme_reg) {
        const std::uint64_t tex0 = s.tex0;
        const std::uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6), tpsm = bits(tex0, 20, 6);
        const int tw = 1 << std::min(10u, bits(tex0, 26, 4)), th = 1 << std::min(10u, bits(tex0, 30, 4));
        Rt* src = rt_at(tbp * 256);
        if (src != nullptr && !tex_drawn(gs, *src, tbp, tbw, tpsm, tw, th)) src = nullptr;
        const gs::TexImage* img = p.tex.get();
        bool from_rt = false;
        if (src != nullptr) {
            const bool one_page = tw <= 64 && th <= 32;  // (a texture inside one page: TBW does not matter)
            const std::uint32_t cbp = bits(tex0, 37, 14), cpsm = bits(tex0, 51, 4);
            Rt* clut_rt = tpsm == 0x13 ? rt_at(cbp * 256) : nullptr;
            // (a CLUT inside a target, in rows the GPU did not draw: the local memory's is current)
            // (a CLUT inside a target, in rows the GPU did not draw or the memory's since -- an upload's, applied: the local memory's
            // is current)
            if (clut_rt != nullptr && clut_rt->gpu_dirty) {
                const std::uint32_t lo = cbp * 256 - clut_rt->lo(), hi = lo + (cpsm == CT32 ? 1024u : 512u);
                const std::uint32_t row_bytes = std::max(1u, clut_rt->fbw) * 8192, pr = clut_rt->page_rows();
                const std::uint32_t y0 = lo / row_bytes * pr, y1 = ((hi - 1) / row_bytes + 1) * pr;
                if (y1 > clut_rt->gd_lo && y0 < clut_rt->gd_hi && clut_rt->pend_hi > clut_rt->pend_lo && y0 >= clut_rt->pend_lo &&
                    y1 <= clut_rt->pend_hi) {
                    flush_batch();
                    end_rendering();
                    apply_pending(gs, *clut_rt);
                }
                if (!clut_rt->gpu_dirty || y1 <= clut_rt->gd_lo || y0 >= clut_rt->gd_hi) clut_rt = nullptr;
            }
            // a 16-bit texture inside a 16-bit frame of the same layout: the frame's copy read with the format's conversion (5 bits a
            // channel, alpha from TEXA by bit 15) -- no download
            const bool sixteen = is16(tpsm) && tpsm == src->psm && (tpsm == CT16 || tpsm == CT16S) && !no_rt16_ &&
                                 (tbw == src->fbw || (tw <= 64 && th <= 64)) && (tbp - src->fbp) % 32 == 0 &&
                                 // (all of it inside the target: rows past it are other memory)
                                 (tbp - src->fbp) / 32 % std::max(1u, src->fbw) * 64 + static_cast<std::uint32_t>(tw) <= std::max(1u, src->fbw) * 64 &&
                                 (tbp - src->fbp) / 32 / std::max(1u, src->fbw) * 64 + static_cast<std::uint32_t>(th) <= src->rows;
            if (sixteen || (is32(tpsm) && is32(src->psm) && (tbw == src->fbw || one_page) && (tbp - src->fbp) % 32 == 0)) {
                from_rt = true;
                const std::uint32_t page = (tbp - src->fbp) / 32;
                const std::uint32_t page_h = sixteen ? 64 : 32;
                {
                    // the texels the primitive may sample (all of the texture when they leave it: a wrap mode then decides)
                    const bool fst_t = bits(s.prim, 8, 1) != 0;
                    float u0 = 1e30f, v0 = 1e30f, u1 = -1e30f, v1 = -1e30f;
                    bool whole = tie;  // (a tie's vertices: tie.vert's)
                    for (std::size_t i = 0; i < p.v.size() && i < 3; ++i) {
                        float u, v;
                        if (fst_t) {
                            u = p.v[i].u;
                            v = p.v[i].v;
                        } else {
                            if (!(p.v[i].q > 0.0f)) { whole = true; break; }
                            u = p.v[i].s / p.v[i].q * static_cast<float>(tw);
                            v = p.v[i].t / p.v[i].q * static_cast<float>(th);
                        }
                        if (!std::isfinite(u) || !std::isfinite(v)) { whole = true; break; }
                        u0 = std::min(u0, u); u1 = std::max(u1, u);
                        v0 = std::min(v0, v); v1 = std::max(v1, v);
                    }
                    int x0 = 0, y0 = 0, x1 = tw, y1 = th;
                    if (!whole && u0 >= 0.0f && v0 >= 0.0f && u1 <= static_cast<float>(tw) && v1 <= static_cast<float>(th)) {
                        x0 = std::max(0, static_cast<int>(std::floor(u0)) - 1);
                        y0 = std::max(0, static_cast<int>(std::floor(v0)) - 1);
                        x1 = std::min(tw, static_cast<int>(std::ceil(u1)) + 1);
                        y1 = std::min(th, static_cast<int>(std::ceil(v1)) + 1);
                    }
                    const int ox = static_cast<int>(page % std::max(1u, src->fbw) * 64), oy = static_cast<int>(page / std::max(1u, src->fbw) * page_h);
                    // each pixel sampling its own texel (texel = pixel, as an effect that reworks the frame in place): the shader reads
                    // the target's pixel itself -- no copy, and each primitive sees what the previous ones drew there, as on the GS
                    if (src == rt && !sixteen && caps_.fetch && !whole && p.v.size() >= 3) {
                        bool same = true;
                        for (std::size_t i = 0; i < 3 && same; ++i) {
                            const float u = fst_t ? p.v[i].u : p.v[i].s / p.v[i].q * static_cast<float>(tw);
                            const float v = fst_t ? p.v[i].v : p.v[i].t / p.v[i].q * static_cast<float>(th);
                            same = std::fabs(u + static_cast<float>(ox) - p.v[i].x) <= 0.75f && std::fabs(v + static_cast<float>(oy) - p.v[i].y) <= 0.75f;
                        }
                        fetch = same;
                    }
                    if (fetch) ++st_fetches_;
                    if (!fetch) refresh_copy(gs, *src, x0 + ox, y0 + oy, x1 + ox, y1 + oy);
                }
                k.tex = fetch ? src->color : src->copy;
                k.pad = fetch ? 1u : 0u;
                pu.toff[0] = static_cast<std::int32_t>(page % std::max(1u, src->fbw) * 64);
                pu.toff[1] = static_cast<std::int32_t>(page / std::max(1u, src->fbw) * page_h);
                pu.toff[2] = scale_;
                if (tpsm == CT24) pu.flags |= 1u << 20;
                if (sixteen) pu.flags |= 1u << 24;
                pu.texa = bits(s.texa, 0, 8) | (bits(s.texa, 15, 1) << 8) | (bits(s.texa, 32, 8) << 16);
                pu.tsize[0] = tw;
                pu.tsize[1] = th;
            } else if (pal_ok_ && tpsm == 0x13 && (is32(src->psm) || (src->psm == CT16 && !no_rt16_)) && (clut_rt == nullptr || !clut_rt->gpu_dirty) &&
                       (cpsm == CT32 || cpsm == CT16 || cpsm == CT16S) && t8_inside(*src, tbp, tbw, tw, th)) {
                // a T8 texture inside a 32-bit or CT16 frame (its bytes the frame's pixels' channels / halves), from any block: the shader
                // finds each texel's byte in the frame's copy and its colour in the CLUT (read from the local memory: the GPU did not draw it),
                // no download
                from_rt = true;
                const bool f16 = src->psm == CT16;
                const std::uint32_t rel = tbp - src->fbp, ppr8 = std::max(1u, tbw / 2), fbw = std::max(1u, src->fbw), page_h = f16 ? 64 : 32;
                const std::uint32_t pages = ((static_cast<std::uint32_t>(th) + 63) / 64 - 1) * ppr8 + (static_cast<std::uint32_t>(tw) + 127) / 128;
                const std::uint32_t first = rel / 32, last = (rel * 256 + pages * 8192 - 1) / 8192;
                refresh_copy(gs, *src, 0, static_cast<int>(first / fbw * page_h), static_cast<int>(fbw * 64), static_cast<int>((last / fbw + 1) * page_h));
                std::array<std::uint32_t, 256>& pal = t8_pal_;
                const std::uint32_t ta0 = bits(s.texa, 0, 8), aem = bits(s.texa, 15, 1), ta1 = bits(s.texa, 32, 8);
                // (the last CLUT kept while the local memory and its key are the same: a frame reads one CLUT for many primitives)
                const std::array<std::uint64_t, 3> pal_key = {gs.generation(), (static_cast<std::uint64_t>(cbp) << 32) | cpsm,
                                                              cpsm == CT32 ? 0 : ta0 | aem << 8 | ta1 << 16 | 1ull << 32};
                const bool pal_same = pal_key == t8_pal_key_;
                t8_pal_key_ = pal_key;
                if (gs::g_race_check != nullptr && !pal_same) gs::g_race_check(cbp * 256, cbp * 256 + 1024, false, "t8 clut");
                for (std::uint32_t raw = 0; raw < 256 && !pal_same; ++raw) {
                    const std::uint32_t j = (raw & 0xe7) | ((raw & 0x08) << 1) | ((raw & 0x10) >> 1), cx = j & 0xf, cy = j >> 4;
                    if (cpsm == CT32) {
                        pal[raw] = gs.read_pixel_untracked(CT32, cbp, 1, cx, cy);
                    } else {
                        const std::uint32_t v = gs.read_pixel_untracked(cpsm, cbp, 1, cx, cy);
                        std::uint32_t a = (v & 0x8000) ? ta1 : ta0;
                        if (aem && (v & 0x7fff) == 0 && !(v & 0x8000)) a = 0;
                        pal[raw] = ((v & 0x1f) << 3) | (((v >> 5) & 0x1f) << 11) | (((v >> 10) & 0x1f) << 19) | (a << 24);
                    }
                }
                if (pals_.empty() || pals_.back() != pal) pals_.push_back(pal);
                k.tex = src->copy;
                k.pad = static_cast<std::uint32_t>(pals_.size()) << 2;
                pu.flags |= 1u << 21;
                if (f16) pu.flags |= 1u << 25;
                pu.t8 = ppr8 | (fbw << 8) | (rel << 16);
                pu.toff[2] = scale_;
                pu.tsize[0] = tw;
                pu.tsize[1] = th;
                ++st_t8_;
            } else if (src->gpu_dirty && !(src->psm == CT24 && (tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c))) {
                // another format: the replica decodes it from the target's pixels (not the 8H / 4HL / 4HH textures inside a 24-bit frame: they
                // live in its upper byte, which the GPU never writes, so the replica's copy is already right)
                if (tie) {  // (a download waits for the GPU: a tie's triangles made here, those off the screen dropped before it)
                    ++st_tie_why_[0];
                    draw_tie_cpu(gs, p);
                    return;
                }
                if (stats_) {
                    static std::set<std::uint64_t> seen;
                    const std::uint64_t key = (static_cast<std::uint64_t>(tbp) << 32) | (tpsm << 24) | (tbw << 16) | (src->psm << 8) | src->fbw;
                    if (seen.insert(key).second)
                        std::fprintf(stderr, "[%s] texture at block %x (psm %x, %u wide, %dx%d) inside the target at block %x (psm %x, %u wide): downloaded (clut %x psm %x%s)\n", tag_, tbp, tpsm,
                                     tbw * 64, tw, th, src->fbp, src->psm, src->fbw * 64, cbp, cpsm, clut_rt != nullptr && clut_rt->gpu_dirty ? ", in a drawn target" : "");
                }
                {
                    // only the target's pages the texture lies in (its pages in its own format, from its first block)
                    const bool t32 = tpsm == CT32 || tpsm == CT24 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c;
                    const bool t16 = tpsm == CT16 || tpsm == 0xa || tpsm == 0x30 || tpsm == 0x31 || tpsm == 0x32 || tpsm == 0x3a;
                    const std::uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
                    const std::uint32_t ppr = std::max(1u, tbw * 64 / pw);
                    const std::uint32_t lo = tbp * 256 - src->fbp * 256;
                    const std::uint32_t hi = lo + (((static_cast<std::uint32_t>(th) + ph - 1) / ph - 1) * ppr + (static_cast<std::uint32_t>(tw) + pw - 1) / pw) * 8192 + 8192;
                    const std::uint32_t sppr = std::max(1u, src->fbw);
                    download(gs, *src, lo / 8192 / sppr * src->page_rows(), (hi / 8192 / sppr + 1) * src->page_rows());
                }
                {
                    MemLock lock(mem_mu_);
                    if (gs::g_race_check != nullptr) race_tex(tex0, "redecode");
                    redecoded = gs.texture_at_kick(tex0, s.texa);
                }
                img = redecoded.get();
            }
        }
        if (!from_rt && redecoded == nullptr) {
            // a texture that starts outside the targets but runs into one the GPU drew (a T8 texture over a 16-bit render:
            // its pixels as indices): those rows downloaded first, then decoded again
            const bool t32 = tpsm == CT32 || tpsm == CT24 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c;
            const bool t16 = tpsm == CT16 || tpsm == 0xa || tpsm == 0x30 || tpsm == 0x31 || tpsm == 0x32 || tpsm == 0x3a;
            const std::uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
            const std::uint32_t ppr = std::max(1u, tbw * 64 / pw);
            const std::uint32_t lo = tbp * 256;
            const std::uint32_t hi = lo + ((static_cast<std::uint32_t>(th) + ph - 1) / ph - 1) * ppr * 8192 +
                                     std::max(ppr, (static_cast<std::uint32_t>(tw) + pw - 1) / pw) * 8192;
            bool any = false;
            for (auto& r : rts_) {
                Rt& rt2 = *r;
                if (!rt2.gpu_dirty || rt2.rows == 0 || rt2.lo() >= hi || rt2.hi() <= lo) continue;
                if (rt2.psm == CT24 && (tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c)) continue;  // (the upper byte: never the GPU's)
                const std::uint32_t row_bytes = std::max(1u, rt2.fbw) * 8192, pr = rt2.page_rows();
                std::uint32_t y0 = (std::max(lo, rt2.lo()) - rt2.lo()) / row_bytes * pr;
                std::uint32_t y1 = (std::min(hi, rt2.hi()) - rt2.lo() + row_bytes - 1) / row_bytes * pr;
                if (y1 <= rt2.gd_lo || y0 >= rt2.gd_hi) continue;  // (rows the GPU did not draw)
                // the target's rows the texture's blocks (and its CLUT's) are in, exactly: the page span above also holds
                // blocks a narrow texture does not use
                {
                    const std::uint32_t bwp = t32 ? 8 : t16 || tpsm == 0x13 ? 16 : 32, bhp = t32 || t16 ? 8 : 16;
                    std::uint32_t r0 = 0xffffffffu, r1 = 0;
                    auto note = [&](std::uint32_t a) {
                        if (a < rt2.lo() || a >= rt2.hi()) return;
                        const std::uint32_t r = (a - rt2.lo()) / row_bytes * pr;
                        r0 = std::min(r0, r);
                        r1 = std::max(r1, r + pr);
                    };
                    const std::uint32_t nbx = (static_cast<std::uint32_t>(tw) + bwp - 1) / bwp, nby = (static_cast<std::uint32_t>(th) + bhp - 1) / bhp;
                    for (std::uint32_t by = 0; by < nby; ++by)
                        for (std::uint32_t bx = 0; bx < nbx; ++bx) {
                            const std::uint32_t x = bx * bwp, y = by * bhp;
                            std::uint32_t a;
                            if (t32) a = gs::Gs::addr32(tbp, tbw, x, y);
                            else if (t16) a = gs::Gs::addr16(tbp, tbw, x, y, tpsm == 0xa || tpsm == 0x3a);
                            else if (tpsm == 0x13) a = gs::Gs::addr8(tbp, tbw, x, y);
                            else a = gs::Gs::addr4(tbp, tbw, x, y) >> 1;
                            note(a & ~255u);
                        }
                    if (tpsm == 0x13 || tpsm == 0x14 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c) {
                        const std::uint32_t cb = bits(tex0, 37, 14) * 256;
                        for (std::uint32_t k = 0; k < 4; ++k) note(cb + k * 256);
                    }
                    if (r1 <= r0) continue;
                    y0 = std::max(y0, r0);
                    y1 = std::min(y1, r1);
                    if (y1 <= y0) continue;
                    // rows an upload rewrote since (applied now): the memory's
                    if (rt2.pend_hi > rt2.pend_lo && y0 >= rt2.pend_lo && y1 <= rt2.pend_hi) {
                        flush_batch();
                        end_rendering();
                        apply_pending(gs, rt2);
                    }
                    if (!rt2.gpu_dirty || y1 <= rt2.gd_lo || y0 >= rt2.gd_hi) continue;
                }
                if (stats_) {
                    static int n = 0;
                    if (n++ % 50 == 0)
                        std::fprintf(stderr, "[%s] texture at block %x (psm %x, %u wide, %dx%d, clut %x) runs into the target at block %x (psm %x): rows %u..%u downloaded\n", tag_, tbp, tpsm, tbw * 64, tw, th,
                                     bits(tex0, 37, 14), rt2.fbp, rt2.psm, y0, y1);
                }
                if (tie) {  // (as above)
                    ++st_tie_why_[0];
                    draw_tie_cpu(gs, p);
                    return;
                }
                download(gs, rt2, y0, y1);
                any = true;
            }
            if (any) {
                {
                    MemLock lock(mem_mu_);
                    if (gs::g_race_check != nullptr) race_tex(tex0, "redecode");
                    redecoded = gs.texture_at_kick(tex0, s.texa);
                }
                img = redecoded.get();
            }
        }
        // mipmapped (TEX1 MXL > 0, MMIN 2..5): the levels the pixels may pick in one image (mip_atlas)
        static const bool no_mip = std::getenv("RAC2_NO_MIP") != nullptr;
        const std::uint32_t mmin_m = bits(s.tex1, 6, 3), mxl_m = std::min(bits(s.tex1, 2, 3), 3u);
        const bool mipped = !from_rt && !no_mip && img == p.tex.get() && mxl_m != 0 && mmin_m >= 2 && mmin_m <= 5 && bits(s.prim, 8, 1) == 0;
        bool atlas = false;
        if (!from_rt) {
            GsImage* ti = nullptr;
            if (mipped && p.mip_n > 0) {
                std::uint32_t aw, ah;
                ti = mip_atlas(p, aw, ah);
                atlas = ti != nullptr;
            }
            if (ti == nullptr && img != nullptr) ti = texture(*img);
            if (ti == nullptr) return;
            arange_img = img;
            arange_mip = mipped;
            k.tex = ti;
            pu.toff[2] = 1;
            pu.tsize[0] = img->w;
            pu.tsize[1] = img->h;
        }
        pu.tsize[2] = static_cast<std::int32_t>(bits(s.clamp, 0, 2));
        pu.tsize[3] = static_cast<std::int32_t>(bits(s.clamp, 2, 2));
        pu.region[0] = static_cast<std::int32_t>(bits(s.clamp, 4, 10));
        pu.region[1] = static_cast<std::int32_t>(bits(s.clamp, 14, 10));
        pu.region[2] = static_cast<std::int32_t>(bits(s.clamp, 24, 10));
        pu.region[3] = static_cast<std::int32_t>(bits(s.clamp, 34, 10));
        pu.flags |= 1u;
        if (bits(s.prim, 8, 1) != 0) pu.flags |= 2u;
        pu.flags |= bits(tex0, 35, 2) << 2;
        if (bits(tex0, 34, 1) != 0) pu.flags |= 16u;
        // TEX1's filters (bilinear; no mipmaps: the base level's filter); not the textures read pixel by pixel (a T8 one
        // inside a frame too: the shader's bilinear reads its four texels through the CLUT, as the GS)
        static const bool nearest = std::getenv("RAC2_NEAREST") != nullptr;
        const std::uint64_t t1 = s.tex1;
        const std::uint32_t mmag = bits(t1, 5, 1), mmin = bits(t1, 6, 3);
        const std::uint32_t min_lin = mmin == 1 || mmin == 4 || mmin == 5 ? 1u : 0u;
        if (!nearest && (mmag | min_lin) != 0 && !fetch)
            pu.filter = 1u | (mmag << 1) | (min_lin << 2) | (bits(t1, 0, 1) << 3) | (bits(t1, 19, 2) << 4) | (bits(t1, 32, 12) << 8);
        if (mipped) {
            pu.mip = 128u | (atlas ? static_cast<std::uint32_t>(p.mip_n & 3) : 0u) | (static_cast<std::uint32_t>(p.mip_lo & 3) << 2) |
                     ((mmin_m == 3 || mmin_m == 5) ? 16u : 0u) | (mxl_m << 5);
            if (pu.filter == 0) pu.filter = (bits(t1, 0, 1) << 3) | (bits(t1, 19, 2) << 4) | (bits(t1, 32, 12) << 8);  // (the LOD's terms)
        }
    }
    if (bits(s.prim, 5, 1) != 0) {
        pu.flags |= 32u;
        pu.fogcol = bits(s.fogcol, 0, 24);
    }
    if (bits(s.fba, 0, 1) != 0) pu.flags |= 1u << 19;

    // the alpha test
    const bool ate = bits(s.test, 0, 1) != 0;
    const std::uint32_t atst = bits(s.test, 1, 3), aref = bits(s.test, 4, 8), afail = bits(s.test, 12, 2);
    bool two = false;
    if (ate && atst != 1) {
        pu.flags |= 64u | (atst << 7) | (aref << 10);
        two = afail != 0;
    }
    // the destination alpha test: the shader reads the target's pixel (local read) and drops those whose alpha's top bit is not DATM
    // (gs_fetch.frag untextured or reading its target; gs_dst.frag with any other texture)
    bool dstread = false;
    if (bits(s.test, 14, 1) != 0) {
        const bool tme_on = (pu.flags & 1u) != 0;
        if (caps_.fetch && fpsm == CT32 && (!tme_on || fetch || caps_.dst_read)) {
            if (fetch) {
                // (the target is the texture already: gs_fetch.frag reads both)
            } else if (!tme_on) {
                fetch = true;
                k.tex = rt->color;
                k.pad |= 1u;
                ++st_fetches_;
            } else {
                dstread = true;
            }
            pu.flags |= (1u << 22) | (bits(s.test, 15, 1) << 23);
        } else if (!warned_date_) {
            warned_date_ = true;
            std::fprintf(stderr, "[%s] DATE (destination alpha test) is not drawn here (psm %x, textured %d)\n", tag_, fpsm, tme_on ? 1 : 0);
        }
    }

    // depth
    const bool zte = bits(s.test, 16, 1) != 0;
    const std::uint32_t ztst = bits(s.test, 17, 2);
    k.cmp = !zte ? kGsAlways
            : ztst == 0 ? kGsNever
            : ztst == 1 ? kGsAlways
            : ztst == 2 ? kGsGreaterOrEqual
                        : kGsGreater;
    k.dwrite = zte && !zmsk ? 1u : 0u;

    // blending
    std::uint32_t mask = 15u;
    if (fpsm == CT24 || fpsm == Z24) mask &= ~8u;
    for (int i = 0; i < 4; ++i)
        if (((fbmsk >> (8 * i)) & 0xffu) == 0xffu) mask &= ~(1u << i);
    std::uint32_t pkey = 0;
    k.bconst = 0.0f;
    if (bits(s.prim, 6, 1) != 0) {
        const std::uint32_t a = bits(s.alpha, 0, 2), b = bits(s.alpha, 2, 2), c = bits(s.alpha, 4, 2), d = bits(s.alpha, 6, 2);
        const std::uint32_t fix = bits(s.alpha, 32, 8);
        const int ds = static_cast<int>(a == 0) - static_cast<int>(b == 0);
        const int dd = static_cast<int>(a == 1) - static_cast<int>(b == 1);
        const bool sd = d == 0, cd = d == 1;
        const bool neg_s = ds < 0 && !sd;
        std::uint32_t f = kGsSrc1Alpha, omf = kGsOneMinusSrc1Alpha;
        if (c == 1 && (fpsm == CT24 || fpsm == Z24)) {  // a 24-bit frame has no alpha: Ad is 0x80 (1.0)
            f = kGsOne;
            omf = kGsZero;
        } else if (c == 1 && fpsm == CT32 && (fetch || caps_.dst_read)) {  // Ad read by the shader (SRC1 its factor)
            dstread = dstread || !fetch;
        } else if (c == 1) {
            f = kGsDstAlpha;
            omf = kGsOneMinusDstAlpha;
            if (!warned_ad_) {
                warned_ad_ = true;
                std::fprintf(stderr, "[%s] blending with C = Ad: approximated\n", tag_);
            }
        } else if (c == 2) {
            f = kGsConstantAlpha;
            omf = kGsOneMinusConstantAlpha;
            k.bconst = std::min(1.0f, static_cast<float>(fix) / 128.0f);
        }
        std::uint32_t dst = kGsZero;
        bool neg_d = false;
        if (dd == 0) dst = cd ? kGsOne : kGsZero;
        else if (dd > 0) dst = cd ? kGsOne : f;  // (1 + C: as 1)
        else if (cd) dst = omf;
        else {
            dst = f;
            neg_d = true;
        }
        std::uint32_t op = kGsAdd;
        std::uint32_t srcf = kGsOne;
        if (!neg_s && neg_d) op = kGsSubtract;
        else if (neg_s && !neg_d) op = kGsReverseSubtract;
        else if (neg_s && neg_d) srcf = dst = kGsZero;
        const bool ad_read = c == 1 && f == kGsSrc1Alpha;
        pu.blend = 1u | ((c == 0 ? 0u : c == 2 ? 1u : ad_read ? 3u : 2u) << 1) | ((a == 0) ? 8u : 0u) | ((b == 0) ? 16u : 0u) | (sd ? 32u : 0u) |
                   (neg_s ? 64u : 0u) | (fix << 8);
        if (bits(s.pabe, 0, 1) != 0 && op == kGsAdd && dst == kGsSrc1Alpha) pu.blend |= 128u;
        pkey = 1u | (static_cast<std::uint32_t>(op) << 1) | (static_cast<std::uint32_t>(srcf) << 3) | (static_cast<std::uint32_t>(dst) << 8);
    }
    if (tie) {
        pkey |= kGsPipeTie;
        pu.xyoff = bits(s.xyoffset, 0, 16) | bits(s.xyoffset, 32, 16) << 16;
    }
    if (fetch) pkey |= kGsPipeFetch;
    else if (dstread) {
        pkey |= kGsPipeDst;
        k.pad |= 3u;
    }
    k.pipe = pkey | (mask << 13);

    // the scissor, in the target's pixels
    const std::int32_t sc = scale_;
    k.sc.x = std::max(0, sx0) * sc;
    k.sc.y = std::max(0, sy0) * sc;
    const std::int32_t sw = (std::min(sx1, static_cast<int>(fbw * 64) - 1) - std::max(0, sx0) + 1) * sc;
    const std::int32_t sh = (std::min(sy1, static_cast<int>(kRtRows) - 1) - std::max(0, sy0) + 1) * sc;
    if (sw <= 0 || sh <= 0) return;
    k.sc.w = static_cast<std::uint32_t>(sw);
    k.sc.h = static_cast<std::uint32_t>(sh);

    // the fragments' alpha bounded (the vertices', the texture's): a test all of them pass, or all fail, is one half only
    int one_half = 0;  // 1 the passing one, 2 the failing one
    static const bool no_one_half = std::getenv("RAC2_NO_ONE_HALF") != nullptr;  // (testing)
    if (two && !no_one_half && (!tme_reg || arange_img != nullptr)) {
        std::uint32_t vlo = 255, vhi = 0;
        for (std::size_t i = 0; i < p.v.size(); ++i) {
            vlo = std::min<std::uint32_t>(vlo, p.v[i].a);
            vhi = std::max<std::uint32_t>(vhi, p.v[i].a);
        }
        if (tie)  // (the instance's colours)
            for (const std::uint32_t c : p.tie->col) {
                vlo = std::min(vlo, c >> 24);
                vhi = std::max(vhi, c >> 24);
            }
        std::uint32_t lo = vlo, hi = vhi;
        const std::uint32_t tfx = bits(s.tex0, 35, 2);
        if (tme_reg && bits(s.tex0, 34, 1) != 0) {
            std::uint32_t r = alpha_range(*arange_img);
            if (arange_mip)
                for (int i = 0; i < p.mip_n && i < 3; ++i)
                    if (p.mip_tex[i]) {
                        const std::uint32_t m = alpha_range(*p.mip_tex[i]);
                        r = std::min(r & 255u, m & 255u) | std::max(r >> 8, m >> 8) << 8;
                    }
            const std::uint32_t tlo = r & 255u, thi = r >> 8;
            if (tfx == 0) lo = std::min(255u, vlo * tlo / 128), hi = std::min(255u, vhi * thi / 128);
            else if (tfx == 2) lo = std::min(255u, tlo + vlo), hi = std::min(255u, thi + vhi);
            else lo = tlo, hi = thi;
        }
        auto pass = [&](std::uint32_t a) {
            switch (atst) {
            case 0: return false;
            case 2: return a < aref;
            case 3: return a <= aref;
            case 4: return a == aref;
            case 5: return a >= aref;
            case 6: return a > aref;
            case 7: return a != aref;
            default: return true;
            }
        };
        const bool in = aref >= lo && aref <= hi;
        bool all_pass, all_fail;
        if (atst == 4) all_pass = lo == hi && lo == aref, all_fail = !in;
        else if (atst == 7) all_pass = !in, all_fail = lo == hi && lo == aref;
        else all_pass = pass(lo) && pass(hi), all_fail = !pass(lo) && !pass(hi);
        one_half = all_pass ? 1 : all_fail ? 2 : 0;
    }

    GsDrawKey k2;
    if (two) {
        k2 = k;
        k2.push.flags |= 1u << 18;
        std::uint32_t mask2 = mask;
        if (afail == 1) k2.dwrite = 0;
        else if (afail == 2) mask2 = 0;
        else {
            mask2 &= 7u;
            k2.dwrite = 0;
        }
        k2.pipe = pkey | (mask2 << 13);
        if (one_half != 0) {
            if (one_half == 2) k = k2;
            two = false;
            ++st_two_one_;
        }
    }

    static const bool no_cover = std::getenv("RAC2_NO_COVER") != nullptr;  // (testing)
    // (a tie's strips whose pixels must be checked against the batch's -- cover: their triangles made here for the coverage, drawn
    // by tie.vert)
    const bool tie_cov = tie && (two || (k.pad & 1u) != 0) && !two_exact_ && !no_cover;
    GsImage* depth = depth_for(zbp, rt->color->w, rt->color->h);
    if (depth == nullptr) return;
    if (rt->pend_hi > rt->pend_lo && cur_rt_ == rt) {  // (an upload since: drawn before this primitive)
        flush_batch();
        end_rendering();
    }
    set_target(rt, depth);
    if (!rendering_ && rt->pend_hi > rt->pend_lo) apply_pending(gs, *rt);
    if (!rt->gpu_dirty) rt->gd_lo = rt->gd_hi = static_cast<std::uint32_t>(by0);
    rt->gpu_dirty = true;
    rt->gd_lo = std::min(rt->gd_lo, static_cast<std::uint32_t>(by0));
    rt->gd_hi = std::max(rt->gd_hi, static_cast<std::uint32_t>(by1) + 1);
    rt->add_dirty(bx0, by0, bx1 + 1, by1 + 1);

    // the vertices
    const bool flat = bits(s.prim, 3, 1) == 0;
    const bool fst = bits(s.prim, 8, 1) != 0;
    auto put = [&](GsVertex& o, const gs::Vertex& v, const gs::Vertex& col) {
        o.x = v.x;
        o.y = v.y;
        o.z = v.z;
        o.rgba = static_cast<std::uint32_t>(col.r) | (static_cast<std::uint32_t>(col.g) << 8) | (static_cast<std::uint32_t>(col.b) << 16) |
                 (static_cast<std::uint32_t>(col.a) << 24);
        if (fst) {
            o.s = v.u;
            o.t = v.v;
            o.q = 1.0f;
        } else {
            o.s = v.s;
            o.t = v.t;
            o.q = v.q;
        }
        o.fog = static_cast<float>(v.fog);
    };
    if (tie) {  // (tie.vert: per vertex its instance's record and its template's vertex)
        const mrp::TieDraw& d = *p.tie;
        const mrp::TiePlan& pl = d.t->plan;
        const mrp::TieGroup& g = pl.groups[p.tie_group];
        const std::uint32_t ib = tie_record(d, tie_base(*d.t));
        if (ib == UINT32_MAX) {
            ++st_tie_why_[3];
            draw_tie_cpu(gs, p);
            return;
        }
        const bool strip = (g.prim & 7) == 4;
        std::uint32_t n = 0;
        for (std::uint32_t si = g.strip_first; si < g.strip_first + g.strip_n; ++si) n += strip ? pl.strips[si].n - 2 : pl.strips[si].n / 3 * 3 / 3;
        const std::uint32_t unit = tie_unit();
        Slot& sl = slots_[slot_i_];
        const std::size_t chk0 = sl.tie_expect.size();
        const bool chk = tie_verify_ && chk0 + 3 * n <= sl.tie_chk->size / 32;
        // the references: per vertex its instance's record and its vertex (a moby chunk's: its occurrence | ADC << 15) | its colour's << 16
        thread_local std::vector<std::uint32_t> refs;
        refs.resize(6 * static_cast<std::size_t>(n));
        std::uint32_t* rp = refs.data();
        for (std::uint32_t si = g.strip_first; si < g.strip_first + g.strip_n; ++si) {
            const mrp::TieStrip& sp = pl.strips[si];
            const std::uint16_t* ix = &pl.vidx[sp.first];
            const std::uint32_t ntri = strip ? sp.n - 2 : sp.n / 3;
            for (std::uint32_t t = 0; t < ntri; ++t) {
                const std::uint32_t i = strip ? t : 3 * t;
                const std::uint32_t c = flat ? ix[i + 2] : 0xffffffffu;
                for (std::uint32_t j = 0; j < 3; ++j, rp += 2) {
                    rp[0] = ib;
                    rp[1] = ix[i + j] | ((c == 0xffffffffu ? ix[i + j] : c) & 0x7fffu) << 16;
                }
            }
        }
        thread_local std::vector<gs::Vertex> ev;
        if (chk || tie_cov) mrp::tie_triangles(d, p.tie_group, s.xyoffset, flat, ev);
        if (tie_cov && ev.size() != 3 * static_cast<std::size_t>(n)) {
            ++st_tie_why_[2];
            draw_tie_cpu(gs, p);
            return;
        }
        // vertices [v0, v1) handed on (false: no room)
        auto emit = [&](std::uint32_t v0, std::uint32_t v1) {
            if (v1 <= v0) return true;
            auto* ob = static_cast<std::uint8_t*>(add_units(k, two ? &k2 : nullptr, v1 - v0, unit));
            if (ob == nullptr) return false;
            if (unit == 8) {
                std::memcpy(ob, &refs[2 * static_cast<std::size_t>(v0)], 8 * static_cast<std::size_t>(v1 - v0));
            } else {  // (checked: 12 bytes each, the check's index third)
                for (std::uint32_t v = v0; v < v1; ++v, ob += 12) {
                    const std::uint32_t r[3] = {refs[2 * v], refs[2 * v + 1], chk ? static_cast<std::uint32_t>(chk0 + v + 1) : 0u};
                    std::memcpy(ob, r, 12);
                }
            }
            return true;
        };
        if (!tie_cov) {
            if (!emit(0, 3 * n)) return;
        } else {
            // as a run's triangles: each checked against the batch's pixels (those with finite coordinates), the batch drawn first where
            // one is covered already; the triangles in between handed on together
            const int zmode = !zte || ztst == 1 || (k.pad & 1u) != 0 ? 0 : ztst == 2 ? 1 : 2;
            std::uint32_t pend = 0;
            for (std::uint32_t t = 0; t < n; ++t) {
                const gs::Vertex* v = &ev[3 * static_cast<std::size_t>(t)];
                const bool fin = finite(v, 3);
                if (fin && cover(3, v, 3, sx0, sy0, sx1, sy1, zmode, false)) {
                    if (!emit(pend, 3 * t)) return;
                    pend = 3 * t;
                    flush_batch();
                    ++st_two_breaks_;
                }
                if (fin) cover(3, v, 3, sx0, sy0, sx1, sy1, zmode, true);
            }
            if (!emit(pend, 3 * n)) return;
            ++st_tie_cov_;
        }
        if (chk) sl.tie_expect.insert(sl.tie_expect.end(), ev.begin(), ev.begin() + std::min<std::size_t>(ev.size(), 3 * static_cast<std::size_t>(n)));
        ++st_tie_gpu_;
        return;
    }
    // (a primitive reading its target -- gs_fetch / gs_dst.frag -- sees what the batch's earlier ones drew there only from another
    // draw: any pixel covered twice breaks the batch)
    const bool reads = (k.pad & 1u) != 0;
    const bool cov = (two || reads) && !two_exact_ && !no_cover;
    const int zmode = !zte || ztst == 1 || reads ? 0 : ztst == 2 ? 1 : 2;
    if (p.type == 3) {  // (a run: its triangles in order, those with finite coordinates)
        const std::size_t n = p.v.size() / 3;
        if (!cov) {
            std::size_t m = 0;
            for (std::size_t t = 0; t < n; ++t) m += finite(&p.v[3 * t], 3) ? 1 : 0;
            GsVertex* o = add(k, two ? &k2 : nullptr, static_cast<std::uint32_t>(3 * m));
            if (o == nullptr) return;
            for (std::size_t t = 0; t < n; ++t) {
                const gs::Vertex* v = &p.v[3 * t];
                if (!finite(v, 3)) continue;
                for (int i = 0; i < 3; ++i) put(*o++, v[i], flat ? v[2] : v[i]);
            }
            return;
        }
        for (std::size_t t = 0; t < n; ++t) {
            const gs::Vertex* v = &p.v[3 * t];
            if (!finite(v, 3)) continue;
            if (cover(3, v, 3, sx0, sy0, sx1, sy1, zmode, false)) {  // (a pixel the batch covers already: the batch drawn first)
                flush_batch();
                ++st_two_breaks_;
            }
            GsVertex* o = add(k, two ? &k2 : nullptr, 3);
            if (o == nullptr) return;
            for (int i = 0; i < 3; ++i) put(o[i], v[i], flat ? v[2] : v[i]);
            cover(3, v, 3, sx0, sy0, sx1, sy1, zmode, true);
        }
        return;
    }
    if (cov && cover(p.type, p.v.data(), p.v.size(), sx0, sy0, sx1, sy1, zmode, false)) {  // (a pixel the batch covers already: the batch drawn first)
        flush_batch();
        ++st_two_breaks_;
    }
    switch (p.type) {
    case 6: {
        const gs::Vertex& v0 = p.v[0];
        const gs::Vertex& v1 = p.v[1];
        const gs::Vertex& l = v0.x <= v1.x ? v0 : v1;
        const gs::Vertex& r = v0.x <= v1.x ? v1 : v0;
        const gs::Vertex& t = v0.y <= v1.y ? v0 : v1;
        const gs::Vertex& b = v0.y <= v1.y ? v1 : v0;
        auto corner = [&](GsVertex& o, const gs::Vertex& hx, const gs::Vertex& vy) {
            gs::Vertex c = v1;
            c.x = hx.x;
            c.u = hx.u;
            c.s = hx.s;
            c.y = vy.y;
            c.v = vy.v;
            c.t = vy.t;
            put(o, c, v1);
        };
        GsVertex* o = add(k, two ? &k2 : nullptr, 6);
        if (o == nullptr) return;
        corner(o[0], l, t);
        corner(o[1], r, t);
        corner(o[2], l, b);
        corner(o[3], r, t);
        corner(o[4], r, b);
        corner(o[5], l, b);
        break;
    }
    default: {  // lines and points: one pixel wide quads
        const gs::Vertex& v0 = p.v[0];
        const gs::Vertex& v1 = p.type == 0 ? p.v[0] : p.v[1];
        const bool xmajor = std::fabs(v1.x - v0.x) >= std::fabs(v1.y - v0.y);
        const float ox = xmajor ? 0.0f : 1.0f, oy = xmajor ? 1.0f : 0.0f;
        gs::Vertex a = v0, b = v1, c = v0, d = v1;
        if (p.type == 0) {
            b.x += 1.0f;
            d.x += 1.0f;
            c.y += 1.0f;
            d.y += 1.0f;
        } else {
            c.x += ox;
            c.y += oy;
            d.x += ox;
            d.y += oy;
        }
        GsVertex* o = add(k, two ? &k2 : nullptr, 6);
        if (o == nullptr) return;
        const gs::Vertex& last = p.type == 0 ? v0 : v1;
        put(o[0], a, flat ? last : a);
        put(o[1], b, flat ? last : b);
        put(o[2], c, flat ? last : c);
        put(o[3], b, flat ? last : b);
        put(o[4], d, flat ? last : d);
        put(o[5], c, flat ? last : c);
        break;
    }
    }
    if (cov) cover(p.type, p.v.data(), p.v.size(), sx0, sy0, sx1, sy1, zmode, true);
}

// a run's triangles drawn one by one
void GsCore::draw_split(gs::Gs& gs, const gs::Primitive& p) {
    gs::Primitive& o = one_;
    o.type = 3;
    o.st = p.st;
    o.tex = p.tex;
    o.mip_lo = p.mip_lo;
    o.mip_n = p.mip_n;
    for (int l = 0; l < 3; ++l) {
        o.mip_tex0[l] = p.mip_tex0[l];
        o.mip_tex[l] = p.mip_tex[l];
    }
    o.vu = p.vu;
    o.moby = p.moby;
    o.wide = p.wide;
    o.sub = p.sub;
    o.vu_start = p.vu_start;
    o.fx = p.fx;
    o.fx_id = p.fx_id;
    for (std::size_t t = 0; t + 3 <= p.v.size(); t += 3) {
        o.v.assign(p.v.begin() + static_cast<std::ptrdiff_t>(t), p.v.begin() + static_cast<std::ptrdiff_t>(t + 3));
        draw(gs, o);
    }
    o.tex.reset();
    for (auto& m : o.mip_tex) m.reset();
}

void GsCore::upload(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w,
                  std::uint32_t h) {
    (void)gs;
    if (rts_.empty() || h == 0) return;
    // the transfer's blocks: [lo, hi) of the local memory
    const auto [lo, hi] = gs::transfer_bytes(bp, bw, psm, x, y, w, h);
    for (auto& r : rts_) {
        Rt& rt = *r;
        if (rt.rows == 0 || rt.lo() >= hi || rt.hi() <= lo) continue;
        const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
        const std::uint32_t y0 = (std::max(lo, rt.lo()) - rt.lo()) / row_bytes * pr;
        const std::uint32_t y1 = std::min(rt.rows, (std::min(hi, rt.hi()) - rt.lo() + row_bytes - 1) / row_bytes * pr);
        if (y1 <= y0) continue;
        if (cur_rt_ == &rt) {  // what was drawn before goes first
            flush_batch();
            end_rendering();
        }
        if (rt.pend_hi > rt.pend_lo) {
            rt.pend_lo = std::min(rt.pend_lo, y0);
            rt.pend_hi = std::max(rt.pend_hi, y1);
        } else {
            rt.pend_lo = y0;
            rt.pend_hi = y1;
        }
        rt.copy_valid = false;
    }
}

void GsCore::store(gs::Gs& gs, std::uint32_t bp, std::uint32_t, std::uint32_t) {
    Rt* rt = rt_at(bp * 256);
    if (rt != nullptr && rt->gpu_dirty) download(gs, *rt);
}

GsCore::Present* GsCore::present_target(std::uint32_t w, std::uint32_t h) {
    if (w != ring_w_ || h != ring_h_) {
        for (int i = 0; i < kPresent; ++i) {
            auto p = std::make_unique<Present>();
            p->img = dev_->make_image(GsImageKind::Present, w, h);
            if (p->img == nullptr) return nullptr;
            ring_[i] = p.get();
            present_.push_back(std::move(p));
        }
        ring_w_ = w;
        ring_h_ = h;
        ring_next_ = 0;
    }
    Present* p = ring_[ring_next_];
    ring_next_ = (ring_next_ + 1) % kPresent;
    return p;
}

void GsCore::publish(Present* p, std::uint32_t w, std::uint32_t h) {
    std::lock_guard<std::mutex> lock(pic_m_);
    latest_.handle = p != nullptr ? dev_->picture(p->img) : nullptr;
    latest_.w = static_cast<int>(w);
    latest_.h = static_cast<int>(h);
}

// A new resolution: every target's pixels to the local memory, the targets and depth buffers dropped; the next draws make
// them again at the new size, from the local memory (the depth buffers cleared: a frame drawn from here on clears its own)
void GsCore::rescale(gs::Gs& gs, int n) {
    flush_batch();
    end_rendering();
    while (!rts_.empty()) drop_rt(gs, rts_.size() - 1);
    cur_depth_ = nullptr;
    for (auto& [k, d] : depths_) trash(d);
    depths_.clear();
    scale_ = n;
    std::fprintf(stderr, "[%s] scale %d\n", tag_, scale_);
}

void GsCore::vsync(gs::Gs& gs, const gs::Pcrtc& crtc) {
    ++vsyncs_;
    flush_batch();
    end_rendering();
    static const char* const scale_at = std::getenv("RAC2_SCALE_AT");  // (testing) <vsync>:<n>: set_scale(n) at that vsync
    if (scale_at != nullptr && std::strtoull(scale_at, nullptr, 10) == vsyncs_)
        if (const char* c = std::strchr(scale_at, ':')) set_scale(std::atoi(c + 1));
    if (const int n = want_scale_.exchange(0); n != 0 && n != scale_) rescale(gs, n);
    Present* shown = nullptr;
    std::uint32_t pw = 0, ph = 0;
    const bool en1 = bits(crtc.pmode, 0, 1) != 0, en2 = bits(crtc.pmode, 1, 1) != 0;
    if (en1 || en2) {
        const std::uint64_t fb = en1 ? crtc.dispfb1 : crtc.dispfb2, disp = en1 ? crtc.display1 : crtc.display2;
        const std::uint32_t fbp = bits(fb, 0, 9) * 32;
        const int dbx = static_cast<int>(bits(fb, 32, 11)), dby = static_cast<int>(bits(fb, 43, 11));
        const int magh = static_cast<int>(bits(disp, 23, 4)) + 1, magv = static_cast<int>(bits(disp, 27, 2)) + 1;
        int w = (static_cast<int>(bits(disp, 32, 12)) + 1) / magh, h = (static_cast<int>(bits(disp, 44, 11)) + 1) / magv;
        if (bits(crtc.smode2, 0, 1) != 0 && bits(crtc.smode2, 1, 1) != 0) h /= 2;
        Rt* rt = nullptr;
        for (auto& r : rts_)
            if (r->fbp == fbp && r->rows != 0) rt = r.get();
        if (w > 0 && h > 0 && w <= 2048 && h <= 2048) {
            if (rt != nullptr) {
                apply_pending(gs, *rt);
                pw = static_cast<std::uint32_t>(w * scale_);
                ph = static_cast<std::uint32_t>(h * scale_);
                shown = present_target(pw, ph);
                if (shown != nullptr) {
                    const std::int32_t sx = dbx * scale_, sy = dby * scale_;
                    const std::int32_t cw = std::min(static_cast<std::int32_t>(pw), static_cast<std::int32_t>(rt->color->w) - sx);
                    const std::int32_t ch = std::min(static_cast<std::int32_t>(ph), static_cast<std::int32_t>(rt->color->h) - sy);
                    dev_->present_copy(rt->color, shown->img, sx, sy, std::max(cw, 0), std::max(ch, 0));
                }
            } else {  // a frame the GPU never drew: the local memory's
                std::vector<std::uint32_t> rgba;
                int rw = 0, rh = 0;
                if (gs::read_display(gs, crtc, rgba, rw, rh)) {
                    pw = static_cast<std::uint32_t>(rw);
                    ph = static_cast<std::uint32_t>(rh);
                    shown = present_target(pw, ph);
                    GsBuffer* buf;
                    std::uint64_t off;
                    std::uint8_t* dst = shown != nullptr ? stage(static_cast<std::uint64_t>(pw) * ph * 4, buf, off) : nullptr;
                    if (dst != nullptr) {
                        std::memcpy(dst, rgba.data(), static_cast<std::size_t>(pw) * ph * 4);
                        dev_->present_upload(shown->img, buf, off);
                    } else {
                        shown = nullptr;
                    }
                }
            }
        }
    }
    submit_slot();
    publish(shown, pw, ph);
    slot_i_ = (slot_i_ + 1) % kSlots;
    begin_slot();

    // textures unused for a while (and done on the GPU) freed
    reclaim_textures(vsyncs_ % 120 == 0);
    if (stats_ && vsyncs_ % 60 == 0) {
        std::fprintf(stderr, "[%s] waits over 60 vsyncs: fence %.1f ms, queue lock %.1f ms\n", tag_, st_fence_us_ / 1000.0, st_lock_us_ / 1000.0);
        st_fence_us_ = st_lock_us_ = 0;
        std::fprintf(stderr, "[%s] vsync %llu: %llu prims, %llu draws, %llu texture uploads, %llu copies, %llu in-place reads, %llu T8-in-frame, %llu downloads, %llu rows up; %zu textures, %zu targets\n", tag_,
                     static_cast<unsigned long long>(vsyncs_), static_cast<unsigned long long>(st_prims_), static_cast<unsigned long long>(st_draws_),
                     static_cast<unsigned long long>(st_tex_up_), static_cast<unsigned long long>(st_copies_),
                     static_cast<unsigned long long>(st_fetches_), static_cast<unsigned long long>(st_t8_), static_cast<unsigned long long>(st_downloads_), static_cast<unsigned long long>(st_rows_up_), texs_.size(), rts_.size());
        std::fprintf(stderr, "[%s]   batch breaks: room %llu pipe %llu set %llu tex %llu region %llu flags %llu other-push %llu scissor %llu depth/blend-const %llu; overlaps (AFAIL, reads) %llu, AFAIL one half %llu\n", tag_,
                     (unsigned long long)st_break_[0], (unsigned long long)st_break_[1], (unsigned long long)st_break_[2], (unsigned long long)st_break_[3],
                     (unsigned long long)st_break_[4], (unsigned long long)st_break_[5], (unsigned long long)st_break_[6], (unsigned long long)st_break_[7],
                     (unsigned long long)st_break_[8], (unsigned long long)st_two_breaks_, (unsigned long long)st_two_one_);
        std::fprintf(stderr, "[%s]   type 9 (ties, moby chunks): %llu by tie.vert (%llu with the coverage), %llu triangles made here (texture from a target "
                     "%llu, no room %llu, cover %llu, no record %llu)\n", tag_, (unsigned long long)st_tie_gpu_, (unsigned long long)st_tie_cov_,
                     (unsigned long long)st_tie_cpu_,
                     (unsigned long long)st_tie_why_[0], (unsigned long long)st_tie_why_[1], (unsigned long long)st_tie_why_[2],
                     (unsigned long long)st_tie_why_[3]);
        st_tie_gpu_ = st_tie_cpu_ = st_tie_cov_ = 0;
        for (auto& w : st_tie_why_) w = 0;
        for (auto& b : st_break_) b = 0;
        st_two_breaks_ = st_two_one_ = 0;
        st_prims_ = st_draws_ = st_tex_up_ = st_copies_ = st_fetches_ = st_t8_ = st_downloads_ = st_rows_up_ = 0;
    }
}

bool GsCore::picture(GpuPicture& out) {
    std::lock_guard<std::mutex> lock(pic_m_);
    if (latest_.handle == nullptr) return false;
    out = latest_;
    return true;
}


}  // namespace

std::unique_ptr<GsRenderer> create_gs_core(std::unique_ptr<GsDevice> device, std::string& error) {
    auto gs = std::make_unique<GsCore>(std::move(device));
    if (!gs->init(error)) return nullptr;
    return gs;
}

}  // namespace rac2::render
