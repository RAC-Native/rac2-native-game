// rac2's GS: the engine's replica (rac::gs::Gs, rac-engine src/rac/gs/gs_replica.h) with rac2's own parts around it (rac-engine
// docs/gs-g6.md, step 3). The replica walks the GIF data, keeps the local memory and its textures, and makes each drawing kick a
// primitive with the state it was kicked with; what is rac2's reaches it through its hooks (rac::gs::Hooks, rac::gs::Vif1):
//   - the marks a primitive carries (Primitive::marks: moby 1, wide 2, sub << 2, UI start 16, fx << 8, fx_id << 32; the helpers below);
//   - the VIF1 chain's walk with the MRP's skip ranges, effects ranges and the widescreen's substitutes (walked here, over the
//     replica's VIF1 stream: vif1_packet);
//   - the wide picture's 2D rules (squeeze_2d), the MRP's sky, the particles' quads, the frame's IMAGE transfers as type 7;
//   - the MRP's records drawn as primitives of type 9 (ties, mobys) and 10 (tfrags), and its 2D reader (mrp/chain_2d.h), which
//     parses the GIF data in the replica's place (chain_2d_mode 1).
// The VU1 programs and their data run on rac2's VU1 (runtime/vu/vu1.h), as the replica's Vif1.
#ifndef RAC2_RUNTIME_GS_GS_EMU_H
#define RAC2_RUNTIME_GS_GS_EMU_H

#include <rac/gs/gs_replica.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace rac2::mrp {
struct TieDraw;
struct TfragDraw;
struct SkyFrame;
}

