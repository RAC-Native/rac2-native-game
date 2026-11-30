// A subset of the PS2's Graphics Synthesizer for the game's own 2D packets (the HUD, text, the
// texture uploads into the GS memory): the VIF1 DMA chain the game builds in EE memory is walked,
// its DIRECT data (GIF packets, path 2) runs on the GS registers, IMAGE transfers fill the 4 MB
// local memory (with its swizzled page / block / column layouts), and drawing kicks are kept as
// primitives (with the drawing state of their kick) for the host to draw. VU1 programs and their
// data (the 3D, drawn by the host from the game's structures) are skipped.
#ifndef RAC2_RUNTIME_GS_GS_EMU_H
#define RAC2_RUNTIME_GS_GS_EMU_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <unordered_map>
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

struct Vertex {
    float x = 0, y = 0;   // pixels, XYOFFSET removed
    uint32_t z = 0;
    uint8_t r = 0, g = 0, b = 0, a = 0;
    float q = 1.0f, s = 0, t = 0;  // ST / Q
    float u = 0, v = 0;            // UV, texels
    uint8_t fog = 0;
};

// The drawing state a primitive was kicked with (raw GS register values, the context's).
struct DrawState {
    uint64_t prim = 0, tex0 = 0, tex1 = 0, clamp = 0, alpha = 0, test = 0, scissor = 0;
    uint64_t texa = 0, fba = 0, frame = 0, zbuf = 0, colclamp = 0, pabe = 0, fogcol = 0, dthe = 0;
    uint64_t miptbp1 = 0;  // MIPTBP1: the mip levels 1..3's bases / widths
    uint64_t xyoffset = 0;  // (host) XYOFFSET of the context: the kicked X / Y are the vertices' x / y x 16 + its x / y
};

// A texture as the local memory held it when a primitive sampled it (TEX0's size, CLUT and
// TEXA applied, RGBA with the raw alpha): the memory is rewritten during a frame (the same
// blocks reused by later uploads), so a texture is read at its draw, as the GS does.
struct TexImage {
    uint64_t id = 0;  // unique per decode
    uint64_t prev = 0;  // the decode of the same TEX0/TEXA this one replaces (its memory changed), 0 none
    int w = 0, h = 0;
    std::vector<uint32_t> px;
};

