// The MRP's ties (docs/mrp.md): a tie class as its VU1 instance program draws it (a template), and an instance as
// the record the program reads. The template is built from VU1 memory where the class has been unpacked (src/game/render/vu1_tie.cpp:
// its vertices in their lists, the GIF packet with its vertex slots); an instance is its matrix rows, its morph factor, its fog
// and one colour per vertex. tie_expand makes the packet the program would kick from the two, bit for bit (but the ST
// quadwords' w, a slot address the GS does not read).
//
// The arithmetic is the VU's (vu_native_fast.h): operands clamped, IEEE single rounding, no fused multiply-add, results
// clamped. The same functions draw the instance in the hand port.
#ifndef RAC2_RUNTIME_MRP_TIE_MRP_H
#define RAC2_RUNTIME_MRP_TIE_MRP_H

#include <runtime/mrp/template_life.h>
#include <runtime/vu/vu_native_fast.h>

#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace rac::gs {
struct Vertex;
}
namespace rac2::gs {
using rac::gs::Vertex;
}

namespace rac2::mrp {

struct MobyNativeChunk;  // (moby_native.h)


// a result clamped as the MAC flag update does (fin, without the flags)
inline vun::I4 tie_clampv(vun::I4 v) {
    const vun::I4 expm = _mm_set1_epi32(0x7f800000);
    const vun::I4 e = _mm_and_si128(v, expm);
    const vun::I4 isz = _mm_cmpeq_epi32(e, _mm_setzero_si128());
    const vun::I4 isi = _mm_cmpeq_epi32(e, expm);
    const vun::I4 sgn = _mm_and_si128(v, _mm_set1_epi32(static_cast<int>(0x80000000u)));
    vun::I4 r = _mm_andnot_si128(_mm_and_si128(isz, _mm_set1_epi32(0x7fffffff)), v);
    return _mm_or_si128(_mm_andnot_si128(isi, r), _mm_and_si128(isi, _mm_or_si128(sgn, _mm_set1_epi32(0x7f7fffff))));
}
inline uint32_t tie_lane(vun::I4 v, int l) {
    alignas(16) uint32_t u[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(u), v);
    return u[l];
}

// An instance's matrix as the program reads it: rows 0..2 as operands, row 3 clamped (MULAw by vf00.w)
struct TieRows {
    vun::I4 r0, r1, r2, r3c;
};

// a morphing vertex's position: position * factor + delta (`f` the factor in the four lanes, an operand)
inline vun::I4 tie_morph(vun::I4 pos, vun::I4 delta, vun::I4 f) {
    using namespace vun;
    return tie_clampv(vadd(cop4(tie_clampv(vmul(cop4(pos), f))), cop4(delta)));
}

// A position (xyz) through the matrix: the clip vector.
inline vun::I4 tie_clip(const TieRows& m, vun::I4 pos) {
    using namespace vun;
    const I4 p = cop4(pos);
    I4 acc = m.r3c;
    acc = tie_clampv(vadd(acc, vmul(m.r0, VUN_BC(p, 0))));
    acc = tie_clampv(vadd(acc, vmul(m.r1, VUN_BC(p, 1))));
    return tie_clampv(vadd(acc, vmul(m.r2, VUN_BC(p, 2))));
}
// One vertex: the position (xyz) through the matrix, the divide, s t q scaled by 1/w. `st` gets the ST quadword's s t q
// (its w left to the caller), `xyzf` the XYZF2 quadword (fog its w).
inline void tie_vertex(const TieRows& m, uint32_t fog, vun::I4 pos, vun::I4 stq, vun::I4& st, uint32_t xyzf[4]) {
    using namespace vun;
    const I4 clip = tie_clip(m, pos);
    // DIV Q, vf00w, clip.w
    const uint32_t wu = tie_lane(clip, 3);
    float q;
    if (cop(wu) == 0.0f) q = f_of((wu & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
    else q = copf(1.0f / cop(wu));
    const I4 qv = vq(q);
    const I4 xyz = tie_clampv(vmul(cop4(clip), qv));
    st = tie_clampv(vmul(cop4(stq), qv));
    alignas(16) uint32_t x[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(x), xyz);
    xyzf[0] = ftoi(x[0], 16.0f);
    xyzf[1] = ftoi(x[1], 16.0f);
    xyzf[2] = ftoi(x[2], 16.0f);
    xyzf[3] = fog;
}

struct TieVertex {
    uint32_t pos[4];    // as in VU memory (w: its slot, unused here)
    uint32_t delta[4];  // (morphing)
    uint32_t stq[4];
    uint32_t morph = 0;  // 1: position * factor + delta
};

// A vector templates hold between them (tie_intern: those of one geometry, which differ in their registers alone): read as a vector;
// written, a copy of its own first when another holds it
template <class T>
class Shared {
public:
    using value_type = T;
    size_t size() const { return v_ != nullptr ? v_->size() : 0; }
    bool empty() const { return size() == 0; }
    const T* data() const { return v_ != nullptr ? v_->data() : nullptr; }
    const T* begin() const { return data(); }
    const T* end() const { return data() + size(); }
    const T& operator[](size_t i) const { return (*v_)[i]; }
    const T& back() const { return v_->back(); }
    T* data() { return own().data(); }
    T* begin() { return own().data(); }
    T* end() { return own().data() + size(); }
    T& operator[](size_t i) { return own()[i]; }
    T& back() { return own().back(); }
    std::vector<T>& own() {
        if (v_ == nullptr) v_ = std::make_shared<std::vector<T>>();
        else if (v_.use_count() > 1) v_ = std::make_shared<std::vector<T>>(*v_);
        return *v_;
    }
    Shared& operator=(std::vector<T>&& v) {
        v_ = std::make_shared<std::vector<T>>(std::move(v));
        return *this;
    }
    void resize(size_t n) { own().resize(n); }
    void resize(size_t n, const T& x) { own().resize(n, x); }
    void assign(size_t n, const T& x) { own().assign(n, x); }
    void push_back(const T& x) { own().push_back(x); }
    void emplace_back() { own().emplace_back(); }
    template <class It>
    void append(It a, It b) {
        std::vector<T>& v = own();
        v.insert(v.end(), a, b);
    }

private:
    std::shared_ptr<std::vector<T>> v_;
};

// The packet as the GS reads it (tie_intern): groups of A+D writes then strips of one PRIM -- a drawing state each
struct TieStrip {
    uint32_t first = 0, n = 0;  // its vertices: plan.vidx[first .. first + n)
};
struct TieGroup {
    uint32_t ad_first = 0, ad_n = 0;        // plan.ad's
    uint32_t strip_first = 0, strip_n = 0;  // plan.strips'
    uint64_t prim = 0;                      // PRIM (the strips' tags' PRE)
    // its vertices' bounds (the operands' values): positions, morphing positions and their deltas; |z| of s t q
    float plo[3] = {}, phi[3] = {}, mlo[3] = {}, mhi[3] = {}, dlo[3] = {}, dhi[3] = {};
    bool has_p = false, has_m = false;
    float sqlo = 0, sqhi = 0;
};
struct TiePlan {
    bool ok = false;  // the packet is A+D tags and vertex tags with PRE (triangles or a strip) only
    std::vector<std::pair<uint32_t, uint64_t>> ad;  // (register, value)
    Shared<TieStrip> strips;
    Shared<uint16_t> vidx;
    Shared<TieGroup> groups;
};

struct TieTemplate {
    uint64_t hash = 0;
    uint32_t id = 0;               // (its index in the cache, from 1)
    // The game loads its textures into a ring of slots: a class comes back with its TEX0 and MIPTBP1 alone others, a template each time
    // (level 3 in four and a half minutes: 78,000 templates of 1,200 geometries, 500 MB when each had its own). What does not change is
    // held once, the first one's; `geo` that one (itself for the first): what is worked out from the geometry alone goes by it
    const TieTemplate* geo = nullptr;
    Shared<TieVertex> verts;       // in the program's order: the instance's colours follow it
    Shared<uint8_t> skel;          // the kicked packet, its vertex slots zero -- but for `patch`: read by skel_copy / skel_low
    std::vector<std::pair<uint32_t, uint64_t>> patch;  // (the quadwords of skel with data of this template's own, rising: the low 8 bytes)
    Shared<int32_t> slot;          // per quadword of the packet: -1, or vertex * 3 + 0 (ST), 1 (RGBAQ), 2 (XYZF2); (a moby chunk's)
                                   // -2: its w not known, 0 in skel (A+D data's: the GS does not read it)
    TiePlan plan;
    // (the world drawn natively, world_assets.h: the class whose exported packet the vertices are; -1 the VU1 memory's)
    int32_t asset_class = -1;
    // (and per plan group its texture, the class's: (kind << 24 | level << 16 | the level's tie / shrub texture) + 1; 0 none)
    std::vector<uint32_t> group_tex;
    // (world_group_texture's, found once per group: the texture and its id; id UINT64_MAX not looked up yet. The drawing's thread only)
    mutable std::vector<std::pair<const void*, uint64_t>> group_tex_found;
    // (the drawing thread's, src/render/gs/gs_core.cpp RAC2_MRP_TIE_TPL_CACHE: the GsCore that last found its plan's refs and its place
    // in the templates' buffer, those two, and the buffer's generation the place is of -- its maps not searched for every primitive)
    mutable const void* draw_ref_core = nullptr;
    mutable const void* draw_ref = nullptr;
    mutable const void* draw_base_core = nullptr;
    mutable uint64_t draw_base_gen = 0;
    mutable uint32_t draw_base = 0;
    // (a moby chunk's, moby_intern: no vertices of its own -- the record's occurrences --, its packets one after the other)
    bool moby = false;
    uint32_t nocc = 0;              // the occurrences (a vertex as the program works it out: the record's)
    Shared<uint16_t> gv;            // the packets' vertices: occurrence | ADC << 15 (slot's and plan.vidx's vertices index it)
    Shared<uint32_t> packets;       // each packet's quadwords
    mutable TieLife life;           // (template_life.h: how long it is kept)

    void skel_copy(uint8_t* out) const {
        if (skel.empty()) return;
        std::memcpy(out, skel.data(), skel.size());
        for (const auto& [q, v] : patch) std::memcpy(out + size_t{q} * 16, &v, 8);
    }
    uint64_t skel_low(size_t q) const {  // (quadword q's low 8 bytes)
        for (const auto& [k, v] : patch)
            if (k == q) return v;
        uint64_t v;
        std::memcpy(&v, skel.data() + q * 16, 8);
        return v;
    }
};

template <class F>
void KnownTemplates::forget(const TieDead& dead, F&& each) {
    ++gen_;
    std::lock_guard<std::mutex> lock(m_);
    for (const auto& t : dead) {
        if (t->moby) continue;  // (never learnt here, and it may go back to the table: tie_vu_forget)
        t->life.retired = true;
        for (const uint64_t key : t->life.keys) {
            all_.erase(key);
            mine_.erase(key);
            each(key);
        }
        t->life.keys.clear();
    }
}

struct TieInstance {
    TieRows m;
    uint32_t factor = 0;  // the morph factor, an operand
    uint32_t fog = 0;     // XYZF2's w: FTOI4 of the record's +5.w
    const TieTemplate* t = nullptr;
    std::vector<uint32_t> col;  // the vertices' colours, four words each (RGBAQ's quadword)
};

// (a moby chunk's, RAC2_MRP_MOBY=4: runtime/mrp/moby_mrp.h) its colours' lighting left to the GPU: the record's light rows and per
// vertex its normal through the matrix (n'.x y z: the lighting's input, as skin_light has it); `col` then alpha << 24 | the entry.
// An entry whose x is kMobyLitColour holds a colour as it is (RGBA in y). The colours themselves: tie_col
constexpr uint32_t kMobyLitColour = 0xffffffffu;
struct MobyLight {
    float light[8][4] = {};
    std::vector<uint32_t> nrm;  // four words an entry: n'.x y z (floats), 0
    std::once_flag once;
    std::vector<uint32_t> col;  // (tie_col's)
};

// An instance as the GS draws it (a primitive of type 9, gs_emu.h): the template, the rows, the morph factor, the fog and the
// colours (RGBA, a byte each: what the GS reads of RGBAQ)
struct TieDraw {
    TieRows m;
    const TieTemplate* t = nullptr;
    uint32_t factor = 0, fog = 0;
    uint64_t serial = 0;  // (unique per instance)
    std::vector<uint32_t> col;
    // (a moby chunk's: the screen offset, Q's numerator, the fog with ADC's; per occurrence two quadwords, the position's
    // integers and its flags (MobyOcc's), s t q's integers -- w 0)
    vun::I4 off = _mm_setzero_si128();
    uint32_t num = 0, fog_adc = 0;
    std::vector<uint32_t> mv;
    // (a moby chunk drawn natively, moby_native.h: its moby's pose and its occurrences' slots; mv and col are then the CPU
    // reference's, for the checks)
    std::shared_ptr<const MobyNativeChunk> native;
    std::shared_ptr<MobyLight> lit;  // (a moby chunk's lighting left to the GPU; null: `col` the colours)
    // (`col`'s alphas' lowest | highest << 8: the GS stage's, as it copies `col` in (rc_gpu.cpp tie_col_alpha), or the drawing's first
    // primitive that asks; UINT32_MAX: not yet)
    mutable uint32_t col_alpha = UINT32_MAX;
    // (the first of a batch, gs::Gs::tie_draw_batch: the batch's instances, itself first; whoever keeps it keeps them too)
    std::vector<const TieDraw*> batch;
    // (a moby chunk's, worked out where the record is handed on -- moby_groups_q, the VU1 stage's thread --: per group of its plan
    // moby_group_q's least and greatest |Q|, the greatest below the least when it draws no vertex; empty: worked out when drawn)
    std::vector<float> group_q;
    // (a moby chunk of a moby whose skinning was skipped: moby_native_fill still to run on it -- left to the sink, g_moby_fill_later)
    bool fill = false;
    // (the moby draw's own record, remade for its next chunk: the sink may take its occurrences and colours -- swap them -- instead of
    // copying them, RAC2_MRP_MOBY_TAKE)
    bool give = false;
    // (a moby chunk's record handed on before its mip bounds and fill are made -- rc_gpu.cpp's moby worker --: nonzero until they are;
    // read and written through std::atomic_ref)
    uint32_t pending = 0;
};
// The colours (RGBA) of an instance: `col`, or (a moby chunk's lighting left to the GPU) worked out from its normals once, on
// whichever thread asks first (moby_mrp.cpp: as the game's skinning does)
const std::vector<uint32_t>& tie_col(const TieDraw& d);
// A moby chunk's vertex as the moby program (src/game/render/vu1_moby.cpp) works it out: the position's integers (ITOF0) through the
// rows (x y z first when `flags` & 1, else z y x; `flags` & 4: x y z, row 3 last -- the clipping program 0x00a's, past a chunk's first
// two vertices), Q = num / w, x y z times Q plus the offset (FTOI4), s t q's integers (ITOF12) times Q -- twice when `flags` & 2. The rows
// as operands, row 3 clamped (TieRows), `off` an operand.
enum : uint8_t { kMobyXyzFirst = 1, kMobyQTwice = 2, kMobyRow3Last = 4 };
// (moby_vertex's first half: the position through the rows, Q = num / w)
inline vun::I4 moby_through(const TieRows& m, uint32_t num, uint8_t flags, vun::I4 pos, float& q) {
    using namespace vun;
    const I4 p = cop4(tie_clampv(_mm_castps_si128(_mm_cvtepi32_ps(pos))));
    I4 acc = m.r3c, pp;
    if ((flags & kMobyRow3Last) != 0) {
        acc = tie_clampv(vmul(m.r0, VUN_BC(p, 0)));
        acc = tie_clampv(vadd(acc, vmul(m.r1, VUN_BC(p, 1))));
        acc = tie_clampv(vadd(acc, vmul(m.r2, VUN_BC(p, 2))));
        pp = tie_clampv(vadd(acc, m.r3c));
    } else if ((flags & kMobyXyzFirst) != 0) {
        acc = tie_clampv(vadd(acc, vmul(m.r0, VUN_BC(p, 0))));
        acc = tie_clampv(vadd(acc, vmul(m.r1, VUN_BC(p, 1))));
        pp = tie_clampv(vadd(acc, vmul(m.r2, VUN_BC(p, 2))));
    } else {
        acc = tie_clampv(vadd(acc, vmul(m.r2, VUN_BC(p, 2))));
        acc = tie_clampv(vadd(acc, vmul(m.r1, VUN_BC(p, 1))));
        pp = tie_clampv(vadd(acc, vmul(m.r0, VUN_BC(p, 0))));
    }
    // DIV Q, num, w
    const uint32_t wu = tie_lane(pp, 3);
    if (cop(wu) == 0.0f) q = f_of(((wu ^ num) & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
    else q = copf(cop(num) / cop(wu));
    return pp;
}
// (moby_vertex's s t q, Q's lane only: ST's q, the GS's Q)
inline uint32_t moby_stq_q(vun::I4 stq, uint8_t flags, float q) {
    using namespace vun;
    const I4 s = cop4(tie_clampv(vmul(_mm_castps_si128(_mm_cvtepi32_ps(stq)), _mm_set1_epi32(0x39800000))));
    const I4 qv = vq(q);
    I4 t = tie_clampv(vmul(s, qv));
    if ((flags & kMobyQTwice) != 0) t = tie_clampv(vmul(cop4(t), qv));
    return tie_lane(t, 2);
}
inline void moby_vertex(const TieRows& m, vun::I4 off, uint32_t num, uint8_t flags, vun::I4 pos, vun::I4 stq, uint32_t st[3], uint32_t xyz[3]) {
    using namespace vun;
    float q;
    const I4 pp = moby_through(m, num, flags, pos, q);
    const I4 s = cop4(tie_clampv(vmul(_mm_castps_si128(_mm_cvtepi32_ps(stq)), _mm_set1_epi32(0x39800000))));
    const I4 qv = vq(q);
    const I4 x = tie_clampv(vadd(cop4(tie_clampv(vmul(cop4(pp), qv))), off));
    I4 t = tie_clampv(vmul(s, qv));
    if ((flags & kMobyQTwice) != 0) t = tie_clampv(vmul(cop4(t), qv));
    for (int l = 0; l < 3; ++l) {
        xyz[l] = ftoi(tie_lane(x, l), 16.0f);
        st[l] = tie_lane(t, l);
    }
}

// clip w's bounds over group `g`'s vertices (widened a little); false: they may hold 0
bool tie_w_bounds(const TieDraw& d, const TieGroup& g, double& lo, double& hi);
// the bytes tie_expand makes, from a TieDraw
void tie_expand(const TieDraw& d, uint8_t* out);

// a moby chunk's template (its skel, slot, gv, packets and nocc filled; its plan made here), kept as tie_intern keeps them
const TieTemplate* moby_intern(TieTemplate&& t);

// (testing) each template interned anew, its plan made (runtime/mrp/asset_check.cpp)
using TieInternHook = void (*)(const TieTemplate& t);
extern TieInternHook g_tie_intern_hook;

// the template with `t`'s contents, kept (one per contents; not drawn for a while it is let go: template_life.h says who may hold its
// pointer, and until when)
const TieTemplate* tie_intern(TieTemplate&& t);
// the packet the program kicks for `in` (template in.t), into `out` (the template's skel.size() bytes); the ST quadwords' w 0
void tie_expand(const TieInstance& in, uint8_t* out);

// (a moby chunk's) the least and the greatest |Q| of the vertices group `group` of `d` draws (a NaN as infinity): the mip levels
// its pixels may pick lie between those the two pick (a pixel's Q between its triangle's vertices'; the level falls as |Q| grows).
// false: no vertices
bool moby_group_q(const TieDraw& d, uint32_t group, float& amin, float& amax);
// (a moby chunk's) moby_group_q's for every group, two floats each (the least, the greatest), into `out` (TieDraw::group_q)
void moby_groups_q(const TieDraw& d, std::vector<float>& out);
// RAC2_MRP_MOBY_GROUP_Q: 1 (the default) the groups' |Q| worked out once a record, where it is handed on (the VU1 stage); 0 where it is
// drawn (the GS stage), group by group, as before
bool moby_group_q_early();

// group `group` of `d`'s triangles as the GS makes them from its packet (three vertices each; flat: the third's colour),
// XYOFFSET `xyoffset` taken off, into `out`
void tie_triangles(const TieDraw& d, uint32_t group, uint64_t xyoffset, bool flat, std::vector<gs::Vertex>& out);

// (the GS threads, rc_gpu.cpp) where the instance draw hands its instances, as records, instead of kicking their packets; null:
// the packets kicked
using TieSink = void (*)(const TieInstance& in);
extern TieSink g_tie_sink;

// (the VU1 stage's thread, rc_gpu.cpp) where the moby draw hands a chunk whose template has a plan, as a record (its TieDraw:
// template, rows, offset, numerator, fogs, occurrences, colours), instead of kicking its packets; null: the packets kicked
using MobySink = void (*)(const TieDraw& d);
extern MobySink g_moby_sink;
// (the VU1 stage's thread, rc_gpu.cpp) a moby's records gathered (true) and handed on to the GS stage together (false): one item a moby,
// its records drawn one after the other under one lock (RAC2_MRP_MOBY_BATCH=0: each on its own, as before); null: none
using MobyBatch = void (*)(bool begin);
extern MobyBatch g_moby_batch;
// (rc_gpu.cpp, as it sets g_moby_sink) the sink runs moby_native_fill itself where TieDraw::fill says (RAC2_MRP_MOBY_WORKER: on a worker
// thread, with the mip bounds); false: the moby draw runs it before the sink
extern bool g_moby_fill_later;
// (testing) each chunk the moby hand port draws: VU1 memory (16 KB) and the chunk's base B (xtop - 0x164), the MRP's asset check's
using MobyChunkHook = void (*)(const uint8_t* mem, uint32_t b);
extern MobyChunkHook g_moby_chunk_hook;
// RAC2_MRP_MOBY_DRAW: 0 off, 1 (the default) the moby chunks drawn from records (primitives of type 9: the GPU works their vertices
// out), 2 check: every chunk's packets made from its record and compared with the program's (testing), 3 as 1, the skinning's
// check (moby_skin_verify; the primitives' check, Gs::moby_check, went with rac2's own replica: rac-engine docs/gs-g6.md)
int moby_draw_mode();

// RAC2_MRP_TIE: 0 off, 1 on (the default), 2 check: every instance's packet expanded from its template and compared with the
// program's (testing)
int tie_mode();
// RAC2_MRP_WORLD (with RAC2_RENDERER=mrp): native (the default) the world drawn by the MRP from its own data, in its own projection
// (docs/mrp-world.md); replica (or 0) the records drawn at the GS's positions, as before -- the reference
bool world_native_on();
// RAC2_MRP_SHRUB: the same for the shrubs' instances (src/game/render/vu1_shrub.cpp; 1, the default, as RAC2_MRP_TIE)
int shrub_mode();

}  // namespace rac2::mrp

#endif