namespace rac2::gs {

using rac::gs::DrawState;
using rac::gs::kVram;
using rac::gs::Primitive;
using rac::gs::TexImage;
using rac::gs::transfer_bytes;
using rac::gs::Vertex;

// Primitive types past the GS's own (0 .. 6): 7 the frame's picture after IMAGE transfers into it (Gs::set_screen_area: `tex`
// the frame's picture, fbw x 64 by its height, CT32; two vertices at its corners), 8 the host's 3D drawn here (a skip range's
// host_3d in fx_id; no vertices), 9 a tie or moby instance's group of strips (the MRP, Gs::tie_draw: record a TieDraw, group,
// n instances from b0: TieDraw::batch), 10 a tfrag record's group of strips (Gs::tfrag_draw: record a TfragDraw)
//
// A primitive's marks (Primitive::marks), rac2's:
//   moby   kicked by the moby VU1 program
//   wide   from a substituted chain (Gs::add_chain_substitute): drawn past the frame's sides
//   sub    1 from a substitute, 2 from the real range it stands for (the drawing takes the projected 3D from the substitute and
//          the 2D from the real range)
//   UI start   first dimming strip over a freshly uploaded menu background
//   fx     kicked inside an effects range (Gs::set_chain_fx): the producer's kind; fx_id the range's id
//   (the sky's vertices in clip space: Primitive::clip)
namespace marks {
constexpr uint64_t kMoby = 1, kWide = 2, kUiStart = 1ull << 4;
constexpr uint64_t make(bool moby, bool wide, uint8_t sub, uint8_t fx, uint32_t fx_id) {
    return (moby ? kMoby : 0) | (wide ? kWide : 0) | (uint64_t{sub} << 2) | (uint64_t{fx} << 8) | (uint64_t{fx_id} << 32);
}
}  // namespace marks
inline bool moby(const Primitive& p) { return (p.marks & marks::kMoby) != 0; }
inline bool wide(const Primitive& p) { return (p.marks & marks::kWide) != 0; }
inline uint8_t sub(const Primitive& p) { return static_cast<uint8_t>((p.marks >> 2) & 3); }
inline uint8_t fx(const Primitive& p) { return static_cast<uint8_t>(p.marks >> 8); }
inline uint32_t fx_id(const Primitive& p) { return static_cast<uint32_t>(p.marks >> 32); }
inline void set_moby(Primitive& p, bool on) { p.marks = (p.marks & ~marks::kMoby) | (on ? marks::kMoby : 0); }
inline void set_fx(Primitive& p, uint8_t kind) { p.marks = (p.marks & ~(0xffull << 8)) | (uint64_t{kind} << 8); }
inline void set_fx_id(Primitive& p, uint32_t id) { p.marks = (p.marks & 0xffffffffull) | (uint64_t{id} << 32); }
// (type 9) its record: kept by whoever hands it to Gs::tie_draw until the primitive is drawn (rc_gpu.cpp tie_keep), held here
// without an owner (no counts per primitive)
inline const mrp::TieDraw* tie(const Primitive& p) { return p.type == 9 ? static_cast<const mrp::TieDraw*>(p.record.get()) : nullptr; }
inline const mrp::TfragDraw* tfrag(const Primitive& p) { return p.type == 10 ? static_cast<const mrp::TfragDraw*>(p.record.get()) : nullptr; }

// (host) A scene of the game's own drawn by the engine's renderer at its place among the primitives: the type its primitive has
// (rac::gs_gpu::kScene; -1, the default: none is made), the number of it its `group`. The game's side asks for one with a write of the number to a
// register the GS does not have, in its packets
inline constexpr uint32_t kSceneMarkerReg = 0x7d;
void set_scene_marker(int type);

class Gs;
// (host, the MRP's 2D: mrp/chain_2d.h) a reader of the GIF data of its own, beside the replica: each GIF tag's span handed to it
// before the replica reads it, and the register writes made other than by GIF data (the records' A+D writes, the world's hand-off:
// Gs::write_reg outside Gs::gif). In mode 1 (the default with the MRP) it parses in the replica's place: Gs::gif hands it the whole
// transfer, its writes and uploads made through parsed_*
struct GifReader {
    virtual ~GifReader() = default;
    virtual void data(Gs& gs, const uint8_t* p, uint32_t qwc, bool vu) = 0;
    virtual void reg(Gs& gs, uint32_t r, uint64_t v) = 0;
    // (Gs::gif_chain_end) path `path`'s IMAGE tag still waiting for data dropped; whether there was one
    virtual bool drop_image(int path) { (void)path; return false; }
};

// (testing) log the GS transfers (TRXDIR writes)
extern bool g_xfer_trace;

class Gs : public rac::gs::Gs {
public:
    Gs();
    ~Gs();
    Gs(const Gs&) = delete;
    Gs& operator=(const Gs&) = delete;
    void reset_frame() {
        rac::gs::Gs::reset_frame();
        fx_mark_ = SIZE_MAX;
        moby_mark_ = SIZE_MAX;
        fx_external_ = false;
        scr_prim_ = -1;
        scr_img_.reset();
    }
    // (host) a vsync, in the GIF data's order: the wide picture's 2D (set_hud_squeeze) learns the frame's effects
    void squeeze_frame();
    // Host (rc::hud_side_at, in the GIF data's order): the primitives that follow belong to a HUD element anchored to the
    // frame's left (1) or right (2) side, moved toward the wide picture's side (set_hud_widen); to the HUD where it is
    // (3: narrowed with the 2D whatever their depth test, as the HUD's 3D models); to the ship's HUD in the space battles (4: each
    // primitive to the side its place in the 4:3 frame says, Gs::squeeze_2d_); to a lock-on box (5: narrowed about its middle, x on
    // the 512-wide screen in sixteenths above the low byte); or to no HUD element (0). `mark`: rc::hud_mark_at's
    void set_hud_side(uint32_t mark) {
        hud_side_ = static_cast<uint8_t>(mark & 0xff);
        hud_middle_ = static_cast<float>(mark >> 8) / 16.0f;
    }
    // Host (the MRP's effects, mrp/fx_native.h, in the GIF data's order): the primitives that follow are effect producer `kind`'s
    // (marks' fx; 0 none). A producer whose primitives are the world's (mrp::fx_world) is not narrowed with the 2D
    void set_fx_kind(uint8_t kind) { fx_now_ = kind; }
    uint8_t hud_side() const { return hud_side_; }
    // Host: the frame the game draws into (block `bp`, `bw` x 64 pixels wide, `h` rows, CT32; bw 0: none). The GS
    // replica draws no pixels into its memory (the host draws its primitives), so an IMAGE transfer into the frame - the game
    // putting a stored picture back as the frame, the Vendor's screens (0x2a0fc8) - is kept as a primitive of type 7 in the
    // primitives' order: the picture of the frame's memory once the transfers in a row are done (before the next primitive, or
    // at the chain's end). Kept until set again.
    void set_screen_area(uint32_t bp, uint32_t bw, uint32_t h) { scr_bp_ = bp; scr_bw_ = bw; scr_h_ = h; }
    // GIF packets (path 2 / 3) of `qwc` quadwords at `p` (EE memory, host pointer)
    void gif(const uint8_t* p, uint32_t qwc) { rac::gs::Gs::gif(p, qwc); }
    void gif_kicked(const uint8_t* p, uint32_t qwc, bool vu, uint32_t start) { rac::gs::Gs::gif_kicked(p, qwc, vu, start); }
    // the GIF path the tag being read belongs to (0 PATH1, 1 PATH2, 2 PATH3; a record's or vu_native's primitives: PATH1)
    int gif_tag_path() const { return vu_native_ ? 0 : rac::gs::Gs::gif_tag_path(); }
    // The VIF1 DMA chain (source chain mode, tags with VIF codes) from `tag` (EE address), up to `end` (its last tag + 1) when the
    // chain has no END: walked here (the skip, effects and substitutes' ranges), each tag's codes and data the replica's VIF1 stream
    void vif1_chain(uint32_t tag, uint32_t end);
    // the same in two steps: the tags and data it reads captured (on the game's thread, after the skips are set), then the
    // chain run on the capture (any thread; the skips set before the capture apply)
    struct ChainCapture {
        uint32_t tag = 0, end = 0;
        std::unique_ptr<uint8_t[]> bytes;  // (grown without zeroing: copied over at once)
        size_t size = 0, cap = 0;
        std::vector<std::array<uint32_t, 3>> spans;  // (EE address, offset in bytes, length; 0xffffffff: a null pointer)
        std::vector<std::array<uint32_t, 3>> subs;  // the substitutes the capture was made with (add_chain_substitute): first, end, size
    };
    void capture_chain(uint32_t tag, uint32_t end, ChainCapture& c) const;
    void vif1_chain(const ChainCapture& c);
    // Host (the MRP skipping the GS / VU1 work of the mobys): the DMA tags of the next
    // vif1_chain at an address in one of the ranges [first, last] (tag addresses, inclusive) are walked but
    // their VIF codes and data are not processed (the skipped skinning leaves the codes the VU0 wrote
    // there unwritten). The range's `mscals` (the VU1 program starts the range's chain makes, in order) are
    // run when its first tag is met, so that the VU1's double buffer flips as it does with the data.
    // Cleared by the next vif1_chain.
    struct SkipRange {
        uint32_t first = 0, last = 0;
        std::vector<uint16_t> mscals;
        // (host) non-zero: the host draws this range's 3D itself (the MRP's moby drawn into a render target, the menus'
        // item models): at the range's first tag a type-8 primitive goes into the primitives' order, with the drawing state of
        // context 1 then (its FRAME the target) and fx_id = host_3d (the MRP: the moby's address)
        uint32_t host_3d = 0;
        // (host) a range of the moby pass's draw loop (the MRP's mobys): moby_mark() is the primitives' count when the first of
        // these is met, where the MRP's mobys go in the primitives' order
        bool moby = false;
    };
    void set_chain_skips(std::vector<SkipRange> ranges);
    // (host) the primitives' count when the chain met its first SkipRange::moby range (SIZE_MAX: none): what the GS replica
    // draws before it (the draw lists that run before the moby pass, 0x1f85b8) belongs under the MRP's mobys
    size_t moby_mark() const { return moby_mark_; }
    // Host (the widescreen's sides): the next chain's range [first, end) (its tags from the tag at `first` up to the
    // tag at `end`) is preceded by `chain`, the chain a shadow run of the same code wrote at `first` (mrp_lod.h): that chain is
    // walked first (its tags and data at [first, first + size) read from `chain`, the rest from EE memory, the skip ranges not
    // applied), its primitives marked sub 1 / `wide`; then the VU1, GIF and GS register state and the local memory it changed
    // are put back as they were before it and the real range is walked, its primitives marked sub 2 (the drawing picks: marks'
    // sub). Several (kMaxSubs at most), one per range, the ranges disjoint; substitute k's effects ranges are FxRange::sub k + 1.
    // Cleared by the next chain.
    static constexpr int kMaxSubs = 4;
    void add_chain_substitute(uint32_t first, uint32_t end, std::vector<uint8_t> chain);
    uint64_t skipped_tags() const { return skipped_tags_; }
    // Host (the MRP's particles): the next chain's tags at addresses in [first, last] (inclusive; `sub`: the substitute's
    // tags, add_chain_substitute, else the real chain's) are processed as usual - VIF codes, the VU1 programs, the GS registers -,
    // their primitives marked `fx`. `external`: the MRP draws them, draw() leaves them. fx_mark(): the primitives' count when the
    // first range was met (SIZE_MAX: none), where the MRP's draw goes in the primitives' order. Cleared by the next chain.
    // `kind` (non-zero) and `id` are copied to the primitives (marks' fx / fx_id); the ranges may come in any order
    // and must not overlap.
    struct FxRange {
        uint32_t first = 0, last = 0;
        uint8_t sub = 0;  // 0: the real chain's tags, k: substitute k - 1's (in the order add_chain_substitute was called)
        uint8_t kind = 1;
        uint32_t id = 0;
    };
    void set_chain_fx(std::vector<FxRange> ranges, bool external);
    size_t fx_mark() const { return fx_mark_; }
    bool fx_external() const { return fx_external_; }