struct Primitive {
    // 0 point, 1 line, 2 line strip, 3 triangle, 4 strip, 5 fan, 6 sprite (assembled: 1 line, 3 triangle, 6 sprite);
    // (host) 7: IMAGE transfers into the frame (Gs::set_screen_area): `tex` the frame's picture after them
    // (fbw x 64 by the frame's height, CT32 as the memory holds it), two vertices at its corners;
    // (host) 8: the host's 3D drawn here (a skip range's host_3d in fx_id), no vertices;
    // (host) 9: a tie instance's group of strips (the MRP, Gs::tie_draw): `tie`, group `tie_group`, no vertices (its
    // textures' mip levels those its vertices may pick)
    // (host) 10: a tfrag record's group of strips (the MRP, Gs::tfrag_draw): `tfrag`, group `tie_group`, no vertices (its
    // vertices worked out on the GPU)
    int type = 0;
    DrawState st;
    std::vector<Vertex> v;  // 2 (line, sprite) or 3 (triangle)
    std::shared_ptr<const TexImage> tex;  // textured: its texture at the kick (mipmapped: level mip_lo)
    // (host) textured, `tex` not decoded: the backend reads the texture from a frame it holds (set_tex_frame_hook) -- the
    // game's copies of its frame
    bool tex_frame = false;
    // mipmapped (TEX1 MXL > 0): the levels mip_lo + 1 .. mip_lo + mip_n its pixels may sample (the
    // GS picks the level per pixel from Q), their TEX0 (base / width / size of the level)
    int mip_lo = 0, mip_n = 0;
    uint64_t mip_tex0[3] = {};
    std::shared_ptr<const TexImage> mip_tex[3];
    bool vu = false;    // kicked by a VU1 program (XGKICK, path 1): the game's projected 3D
    bool moby = false;  // kicked specifically by the moby VU1 program
    bool wide = false;  // (host) from a substituted chain (Gs::add_chain_substitute): drawn past the frame's sides
    // (host) 1: from a substitute, 2: from the real range it stands for. The drawing takes the projected 3D from the
    // substitute and the 2D (the HUD, the text: the substitute's may use VRAM its texture uploads did not reach) from the real range.
    uint8_t sub = 0;
    uint32_t vu_start = 0;  // the micro address of the VU1 program that kicked it (testing: RAC2_GS_PRIMDBG)
    // (host) kicked inside an effects range (Gs::set_chain_fx): the MRP draws it (mrp_fx.h); its value the range's kind
    // (the producer, whose projection takes the vertices back to the world), fx_id the range's id
    uint8_t fx = 0;
    uint32_t fx_id = 0;
    // (host, the MRP's sky: mrp/sky_native.h) the vertices in clip space: x and y the GS pixel (XYOFFSET out) times w, z w's bits; the
    // GPU clips them. S, T, Q as given (over w: the perspective's)
    bool clip = false;
    // (type 9) its record, by a plain pointer: whoever hands it to Gs::tie_draw keeps it until the primitive is drawn (rc_gpu.cpp
    // tie_keep: a shared pointer's counts a primitive were most of the GS stage's handing on)
    const mrp::TieDraw* tie = nullptr;
    uint32_t tie_group = 0;                   // (type 9, 10)
    // (type 9, Gs::tie_draw_batch) the instances drawn by this group: 1, `tie`'s; more, tie->batch[tie_b0 ..] (consecutive instances of
    // one template, the group drawn for each in turn)
    uint32_t tie_n = 1, tie_b0 = 0;
    std::shared_ptr<const mrp::TfragDraw> tfrag;  // (type 10)
};

class Gs;
// (host, the MRP's 2D: mrp/chain_2d.h) a reader of the GIF data of its own, beside the replica: each GIF tag's span handed to it
// before the replica reads it (so that it sees the local memory as the replica does at each of its primitives), and the register
// writes made other than by GIF data (the records' A+D writes, the world's hand-off: Gs::write_reg outside Gs::gif)
struct GifReader {
    virtual ~GifReader() = default;
    virtual void data(Gs& gs, const uint8_t* p, uint32_t qwc, bool vu) = 0;
    virtual void reg(Gs& gs, uint32_t r, uint64_t v) = 0;
    // (Gs::gif_chain_end) path `path`'s IMAGE tag still waiting for data dropped; whether there was one
    virtual bool drop_image(int path) { (void)path; return false; }
};

// (testing) log the GS transfers (TRXDIR writes)
extern bool g_xfer_trace;

