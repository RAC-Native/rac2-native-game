// See gs_emu.h: rac2's parts around the engine's GS replica (rac-engine docs/gs-g6.md, step 3). From rac2's own replica (polish
// 9883cd7, native/1.0 8502200: runtime/gs/gs_emu.cpp), its game parts as they were there, the replica's now the engine's.
#include <runtime/vu/vu1.h>
#include <runtime/gs/gs_emu.h>
#include "menu_observer.h"
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/fx_native.h>
#include <runtime/mrp/sky_native.h>
#include <runtime/mrp/tie_mrp.h>

#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>

namespace rac2::gs {

namespace {
uint64_t r64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
uint32_t bits(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }
constexpr uint32_t CT32 = 0x00;

UploadHook g_upload_hook = nullptr;
UploadDoneHook g_upload_done_hook = nullptr;
TexFrameHook g_tex_frame_hook = nullptr;
DecodeHook g_decode_hook = nullptr;  // (testing: set_decode_hook)
StoreImageHook g_store_image_hook = nullptr;
// (RAC2_MRP_READER_FAST, 1 by default, as rc_gpu.cpp's reader_fast: Gs::mip_level_c in tie_draw_batch)
const bool g_reader_fast = std::getenv("RAC2_MRP_READER_FAST") == nullptr || std::atoi(std::getenv("RAC2_MRP_READER_FAST")) != 0;
std::atomic<float> g_hud_squeeze{1.0f};
}  // namespace

bool g_xfer_trace = false;
RaceCheck g_race_check = nullptr;

// ---- the replica's hooks: rac2's parts ----

struct Gs::Hooks final : rac::gs::Hooks {
    Gs& g;
    explicit Hooks(Gs& gs) : g(gs) {}
    bool kick(rac::gs::Gs&, Primitive& p) override { return g.kick(p); }
    void reg(rac::gs::Gs&, uint32_t r, uint64_t v, bool gif) override {
        if (g.reader_ != nullptr && !gif) g.reader_->reg(g, r, v);  // (a write not of the GIF data: the records', the hand-offs)
    }
    bool gif(rac::gs::Gs&, const uint8_t* p, uint32_t qwc) override {
        if (g.world_gif_ != nullptr) g.world_gif_(p, qwc);
        if (g.reader_mode_ != 1) return false;
        // (the MRP's reader parses in the replica's place: its writes and uploads made through parsed_*)
        g.reader_->data(g, p, qwc, g.vu_kick());
        return true;
    }
    void upload(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) override {
        if (g_upload_hook != nullptr) g_upload_hook(bp, bw, psm, x, y, w, h);  // (first: a drawing on another thread finishes what comes before)
        g.upload_started();
    }
    void upload_done() override {
        if (g_upload_done_hook != nullptr) g_upload_done_hook();
    }
    void store_image(uint32_t bp, uint32_t bw, uint32_t psm) override {
        if (g_store_image_hook != nullptr) g_store_image_hook(bp, bw, psm);
    }
    bool tex_frame(uint64_t tex0) override { return g_tex_frame_hook != nullptr && g_tex_frame_hook(tex0); }
    void pixel_changed(uint32_t a, uint32_t n, const uint8_t* before) override {
        if (!g.vundo_on_) return;  // (the substitute's uploads, put back before the real range)
        uint32_t w = 0;
        std::memcpy(&w, before, n);
        g.vundo_.push_back({a, n, w});
    }
    bool fast_upload() override { return !g.vundo_on_; }
    bool drop_image(int path) override { return g.reader_ != nullptr && g.reader_->drop_image(path); }
    void decoded(uint64_t tex0, const TexImage& img) override {
        if (g_decode_hook != nullptr) g_decode_hook(tex0, img);
    }
    void flush(rac::gs::Gs&) override { g.flush_part(); }
    void draw_begin(rac::gs::Gs&) override {
        if (g.scr_prim_ >= 0) g.screen_picture();  // (the frame's picture put back before this primitive)
    }
    bool packed_ok() override { return g.scr_prim_ < 0; }
};

// The VU1 side of the VIF1 stream: rac2's VU1 (the start handed on with the program's index above it: RAC2_PASS_STATS)
struct Gs::Vu1Side final : rac::gs::Vif1 {
    uint32_t data_bytes(uint32_t code) override { return vu1::vif_data_bytes(vu1::vu1_global(), code); }
    void command(uint32_t code, const uint8_t* data, const Kick& kick) override {
        vu1::vif1_command(vu1::vu1_global(), code, data, [&kick](const uint8_t* d, uint32_t q) { kick(d, q, vu1::g_last_start | vu1::g_last_prog << 12); });
    }
};

Gs::Gs() : hooks_(std::make_unique<Hooks>(*this)), vu1_(std::make_unique<Vu1Side>()) {
    set_hooks(hooks_.get());
    set_vif1(vu1_.get());
}
Gs::~Gs() = default;

Gs& gs_global() {
    static Gs gs;
    return gs;
}

// The first dimming pass can precede the actual pause picture. Wait
// for the tiled 24-bit upload of the back buffer in this frame.
bool Gs::menu_background_uploaded() const {
    for (const auto& upload : sq_uploads_)
        if (upload.first == 0x1e80 && upload.area >= 512 * 416) return true;
    return false;
}

bool Gs::menu_background_strip(const Primitive& p) const {
    return p.type == 6 && p.st.prim == 0x146 && (p.st.frame & 0x3f01ff) == 0x800f4 && p.v.size() == 2 &&
           p.v[0].y <= 1 && p.v[1].y >= 400 && menu_background_uploaded();
}

static MenuObserver menu_observer = nullptr;
void set_menu_observer(MenuObserver observer) { menu_observer = observer; }

// Both the replica and the MRP 2D reader can produce menu packets.
static bool consume_menu(const Gs& gs, const Primitive& p) {
    const auto target = p.st.frame & 0x3f01ff;
    return (target == 0x800f4 || target == 0x401df) && menu_observer && menu_observer(gs, p);
}

// a kicked primitive (the replica's, its state, vertices and textures made): the 2D's rules, its marks (false: not drawn now)
bool Gs::kick(Primitive& p) {
    if (consume_menu(*this, p)) return false;
    const bool ui = menu_background_strip(p) && p.v[0].x <= 1;
    squeeze_2d(p);
    // a substituted range: both kept, marked (the drawing takes the projected 3D from the substitute, the 2D from the real range)
    p.marks = marks_now() | (ui ? marks::kUiStart : 0);
    if (sub_drop_) ++sub_dropped_;
    return sink_rules(p);
}

// (rac2's replica's sink_prim) a primitive on its way to the sink: the sky's triangles kept as its state, the particles' quads paired,
// the particle held back put out first (false: not drawn now)
bool Gs::sink_rules(Primitive& p) {
    if (sky_ != nullptr && !p.vu && (p.type == 3 || p.type == 4)) {  // (the sky's triangles: their state kept, not drawn)
        const bool tme = bits(p.st.prim, 4, 1) != 0;
        if (tme && p.tex != nullptr && (sky_decodes_.empty() || sky_decodes_.back().first != p.st.tex0)) {
            bool have = false;
            for (const auto& [t0, img] : sky_decodes_) have = have || t0 == p.st.tex0;
            if (!have) sky_decodes_.emplace_back(p.st.tex0, p.tex);
        }
        if (!(tme ? sky_tex_ : sky_flat_)) {
            (tme ? sky_st_tex_ : sky_st_flat_) = p.st;
            (tme ? sky_tex_ : sky_flat_) = true;
            sky_off_ = p.st.xyoffset;
        }
        return false;
    }
    // (the MRP's effects: the particle program's billboards -- two triangles sharing a diagonal -- are sized with the projection's
    // horizontal scale both ways, so a widened view shrank them in height as well (at 32:9 2.67 times smaller, at 16:9 1.33): each
    // quad's vertices put that much further from its centre vertically, its size the 4:3 frame's. Their places are the game's)
    if (fx(p) == mrp::kFxParticles && p.vu && p.type == 3 && p.v.size() == 3 && mrp::fx_native_on() &&
        g_hud_squeeze.load(std::memory_order_relaxed) > 1.0001f) {
        auto same = [](const Vertex& a, const Vertex& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
        // (a billboard: its four corners at one depth; a quad laid in the world -- the ripples on the ground -- is projected already)
        const uint32_t z = p.v[0].z;
        if (part_open_ && same(part_.v[1], p.v[0]) && same(part_.v[2], p.v[1]) && part_.v[0].z == z && p.v[1].z == z && p.v[2].z == z) {
            const float k = g_hud_squeeze.load(std::memory_order_relaxed);
            const float cy = 0.5f * (p.v[0].y + p.v[1].y);  // (the shared diagonal's middle: the quad's centre)
            for (Vertex& v : part_.v) v.y = cy + (v.y - cy) * k;
            for (Vertex& v : p.v) v.y = cy + (v.y - cy) * k;
            part_open_ = false;
            emit(part_, true);
            return true;
        }
        flush_part();  // (a triangle not of a quad: as it is)
        part_ = p;
        part_open_ = true;
        return false;
    }
    flush_part();
    return true;
}

void Gs::flush_part() {
    if (!part_open_) return;
    part_open_ = false;
    emit(part_, true);
}

// (the MRP's 2D) the reader's primitive into the sink, in the place of the replica's
void Gs::emit_2d(Primitive& p) {
    if (consume_menu(*this, p)) return;
    // Keep the decision on the packet. The drawing thread can be several
    // transfers behind the reader when the back buffer changes role.
    p.marks &= ~marks::kUiStart;
    if (menu_background_strip(p) && p.v[0].x <= 1) p.marks |= marks::kUiStart;
    squeeze_2d(p);
    if (scr_prim_ >= 0) screen_picture();
    if (sink_rules(p)) emit(p, true);
}

namespace {
std::atomic<int> g_scene_marker{-1};
}  // namespace
void set_scene_marker(int type) { g_scene_marker.store(type, std::memory_order_relaxed); }

void Gs::parsed_reg(uint32_t r, uint64_t v) {
    r &= 0x7f;
    if (r == kSceneMarkerReg) {
        const int type = g_scene_marker.load(std::memory_order_relaxed);
        if (type < 0) return;
        if (scr_prim_ >= 0) screen_picture();
        flush_part();
        Primitive p;
        p.type = type;
        p.group = static_cast<uint32_t>(v);
        DrawState& s = p.st;  // (context 1's, as the host's 3D's: chain_walk)
        s.prim = reg(0x00), s.alpha = reg(0x42), s.test = reg(0x47), s.scissor = reg(0x40), s.fba = reg(0x4a);
        s.frame = reg(0x4c), s.zbuf = reg(0x4e), s.xyoffset = reg(0x18), s.fogcol = reg(0x3d);
        emit(p, false);
        return;
    }
    if (r == 0x04 || r == 0x0c || r == 0x05 || r == 0x0d) {  // (a vertex: the register, no kick -- the reader's)
        set_reg_raw(r, v);
        return;
    }
    write_reg(r, v);
}

void Gs::sky_mark(std::shared_ptr<const mrp::SkyFrame> f) {
    if (f == sky_) return;
    flush_run();
    if (sky_ != nullptr) {  // (the sky's end: its primitives, with the states its triangles had)
        const std::shared_ptr<const mrp::SkyFrame> s = std::move(sky_);
        sky_.reset();
        mrp::sky_primitives(*s, sky_tex_ ? &sky_st_tex_ : nullptr, sky_flat_ ? &sky_st_flat_ : nullptr, sky_off_, sky_decodes_,
                            [this](Primitive& p) { emit(p, false); });
    }
    sky_ = std::move(f);
    sky_tex_ = sky_flat_ = false;
    sky_decodes_.clear();
}

// (a host -> local transfer starts) into the frame: a type-7 primitive; the squeeze's pictures
void Gs::upload_started() {
    if (g_xfer_trace)
        std::fprintf(stderr, "[xfer] dir 0 bitbltbuf %016llx trxpos %016llx trxreg %016llx (after %zu prims)\n", (unsigned long long)reg(0x50),
                     (unsigned long long)reg(0x51), (unsigned long long)reg(0x52), primitives().size());
    if (scr_bw_ != 0) screen_transfer(bits(reg(0x50), 32, 14));
    {  // (squeeze_2d) a picture's blocks: the rows of pages (32 blocks each) its rectangle's rows are in
        const uint64_t bb = reg(0x50);
        const uint32_t dbp = bits(bb, 32, 14), dbw = std::max(1u, bits(bb, 48, 6)), psm = bits(bb, 56, 6) & 0xf;
        const uint32_t page_w = psm == 3 || psm == 4 ? 128 : 64, page_h = psm == 4 ? 128 : psm == 0 || psm == 1 ? 32 : 64;
        const uint32_t y0 = bits(reg(0x51), 48, 11), y1 = y0 + bits(reg(0x52), 32, 12);
        const uint32_t per_row = (dbw * 64u + page_w - 1) / page_w * 32u;
        // the transfers into one buffer this frame together (the same DBW, blocks that meet: a movie's
        // macroblocks, a row at a time), in a frame's format (32 or 24 bits): a picture's when they cover at
        // least a quarter of a 512 x 448 screen, not a texture's or a font's (an 8-bit sky's: Oozla's stars)
        const uint32_t area = bits(reg(0x52), 0, 12) * (y1 - y0);
        const uint32_t first = dbp + y0 / page_h * per_row, end = dbp + (y1 + page_h - 1) / page_h * per_row;
        auto it = std::find_if(sq_uploads_.begin(), sq_uploads_.end(),
                               [&](const SqUpload& u) { return psm <= 1 && u.dbw == dbw && first <= u.end && end >= u.first; });
        if (it != sq_uploads_.end()) it->first = std::min(it->first, first), it->end = std::max(it->end, end), it->area += area;
        else if (y1 > y0 && psm <= 1 && sq_uploads_.size() < 256) sq_uploads_.push_back({dbp, dbw, first, end, area});
    }
}


namespace {
std::atomic<bool> g_movie_fill{false};
std::atomic<bool> g_movie_on{false};  // a movie playing (set_movie_fill's call, whatever RAC2_MOVIE_FILL)
}  // namespace
void set_movie_fill(bool on) {
    g_movie_on.store(on, std::memory_order_relaxed);
    static const bool fill = std::getenv("RAC2_MOVIE_FILL") != nullptr && std::atoi(std::getenv("RAC2_MOVIE_FILL")) != 0;
    g_movie_fill.store(on && fill, std::memory_order_relaxed);
}

namespace {
std::atomic<float> g_hud_widen{1.0f};
}  // namespace
void set_hud_widen(float widen) { g_hud_widen.store(std::max(widen, 1.0f), std::memory_order_relaxed); }

void set_hud_squeeze(float k) { g_hud_squeeze.store(std::max(k, 1.0f), std::memory_order_relaxed); }
namespace {
std::atomic<float> g_picture_squeeze{1.0f};
}  // namespace
void set_picture_squeeze(float k) { g_picture_squeeze.store(std::max(k, 1.0f), std::memory_order_relaxed); }
float hud_squeeze() { return g_hud_squeeze.load(std::memory_order_relaxed); }

// (set_hud_squeeze) a 2D primitive narrowed about the screen's centre. Left alone, besides what is not drawn into a
// screen: what is textured from one or from its depth buffer (the frame's copies, the post effects, the
// depth fog), what spans the screen's width or height (fades, fills in columns; not a picture a transfer loaded, the
// movies' and the front end's pages: those keep their shape), a line down a side, what is fogged or
// depth tested at the world's depths (its particles: the HUD's boxes are tested at the front; not the HUD's own
// elements, rc::hud_side_at), and the draw states whose primitives together reached past both of the screen's sides
// last frame (the fog: the world's effects the EE draws in pieces).
namespace {
// (testing, RAC2_MRP_FX_STATS=1: every 600 vsyncs, per effect producer, its primitives -- the VU1's, the EE's, sprites -- and those the
// 2D's rules narrowed)
struct FxStat {
    uint64_t prims = 0, vu = 0, sprites = 0, narrowed = 0, shaped = 0;
    double log_shape = 0;  // (each primitive's box, width over height in GS pixels: logs summed)
};
FxStat g_fx_stats[mrp::kFxKinds];
uint64_t g_fx_frames = 0;
const bool g_fx_stats_on = std::getenv("RAC2_MRP_FX_STATS") != nullptr;
}  // namespace

void Gs::squeeze_2d(Primitive& p) {
    if (g_fx_stats_on && fx_now_ < mrp::kFxKinds) {
        FxStat& st = g_fx_stats[fx_now_];
        ++st.prims;
        st.vu += vu_kick() ? 1 : 0;
        st.sprites += p.type == 6 ? 1 : 0;
        if (p.v.size() >= 2) {
            float lo = p.v[0].x, hi = lo, top = p.v[0].y, bot = top;
            for (const Vertex& v : p.v) lo = std::min(lo, v.x), hi = std::max(hi, v.x), top = std::min(top, v.y), bot = std::max(bot, v.y);
            if (hi - lo > 0.5f && bot - top > 0.5f && hi - lo < 200.0f && bot - top < 200.0f) {
                ++st.shaped;
                st.log_shape += std::log(static_cast<double>((hi - lo) / (bot - top)));
            }
        }
        const float x0 = p.v.empty() ? 0.0f : p.v[0].x;
        squeeze_2d_(p);
        st.narrowed += !p.v.empty() && p.v[0].x != x0 ? 1 : 0;
        return;
    }
    squeeze_2d_(p);
}

void Gs::squeeze_2d_(Primitive& p) {
    // (an effect producer's primitive, the world's: projected in the frame's widened view, where the game put it -- mrp/fx_native.h)
    // -- unless it is 2D the level draws from those lists: a HUD element's (noted: its models, a lock-on box), or the EE's, not fogged,
    // its depth test off or always passing, all of it at the front (the door's hacking puzzle's banners and texts, Maktar's arena's
    // menus, from the d880 list: in a wide picture they were stretched). The world's own effects are VU1's, fogged, depth tested, or
    // (level 22's sprites, the only EE ones that always pass) at the world's depths.
    if (mrp::fx_world(fx_now_) && mrp::fx_native_on() && hud_side_ == 0) {
        const DrawState& s = p.st;
        bool front = !vu_kick() && bits(s.prim, 5, 1) == 0 && (bits(s.test, 16, 1) == 0 || bits(s.test, 17, 2) == 1) && !p.v.empty();
        const uint32_t zpsm = bits(s.zbuf, 24, 4);
        const uint32_t zmax = zpsm == 0 ? 0xffffffffu : zpsm == 1 ? 0xffffffu : 0xffffu;
        for (const Vertex& v : p.v) front = front && v.z >= zmax - (zmax >> 8);
        if (!front) return;
    }
    const float k = g_hud_squeeze.load(std::memory_order_relaxed);
    if (k <= 1.0001f || (p.v.empty() && p.type != 9 && p.type != 10)) return;
    const DrawState& s = p.st;
    const uint32_t fbw = static_cast<uint32_t>((s.frame >> 16) & 0x3f);
    if (fbw != 8 && fbw != 10) return;  // not the screen (512 wide in the levels, 640 in the front end)
    if (vu_kick()) {  // a picture loaded into this buffer and the 3D drawn into it since: a frame now (sq_uploads_)
        const uint32_t at = static_cast<uint32_t>(s.frame & 0x1ff) * 32u, end = at + fbw * 32u * 14u;
        for (auto* list : {&sq_uploads_, &sq_uploads_last_})
            for (SqUpload& u : *list)
                if (u.first < end && at < u.end) u.drawn = true;
    }
    // A screen: drawn into with a full-height scissor (not a picture made off screen, the save's preview). Its blocks:
    // fbw pages across (64 x 32 pixels, 64 x 64 for a 16-bit format) by the scissor's height; its depth buffer's too
    // (read as a texture by the depth fog).
    const uint32_t rows = static_cast<uint32_t>(bits(s.scissor, 48, 11)) + 1;
    const uint32_t fbp = static_cast<uint32_t>(s.frame & 0x1ff) * 32u;
    if (rows >= 384)
        for (const auto [buf, psm] : {std::pair{s.frame, bits(s.frame, 24, 6)}, std::pair{s.zbuf, bits(s.zbuf, 24, 4) | 0x30}}) {
            const uint32_t page_h = (psm & 0xf) == 2 || (psm & 0xf) == 0xa ? 64 : 32;
            const uint32_t first = static_cast<uint32_t>(buf & 0x1ff) * 32u;
            const std::pair<uint32_t, uint32_t> screen{first, first + fbw * ((rows + page_h - 1) / page_h) * 32u};
            if (std::find(sq_screens_.begin(), sq_screens_.end(), screen) == sq_screens_.end()) sq_screens_.push_back(screen);
        }
    if (vu_kick()) return;
    const auto is_frame = [fbp](const std::pair<uint32_t, uint32_t>& b) { return b.first == fbp; };
    if (std::none_of(sq_screens_.begin(), sq_screens_.end(), is_frame) &&
        std::none_of(sq_screens_last_.begin(), sq_screens_last_.end(), is_frame))
        return;  // drawn off screen
    const float w = static_cast<float>(fbw * 64u);
    float lo = p.v[0].x, hi = p.v[0].x, top = p.v[0].y, bottom = p.v[0].y;
    for (const Vertex& v : p.v) {
        lo = std::min(lo, v.x);
        hi = std::max(hi, v.x);
        top = std::min(top, v.y);
        bottom = std::max(bottom, v.y);
    }
    // textured from a host -> local transfer loaded this frame or the last (sq_uploads_); a full-screen one is a picture
    bool uploaded = false, picture = false;
    if (bits(s.prim, 4, 1) != 0) {
        const uint32_t tbp = static_cast<uint32_t>(s.tex0 & 0x3fff), tbw = bits(s.tex0, 14, 6);
        for (const auto* list : {&sq_uploads_, &sq_uploads_last_})  // (loaded as the texture reads it: the same width)
            for (const SqUpload& u : *list)
                if (!u.drawn && u.dbw == tbw && tbp >= u.first && tbp < u.end) {
                    uploaded = true;
                    if (u.area >= 512u * 448u / 4u) picture = true;
                }
    }
    // clipped to a scissor narrower than the screen: a panel's (the map's sprite, wider than the screen, cut to its
    // panel), not a screen's effect whatever its extent
    const float x0 = static_cast<float>(bits(p.st.scissor, 0, 11)), x1 = static_cast<float>(bits(p.st.scissor, 16, 11)) + 1.0f;
    const bool panel = x0 > 0.0f || x1 < w;
    if (!panel && hud_side_ == 0) {
        const uint64_t key = (s.prim & 0x7ff) | (s.test & 0x7ffff) << 11 | (s.alpha & 0xff) << 30 | ((s.alpha >> 32) & 0xff) << 38;
        auto it = std::find_if(sq_now_.begin(), sq_now_.end(), [&](const SqState& q) { return q.key == key; });
        if (it == sq_now_.end()) sq_now_.push_back({key, lo, hi - w});
        else it->lo = std::min(it->lo, lo), it->hi = std::max(it->hi, hi - w);
        // (an uploaded texture keeps its shape: narrowed whatever its extent, the movies' strips, the front end's pages)
        const bool spread = !uploaded;
        if (spread && std::find(sq_across_.begin(), sq_across_.end(), key) != sq_across_.end()) return;
        if (spread && lo <= 1.0f && hi >= w - 1.0f) return;                              // across the whole width
        if (spread && top <= 1.0f && bottom >= static_cast<float>(rows) - 1.0f) return;  // or height (a fill in columns)
    }
    if (hi - lo < 1.0f && (hi <= 1.0f || lo >= w - 1.0f)) return;              // a line down a side
    if (bits(s.prim, 5, 1) != 0 && hud_side_ == 0) return;  // fogged: the world's (the 2D has no fog; Feltzin's ship's shield)
    if (bits(s.test, 16, 1) && bits(s.test, 17, 2) >= 2 && hud_side_ == 0) {  // depth tested: the world's, unless put in front of it
        // (or the HUD's: its 3D models, rc::hud_side_at)
        const uint32_t zpsm = bits(s.zbuf, 24, 4);
        const uint32_t zmax = zpsm == 0 ? 0xffffffffu : zpsm == 1 ? 0xffffffu : 0xffffu;
        for (const Vertex& v : p.v)
            if (v.z < zmax - (zmax >> 8)) return;
    }
    if (bits(s.prim, 4, 1) != 0) {
        const uint32_t tbp = static_cast<uint32_t>(s.tex0 & 0x3fff);
        // the high byte of a 24-bit depth buffer holds textures too, loaded with the level (T8H, T4HL, T4HH: the vendor's bolts, issue
        // 62): one of another width than the screen's is a texture, not a read of the screen (the frame's alpha, as wide as it)
        const uint32_t psm = bits(s.tex0, 20, 6), tbw = bits(s.tex0, 14, 6);
        const bool resident = (psm == 0x1b || psm == 0x24 || psm == 0x2c) && tbw != fbw;
        if (!uploaded && !resident && hud_side_ == 0)  // (a texture uploaded into a screen's or zbuf's memory: narrowed as the 2D)
            for (const auto* list : {&sq_screens_, &sq_screens_last_})
                for (const auto& [first, end] : *list)
                    if (tbp >= first && tbp < end) return;
    }
    // (a picture to its own shape: set_picture_squeeze)
    const float c = w * 0.5f, inv = 1.0f / (picture ? g_picture_squeeze.load(std::memory_order_relaxed) : k);
    if (g_movie_fill.load(std::memory_order_relaxed) && bits(s.prim, 0, 3) == 6 && bits(s.prim, 4, 1) != 0 &&
        bottom - top >= static_cast<float>(rows) * 0.5f) {  // a strip of the movie's picture: zoomed, the width kept
        const float cy = static_cast<float>(rows) * 0.5f;
        for (Vertex& v : p.v) v.y = cy + (v.y - cy) * k;
        return;
    }
    // a HUD element anchored to a side: moved toward it, by whole pixels of the frame (as sharp)
    float dx = 0.0f;
    uint8_t side = hud_side_;
    if (side == 4) {  // (the ship's HUD, tools/recomp/fixes.py _ship_hud) each primitive's side from its place in the 4:3 frame
        const float fx = w / 512.0f, fy = static_cast<float>(rows) / 448.0f;
        // the top bar: its corners' boxes with their wings, cut where a wing meets the shield's frame (x 147, 365); the frame stays
        if (bottom <= 80.0f * fy)
            side = lo < 146.0f * fx && hi <= 170.0f * fx ? 1 : hi > 366.0f * fx && lo >= 342.0f * fx ? 2 : 0;
        else if (bottom <= 100.0f * fy && hi <= 146.0f * fx)  // the second box at the left, under the ships' (the mines': x 12 .. 137, y 50 .. 97)
            side = 1;
        else if (top >= 260.0f * fy)  // the bottom: the enemy and wave panels at the left, the radar at the right
            side = hi <= 256.0f * fx ? 1 : lo >= 256.0f * fx ? 2 : 0;
        else
            side = 0;  // (the middle: the reticle, the messages)
    }
    if (side == 1 || side == 2) {
        const float widen = std::min(g_hud_widen.load(std::memory_order_relaxed), k);
        dx = std::round(c * (widen - 1.0f) * inv) * (side == 1 ? -1.0f : 1.0f);
    } else if (side == 5) {  // a lock-on box: narrowed about its middle -- where the game put it, its shape kept
        const float cp = hud_middle_ * w / 512.0f;
        dx = cp - c - (cp - c) * inv;
    }
    for (Vertex& v : p.v) v.x = c + (v.x - c) * inv + dx;
    // its scissor with it, when narrower than the screen (a panel's text clipped to the panel)
    if (panel) {
        const auto nx0 = static_cast<uint64_t>(std::max(0.0f, std::floor(c + (x0 - c) * inv + dx)));
        const auto nx1 = static_cast<uint64_t>(std::max(0.0f, std::ceil(c + (x1 - c) * inv + dx) - 1.0f));
        p.st.scissor = (p.st.scissor & ~0x07ff07ffull) | (nx0 & 0x7ff) | (nx1 & 0x7ff) << 16;
    }
    // (a screen buffer into which narrowed 2D primitives have been drawn over an uploaded snapshot -- the pause menu's
    // background at 0x1e80 -- is a screen frame now, not an untouched 4:3 picture to be narrowed again when copied to display)
    const uint32_t end = fbp + fbw * 32u * 14u;
    for (auto* list : {&sq_uploads_, &sq_uploads_last_})
        for (SqUpload& u : *list)
            if (u.first < end && fbp < u.end) u.drawn = true;
}

void Gs::squeeze_frame() {
    ++g_fx_frames;
    if (g_fx_stats_on && g_fx_frames % 600 == 0) {
        for (uint8_t k = 0; k < mrp::kFxKinds; ++k) {
            const FxStat& st = g_fx_stats[k];
            if (st.prims != 0)
                std::fprintf(stderr, "[mrp-fx] %s: %llu primitives (%llu the VU1's, %llu sprites), %llu narrowed with the 2D; their boxes %.3f wide a pixel high\n",
                             mrp::fx_kind_name(k), (unsigned long long)st.prims, (unsigned long long)st.vu, (unsigned long long)st.sprites,
                             (unsigned long long)st.narrowed, st.shaped != 0 ? std::exp(st.log_shape / static_cast<double>(st.shaped)) : 0.0);
        }
        std::fill(std::begin(g_fx_stats), std::end(g_fx_stats), FxStat{});
    }
    sq_across_.clear();
    for (const SqState& q : sq_now_)
        if (q.lo < -1.0f && q.hi > 1.0f) sq_across_.push_back(q.key);
    sq_now_.clear();
    sq_screens_last_.swap(sq_screens_);
    sq_screens_.clear();
    sq_uploads_last_.swap(sq_uploads_);
    sq_uploads_.clear();
}
// ---- the MRP's records: primitives of type 9 and 10 ----

namespace {
// a record's group's primitive, cleared for its state and textures (rec_ keeps its vertices' storage)
void rec_clear(Primitive& p, int type) {
    p.type = type;
    p.v.clear();
    p.tex.reset();
    p.tex_frame = false;
    p.mip_lo = p.mip_n = 0;
    for (int l = 0; l < 3; ++l) {
        p.mip_tex0[l] = 0;
        p.mip_tex[l].reset();
    }
    p.clip = false;
    p.record.reset();
    p.group = 0;
    p.n = 1;
    p.b0 = 0;
}
// (type 9) a record held without an owner: its keeper is rc_gpu.cpp's tie_keep
std::shared_ptr<const void> unowned(const void* r) { return std::shared_ptr<const void>(std::shared_ptr<const void>(), r); }
}  // namespace

void Gs::tie_draw(const mrp::TieDraw* dp, uint32_t start) {
    const mrp::TieDraw& d = *dp;
    const mrp::TiePlan& pl = d.t->plan;
    vu_native_ = true;
    native_start_ = start;
    const bool adc = ((d.fog >> 15) & 1) != 0;  // (every vertex's XYZF2: no triangle drawn)
    for (uint32_t gi = 0; gi < pl.groups.size(); ++gi) {
        const mrp::TieGroup& g = pl.groups[gi];
        for (uint32_t k = g.ad_first; k < g.ad_first + g.ad_n; ++k) write_reg(pl.ad[k].first, pl.ad[k].second);
        write_reg(0x00, g.prim);
        DrawState ws;  // (the MRP's native world: the group's state from the world's own registers)
        if (world_group_ != nullptr) world_group_(&d, nullptr, gi, ws);
        if (adc || g.strip_n == 0) continue;  // (no triangle drawn: no primitive, as a kick's)
        const uint64_t prim = bits(reg(0x1a), 0, 1) ? reg(0x00) : (reg(0x1b) & ~7ull) | (reg(0x00) & 7);
        const int ctx = bits(prim, 9, 1);
        Primitive& p = rec_;
        rec_clear(p, 9);
        fill_state(p.st, prim, ctx, reg(0x18 + ctx));
        if (world_group_ != nullptr) {
            if (world_check_ != nullptr) world_check_(p.st, ws, 9);
            p.st = ws;
        }
        if (bits(prim, 4, 1) != 0) {
            if (mipmapped(p.st)) {
                const int mxl = static_cast<int>(std::min(bits(p.st.tex1, 2, 3), 3u));
                int lo = 0, hi = mxl;
                double wlo, whi;
                if (d.t->moby) {
                    // (a moby chunk's) the levels its vertices' Q pick, as the packets' triangles do: a level no pixel picks is
                    // never read (the game uploads only the levels it draws with: a far moby's base level is someone else's)
                    float qlo, qhi;
                    if (mrp::moby_group_q(d, gi, qlo, qhi)) {
                        lo = mip_level(p.st.tex1, qhi);
                        hi = mip_level(p.st.tex1, qlo);
                        if (mip_two(p.st.tex1)) ++hi;
                    }
                } else if (mrp::tie_w_bounds(d, g, wlo, whi)) {
                    // the levels its vertices' Q may pick: Q = (s t q's z) / w, the level falling as |Q| grows
                    const double alo = wlo > 0 ? wlo : -whi, ahi = wlo > 0 ? whi : -wlo;  // (|w|)
                    const float qmin = static_cast<float>(g.sqlo / ahi * (1.0 - 1e-4)), qmax = static_cast<float>(g.sqhi / alo * (1.0 + 1e-4));
                    lo = mip_level(p.st.tex1, std::isfinite(qmax) ? qmax : 3.0e38f);
                    hi = mip_level(p.st.tex1, qmin);
                    if (mip_two(p.st.tex1)) ++hi;
                }
                mip_textures(p, lo, hi);
            }
            p.tex = texture_at_kick(p.st.tex0, p.st.texa);
        }
        p.vu = true;
        p.vu_start = start;
        p.marks = marks_now();
        if (sub_drop_) ++sub_dropped_;
        p.record = unowned(dp);
        p.group = gi;
        squeeze_2d(p);
        flush_part();
        emit(p, true);
        p.record.reset();
    }
    clear_queue();
    flush_run();
    vu_native_ = false;
}

void Gs::tie_draw_batch(const mrp::TieDraw* dp, uint32_t start) {
    const mrp::TieDraw& d = *dp;
    const mrp::TiePlan& pl = d.t->plan;
    const uint32_t n = static_cast<uint32_t>(d.batch.size());
    vu_native_ = true;
    native_start_ = start;
    thread_local std::vector<std::pair<int, int>> lv;  // (per instance the mip levels its vertices' Q may pick: tie_draw's)
    for (uint32_t gi = 0; gi < pl.groups.size(); ++gi) {
        const mrp::TieGroup& g = pl.groups[gi];
        for (uint32_t k = g.ad_first; k < g.ad_first + g.ad_n; ++k) write_reg(pl.ad[k].first, pl.ad[k].second);
        write_reg(0x00, g.prim);
        DrawState ws;  // (the group's state: the template's, the same for each instance)
        if (world_group_ != nullptr) world_group_(&d, nullptr, gi, ws);
        if (g.strip_n == 0) continue;
        const uint64_t prim = bits(reg(0x1a), 0, 1) ? reg(0x00) : (reg(0x1b) & ~7ull) | (reg(0x00) & 7);
        const int ctx = bits(prim, 9, 1);
        Primitive& p = rec_;
        rec_clear(p, 9);
        fill_state(p.st, prim, ctx, reg(0x18 + ctx));
        if (world_group_ != nullptr) p.st = ws;
        const bool tme = bits(prim, 4, 1) != 0, mip = tme && mipmapped(p.st);
        lv.assign(n, {0, 0});
        if (mip) {
            const int mxl = static_cast<int>(std::min(bits(p.st.tex1, 2, 3), 3u));
            const LodConst lc = lod_const(p.st.tex1);
            for (uint32_t i = 0; i < n; ++i) {
                int lo = 0, hi = mxl;
                double wlo, whi;
                if (mrp::tie_w_bounds(*d.batch[i], g, wlo, whi)) {
                    const double alo = wlo > 0 ? wlo : -whi, ahi = wlo > 0 ? whi : -wlo;
                    const float qmin = static_cast<float>(g.sqlo / ahi * (1.0 - 1e-4)), qmax = static_cast<float>(g.sqhi / alo * (1.0 + 1e-4));
                    if (g_reader_fast) {
                        lo = mip_level_c(lc, std::isfinite(qmax) ? qmax : 3.0e38f);
                        hi = mip_level_c(lc, qmin);
                    } else {
                        lo = mip_level(p.st.tex1, std::isfinite(qmax) ? qmax : 3.0e38f);
                        hi = mip_level(p.st.tex1, qmin);
                    }
                    if (lc.two) ++hi;
                }
                lv[i] = {lo, hi};
            }
        }
        // a primitive per run of instances whose levels are the same (the textures as each instance's own primitive has them; the
        // state as the group's, each: the sink takes the primitive, squeeze_2d changes it)
        const DrawState st0 = p.st;
        for (uint32_t i0 = 0; i0 < n;) {
            uint32_t i1 = i0 + 1;
            while (i1 < n && lv[i1] == lv[i0]) ++i1;
            rec_clear(p, 9);
            p.st = st0;
            if (tme) {
                if (mip) mip_textures(p, lv[i0].first, lv[i0].second);
                p.tex = texture_at_kick(p.st.tex0, p.st.texa);
            }
            p.vu = true;
            p.vu_start = start;
            p.marks = marks_now();
            if (sub_drop_) ++sub_dropped_;
            const bool one = i1 - i0 == 1;
            p.record = unowned(one ? d.batch[i0] : dp);
            p.n = i1 - i0;
            p.b0 = one ? 0 : i0;
            p.group = gi;
            squeeze_2d(p);
            flush_part();
            emit(p, true);
            i0 = i1;
        }
        p.record.reset();
        p.n = 1;
        p.b0 = 0;
    }
    clear_queue();
    flush_run();
    vu_native_ = false;
}

void Gs::tfrag_draw(const std::shared_ptr<const mrp::TfragDraw>& dp, uint32_t start) {
    const mrp::TfragDraw& d = *dp;
    const mrp::TfragLayout& l = d.l;
    vu_native_ = true;
    native_start_ = start;
    // (the levels its vertices' Q may pick: Q = C0.x / w, s t q's z 1)
    double wlo = 0, whi = 0;
    const bool wb = mrp::tfrag_w_bounds(d.r, wlo, whi);
    float c0x;
    std::memcpy(&c0x, &d.r.consts[0], 4);
    for (uint32_t gi = 0; gi < l.groups.size(); ++gi) {
        const mrp::TfragGroup& g = l.groups[gi];
        if (l.tex_pre) write_reg(0x00, l.tex_prim);
        for (uint32_t k = 0; k < 5; ++k) {
            const uint8_t* q = reinterpret_cast<const uint8_t*>(&d.r.image[(g.tex + k) * 4]);
            write_reg(q[8], r64(q));
        }
        write_reg(0x00, l.strip_prim);
        DrawState ws;  // (the MRP's native world: the group's state from the world's own registers)
        if (world_group_ != nullptr) world_group_(nullptr, &d, gi, ws);
        if (g.ntri == 0) continue;
        const uint64_t prim = bits(reg(0x1a), 0, 1) ? reg(0x00) : (reg(0x1b) & ~7ull) | (reg(0x00) & 7);
        const int ctx = bits(prim, 9, 1);
        Primitive& p = rec_;
        rec_clear(p, 10);
        fill_state(p.st, prim, ctx, reg(0x18 + ctx));
        if (world_group_ != nullptr) {
            if (world_check_ != nullptr) world_check_(p.st, ws, 10);
            p.st = ws;
        }
        if (bits(prim, 4, 1) != 0) {
            if (mipmapped(p.st)) {
                const int mxl = static_cast<int>(std::min(bits(p.st.tex1, 2, 3), 3u));
                int lo = 0, hi = mxl;
                if (wb) {
                    const double alo = wlo > 0 ? wlo : -whi, ahi = wlo > 0 ? whi : -wlo;  // (|w|)
                    const float qmin = static_cast<float>(std::fabs(c0x) / ahi * (1.0 - 1e-4)), qmax = static_cast<float>(std::fabs(c0x) / alo * (1.0 + 1e-4));
                    lo = mip_level(p.st.tex1, std::isfinite(qmax) ? qmax : 3.0e38f);
                    hi = mip_level(p.st.tex1, qmin);
                    if (mip_two(p.st.tex1)) ++hi;
                }
                mip_textures(p, lo, hi);
            }
            p.tex = texture_at_kick(p.st.tex0, p.st.texa);
        }
        p.vu = true;
        p.vu_start = start;
        p.marks = marks::make(false, sub_wide_, sub_wide_ ? 1 : sub_drop_ ? 2 : 0, fx_now_, fx_id_);  // (never the moby program's)
        if (sub_drop_) ++sub_dropped_;
        p.record = dp;
        p.group = gi;
        squeeze_2d(p);
        flush_part();
        emit(p, true);
        p.record.reset();
    }
    clear_queue();
    flush_run();
    vu_native_ = false;
}

// ---- the frame's IMAGE transfers (type 7) ----

// an IMAGE transfer into the local memory at block `dbp` begins: into the frame, a type-7 primitive (one for transfers in a row)
void Gs::screen_transfer(uint32_t dbp) {
    const uint32_t blocks = scr_bw_ * 64 * scr_h_ * 4 / 256;
    if (dbp < scr_bp_ || dbp >= scr_bp_ + blocks || scr_prim_ >= 0) return;
    Primitive p;
    p.type = 7;
    p.v.resize(2);
    p.v[1].x = static_cast<float>(scr_bw_ * 64);
    p.v[1].y = static_cast<float>(scr_h_);
    // a movie's picture loaded into the frame (the first movie's): in the wide picture it keeps its shape (4:3, or 16:9
    // with the game's option: set_picture_squeeze), narrowed about the frame's centre (the frame holds nothing else then)
    if (const float k = g_picture_squeeze.load(std::memory_order_relaxed); k > 1.0001f && g_movie_on.load(std::memory_order_relaxed)) {
        const float c = p.v[1].x * 0.5f;
        p.v[0].x = c - c / k;
        p.v[1].x = c + c / k;
    }
    p.st.frame = (scr_bp_ / 32) | (static_cast<uint64_t>(scr_bw_) << 16);
    scr_img_ = std::make_shared<TexImage>();  // (its pixels once the transfers in a row are done: screen_picture)
    p.tex = scr_img_;
    scr_prim_ = static_cast<long>(primitives().size());
    add_primitive(std::move(p));
}

// the type-7 primitive's picture: the frame's memory now
void Gs::screen_picture() {
    TexImage& img = *scr_img_;
    img.id = new_tex_id();
    img.w = static_cast<int>(scr_bw_ * 64);
    img.h = static_cast<int>(scr_h_);
    img.px.resize(static_cast<size_t>(img.w) * img.h);
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) img.px[static_cast<size_t>(y) * img.w + x] = read_pixel(CT32, scr_bp_, scr_bw_, static_cast<uint32_t>(x), static_cast<uint32_t>(y));
    scr_img_.reset();
    scr_prim_ = -1;
}

// ---- the VIF1 chain: the skip ranges, the effects ranges, the substitutes ----

void Gs::add_chain_substitute(uint32_t first, uint32_t end, std::vector<uint8_t> chain) {
    Sub u;
    u.first = first & 0x03fffff0u;
    u.end = end & 0x03fffff0u;
    u.chain = std::move(chain);
    if (u.chain.empty() || u.first == 0 || static_cast<int>(subs_.size()) >= kMaxSubs) return;
    subs_.push_back(std::move(u));
}
uint32_t Gs::sub_size_of(int k) const {
    if (k < 0 || k >= static_cast<int>(subs_.size())) return 0;
    const Sub& u = subs_[static_cast<size_t>(k)];
    return u.replay_size != 0xffffffffu ? u.replay_size : static_cast<uint32_t>(u.chain.size());
}
// (host) EE memory, or substitute k's bytes for an address that carries kSubFlag (and k)
const uint8_t* Gs::sub_mem(uint32_t a) const {
    if ((a & kSubFlag) == 0) return static_cast<const uint8_t*>(ee_ram_ptr_read(a));
    const size_t k = (a >> kSubShift) & 7u;
    if (k >= subs_.size()) return nullptr;
    const Sub& u = subs_[k];
    const uint32_t o = (a & 0x03ffffffu) - u.first;
    return o < u.chain.size() ? u.chain.data() + o : nullptr;
}

// (host) see gs_emu.h
void Gs::set_chain_fx(std::vector<FxRange> ranges, bool external) {
    std::sort(ranges.begin(), ranges.end(), [](const FxRange& a, const FxRange& b) { return a.sub != b.sub ? a.sub < b.sub : a.first < b.first; });
    fx_ranges_ = std::move(ranges);
    fx_external_ = external && !fx_ranges_.empty();
}
// (the range holding the tag at `addr`, by a binary search: a frame has hundreds of them, one per effect quad)
const Gs::FxRange* Gs::fx_tag(uint32_t addr, uint8_t sub) const {
    auto it = std::upper_bound(fx_ranges_.begin(), fx_ranges_.end(), std::make_pair(sub, addr), [](const std::pair<uint8_t, uint32_t>& k, const FxRange& r) {
        return k.first != r.sub ? k.first < r.sub : k.second < r.first;
    });
    if (it == fx_ranges_.begin()) return nullptr;
    --it;
    return it->sub == sub && addr >= it->first && addr <= it->last ? &*it : nullptr;
}

void Gs::set_chain_skips(std::vector<SkipRange> ranges) {
    std::sort(ranges.begin(), ranges.end(), [](const SkipRange& a, const SkipRange& b) { return a.first < b.first; });
    skip_ranges_ = std::move(ranges);
    skip_started_.assign(skip_ranges_.size(), false);
}

// (host) whether the tag at `addr` is in a skip range (the last range starting at or before it)
bool Gs::tag_skipped(uint32_t addr, size_t* range) const {
    if (skip_ranges_.empty()) return false;
    auto it = std::upper_bound(skip_ranges_.begin(), skip_ranges_.end(), addr, [](uint32_t a, const SkipRange& r) { return a < r.first; });
    while (it != skip_ranges_.begin()) {
        --it;
        if (addr <= it->last) {
            if (range != nullptr) *range = static_cast<size_t>(it - skip_ranges_.begin());
            return true;
        }
        if (addr - it->first > 0x100000u) break;  // (ranges are short: no need to look further back)
    }
    return false;
}

// The chain walked (its DMA tags followed) by `mem` (the tag's or the data's EE address and length -> the bytes, nullptr: none):
// each tag's VIF codes (its upper 64 bits, stream offsets 8 and 12; its lower half, not sent to the VIF, as two NOPs) then its data
// from the next quadword, one stream for the replica's VIF1 (vif1_packet). A skipped tag's are not streamed (its codes and data not
// processed); a substitute's range is walked twice, the state its first walk changed put back between.
template <class Mem>
void Gs::chain_walk(uint32_t tag, uint32_t end, Mem&& mem) {
    struct ClearSkips {  // (host) the skip ranges last for one chain
        Gs& g;
        ~ClearSkips() {
            g.skip_ranges_.clear();
            g.fx_ranges_.clear();
            g.fx_now_ = 0;
        }
    } clear_skips{*this};
    struct ClearSub {  // (host) the substitutes last for one chain
        Gs& g;
        ~ClearSub() {
            g.subs_.clear();
            g.sub_wide_ = g.sub_drop_ = g.vundo_on_ = false;
        }
    } clear_sub{*this};
    std::vector<uint32_t> stack;
    std::vector<uint8_t> buf;
    uint32_t addr = tag & 0x03fffff0u;
    // inside substitute `cur`: an address in [first, first + size) is the substitute's (kSubFlag)
    bool in_sub = false;
    int cur = -1;
    uint32_t sub_lo = 0, sub_hi = 0;
    uint32_t done = 0;  // (the substitutes walked)
    auto sub_addr = [&](uint32_t a) { return in_sub && a >= sub_lo && a < sub_hi ? sub_flagged(a, cur) : a; };
    vu1::Vu1 vu_saved;
    std::unique_ptr<ParseState> gs_saved;  // the GIF and GS register state the substitute's walk changes (its uploads: vundo_)
    for (int guard = 0; guard < 200000; ++guard) {
        if (!in_sub && !sub_drop_)  // a substitute first, from the real range's first tag
            for (int k = 0; k < static_cast<int>(subs_.size()); ++k)
                if ((done >> k & 1u) == 0 && addr == subs_[static_cast<size_t>(k)].first) {
                    cur = k;
                    sub_lo = subs_[static_cast<size_t>(k)].first;
                    sub_hi = sub_lo + sub_size_of(k);
                    break;
                }
        if (cur >= 0 && !in_sub && !sub_drop_ && (done >> cur & 1u) == 0 && addr == sub_lo) {
            vu_saved = vu1::vu1_global();
            vundo_.clear();
            vundo_on_ = true;
            gs_saved = std::make_unique<ParseState>();
            save_parse(*gs_saved);
            in_sub = sub_wide_ = true;
            sub_prims_ = primitives().size();
            sub_dropped_ = 0;
            stack.clear();
        }
        if (in_sub && addr == sub_hi) {  // its end: the state put back, the real range walked (its primitives marked sub 2)
            vu1::vu1_global() = vu_saved;
            vundo_on_ = false;  // (the local memory as before the substitute: the real range's textures are its own)
            for (auto it = vundo_.rbegin(); it != vundo_.rend(); ++it) {
                std::memcpy(vram() + it->a, &it->before, it->n);
                note_change(it->a, it->n);
            }
            vundo_.clear();
            restore_parse(*gs_saved);
            in_sub = sub_wide_ = false;
            sub_drop_ = true;
            addr = sub_lo;
            stack.clear();
        }
        if (sub_drop_ && addr == subs_[static_cast<size_t>(cur)].end) {
            sub_drop_ = false;
            done |= 1u << cur;
            static const bool trace = std::getenv("RAC2_SUB_TRACE") != nullptr;  // (testing)
            if (trace)
                std::fprintf(stderr, "[sub] %d %08x..%08x: substitute + real %zu prims, real %llu\n", cur, sub_lo, subs_[static_cast<size_t>(cur)].end,
                             primitives().size() - sub_prims_, static_cast<unsigned long long>(sub_dropped_));
            cur = -1;
        }
        if (end != 0 && !in_sub && addr == (end & 0x03fffff0u)) return;  // (the substitute may reach past the real chain's end)
        const uint8_t* t = mem(sub_addr(addr), 16u);
        if (t == nullptr) return;
        const uint64_t lo = r64(t);
        const uint32_t qwc = bits(lo, 0, 16), id = bits(lo, 28, 3);
        const uint32_t a = bits(lo, 32, 31) & 0x03fffff0u;
        uint32_t data = addr + 16, next = addr + 16 + qwc * 16;
        bool stop = false;
        switch (id) {
        case 0: data = a; stop = true; break;               // REFE
        case 1: break;                                      // CNT
        case 2: next = a; break;                            // NEXT
        case 3: case 4: data = a; next = addr + 16; break;  // REF / REFS
        case 5: stack.push_back(next); next = a; break;     // CALL
        case 6:                                             // RET
            if (stack.empty()) stop = true;
            else { next = stack.back(); stack.pop_back(); }
            break;
        case 7: stop = true; break;  // END
        }
        static const bool vif_trace = std::getenv("RAC2_VIF_TRACE") != nullptr;
        if (vif_trace) std::fprintf(stderr, "[DMA] tag @%08x id %u qwc %u data %08x\n", addr, id, qwc, data);
        static const bool vu1_trace = std::getenv("RAC2_VU1_TRACE") != nullptr;  // testing: where in the chain the VU1 events are
        if (vu1_trace) std::fprintf(stderr, "[VU1] tag @%08x data %08x qwc %u\n", addr, data, qwc);
        size_t k = 0;
        const bool dry = !in_sub && tag_skipped(addr, &k);  // (the skip ranges are the real chain's)
        {  // (the MRP's effects)
            const FxRange* fr = fx_ranges_.empty() ? nullptr : fx_tag(addr, in_sub ? static_cast<uint8_t>(cur + 1) : 0);
            fx_now_ = fr != nullptr ? fr->kind : 0;
            fx_id_ = fr != nullptr ? fr->id : 0;
        }
        if (fx_now_ != 0 && fx_mark_ == SIZE_MAX) fx_mark_ = primitives().size();
        if (dry) {
            ++skipped_tags_;
            if (!skip_started_[k]) {  // the range's VU1 program starts, once
                skip_started_[k] = true;
                if (skip_ranges_[k].moby && moby_mark_ == SIZE_MAX) moby_mark_ = primitives().size();
                if (skip_ranges_[k].host_3d != 0) {  // the host's 3D in the primitives' order, with context 1's state now
                    if (scr_prim_ >= 0) screen_picture();
                    Primitive p;
                    p.type = 8;
                    DrawState& s = p.st;
                    s.prim = reg(0x00);
                    s.alpha = reg(0x42);
                    s.test = reg(0x47);
                    s.scissor = reg(0x40);
                    s.fba = reg(0x4a);
                    s.frame = reg(0x4c);
                    s.zbuf = reg(0x4e);
                    s.xyoffset = reg(0x18);
                    set_fx_id(p, skip_ranges_[k].host_3d);
                    add_primitive(std::move(p));
                }
                // (their kicks with the program's own start: rac-engine docs/gs-g6.md, rac2's second decision)
                vu1::Vu1& vu = vu1::vu1_global();
                for (uint16_t m : skip_ranges_[k].mscals)
                    vu1::vif1_command(vu, 0x14000000u | m, nullptr, [this](const uint8_t* d, uint32_t q) {
                        rac::gs::Gs::gif_kicked(d, q, true, vu1::g_last_start | vu1::g_last_prog << 12);
                    });
            }
            if (stop) return;
            addr = next;
            continue;  // (a skipped tag's VIF codes and data are not processed, its data not read)
        }
        buf.assign(16, 0);
        std::memcpy(buf.data() + 8, t + 8, 8);
        if (qwc != 0) {
            const uint8_t* d = mem(sub_addr(data), qwc * 16);
            if (d != nullptr) buf.insert(buf.end(), d, d + qwc * 16);
        }
        vif1_packet(buf.data(), static_cast<uint32_t>(buf.size()));
        if (stop) return;
        addr = next;
    }
}

void Gs::vif1_chain(uint32_t tag, uint32_t end) {
    chain_walk(tag, end, [this](uint32_t a, uint32_t) { return sub_mem(a); });
    if (scr_prim_ >= 0) screen_picture();
}

// the tags and the data a vif1_chain(tag, end) would read, in its order (the skipped tags' data not)
void Gs::capture_chain(uint32_t tag, uint32_t end, ChainCapture& c) const {
    c.tag = tag;
    c.end = end;
    c.size = 0;
    c.spans.clear();
    c.subs.clear();
    for (int k = 0; k < static_cast<int>(subs_.size()); ++k) c.subs.push_back({subs_[static_cast<size_t>(k)].first, subs_[static_cast<size_t>(k)].end, sub_size_of(k)});
    auto take = [&c, this](uint32_t a, uint32_t len) -> const uint8_t* {
        const uint8_t* src = sub_mem(a);
        const size_t at = c.size;
        c.spans.push_back({a, static_cast<uint32_t>(at), src == nullptr ? 0xffffffffu : len});
        if (src == nullptr) return nullptr;
        if (at + len > c.cap) {
            const size_t ncap = std::max<size_t>(at + len, c.cap * 2 + 65536);
            std::unique_ptr<uint8_t[]> nb(new uint8_t[ncap]);
            if (at != 0) std::memcpy(nb.get(), c.bytes.get(), at);
            c.bytes = std::move(nb);
            c.cap = ncap;
        }
        std::memcpy(c.bytes.get() + at, src, len);
        c.size = at + len;
        return c.bytes.get() + at;
    };
    std::vector<uint32_t> stack;
    uint32_t addr = tag & 0x03fffff0u;
    // the substitute walked as chain_walk walks it (the same addresses asked for, in the same order)
    bool in_sub = false, drop = false;
    int cur = -1;
    uint32_t sub_lo = 0, sub_hi = 0, done = 0;
    auto sub_addr = [&](uint32_t a) { return in_sub && a >= sub_lo && a < sub_hi ? sub_flagged(a, cur) : a; };
    for (int guard = 0; guard < 200000; ++guard) {
        if (!in_sub && !drop)
            for (int k = 0; k < static_cast<int>(subs_.size()); ++k)
                if ((done >> k & 1u) == 0 && addr == subs_[static_cast<size_t>(k)].first) {
                    cur = k;
                    sub_lo = subs_[static_cast<size_t>(k)].first;
                    sub_hi = sub_lo + sub_size_of(k);
                    in_sub = true;
                    stack.clear();
                    break;
                }
        if (in_sub && addr == sub_hi) {
            in_sub = false;
            drop = true;
            addr = sub_lo;
            stack.clear();
        }
        if (drop && addr == subs_[static_cast<size_t>(cur)].end) {
            drop = false;
            done |= 1u << cur;
            cur = -1;
        }
        if (end != 0 && !in_sub && addr == (end & 0x03fffff0u)) return;  // (the substitute may reach past the real chain's end)
        const uint8_t* t = take(sub_addr(addr), 16u);
        if (t == nullptr) return;
        const uint64_t lo = r64(t);
        const uint32_t qwc = bits(lo, 0, 16), id = bits(lo, 28, 3);
        const uint32_t a = bits(lo, 32, 31) & 0x03fffff0u;
        uint32_t data = addr + 16, next = addr + 16 + qwc * 16;
        bool stop = false;
        switch (id) {
        case 0: data = a; stop = true; break;
        case 1: break;
        case 2: next = a; break;
        case 3: case 4: data = a; next = addr + 16; break;
        case 5: stack.push_back(next); next = a; break;
        case 6:
            if (stack.empty()) stop = true;
            else { next = stack.back(); stack.pop_back(); }
            break;
        case 7: stop = true; break;
        }
        if (qwc != 0 && (in_sub || !tag_skipped(addr, nullptr))) take(sub_addr(data), qwc * 16);
        if (stop) return;
        addr = next;
    }
}

// vif1_chain on a capture (any thread: no EE memory read)
void Gs::vif1_chain(const ChainCapture& c) {
    size_t at = 0;
    subs_.clear();  // (the substitutes' addresses as the capture saw them; their bytes are in the capture)
    for (const auto& u : c.subs) {
        Sub v;
        v.first = u[0];
        v.end = u[1];
        v.replay_size = u[2];
        subs_.push_back(std::move(v));
    }
    chain_walk(c.tag, c.end, [&c, &at](uint32_t a, uint32_t) -> const uint8_t* {
        if (at < c.spans.size() && c.spans[at][0] == a) {
            const auto& sp = c.spans[at++];
            return sp[2] == 0xffffffffu ? nullptr : c.bytes.get() + sp[1];
        }
        return static_cast<const uint8_t*>(ee_ram_ptr_read(a));  // (never: the capture follows the same tags)
    });
    if (scr_prim_ >= 0) screen_picture();
}

// ---- the host's hooks, the worker ----

void set_upload_hook(UploadHook hook) { g_upload_hook = hook; }
void set_upload_done_hook(UploadDoneHook hook) { g_upload_done_hook = hook; }
void set_tex_frame_hook(TexFrameHook hook) { g_tex_frame_hook = hook; }
void set_decode_hook(DecodeHook hook) { g_decode_hook = hook; }
void set_store_image_hook(StoreImageHook hook) { g_store_image_hook = hook; }
StoreImageHook store_image_hook() { return g_store_image_hook; }

namespace {
// the chain's run on a worker thread
struct ChainWorker {
    std::mutex m;
    std::condition_variable cv;
    std::thread th;
    bool job = false, busy = false, quit = false;
    const Gs::ChainCapture* cap = nullptr;
    std::exception_ptr error;
    void loop() {
        std::unique_lock<std::mutex> lk(m);
        for (;;) {
            cv.wait(lk, [this] { return job || quit; });
            if (quit) return;
            job = false;
            lk.unlock();
            try {
                gs_global().vif1_chain(*cap);
            } catch (...) {
                error = std::current_exception();
            }
            lk.lock();
            busy = false;
            cv.notify_all();
        }
    }
    ~ChainWorker() {
        {
            std::lock_guard<std::mutex> lk(m);
            quit = true;
        }
        cv.notify_all();
        if (th.joinable()) th.join();
    }
} g_chain_worker;
}  // namespace

void chain_start_async(const Gs::ChainCapture& c) {
    ChainWorker& w = g_chain_worker;
    chain_join();
    std::lock_guard<std::mutex> lk(w.m);
    if (!w.th.joinable()) w.th = std::thread([] { g_chain_worker.loop(); });
    w.cap = &c;
    w.error = nullptr;
    w.busy = true;
    w.job = true;
    w.cv.notify_all();
}

void chain_join() {
    ChainWorker& w = g_chain_worker;
    std::unique_lock<std::mutex> lk(w.m);
    w.cv.wait(lk, [] { return !g_chain_worker.busy; });
    if (w.error) {
        std::exception_ptr e = w.error;
        w.error = nullptr;
        std::rethrow_exception(e);
    }
}

}  // namespace rac2::gs