    // (host, the MRP's native world: runtime/mrp/world_state.h) while set, the GIF data read are handed to `gif` first, and each
    // group of a record (tie_draw / tfrag_draw) to `group`, which applies its writes to the world's own register file and gives
    // the drawing state from it: the group is drawn with that state (`check`, testing: given the GS's first)
    using WorldGifHook = void (*)(const uint8_t* p, uint32_t qwc);
    using WorldGroupHook = void (*)(const mrp::TieDraw* tie, const mrp::TfragDraw* tfrag, uint32_t group, DrawState& st);
    using WorldCheckHook = void (*)(const DrawState& gs_state, const DrawState& world_state, uint32_t type);
    void set_world_hooks(WorldGifHook gif, WorldGroupHook group, WorldCheckHook check) {
        world_gif_ = gif;
        world_group_ = group;
        world_check_ = check;
    }
    // (host, the MRP's sky: mrp/sky_native.h, in the GIF data's order) the sky's chain begins (`f` its record) or ends (null): its
    // triangles not drawn, their drawing state kept; at its end the record's primitives in their place
    void sky_mark(std::shared_ptr<const mrp::SkyFrame> f);
    // (host, the MRP's 2D: mrp/chain_2d.h) the reader of the GIF data beside the replica; mode 1: it parses the GIF data in the
    // replica's place and its primitives are drawn (the replica's own drawing kicks are not made). The reader calls back for what
    // is game state or the 2D's rules: the textures from the local memory (kick_textures), the wide picture's rules (squeeze), the
    // producer marked (fx_kind), the sink (emit_2d). (Its testing modes 2 and 3, against the replica's parse, are not kept.)
    void set_gif_reader(GifReader* r, int mode) {
        reader_ = mode == 1 ? r : nullptr;
        reader_mode_ = reader_ != nullptr ? 1 : 0;
    }
    // (the reader) the program that kicked the data being read (vu_native's start inside it)
    uint32_t vu_start() const { return vu_native_ ? native_start_ : rac::gs::Gs::vu_start(); }
    void squeeze(Primitive& p) { squeeze_2d(p); }
    uint8_t fx_kind() const { return fx_now_; }
    void emit_2d(Primitive& p);
    bool menu_background_uploaded() const;
    bool menu_background_strip(const Primitive& p) const;
    // (the reader parsing in the replica's place: Gs::gif hands it the whole transfer, the replica parses nothing) the writes the
    // replica's parse made: a register as write_reg (its kicks left: the reader's), PACKED RGBAQ stored, an IMAGE's data uploaded
    void parsed_reg(uint32_t r, uint64_t v);
    void parsed_rgbaq(uint64_t v) { set_reg_raw(0x01, v); }
    void parsed_image(const uint8_t* p, uint32_t bytes) { image_data(p, bytes); }
    // (host, the MRP) a tie instance's packet read as its template's plan says (mrp::TiePlan): the A+D writes, a primitive of
    // type 9 per group of strips. Only with the runs to a sink (set_batch_runs, set_primitive_sink): tie_ok().
    void tie_draw(const mrp::TieDraw* d, uint32_t start);
    // (host, the MRP's world: RAC2_MRP_TIE_BATCH) `d`'s batch -- `d` and the instances after it of the same template, in d->batch -- as
    // one primitive of type 9 per group, its state and textures worked out once (the groups in turn, each for every instance)
    void tie_draw_batch(const mrp::TieDraw* d, uint32_t start);
    bool tie_ok() const { return batches_ && sink_ && scr_prim_ < 0 && path_tag_left(0) == 0; }
    // (host, the MRP) a tfrag record's packets read as its layout says (mrp::TfragLayout): the texture switches' A+D writes and
    // the strips' PRIM, a primitive of type 10 per group (with tie_ok() only)
    void tfrag_draw(const std::shared_ptr<const mrp::TfragDraw>& d, uint32_t start);
    // (host, the MRP: mrp/fx_particles.h) a VU1 program's primitives handed on in place of its kick, read by `f` as the kick's would
    // be (PATH1, the program's start)
    template <class F>
    void vu_native(uint32_t start, F&& f) {
        vu_native_ = true;
        native_start_ = start;
        f();
        vu_native_ = false;
    }
    // (with a sink: Gs::set_primitive_sink, set_batch_runs, as the replica's; kept here for tie_ok)
    void set_primitive_sink(PrimitiveSink sink) {
        sink_ = sink != nullptr;
        rac::gs::Gs::set_primitive_sink(std::move(sink));
    }
    void set_batch_runs(bool on) {
        batches_ = on;
        rac::gs::Gs::set_batch_runs(on);
    }
    // (host, the VIF1 DMA's sink: a chain ended) a PATH2 IMAGE tag still waiting for its data is dropped, the reader's too (RAC2_GIF_CHAIN_END,
    // 1 by default; docs/mrp-performance.md, ninth round): level 17 at vsync ~5,200 sends a texture upload's A+D and IMAGE tag (64
    // quadwords) and then ends the chain with a zero tag, no data; the next chain's DIRECT packets were read as that image's bytes, the
    // parsing lost its step, read an XYZ2 pair as a REGLIST tag of 458,624 registers and wrote every later PATH2 transfer into the
    // registers: decodes of garbage TEX0s, gigabytes, the vsync stopped. Whether one was dropped
    void set_moby_kick(bool mk) { moby_kick_ = mk; }
    bool moby_kick() const { return moby_kick_; }

private:
    struct Hooks;
    std::unique_ptr<Hooks> hooks_;
    struct Vu1Side;
    std::unique_ptr<Vu1Side> vu1_;
    bool sink_ = false, batches_ = false;
    bool vu_native_ = false;    // (vu_native, the records: a VU1 program's primitives made here)
    uint32_t native_start_ = 0;
    bool vu_kick() const { return gif_tag_path() == 0; }
    // the kick hook: marks, the 2D's rules, the sky's and the particles' (false: not drawn now)
    bool kick(Primitive& p);
    bool sink_rules(Primitive& p);
    void squeeze_2d(Primitive& p);
    void squeeze_2d_(Primitive& p);
    uint64_t marks_now() const { return marks::make(moby_kick_, sub_wide_, sub_wide_ ? 1 : sub_drop_ ? 2 : 0, fx_now_, fx_id_); }
    // (the MRP's effects, mrp/fx_native.h) a particle's quad, its two triangles: their height follows the view's (kick)
    Primitive part_;
    bool part_open_ = false;
    void flush_part();
    // a record's group's primitive (type 9, 10): its state, textures and marks made; into the sink as a kick's
    Primitive rec_;
    template <class Mem>
    void chain_walk(uint32_t tag, uint32_t end, Mem&& mem);
    bool tag_skipped(uint32_t addr, size_t* range) const;
    const FxRange* fx_tag(uint32_t addr, uint8_t sub) const;
    void upload_started();
    void screen_transfer(uint32_t dbp);
    void screen_picture();