class Gs {
public:
    Gs();
    void reset_frame() { prims_.clear(); tag_left_ = 0; fx_mark_ = SIZE_MAX; moby_mark_ = SIZE_MAX; fx_external_ = false; scr_prim_ = -1; }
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
    // (Primitive::fx; 0 none). A producer whose primitives are the world's (mrp::fx_world) is not narrowed with the 2D
    void set_fx_kind(uint8_t kind) { fx_now_ = kind; }
    uint8_t hud_side() const { return hud_side_; }
    // Host: the frame the game draws into (block `bp`, `bw` x 64 pixels wide, `h` rows, CT32; bw 0: none). The GS
    // replica draws no pixels into its memory (the host draws its primitives), so an IMAGE transfer into the frame - the game
    // putting a stored picture back as the frame, the Vendor's screens (0x2a0fc8) - is kept as a primitive of type 7 in the
    // primitives' order: the picture of the frame's memory once the transfers in a row are done (before the next primitive, or
    // at the chain's end). Kept until set again.
    void set_screen_area(uint32_t bp, uint32_t bw, uint32_t h) { scr_bp_ = bp; scr_bw_ = bw; scr_h_ = h; }
    // A GS register write (A+D / REGLIST / the PACKED forms' results).
    void write_reg(uint32_t reg, uint64_t value);
    // GIF packets (path 2 / 3) of `qwc` quadwords at `p` (EE memory, host pointer).
    void gif(const uint8_t* p, uint32_t qwc);
    // The VIF1 DMA chain (source chain mode, tags with VIF codes) from `tag` (EE address), up
    // to `end` (its last tag + 1) when the chain has no END.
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
    // applied), its primitives marked sub 1 / `wide`; then the VU1, VIF, GIF and GS register state and the local memory it changed
    // are put back as they were before it and the real range is walked, its primitives marked sub 2 (the drawing picks: Primitive
    // ::sub). Several (kMaxSubs at most), one per range, the ranges disjoint; substitute k's effects ranges are FxRange::sub k + 1.
    // Cleared by the next chain.
    static constexpr int kMaxSubs = 4;
    void add_chain_substitute(uint32_t first, uint32_t end, std::vector<uint8_t> chain);
    uint64_t skipped_tags() const { return skipped_tags_; }
    // Host (the MRP's particles): the next chain's tags at addresses in [first, last] (inclusive; `sub`: the substitute's
    // tags, add_chain_substitute, else the real chain's) are processed as usual - VIF codes, the VU1 programs, the GS registers -,
    // their primitives marked `fx`. `external`: the MRP draws them, draw() leaves them. fx_mark(): the primitives' count when the
    // first range was met (SIZE_MAX: none), where the MRP's draw goes in the primitives' order. Cleared by the next chain.
    // `kind` (non-zero) and `id` are copied to the primitives (Primitive::fx / fx_id); the ranges may come in any order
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