    WorldGifHook world_gif_ = nullptr;
    WorldGroupHook world_group_ = nullptr;
    WorldCheckHook world_check_ = nullptr;
    uint8_t hud_side_ = 0;    // (set_hud_side)
    float hud_middle_ = 0.0f;  // (set_hud_side: a lock-on box's middle, x on the 512-wide screen)
    GifReader* reader_ = nullptr;  // (set_gif_reader)
    int reader_mode_ = 0;
    std::shared_ptr<const mrp::SkyFrame> sky_;  // (sky_mark) the sky's chain being read: its record
    bool sky_tex_ = false, sky_flat_ = false;   // its triangles' states kept: textured, untextured
    DrawState sky_st_tex_, sky_st_flat_;
    uint64_t sky_off_ = 0;
    std::vector<std::pair<uint64_t, std::shared_ptr<const TexImage>>> sky_decodes_;  // (the textures its triangles read, by TEX0)
    // (squeeze_2d) the screen-sized buffers drawn into this frame and the last (their blocks [first, end)); the 2D's draw
    // states this frame with their extent across, and those whose primitives reached past both sides last frame
    std::vector<std::pair<uint32_t, uint32_t>> sq_screens_, sq_screens_last_;
    // (squeeze_2d) the blocks host -> local transfers wrote this frame and the last: a picture loaded there and no 3D drawn
    // into since (a movie's, the front end's pages) is not a copy of a drawn frame, though in a screen's memory
    struct SqUpload {
        uint32_t dbp, dbw, first, end, area;  // the buffer (its first), the blocks its rows of pages span, the pixels written
        bool drawn = false;  // the 3D drawn into it since (a frame then: a copy of it is a frame copy)
    };
    std::vector<SqUpload> sq_uploads_, sq_uploads_last_;
    struct SqState { uint64_t key; float lo, hi; };  // (hi: past the right side)
    std::vector<SqState> sq_now_;
    std::vector<uint64_t> sq_across_;
    bool moby_kick_ = false;  // the GIF data comes from the moby VU1 program
    std::vector<SkipRange> skip_ranges_;  // sorted by first
    std::vector<bool> skip_started_;
    // the substitutes (add_chain_substitute); while walking one, addresses in it carry kSubFlag and its index (bits 26..28)
    struct Sub {
        uint32_t first = 0, end = 0;
        std::vector<uint8_t> chain;
        uint32_t replay_size = 0xffffffffu;  // (a capture's replay: the substitute's size it was made with)
    };
    std::vector<Sub> subs_;
    bool sub_wide_ = false, sub_drop_ = false;
    static constexpr uint32_t kSubFlag = 0x80000000u;
    static constexpr int kSubShift = 26;
    static uint32_t sub_flagged(uint32_t a, int k) { return a | kSubFlag | (static_cast<uint32_t>(k) << kSubShift); }
    size_t sub_prims_ = 0;
    struct VUndo {
        uint32_t a, n, before;
    };
    std::vector<VUndo> vundo_;  // the local memory's bytes the substitute's walk changed, as they were
    bool vundo_on_ = false;
    uint64_t sub_dropped_ = 0;
    uint32_t sub_size_of(int k) const;
    const uint8_t* sub_mem(uint32_t a) const;
    uint64_t skipped_tags_ = 0;
    uint32_t scr_bp_ = 0, scr_bw_ = 0, scr_h_ = 0;  // set_screen_area
    long scr_prim_ = -1;                            // the type-7 primitive whose picture is still to read
    std::shared_ptr<TexImage> scr_img_;             // (its picture, filled by screen_picture)
    std::vector<FxRange> fx_ranges_;  // (sorted by sub then first)
    bool fx_external_ = false;
    uint8_t fx_now_ = 0;
    uint32_t fx_id_ = 0;
    size_t fx_mark_ = SIZE_MAX;
    size_t moby_mark_ = SIZE_MAX;
};

// Host: the wide picture's 2D. With the picture wider than 4:3 by `k` (aspect x 3/4), the 3D gets a wider view
// (rc::set_view_aspect) and the game's 2D (the primitives not kicked by VU1: the HUD, the menus, the text) is narrowed
// by 1 / k about the screen's centre (its frame: 512 wide in the levels, 640 in the front end), so that it keeps its
// shape once the picture is stretched. Left alone: the screen's effects (Gs::squeeze_2d). 1: none.
void set_hud_squeeze(float k);
// Host: the pictures' narrowing (the movies, the front end's pages: Gs::squeeze_2d's pictures): to their own shape, the
// view's aspect over 4:3, or over 16:9 with the game's own 16:9 option (rc). 1: none.
void set_picture_squeeze(float k);
float hud_squeeze();
// Host: the HUD's side elements in the wide picture (rc::set_hud_aspect): the box they are anchored to, its width over
// the 4:3 frame's (1: the frame, the original). Their primitives (Gs::set_hud_side) are moved by the frame's half width
// times (widen - 1), narrowed as the rest of the 2D: to the box's left or right edge.
void set_hud_widen(float widen);
// Host: a movie's pictures on screen (rc play_movie). In the wide picture they keep their 4:3 shape, narrowed as the
// rest of the 2D, black at the sides (rc's blank_sides). RAC2_MOVIE_FILL=1: they fill it instead, zoomed by k about the
// centre (the movies are letterboxed, about 1.87:1: the bars go, more is cut the wider the picture).
void set_movie_fill(bool on);

// The one GS the game's packets and uploads (libgraph's image loads, the frame's chain) go to.
Gs& gs_global();
// gs_global().vif1_chain(capture) on a worker thread (the capture kept alive until chain_join); chain_join waits for it
// (before anything else uses gs_global(): the drawing, the next chain, libgraph's image transfers)
void chain_start_async(const Gs::ChainCapture& c);
void chain_join();
// Host: called by the game's GS -> EE transfers (libgraph's 0x1227d8) before they read the local memory at block `bp`
// (`bw` x 64 pixels wide, format `psm`): the host may put there what the GS would hold - the frame it drew, which the replica
// does not draw into its memory. nullptr: none.
using StoreImageHook = void (*)(uint32_t bp, uint32_t bw, uint32_t psm);
void set_store_image_hook(StoreImageHook hook);
StoreImageHook store_image_hook();
// Host: called when a host -> local transfer starts (TRXDIR 0), with its destination rectangle (BITBLTBUF's DBP / DBW /
// DPSM, TRXPOS's DSAX / DSAY, TRXREG's RRW / RRH): a GPU renderer holding that memory as a frame takes the data from the
// local memory before it draws there again. nullptr: none.
using UploadHook = void (*)(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h);
// (testing, RAC2_RACE_CHECK=1) the drawing's thread reads (write: writes) the local memory's bytes [lo, hi): rc_gpu.cpp reports
// those a transfer rewrote after the item being drawn was handed on (a hazard the GS stage did not wait for)
using RaceCheck = void (*)(uint32_t lo, uint32_t hi, bool write, const char* what);
extern RaceCheck g_race_check;
void set_upload_hook(UploadHook hook);
// Host: called when a host -> local transfer's last pixel is written (the one set_upload_hook's call announced): its
// bytes are all in the local memory now, before any later primitive. nullptr: none.
using UploadDoneHook = void (*)();
void set_upload_done_hook(UploadDoneHook hook);
// Host: whether a GPU backend reads the texture TEX0 `tex0` of a primitive kicked now from a frame it holds, so that the
// replica need not decode it (a 32-bit texture from a 32-bit frame's page: the game's copies of its frame). nullptr: none.
using TexFrameHook = bool (*)(uint64_t tex0);
void set_tex_frame_hook(TexFrameHook hook);
// (testing) each texture the replica decodes anew (its TEX0, the image)
using DecodeHook = void (*)(uint64_t tex0, const TexImage& img);
void set_decode_hook(DecodeHook hook);

}  // namespace rac2::gs

#endif