    const std::vector<Primitive>& primitives() const { return prims_; }
    // (host, the recompiled game's software GS) each primitive handed to `sink` at its kick instead of kept: drawn
    // there and then, so a later primitive's texture read sees it (render to texture), as on the GS. The sink may take
    // the primitive's contents (moved out): the GS fills it again at the next kick, keeping whatever vertex storage the
    // sink leaves in it
    using PrimitiveSink = std::function<void(Primitive&)>;
    void set_primitive_sink(PrimitiveSink sink) { prim_sink_ = std::move(sink); }
    // (host, with a sink) consecutive triangles of the same state handed on as one primitive (type 3, 3n vertices), within
    // one gif() call: the sink and the drawing work once per run, not once per triangle
    void set_batch_runs(bool on) { batch_runs_ = on; }
    // (testing) another GS replica fed the same GIF data (RAC2_DUAL: the software raster beside the GPU's); a copy of
    // this one drops its texture snapshots (the memory it was copied from may have changed under them)
    void set_mirror(Gs* m) { mirror_ = m; }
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
    // (host, the MRP's 2D: mrp/chain_2d.h) the reader of the GIF data beside the replica; mode 1: its primitives drawn in the place of
    // the replica's own -- those not kicked by a VU1 program, the 2D --; 2 (testing): the replica's drawn, each compared with the
    // reader's (check_2d). The reader calls back for what is game state or the 2D's rules: the textures from the local memory
    // (kick_textures), the wide picture's rules (squeeze), the producer marked (fx_kind), the sink (emit_2d)
    void set_gif_reader(GifReader* r, int mode) { reader_ = r; reader_mode_ = r != nullptr ? mode : 0; }
    void kick_textures(Primitive& p, bool frame_hook = true);
    // (the reader) a VU1 program's triangle tag is made at once here (packed_tris: its textures without the frame hook)
    bool packed_ok() const;
    uint32_t vu_start() const { return vu_start_; }
    void squeeze(Primitive& p) { squeeze_2d(p); }
    uint8_t fx_kind() const { return fx_now_; }
    void emit_2d(Primitive& p);
    void check_2d(Primitive&& p) { check_q_.push_back(std::move(p)); }
    // (the reader parsing in the replica's place, mode 1: Gs::gif hands it the whole transfer, the replica parses nothing) the writes
    // the replica's parse made: a register as write_reg (its kicks left: the reader's), PACKED RGBAQ stored, an IMAGE's data uploaded
    void parsed_reg(uint32_t r, uint64_t v);
    void parsed_rgbaq(uint64_t v);
    void parsed_image(const uint8_t* p, uint32_t bytes);
    // (testing, RAC2_MRP_CHAIN_CHECK=2) the replica's own writes and uploads logged, and the reader's, compared at each transfer's end
    struct StateWrite {
        uint32_t r;
        uint64_t v;
    };
    std::vector<StateWrite> state_log_[2];  // [0] the replica's, [1] the reader's
    uint64_t state_n_[2] = {};              // writes compared, different
    // (testing, mode 2) the comparisons so far: primitives compared, different, the reader's left over, the replica's without one
    uint64_t check_counts(int k) const { return (k & 3) == 2 ? check_q_.size() : check_n_[k & 3]; }
    void drop_snapshots() {
        tex_snaps_.clear();
        last_snap_ = nullptr;
        tex_content_.clear();
        tex_content_px_ = 0;
    }
    // (host) VIF1 data as the DMAC hands it over: VIF codes and their data (`bytes`, the codes' DIRECT data
    // quadword-aligned from `p`)
    void vif1_packet(const uint8_t* p, uint32_t bytes) { vif_stream(p, bytes, true); }
    // (rc_gpu.cpp's RAC2_VIF1_REF_PTR) vif1_packet of a chain tag's quadword (its codes at 8 and 12) followed by `bytes` of data at `p`,
    // without the two put together: the code at 12 takes its data from `p`. False, nothing done, when the code at 8 has data (it
    // would begin inside the tag's quadword): the caller puts them together then
    bool vif1_packet_split(const uint8_t* tag16, const uint8_t* p, uint32_t bytes);
    // (host) the GIF data of the VIF1 stream (DIRECT, the VU1 programs' XGKICK) handed to `out` instead of read here:
    // the GS's side on its own thread (rc_gpu.cpp), the VIF1 / VU1 on the caller's. vu: kicked by a VU1 program
    // started at micro address `start`. gif_kicked reads such data.
    using GifOut = void (*)(const uint8_t* p, uint32_t qwc, bool vu, uint32_t start);
    void set_gif_out(GifOut out) { gif_out_ = out; }
    // (host, the MRP) a tie instance's packet read as its template's plan says (mrp::TiePlan): the A+D writes, a primitive of
    // type 9 per group of strips. Only with the runs to a sink (set_batch_runs, set_primitive_sink): tie_ok().
    void tie_draw(const mrp::TieDraw* d, uint32_t start);
    // (host, the MRP's world: RAC2_MRP_TIE_BATCH) `d`'s batch -- `d` and the instances after it of the same template, in d->batch -- as
    // one primitive of type 9 per group, its state and textures worked out once (the groups in turn, each for every instance)
    void tie_draw_batch(const mrp::TieDraw* d, uint32_t start);
    bool tie_ok() const { return batch_runs_ && prim_sink_ != nullptr && scr_prim_ < 0 && (tag_path_ == 0 ? tag_left_ : path_tags_[0].left) == 0; }
    // (host, the MRP) a tfrag record's packets read as its layout says (mrp::TfragLayout): the texture switches' A+D writes and
    // the strips' PRIM, a primitive of type 10 per group (with tie_ok() only)
    void tfrag_draw(const std::shared_ptr<const mrp::TfragDraw>& d, uint32_t start);
    void gif_kicked(const uint8_t* p, uint32_t qwc, bool vu, uint32_t start) {
        vu_kick_ = vu;
        vu_start_ = start;
        gif_path_ = !vu && start == kGifPath2 ? 1 : 2;
        gif(p, qwc);
        gif_path_ = 2;
        vu_kick_ = false;
    }
    // (host, the MRP: mrp/fx_particles.h) a VU1 program's primitives handed on in place of its kick, read by `f` as the kick's would
    // be (PATH1, the program's start)
    template <class F>
    void vu_native(uint32_t start, F&& f) {
        vu_kick_ = true;
        vu_start_ = start;
        f();
        vu_kick_ = false;
    }
    // (GifOut's `start` for VIF1's DIRECT data: PATH2, not the GIF channel's PATH3)
    static constexpr uint32_t kGifPath2 = 0xffffffffu;
    // the GIF path the tag being read belongs to: 0 PATH1 (a VU1 program's kick), 1 PATH2 (VIF1's DIRECT), 2 PATH3 (the GIF channel).
    // Each path has its own tag in progress, as on the GIF: a VU1 program's kick between a DIRECT's packets, or the GIF channel's,
    // does not take over the tag another path left unfinished (one tag shared read the one's data as the other's)
    int gif_tag_path() const { return vu_kick_ ? 0 : gif_path_; }
    // (host, the VIF1 DMA's sink: a chain ended) a PATH2 IMAGE tag still waiting for its data is dropped, the reader's too (RAC2_GIF_CHAIN_END,
    // 1 by default; docs/mrp-performance.md, ninth round): level 17 at vsync ~5,200 sends a texture upload's A+D and IMAGE tag (64
    // quadwords) and then ends the chain with a zero tag, no data; the next chain's DIRECT packets were read as that image's bytes, the
    // parsing lost its step, read an XYZ2 pair as a REGLIST tag of 458,624 registers and wrote every later PATH2 transfer into the
    // registers: decodes of garbage TEX0s, gigabytes, the vsync stopped. Whether one was dropped
    bool gif_chain_end();
    // (host) a drawing changed the local memory's bytes [lo, hi): the textures read from them are decoded again
    void note_drawn(uint32_t lo, uint32_t hi);
    // A texel of the texture TEX0 `tex0` (CLUT applied, TEXA for 16/24 bit): RGBA, alpha raw (0x80 = 1).
    uint32_t texel(uint64_t tex0, uint64_t texa, int x, int y) const;
    uint8_t* vram() { return vram_.data(); }
    const uint8_t* vram() const { return vram_.data(); }
    uint64_t reg(uint32_t r) const { return regs_[r & 0x7f]; }
    // (testing, RAC2_MRP_WORLD_STATE_CHECK) the register file as it is, and put back
    static constexpr uint32_t kRegs = 0x80;
    void regs_get(uint64_t* out) const { std::memcpy(out, regs_, sizeof regs_); }
    void regs_set(const uint64_t* in) { std::memcpy(regs_, in, sizeof regs_); }
    uint64_t generation() const { return gen_; }  // bumped by every upload into the local memory

    // Local memory addressing (bytes; PSMT4: half bytes) of pixel (x, y) in a buffer at block
    // `bp` of width `bw` (in 64 pixels).
    static uint32_t addr32(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);
    static uint32_t addr16(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, bool s);
    static uint32_t addr8(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);
    static uint32_t addr4(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);  // half bytes
    uint32_t read_pixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const;
    // (another thread's: the drawing's) the same, the read not noted for the texture decode in progress
    uint32_t read_pixel_untracked(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const;
    // n pixels of row y from x0 on, as read_pixel_untracked would read them (CT32 / CT24 words, CT16 / CT16S halves), the
    // swizzle worked out once a block's row (8 or 16 pixels), not once a pixel.
    void read_row(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t y, uint32_t x0, uint32_t n, uint32_t* out) const;
    // read_row's CT32 / CT24 / CT16 / CT16S rows from another copy of the local memory, `mem` (4 MiB: a GPU backend's own,
    // VkGs's); the other formats as a word by addr32, as read_pixel_untracked reads them
    static void read_row_in(const uint8_t* mem, uint32_t psm, uint32_t bp, uint32_t bw, uint32_t y, uint32_t x0, uint32_t n, uint32_t* out);
    void write_pixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v);
    void write_pixel_raw(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v);
    // (host) a w x h CT32 picture written at block bp (bw x 64 wide) at once: the memory's change noted once (a store
    // hook's frame: write_pixel's per-pixel bookkeeping cost ~150 ms for a 512 x 416 frame)
    void write_ct32_rect(uint32_t bp, uint32_t bw, uint32_t w, uint32_t h, const uint32_t* px);
    std::shared_ptr<const TexImage> texture_at_kick(uint64_t tex0, uint64_t texa);
    bool decode_fast(uint64_t tex0, uint64_t texa, TexImage& img) const;  // (texel()'s loops by format, with the read ranges)

    // The local -> host transfer (TRXDIR 1): the pixels of BITBLTBUF's source rectangle, packed as its format packs them
    // (32 / 24 / 16 / 8 / 4 bits), read by the EE through the VIF1 FIFO (a DMA towards memory, or the FIFO register).
    bool image_read_pending() const { return rd_left_ != 0; }
    // Up to `qwc` quadwords of it into `dst`; the quadwords given (the rest of `dst` untouched).
    uint32_t read_image(uint8_t* dst, uint32_t qwc);
    // The FINISH register's writes so far (CSR.FINISH: the GS has drawn everything before it).
    uint64_t finish_count() const { return finish_count_; }

private:
    template <bool kTrack>
    uint32_t read_pixel_t(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const;
    bool tag_skipped(uint32_t addr, size_t* range) const;
    template <class Mem>
    void chain_walk(uint32_t tag, uint32_t end, Mem&& mem);
    void vertex_kick(const Vertex& v, bool draw);
    void squeeze_2d(Primitive& p);
    // (the MRP's effects, mrp/fx_native.h) a particle's quad, its two triangles: their height follows the view's (sink_prim)
    Primitive part_;
    bool part_open_ = false;
    void flush_part();
    void emit_part();
    void sink_prim_(Primitive& p);
    void squeeze_2d_(Primitive& p);
    void packed(const uint8_t* q, uint32_t reg);
    void image_data(const uint8_t* p, uint32_t bytes);
    bool image_data_fast(const uint8_t* p, uint32_t bytes);  // (image_data's loops by format; false: not one of them)
    void vif_stream(const uint8_t* p, uint32_t bytes, bool tag_codes);
    // (vif_stream's step) the code at p + i (its data from p + i + 4 on, `n` the stream's bytes): the index past it and its data;
    // UINT32_MAX in a skipped range (vif_stream's dry_)
    uint32_t vif_code(const uint8_t* p, uint32_t i, uint32_t n);

    std::vector<uint8_t> vram_;
    uint64_t regs_[0x80] = {};
    Vertex cur_;          // RGBAQ / ST / UV / FOG accumulated
    std::vector<Vertex> queue_;
    // the host -> local transfer in progress
    bool xfer_ = false;
    void end_upload();  // (a transfer's last pixel written: the upload done hook)
    uint32_t xx_ = 0, xy_ = 0;
    std::vector<uint8_t> xpend_;  // partial pixels between packets (24 / 4 bit)
    // the local -> host transfer in progress: its pixels packed, the bytes not yet read
    std::vector<uint8_t> rd_;
    size_t rd_pos_ = 0, rd_left_ = 0;
    uint64_t finish_count_ = 0;
    void start_image_read();
    std::vector<Primitive> prims_;
    PrimitiveSink prim_sink_;
    Gs* mirror_ = nullptr;
    WorldGifHook world_gif_ = nullptr;
    WorldGroupHook world_group_ = nullptr;
    WorldCheckHook world_check_ = nullptr;
    uint64_t tex_uses_ = 0, draw_uses_ = 0;  // (note_drawn: a texture read since the last drawing starts a new log entry)
    bool draw_open_ = false;
    // the GIF tag in progress (its data left: quadwords, or REGLIST double words)
    uint32_t tag_left_ = 0, tag_flg_ = 0, tag_nreg_ = 1, tag_reg_ = 0;
    uint64_t tag_regs_ = 0;
    // (the tags of the paths not being read: tag_* above are path tag_path_'s; gif() swaps them)
    struct PathTag {
        uint32_t left = 0, flg = 0, nreg = 1, reg = 0;
        uint64_t regs = 0;
    };
    PathTag path_tags_[3];
    int tag_path_ = 2, gif_path_ = 2;
    void gif_switch_path(int path) {
        if (path == tag_path_) return;
        path_tags_[tag_path_] = {tag_left_, tag_flg_, tag_nreg_, tag_reg_, tag_regs_};
        const PathTag& t = path_tags_[path];
        tag_left_ = t.left, tag_flg_ = t.flg, tag_nreg_ = t.nreg, tag_reg_ = t.reg, tag_regs_ = t.regs;
        tag_path_ = path;
    }
    // VIF state
    uint32_t vif_cl_ = 1, vif_wl_ = 1;
    bool vu_kick_ = false;    // the GIF data being read comes from the VU1 (path 1)
    uint8_t hud_side_ = 0;    // (set_hud_side)
    float hud_middle_ = 0.0f;  // (set_hud_side: a lock-on box's middle, x on the 512-wide screen)
    GifReader* reader_ = nullptr;  // (set_gif_reader)
    int reader_mode_ = 0;
    bool reading_gif_ = false;     // (inside gif(): its register writes are the data's)
    bool parsing_for_reader_ = false;
    std::vector<Primitive> check_q_;  // (mode 2: the reader's primitives not compared yet)
    uint64_t check_n_[4] = {};
    void check_one(const Primitive& p);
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
    uint32_t vu_start_ = 0;   // (its program's micro address)
    Primitive kick_;          // (vertex_kick's primitive, handed to the sink)
    Primitive run_;           // (batch_runs_: the triangles of one state so far, not handed on yet)
    bool run_open_ = false, batch_runs_ = false;
    void flush_run() {
        flush_part();
        if (!run_open_) return;
        run_open_ = false;
        prim_sink_(run_);
    }
    // (vertex_kick's last LODs, by TEX1 and Q's bits: a strip's vertices come back in the next kicks)
    struct LodMemo {
        uint64_t tex1 = ~0ull;
        uint32_t q = 0;
        int level = 0;  // the level the LOD picks (MMIN 3 / 5: its floor)
    };
    LodMemo lod_memo_[4];
    unsigned lod_next_ = 0;
    void fill_state(DrawState& s, uint64_t prim, int ctx, uint64_t off) const;
    static bool mipmapped(const DrawState& s);
    static bool mip_two(uint64_t tex1);
    int mip_level(uint64_t tex1, float q);
    // (RAC2_MRP_READER_FAST: tie_draw_batch's) mip_level's arithmetic with TEX1's fields worked out once for a group, no memo (a
    // batch's instances' Qs differ: it seldom found one)
    struct LodConst {
        uint64_t tex1 = 0;
        uint32_t mxl = 0;
        float k = 0, scale = 1;
        bool two = false, fixed = false;
    };
    static LodConst lod_const(uint64_t tex1);
    static int mip_level_c(const LodConst& c, float q);
    static uint64_t mip_level_tex0(const DrawState& s, int level);
    void mip_textures(Primitive& p, int lo, int hi);
    void sink_prim(Primitive& p);
    void packed_tris(const uint8_t* q, uint32_t nloop);
    void packed_tris_check(const uint8_t* q, uint32_t nloop);
    void moby_kicks(const mrp::TieDraw& d, std::vector<Primitive>& out);
    void moby_check(const mrp::TieDraw& d, const std::vector<Primitive>& drawn, const std::vector<Primitive>& made);
    static constexpr size_t kRunMax = 3 * 256;  // (a run's vertices at most)
    std::vector<Vertex> fv_;
    std::vector<uint8_t> fadc_;
    std::vector<int8_t> flv_;
    GifOut gif_out_ = nullptr;
    bool moby_kick_ = false;  // the GIF data comes from the moby VU1 program
    uint64_t gen_ = 0;
    std::vector<SkipRange> skip_ranges_;  // sorted by first
    std::vector<bool> skip_started_;
    bool dry_ = false;                                        // the tag in hand is in a skipped range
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
    size_t sub_prims0_ = 0;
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
    void screen_transfer(uint32_t dbp);
    void screen_picture();
    std::vector<FxRange> fx_ranges_;  // (sorted by sub then first)
    bool fx_external_ = false;
    uint8_t fx_now_ = 0;
    uint32_t fx_id_ = 0;
    size_t fx_mark_ = SIZE_MAX;
    size_t moby_mark_ = SIZE_MAX;
    const FxRange* fx_tag(uint32_t addr, uint8_t sub) const;
public:
    void set_moby_kick(bool mk) { moby_kick_ = mk; }
    bool moby_kick() const { return moby_kick_; }
private:
    // the textures read since the memory last changed (TEX0 without CLD, TEXA) -> image
    // (valid while the local memory it read, [rd_lo, rd_hi), has not changed since `seq`: an upload that
    // writes the bytes already there changes nothing, so a texture the game loads again each frame is
    // decoded once)
    struct TexSnap {
        uint64_t gen = ~0ull;
        std::shared_ptr<const TexImage> img;
        uint64_t seq = 0;
        uint32_t rd_lo[2] = {0, 0}, rd_hi[2] = {0, 0};  // the texture's bytes, and its CLUT's
    };
    struct TexKeyHash {
        size_t operator()(const std::pair<uint64_t, uint64_t>& k) const { return static_cast<size_t>((k.first * 0x9e3779b97f4a7c15ull) ^ (k.second + (k.first >> 29))); }
    };
    std::unordered_map<std::pair<uint64_t, uint64_t>, TexSnap, TexKeyHash> tex_snaps_;
    // (the last lookup's: a run of primitives with one texture finds it without hashing; the map's nodes do not move)
    TexSnap* last_snap_ = nullptr;
    uint64_t last_snap_tex0_ = 0, last_snap_texa_ = 0;
    uint64_t tex_ids_ = 0;
    // decodes by content: (TEX0 without CLD, TEXA, a hash of the bytes they read) -> image. The game loads the same
    // textures into the same memory again and again (other ones in between): a stale snapshot whose bytes hash
    // to a decode already made takes that image (the renderer keeps its upload by id).
    struct TexByContent {
        std::shared_ptr<const TexImage> img;
        uint64_t last = 0;  // tex_uses_ when last taken
    };
    std::unordered_map<uint64_t, TexByContent> tex_content_;
    // (texture_at_kick's caches: the GS stage's thread and the drawing one, a texture decoded again, both decode)
    struct TexMutex : std::recursive_mutex {  // (a copy of the GS, RAC2_DUAL's: a mutex of its own)
        TexMutex() = default;
        TexMutex(const TexMutex&) : std::recursive_mutex() {}
        TexMutex& operator=(const TexMutex&) { return *this; }
    };
    TexMutex tex_mu_;
    uint64_t tex_content_px_ = 0;  // texels held by tex_content_
    uint64_t content_key(uint64_t tex0, uint64_t texa, const uint32_t lo[2], const uint32_t hi[2]) const;  // 0: too wide to hash
    void content_put(uint64_t key, const std::shared_ptr<const TexImage>& img);
    // the writes that changed the local memory's bytes: [lo, hi) per run of changes, numbered
    struct WrRange {
        uint64_t seq;
        uint32_t lo, hi;
    };
    std::vector<WrRange> wr_log_;
    uint64_t wr_seq_ = 0;    // the last number given
    uint64_t wr_floor_ = 0;  // the log is complete after this number
    bool wr_open_ = false;   // the last entry still takes changes
    void note_change(uint32_t a, uint32_t n);
    bool snap_stale(const TexSnap& s) const;
    mutable bool rd_track_ = false;  // a texture decode notes the bytes it reads
    mutable uint32_t rd_lo_[2] = {0xffffffffu, 0xffffffffu}, rd_hi_[2] = {0, 0};
    mutable int rd_slot_ = 0;  // 0: the texture's pixels, 1: its CLUT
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
// The local memory's bytes [first, second) a transfer's rectangle writes: from its blocks (the whole pages' rows, for
// the depth formats), not wrapping past the memory's end
std::pair<uint32_t, uint32_t> transfer_bytes(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h);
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
