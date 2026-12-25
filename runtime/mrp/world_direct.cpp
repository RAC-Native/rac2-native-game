#include <runtime/mrp/world_direct.h>

#include <runtime/mem_stats.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/mrp/tie_mrp.h>
#include <runtime/mrp/world_chain.h>
#include <runtime/mrp/world_tfrag_direct.h>
#include <runtime/recomp/rc_hw.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/vu/vu_interpreter.h>
#include <runtime/vu/vu_native_fast.h>

#include <algorithm>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace rac2::mrp {

namespace {

WorldDirectLink g_link;

const uint8_t* dma_ptr(uint32_t a) {
    if ((a & 0x80000000u) != 0) return ee_detail::g_spr + (a & 0x3ff0u);
    return ee_detail::g_ram + (a & 0x03fffff0u);
}

// --- (testing) RAC2_MRP_WORLD_DUMP=<vsync>: that vsync's world tags, their VIF codes -----------------------------------------
// (RAC2_MRP_WORLD_DUMP=<vsync>[:<last>]: those vsyncs')
const long g_dump_at = std::getenv("RAC2_MRP_WORLD_DUMP") != nullptr ? std::atol(std::getenv("RAC2_MRP_WORLD_DUMP")) : -1;
const long g_dump_to = std::getenv("RAC2_MRP_WORLD_DUMP") != nullptr && std::strchr(std::getenv("RAC2_MRP_WORLD_DUMP"), ':') != nullptr
                           ? std::atol(std::strchr(std::getenv("RAC2_MRP_WORLD_DUMP"), ':') + 1)
                           : g_dump_at;

const char* vif_name(uint32_t code) {
    const uint32_t cmd = (code >> 24) & 0x7f;
    if (cmd >= 0x60) return "UNPACK";
    switch (cmd) {
    case 0x00: return "NOP";
    case 0x01: return "STCYCL";
    case 0x02: return "OFFSET";
    case 0x03: return "BASE";
    case 0x04: return "ITOP";
    case 0x05: return "STMOD";
    case 0x06: return "MSKPATH3";
    case 0x07: return "MARK";
    case 0x10: return "FLUSHE";
    case 0x11: return "FLUSH";
    case 0x13: return "FLUSHA";
    case 0x14: return "MSCAL";
    case 0x15: return "MSCALF";
    case 0x17: return "MSCNT";
    case 0x20: return "STMASK";
    case 0x30: return "STROW";
    case 0x31: return "STCOL";
    case 0x4a: return "MPG";
    case 0x50: return "DIRECT";
    case 0x51: return "DIRECTHL";
    default: return "?";
    }
}

void dump_tag(uint32_t tadr, const char* what) {
    uint32_t q[4];
    std::memcpy(q, dma_ptr(tadr), 16);
    const uint32_t qwc = q[0] & 0xffff, id = (q[0] >> 28) & 7;
    static const char* const ids[8] = {"refe", "cnt", "next", "ref", "refs", "call", "ret", "end"};
    std::fprintf(stderr, "[world-dump] %s %08x %-4s qwc %3u addr %08x | %08x %-8s %08x %-8s", what, tadr, ids[id], qwc, q[1], q[2], vif_name(q[2]),
                 q[3], vif_name(q[3]));
    if ((id == 1 || id == 3) && qwc != 0) {
        const uint32_t* d = reinterpret_cast<const uint32_t*>(dma_ptr(id == 1 ? tadr + 16 : q[1]));
        std::fprintf(stderr, " | data %08x %08x %08x %08x", d[0], d[1], d[2], d[3]);
    }
    std::fprintf(stderr, "\n");
}

// --- the tie pass's chain (world_tie_chain_a) ------------------------------------------------------------------------------------
struct Range {
    uint32_t first = 0, end = 0;
    uint64_t tag0 = 0, tag1 = 0;  // (its first tag when noted: the range is the chain's while the memory still holds it)
    uint64_t seen = UINT64_MAX;   // (the vsync it was last looked at, and what was found)
    bool ok = false;
    bool live() const {
        uint64_t t[2];
        std::memcpy(t, dma_ptr(first), 16);
        return end > first && t[0] == tag0 && t[1] == tag1;
    }
};
// (the game's thread) per pass, the chain it wrote this frame and the frame before (the frame's packet buffers alternate: the one
// before that is being written over)
Range g_ranges[4][2];
// (kTieB: world_tie_chain_b's chain, the ties near the camera for the clipping program 736ffd33c9602310 -- the world off VU1 only)
enum : int { kTie = 0, kShrub = 1, kTfrag = 2, kTieB = 3, kNone = -1 };

bool in_range(int kind, uint32_t a) {
    a &= 0x03ffffffu;
    for (Range& r : g_ranges[kind])
        if (a >= r.first && a < r.end) {
            // (its first tag looked at once a vsync: the chain is sent once)
            const uint64_t vs = rc::kernel_vsyncs();
            if (r.seen != vs) r.seen = vs, r.ok = r.live();
            if (r.ok) return true;
        }
    return false;
}
int g_tie_kind = kTie;  // (the tie chain the walk is in: a's or b's)
bool in_tie_range(uint32_t a) { return in_range(g_tie_kind, a); }
int range_of(uint32_t a) {
    return in_range(kTie, a) ? kTie : in_range(kShrub, a) ? kShrub : in_range(kTfrag, a) ? kTfrag : in_range(kTieB, a) ? kTieB : kNone;
}

void note(int kind, uint32_t first, uint32_t end) {
    first &= 0x03ffffffu;
    end &= 0x03ffffffu;
    Range r;
    if (end > first) {
        r.first = first, r.end = end;
        std::memcpy(&r.tag0, dma_ptr(first), 8);
        std::memcpy(&r.tag1, dma_ptr(first) + 8, 8);
    }
    g_ranges[kind][1] = g_ranges[kind][0];
    g_ranges[kind][0] = r;
}

// A tag as the DMAC reads it
struct Tag {
    uint32_t at;     // its address
    uint32_t q[4];   // the tag: qwc | id, addr; its two VIF codes
    uint32_t qwc() const { return q[0] & 0xffff; }
    uint32_t id() const { return (q[0] >> 28) & 7; }
    // the next tag's address (cnt: past its data; ref / refs: the next quadword); 0 for any other (the walk stops)
    uint32_t next() const { return id() == 1 ? at + 16 + qwc() * 16 : id() == 3 || id() == 4 ? at + 16 : 0; }
    // its data's address
    uint32_t data() const { return id() == 1 ? at + 16 : q[1]; }
};
Tag tag_at(uint32_t a) {
    Tag t;
    t.at = a;
    std::memcpy(t.q, dma_ptr(a), 16);
    return t;
}
bool has_code(const Tag& t, uint32_t code) { return t.q[2] == code || t.q[3] == code; }

// The class part of a block (chain_a's REFs of the class's LOD packet, unpacked, then MSCAL 6 or 8), as a key: its tags and the data
// they send (the classes' ad-gifs hold run-time texture addresses)
uint64_t mix_bytes(uint64_t h, const uint8_t* p, size_t n) {
    uint64_t a = h, b = h ^ 0x9e3779b97f4a7c15ull;
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        uint64_t w[2];
        std::memcpy(w, p + i, 16);
        a = (a ^ w[0]) * 0x9e3779b97f4a7c15ull;
        b = (b ^ w[1]) * 0xc2b2ae3d27d4eb4full;
        a ^= a >> 29;
        b ^= b >> 31;
    }
    for (; i < n; ++i) a = (a ^ p[i]) * 0x100000001b3ull;
    return a ^ (b * 0x9e3779b97f4a7c15ull);
}

// The instances' tags as the first block showed them (chain_a's templates at tie_tmpl): the matrix's REF, the colours' REF (its
// UNPACK's count the instance's), the start's CNT. 0: not seen yet
struct Pattern {
    bool known = false;
    uint32_t mat_q0 = 0, mat_c2 = 0, mat_c3 = 0;  // (the REF's qwc and id, its two codes)
    uint32_t col_q0hi = 0, col_c2 = 0, col_c3_mask = 0;
    uint32_t run_q0 = 0, run_c2 = 0, run_c3 = 0;
};

// What the VU1 stage told: the template of each class key seen through it (key -> template, start)
struct Known {
    const TieTemplate* t;
    uint32_t start;
};
std::mutex g_known_mu;
std::unordered_map<uint64_t, Known> g_known;
uint64_t g_pending = 0;  // (the VU1 stage's thread)

struct Stats {
    uint64_t blocks = 0, native = 0, forwarded = 0, unknown = 0, insts = 0, bad = 0;
} g_stats[2];
void report(int kind) {
    const Stats& st = g_stats[kind];
    if ((st.native & (st.native - 1)) == 0 && st.native >= 64)
        std::fprintf(stderr, "[world-direct] %s blocks: %llu, %llu drawn here (%llu instances), %llu let through (%llu unknown classes, %llu not drawable)\n",
                     kind == kTie ? "tie" : "shrub", static_cast<unsigned long long>(st.blocks), static_cast<unsigned long long>(st.native),
                     static_cast<unsigned long long>(st.insts), static_cast<unsigned long long>(st.forwarded),
                     static_cast<unsigned long long>(st.unknown), static_cast<unsigned long long>(st.bad));
}
// a class key's kind (its bit 1): a tie's learns from the tie program's instance draw (start 0), a shrub's from the shrub program's
// (start 0x063)
// (and the program VU1 has loaded: the shrub chain loads another program midway -- 202c265b05300479's instances drawn by its own
// starts --, whose classes are the same data and tags as the first program's; g_prog, noted at each MPG the walk passes)
uint64_t g_prog[2] = {};
// (the shrub chain's first program this frame, 617e427100e072d3's, and whether the next MPG is the chain's first: the second program's
// blocks -- 202c265b05300479, the shrubs near the camera, for its clipping -- are drawn with the first's templates, their class
// data the same, the GPU clipping them)
uint64_t g_prog_first = 0;
bool g_prog_fresh = false;
uint64_t kind_key_p(uint64_t h, int kind, uint64_t prog) {
    h ^= prog * 0x9e3779b97f4a7c15ull;
    return kind == kShrub ? h | 3 : (h | 1) & ~2ull;
}
uint64_t kind_key(uint64_t h, int kind) { return kind_key_p(h, kind, g_prog[kind]); }
// a tag in a pass's range that is not a block: an MPG in its data's first codes (the chain's REF of a program) noted as the program
void note_program(int kind, uint32_t tadr) {
    uint32_t q[4];
    std::memcpy(q, dma_ptr(tadr), 16);
    const uint32_t qwc = q[0] & 0xffff, id = (q[0] >> 28) & 7;
    if ((id != 1 && id != 3) || qwc < 2) return;
    const uint32_t* d = reinterpret_cast<const uint32_t*>(dma_ptr(id == 1 ? tadr + 16 : q[1]));
    for (int i = 0; i < 4; ++i)
        if (((d[i] >> 24) & 0x7f) == 0x4a) {
            g_prog[kind] = mix_bytes(d[i], reinterpret_cast<const uint8_t*>(d + i + 1), std::min<uint32_t>(qwc * 16 - 4 * (i + 1), 256)) | 1;
            if (kind == kShrub && g_prog_fresh) g_prog_first = g_prog[kind], g_prog_fresh = false;
            return;
        }
}
Known known(uint64_t key) {
    // (the game's thread's copy of what it has asked: a key once known stays known -- the lock only for the keys it has not seen)
    static std::unordered_map<uint64_t, Known> mine;
    const auto at = mine.find(key);
    if (at != mine.end()) return at->second;
    std::lock_guard<std::mutex> lock(g_known_mu);
    const auto it = g_known.find(key);
    if (it == g_known.end()) return Known{nullptr, 0};
    mine.emplace(key, it->second);
    return it->second;
}
// A block's class part as a key: its tags, and the data they send. The data are mostly the class's packet as it was the frame
// before (the same LOD packet, its texture addresses the same): each tag sequence keeps the bytes it hashed last and its key, and a
// comparison with them stands for the hash when nothing changed (the hash was a sixth of the DMA's time on level 1).
uint64_t class_hash(const Tag* t, size_t n) {
    uint64_t sig = 0x243f6a8885a308d3ull;
    size_t bytes = 0;
    for (size_t i = 0; i < n; ++i) {
        sig = mix_bytes(sig, reinterpret_cast<const uint8_t*>(t[i].q), 16);
        bytes += t[i].qwc() * 16u;
    }
    struct Seen {
        std::vector<uint8_t> data;
        uint64_t key = 0;
    };
    static std::unordered_map<uint64_t, Seen> seen;  // (the game's thread)
    Seen& e = seen[sig];
    bool same = e.key != 0 && e.data.size() == bytes;
    for (size_t i = 0, off = 0; i < n && same; off += t[i].qwc() * 16u, ++i)
        same = t[i].qwc() == 0 || std::memcmp(e.data.data() + off, dma_ptr(t[i].data()), t[i].qwc() * 16u) == 0;
    if (same) return e.key;
    e.data.resize(bytes);
    uint64_t key = sig;
    for (size_t i = 0, off = 0; i < n; off += t[i].qwc() * 16u, ++i) {
        if (t[i].qwc() == 0) continue;
        std::memcpy(e.data.data() + off, dma_ptr(t[i].data()), t[i].qwc() * 16u);
        key = mix_bytes(key, e.data.data() + off, t[i].qwc() * 16u);
    }
    key |= 1;
    e.key = key;
    if (seen.size() > 65536) seen.clear();  // (a level's classes are a few thousand)
    return key;
}

// (RAC2_MRP_WALK_FAST) class_hash's table flat, with what the walk asks of a class next -- its kind's key, the template the VU1 stage
// learnt for it, the template's vertex count --: one probe of a table where class_hash's map, known's map and the template were
// three misses of the cache a block (half the walk's time on level 5). The keys class_hash's.
struct ClassSlot {
    uint64_t sig = 0, hash = 0, kkey = 0;  // (hash 0: empty; kkey: the kind's key `k` was looked up for)
    uint32_t off = 0, bytes = 0;           // (the data last hashed, in g_class_data)
    Known k{nullptr, 0};
    uint32_t nv = 0, need = 1;  // (need: a shrub's colours its vertices name -- B's w -- , shrub_block's)
};
constexpr size_t kClassSlots = 1u << 15;
std::vector<ClassSlot> g_class_slots;  // (the game's thread)
std::vector<uint8_t> g_class_data;
size_t g_class_used = 0;
ClassSlot& class_slot(const Tag* t, size_t n) {
    if (g_class_slots.empty()) g_class_slots.resize(kClassSlots);
    uint64_t sig = 0x243f6a8885a308d3ull;
    uint32_t bytes = 0;
    for (size_t i = 0; i < n; ++i) {
        sig = mix_bytes(sig, reinterpret_cast<const uint8_t*>(t[i].q), 16);
        bytes += t[i].qwc() * 16u;
    }
    const auto probe = [&] {
        size_t at = (sig * 0x9e3779b97f4a7c15ull) >> 49;
        while (g_class_slots[at].hash != 0 && g_class_slots[at].sig != sig) at = (at + 1) & (kClassSlots - 1);
        return &g_class_slots[at];
    };
    ClassSlot* e = probe();
    if (e->hash != 0 && e->bytes == bytes) {
        bool same = true;
        for (size_t i = 0, off = e->off; i < n && same; off += t[i].qwc() * 16u, ++i)
            same = t[i].qwc() == 0 || std::memcmp(g_class_data.data() + off, dma_ptr(t[i].data()), t[i].qwc() * 16u) == 0;
        if (same) return *e;
    }
    if (e->hash == 0 && (g_class_used >= kClassSlots / 2 || g_class_data.size() + bytes > (32u << 20))) {  // (full: begun anew)
        std::fill(g_class_slots.begin(), g_class_slots.end(), ClassSlot{});
        g_class_data.clear();
        g_class_used = 0;
        e = probe();
    }
    if (e->hash == 0) ++g_class_used;
    if (e->hash == 0 || e->bytes != bytes) {
        e->off = static_cast<uint32_t>(g_class_data.size());
        g_class_data.resize(g_class_data.size() + bytes);
    }
    e->sig = sig;
    e->bytes = bytes;
    uint64_t key = sig;  // (class_hash's: the tags, then the data)
    for (size_t i = 0, off = e->off; i < n; off += t[i].qwc() * 16u, ++i) {
        if (t[i].qwc() == 0) continue;
        std::memcpy(g_class_data.data() + off, dma_ptr(t[i].data()), t[i].qwc() * 16u);
        key = mix_bytes(key, g_class_data.data() + off, t[i].qwc() * 16u);
    }
    e->hash = key | 1;
    e->kkey = 0;
    e->k = Known{nullptr, 0};
    e->nv = 0;
    return *e;
}
// the slot's kind's key, its template once the VU1 stage learnt it
void class_known(ClassSlot& e, uint64_t kkey) {
    if (e.kkey == kkey && e.k.t != nullptr) return;
    e.kkey = kkey;
    e.k = known(kkey);
    e.nv = e.k.t != nullptr ? static_cast<uint32_t>(e.k.t->verts.size()) : 0;
    e.need = 1;
    if (e.k.t != nullptr)
        for (const TieVertex& v : e.k.t->verts) e.need = std::max(e.need, (v.stq[3] & 0x7fffu) + 1);
}

// (the game's thread) the walk's state: tags to let through as they are
uint32_t g_let = 0;

// (the game's thread) a class's key sent to the VU1 stage, for the template its block's first record shows. It holds for that block
// alone: the next block takes it back (world_direct_chain). A block may make no record -- instances of another alpha than 0x80, a
// tie fading between its levels of detail, are the generated port's --, and its key left pending named the next class's template:
// the class drawn with another's vertices from then on, templates being learnt once.
bool g_key_out = false;
void send_key(uint64_t key) {
    g_link.key(key);
    g_key_out = key != 0;
}

// an instance's rows as the programs read them: rows 0..2 as operands, row 3 clamped (TieRows)
void rows(const uint32_t* w, uint32_t* out) {
    using namespace vun;
    for (int r = 0; r < 4; ++r) {
        I4 v = cop4(_mm_loadu_si128(reinterpret_cast<const __m128i*>(w + 4 * r)));
        if (r == 3) v = tie_clampv(v);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + 4 * r), v);
    }
}
int g_in = -1;  // (the range the last tag was in: kTie, kShrub, kNone)

}  // namespace

void world_direct_install(const WorldDirectLink& link) { g_link = link; }

void world_direct_tie_note(uint32_t first, uint32_t end) { note(kTie, first, end); }
void world_direct_shrub_note(uint32_t first, uint32_t end) { note(kShrub, first, end); }
void world_direct_tfrag_note(uint32_t first, uint32_t end) { note(kTfrag, first, end); }
void world_direct_tie_b_note(uint32_t first, uint32_t end) { note(kTieB, first, end); }

uint64_t world_direct_pending_key() { return g_pending; }
void world_direct_set_pending(uint64_t key) { g_pending = key; }
void world_direct_learn(const TieTemplate* t, uint32_t start) {
    const uint64_t key = g_pending;
    g_pending = 0;
    if (key == 0 || t == nullptr || (start & 0xfff) != ((key & 2) != 0 ? 0x063u : 0u)) return;
    std::lock_guard<std::mutex> lock(g_known_mu);
    g_known.emplace(key, Known{t, start});
}

bool world_direct_shadow() {
    static const bool on = std::getenv("RAC2_MRP_WORLD_SHADOW") != nullptr && std::atoi(std::getenv("RAC2_MRP_WORLD_SHADOW")) != 0;
    return on;
}

void (*g_tie_skip)(vu1::Vu1& vu, uint32_t n) = nullptr;
void (*g_shrub_skip)(vu1::Vu1& vu, const uint32_t* counts, uint32_t n) = nullptr;
const TieTemplate* (*g_tie_learn)(const VUState& s) = nullptr;

int world_direct_mode() {
    static const int mode = !world_native_on() ? 0 : std::getenv("RAC2_MRP_WORLD_DIRECT") != nullptr ? std::atoi(std::getenv("RAC2_MRP_WORLD_DIRECT")) : 3;
    return mode;
}
int world_walk_fast_mode() {
    static const int mode = std::getenv("RAC2_MRP_WALK_FAST") != nullptr ? std::atoi(std::getenv("RAC2_MRP_WALK_FAST")) : 3;
    return mode;
}
bool world_walk_fast() { return (world_walk_fast_mode() & 1) != 0; }
int world_resident_mode() {
    static const int mode = world_direct_mode() == 0 || world_direct_shadow() ? 0
                            : std::getenv("RAC2_MRP_WORLD_RESIDENT") != nullptr ? std::atoi(std::getenv("RAC2_MRP_WORLD_RESIDENT"))
                                                                                 : 7;
    return mode;
}
int world_tie_b_learn_mode() {
    static const int mode = (world_resident_mode() & 5) != 5               ? 0
                            : std::getenv("RAC2_MRP_TIE_B_LEARN") != nullptr ? std::atoi(std::getenv("RAC2_MRP_TIE_B_LEARN"))
                                                                              : 1;
    return mode;
}
bool world_tie_b_learn() { return world_tie_b_learn_mode() != 0; }
const TieTemplate* world_direct_known(uint64_t key) {
    std::lock_guard<std::mutex> lock(g_known_mu);
    const auto it = g_known.find(key);
    return it != g_known.end() ? it->second.t : nullptr;
}

namespace {

// (chain b) the clipping program's viewport, from the chain's setup (its unpack of 10 quadwords at 0x3c6: +7 the centre, +8 the
// scale -- x and y; its guard band 4 times the screen): chain b's rows are the view's clip space, the GS's position after the clip
// x / w * scale + centre. Valid while `g_vp_ok`.
float g_vp_c[2] = {}, g_vp_s[2] = {};
bool g_vp_ok = false;
// (the shrub chain's second program's: its setup unpacks 6 quadwords at 0, +3 the scale, +4 the centre)
float g_svp_c[2] = {}, g_svp_s[2] = {};
bool g_svp_ok = false;
void shrub_viewport(const Tag& t) {
    if (t.id() != 1 || t.qwc() != 6 || t.q[3] != 0x6c060000u) return;
    const float* f = reinterpret_cast<const float*>(dma_ptr(t.at + 16));
    g_svp_s[0] = f[12], g_svp_s[1] = f[13], g_svp_c[0] = f[16], g_svp_c[1] = f[17];
    g_svp_ok = g_svp_s[0] != 0 && g_svp_s[1] != 0;
}
// a clip-space row (x y z w) turned to the GS's: x * scale + w * centre, y likewise
void clip_to_gs(const uint32_t* in, uint32_t* out, const float* sc, const float* ce) {
    using namespace vun;
    for (int r = 0; r < 4; ++r) {
        float v[4];
        for (int l = 0; l < 4; ++l) v[l] = cop(in[4 * r + l]);
        v[0] = v[0] * sc[0] + v[3] * ce[0];
        v[1] = v[1] * sc[1] + v[3] * ce[1];
        for (int l = 0; l < 4; ++l) out[4 * r + l] = u_of(v[l]);
    }
}
void tie_b_viewport(const Tag& t) {
    if (t.id() != 3 || t.qwc() != 10 || ((t.q[3] >> 24) & 0x7f) != 0x6c || (t.q[3] & 0x3ff) != 0x3c6) return;
    const float* f = reinterpret_cast<const float*>(dma_ptr(t.data()));
    g_vp_c[0] = f[28], g_vp_c[1] = f[29], g_vp_s[0] = f[32], g_vp_s[1] = f[33];
    g_vp_ok = g_vp_s[0] != 0 && g_vp_s[1] != 0;
}

// the tie instance's record whose tags are at `at`: the morph factor (+4.x, an operand), the fog (FTOI4 of +5.w), the rows (chain b's
// turned to chain a's: x' = x * scale + w * centre, y' likewise -- the GPU then clips them as chain a's)
void tie_record_m(uint32_t mat, uint32_t rec[24]) {
    using namespace vun;
    const uint32_t* w = reinterpret_cast<const uint32_t*>(dma_ptr(mat));
    rec[0] = u_of(cop(w[16]));
    rec[1] = ftoi(w[23], 16.0f);
    if (g_tie_kind == kTieB) {
        alignas(16) uint32_t m[16];
        clip_to_gs(w, m, g_vp_s, g_vp_c);
        rows(m, &rec[2]);
        return;
    }
    rows(w, &rec[2]);
}
void tie_record(uint32_t at, uint32_t rec[24]) { tie_record_m(tag_at(at).data(), rec); }
// A block's last instances left to VU1: its memory as the block leaves it (the records' unpacks fill the VIF's double buffer, the
// last two of them both halves; the program writes no vertex of an instance handed on as a record)
constexpr uint32_t kTieKept = 2;
struct Plan {
    uint32_t at = 0;  // (0: none) the tag where it runs
    const TieTemplate* t = nullptr;
    uint32_t start = 0, nv = 0;
    std::vector<uint32_t> inst;
} g_plan;

// A shrub block's batches left out of VU1 (shrub_block)
struct ShrubPlan {
    uint32_t at = 0;  // (0: none) the first batch's tag, where it runs
    const TieTemplate* t = nullptr;
    uint32_t start = 0, let = 0;  // (let: the tags after the batches left out, to the block's end)
    bool shadow = false;
    bool whole = false;           // (the class's tags and every batch: none of the block on VU1)
    uint32_t class_start = 0, class_base = 0;  // (whole: the class's MSCAL and BASE)
    bool clip = false;                         // (the second program's: its rows the view's clip space, shrub_viewport)
    std::vector<uint32_t> batch;  // (the batches made here)
} g_shrub_plan;

// A tie block of world_tie_chain_a's: the class part up to its MSCAL 6 / 8 (REFs of the class's LOD packet, unpacked), then its
// instances, three tags each (the matrix's REF, the colours' REF, the start's CNT with MSCAL 0). Where the walk goes on.
// A tie block parsed: its class part, its instances, its key and whether the walk draws them
struct TieParse {
    uint32_t at = 0, end = 0;  // (its first tag; the tag after its last)
    std::vector<Tag> cls;
    std::vector<uint32_t> inst;  // (each instance's first tag)
    std::vector<uint32_t> mat, col;  // (RAC2_MRP_WALK_FAST: each instance's matrix and colours, the tags read once)
    uint32_t starts = 0;             // (its class part's MSCALs / MSCALFs)
    uint32_t ncol = 0, mqwc = 0;     // (fast: the instances' colour count, ~0 if they differ; their matrices' least qwc)
    bool irq = false, keyed = false, native = false;
    uint64_t key = 0;
    Known k{nullptr, 0};
    uint32_t nv = 0;
};
// the block at `tadr` (false: not a class -- the tag let through); its key and template when `keyed` asks or its instances are many
bool tie_parse(uint32_t tadr, TieParse& p, bool keyed) {
    const bool fast = world_walk_fast();
    p.at = tadr;
    p.cls.clear();
    p.inst.clear();
    p.mat.clear();
    p.col.clear();
    p.starts = 0;
    p.ncol = 0, p.mqwc = 0xffff;
    p.irq = p.keyed = p.native = false;
    p.k = Known{nullptr, 0};
    p.nv = 0;
    uint32_t a = tadr;
    for (int n = 0; n < 32; ++n) {
        const Tag t = tag_at(a);
        // (a class part starts the program at 0x004 and 0x006 / 0x008 only: another start before -- the ties drawn blended, 0x00c and
        // 0x00e with their own data -- is not the class's, and goes to VU1 as it is)
        for (const uint32_t c : {t.q[2], t.q[3]}) {
            const uint32_t cmd = (c >> 24) & 0x7f, imm = c & 0xffff;
            if ((cmd == 0x14 || cmd == 0x15 || cmd == 0x17) && !(cmd == 0x14 && (imm == 4 || imm == 6 || imm == 8))) return false;
            p.starts += cmd == 0x14 || cmd == 0x15;
        }
        p.cls.push_back(t);
        if (has_code(t, 0x14000006u) || has_code(t, 0x14000008u)) break;
        a = t.next();
        if (a == 0 || !in_tie_range(a)) break;
    }
    const Tag& last = p.cls.back();
    if (!(has_code(last, 0x14000006u) || has_code(last, 0x14000008u)) || last.next() == 0) return false;
    static Pattern pat;
    a = last.next();
    for (;;) {
        if (!in_tie_range(a)) break;
        const Tag m = tag_at(a), c = tag_at(a + 16);
        const Tag r = tag_at(c.next() != 0 ? c.next() : a);
        if (m.id() != 3 || c.id() != 3 || r.id() != 1 || r.at != a + 32) break;
        if (!pat.known) {
            if (!has_code(r, 0x14000000u)) break;
            pat.known = true;
            pat.mat_q0 = m.q[0], pat.mat_c2 = m.q[2], pat.mat_c3 = m.q[3];
            pat.col_q0hi = c.q[0] & 0xffff0000u, pat.col_c2 = c.q[2], pat.col_c3_mask = c.q[3] & 0xff00ffffu;
            pat.run_q0 = r.q[0], pat.run_c2 = r.q[2], pat.run_c3 = r.q[3];
        }
        if (m.q[0] != pat.mat_q0 || m.q[2] != pat.mat_c2 || m.q[3] != pat.mat_c3 || (c.q[0] & 0xffff0000u) != pat.col_q0hi ||
            c.q[2] != pat.col_c2 || (c.q[3] & 0xff00ffffu) != pat.col_c3_mask || r.q[0] != pat.run_q0 || r.q[2] != pat.run_c2 ||
            r.q[3] != pat.run_c3)
            break;
        p.inst.push_back(a);
        if (fast) {
            p.mat.push_back(m.data());
            p.col.push_back(c.data());
            p.irq = p.irq || ((m.q[0] | c.q[0] | r.q[0]) & 0x80000000u) != 0;
            const uint32_t nc = (c.q[3] >> 16) & 0xff;
            p.ncol = p.inst.size() == 1 || p.ncol == nc ? nc : ~0u;
            p.mqwc = std::min(p.mqwc, m.qwc());
        }
        a = r.next();
    }
    p.end = a;
    // (a tag with IRQ stops the DMAC there -- the game takes the transfer's end and goes on later, a vsync later maybe: such a block
    // is let through as it is)
    if (!fast)
        for (const uint32_t at : p.inst)
            p.irq = p.irq || ((tag_at(at).q[0] | tag_at(at + 16).q[0] | tag_at(at + 32).q[0]) & 0x80000000u) != 0;
    if (!keyed && (p.irq || p.inst.size() <= kTieKept)) return true;
    p.keyed = true;
    if (fast) {
        const Tag* ct = p.cls.data();
        size_t cn = p.cls.size();
        thread_local std::vector<Tag> a_part;
        if (g_tie_kind == kTieB) {  // (as below)
            a_part.clear();
            for (const Tag& t : p.cls)
                if (!(((t.q[3] >> 24) & 0x7f) >= 0x60 && (t.q[3] & 0x3ff) == 0x01e)) a_part.push_back(t);
            ct = a_part.data(), cn = a_part.size();
        }
        ClassSlot& e = class_slot(ct, cn);
        p.key = kind_key(e.hash, kTie);
        class_known(e, p.key);
        p.k = e.k;
        p.native = p.k.t != nullptr && !p.inst.empty() && (world_direct_mode() & 1) != 0;
        p.nv = p.native ? e.nv : 0;
        p.native = p.native && p.ncol == p.nv && p.mqwc >= 6;
        if (p.native)
            for (const uint32_t m : p.mat)
                if ((reinterpret_cast<const uint32_t*>(dma_ptr(m))[17] & 0xffff) != 0x80) {
                    p.native = false;
                    break;
                }
        return true;
    }
    if (g_tie_kind == kTieB) {  // (chain b's class part holds one REF more, the clipping program's: V4-8 at 0x01e -- the key without it)
        thread_local std::vector<Tag> a_part;
        a_part.clear();
        for (const Tag& t : p.cls)
            if (!(((t.q[3] >> 24) & 0x7f) >= 0x60 && (t.q[3] & 0x3ff) == 0x01e)) a_part.push_back(t);
        p.key = kind_key(class_hash(a_part.data(), a_part.size()), kTie);
    } else {
        p.key = kind_key(class_hash(p.cls.data(), p.cls.size()), kTie);
    }
    p.k = known(p.key);
    // the instances drawn here only when each is one the hand port draws as a record: its colours' count the template's, alpha 0x80
    p.native = p.k.t != nullptr && !p.inst.empty() && (world_direct_mode() & 1) != 0;
    p.nv = p.native ? static_cast<uint32_t>(p.k.t->verts.size()) : 0;
    if (p.native)
        for (const uint32_t at : p.inst) {
            const Tag m = tag_at(at), c = tag_at(at + 16);
            const uint32_t* rec = reinterpret_cast<const uint32_t*>(dma_ptr(m.data()));
            if (((c.q[3] >> 16) & 0xff) != p.nv || (rec[17] & 0xffff) != 0x80 || m.qwc() < 6) {
                p.native = false;
                break;
            }
        }
    return true;
}

// (bit 1 of world_resident_mode) the tie chain's blocks as the walk found them at its first block this frame, and from which one on
// the walk takes them whole: the tie program's class starts turn VU1's registers (its output buffers, vf21) from their last values,
// so a block VU1 draws after classes left out would not find what the original's finds. The blocks up to the last one VU1 must draw
// (a class not learnt yet -- the keys hold the frame's texture addresses: a class is learnt anew now and then --, an instance the
// hand port does not draw as a record) go as before, VU1's state the original's; those after it are the walk's whole.
struct TieScan {
    bool done = false, whole = false;
    size_t cur = 0;
    size_t first_whole = 0;  // (the blocks from this one on taken whole: those after the last block VU1 must draw)
    std::vector<TieParse> blocks;
    uint64_t frames = 0, whole_frames = 0, unknown = 0, undrawable = 0, irq = 0;  // (the frames not whole: their first reason)
} g_tie_scans[2];
void tie_scan(uint32_t tadr) {
    TieScan& sc = g_tie_scans[g_tie_kind == kTieB];
    sc.done = true;
    sc.cur = 0;
    size_t n = 0;
    bool whole = true;
    sc.first_whole = 0;
    int guard = 0;
    for (uint32_t a = tadr; in_tie_range(a) && n < 4096 && ++guard < 65536;) {
        if (sc.blocks.size() <= n) sc.blocks.emplace_back();
        TieParse& p = sc.blocks[n];
        if (!tie_parse(a, p, true)) {
            // (a tag of the chain not a block's -- an instance of another start, 0x00e: the ties drawn blended --: one that starts a
            // program runs on VU1, so the blocks before it go as before; the walk goes on past it)
            const Tag t = tag_at(a);
            for (const uint32_t c : {t.q[2], t.q[3]})
                if (((c >> 24) & 0x7f) == 0x14 || ((c >> 24) & 0x7f) == 0x15 || ((c >> 24) & 0x7f) == 0x17) sc.first_whole = n;
            a = t.next();
            if (a == 0) break;
            continue;
        }
        ++n;
        if (p.irq || !(p.inst.empty() || p.native)) sc.first_whole = n;  // (this block, n - 1, and those before it: as before)
        if (whole && (p.irq || !(p.inst.empty() || p.native))) {
            ++(p.irq ? sc.irq : p.k.t == nullptr ? sc.unknown : sc.undrawable);
            if (p.k.t == nullptr && !p.irq) {  // (a class that stays unknown frame after frame: said once)
                static std::unordered_map<uint64_t, uint32_t> seen;
                if (++seen[p.key] == 64)
                    std::fprintf(stderr, "[world-direct] tie class %016llx at %08x (%zu class tags, %zu instances, %u colours, alpha %x) not learnt in 64 frames\n",
                                 static_cast<unsigned long long>(p.key), p.at, p.cls.size(), p.inst.size(), (tag_at(p.inst[0] + 16).q[3] >> 16) & 0xff,
                                 reinterpret_cast<const uint32_t*>(dma_ptr(tag_at(p.inst[0]).data()))[17]);
            }
            whole = false;
        }
        a = p.end;
    }
    sc.blocks.resize(n);
    sc.whole = sc.first_whole < n;
    ++sc.frames;
    sc.whole_frames += sc.first_whole == 0 && n != 0;
    if ((sc.frames & (sc.frames - 1)) == 0 && sc.frames >= 64)
        std::fprintf(stderr, "[world-direct] tie chains: %llu, %llu taken whole; the others' first block VU1's: %llu a class not learnt, %llu "
                     "an instance not a record, %llu an IRQ\n", static_cast<unsigned long long>(sc.frames), static_cast<unsigned long long>(sc.whole_frames),
                     static_cast<unsigned long long>(sc.unknown), static_cast<unsigned long long>(sc.undrawable), static_cast<unsigned long long>(sc.irq));
}

// (world_tie_b_learn) a chain b block of a class not learnt: its class part in chain a's form -- without the clipping program's REF
// (V4-8 at 0x01e), as its key -- handed to the VU1 stage to learn the class from (a few tries a key: a class it cannot learn stays
// VU1's)
void tie_b_learn(const TieParse& p) {
    if (!world_tie_b_learn() || g_link.tie_learn == nullptr || !p.keyed || p.irq || p.inst.empty()) return;
    if (p.k.t != nullptr && world_tie_b_learn_mode() != 2) return;
    static std::unordered_map<uint64_t, uint32_t> tries;
    if (++tries[p.key] > 4) return;
    thread_local std::vector<uint8_t> vif;
    vif.clear();
    for (const Tag& t : p.cls) {
        if (((t.q[3] >> 24) & 0x7f) >= 0x60 && (t.q[3] & 0x3ff) == 0x01e) continue;
        const uint8_t* c = reinterpret_cast<const uint8_t*>(&t.q[2]);
        vif.insert(vif.end(), c, c + 8);
        if (t.qwc() != 0) vif.insert(vif.end(), dma_ptr(t.data()), dma_ptr(t.data()) + t.qwc() * 16u);
    }
    g_link.tie_learn(p.key, vif.data(), static_cast<uint32_t>(vif.size()));
}

uint32_t tie_block(uint32_t tadr, bool dump) {
    Stats& st = g_stats[kTie];
    const bool resident = (world_resident_mode() & 1) != 0 && !dump;
    thread_local TieParse own;
    TieParse* pp = &own;
    if (resident) {
        TieScan& sc = g_tie_scans[g_tie_kind == kTieB];
        if (g_tie_kind == kTieB) tie_b_viewport(tag_at(tadr));
        if (!sc.done) {
            if (!tie_parse(tadr, own, false)) return tadr;  // (not a class: let the tag through)
            // (world_tie_b_learn: VU1 at chain a's first block -- its program and constants loaded -- kept to learn chain b's classes on)
            if (g_tie_kind == kTie && world_tie_b_learn() && g_link.tie_snap != nullptr) g_link.tie_snap();
            tie_scan(tadr);
        }
        bool whole = false;
        if (sc.cur < sc.blocks.size() && sc.blocks[sc.cur].at == tadr) {
            whole = sc.whole && sc.cur >= sc.first_whole && (g_tie_kind == kTie || g_vp_ok);
            pp = &sc.blocks[sc.cur++];
        } else {
            if (!tie_parse(tadr, own, false)) return tadr;  // (not a block: let through, as the scan found it)
            if (sc.whole && sc.cur < sc.blocks.size()) std::fprintf(stderr, "[world-direct] the tie chain left its scan at %08x\n", tadr);
            sc.whole = false;
        }
        if (whole) {  // the whole block: every instance's record made here, nothing of it on VU1 (docs/mrp-world.md, "The world off VU1")
            const TieParse& p = *pp;
            ++st.blocks;
            ++st.native;
            if (!p.mat.empty()) {  // (RAC2_MRP_WALK_FAST: the tags as the parse read them)
                for (size_t i = 0; i < p.mat.size(); ++i) {
                    alignas(16) uint32_t rec[24];
                    tie_record_m(p.mat[i], rec);
                    g_link.tie(p.k.t, p.k.start, rec, dma_ptr(p.col[i]), p.nv);
                }
                st.insts += p.mat.size();
                if (g_tie_kind == kTie) g_link.tie_skip(0x80000000u | std::min(p.starts, 0x7fu) << 24 | static_cast<uint32_t>(p.inst.size()));
                report(kTie);
                return p.end;
            }
            for (const uint32_t at : p.inst) {
                alignas(16) uint32_t rec[24];
                tie_record(at, rec);
                g_link.tie(p.k.t, p.k.start, rec, dma_ptr(tag_at(at + 16).data()), p.nv);
                ++st.insts;
            }
            // (VU1 told of the block left out: its class part's starts and its instances -- the tie program's class start turns the
            // output buffers from their last values, and the chain after this one, world_tie_chain_b's, runs the same program on
            // them: vu1_tie_skip. Chain b's blocks -- the clipping program's, 736ffd33c9602310, drawn with chain a's templates, the
            // GPU clipping them -- the last of its chain VU1 draws)
            if (g_tie_kind == kTie) {
                uint32_t starts = 0;
                for (const Tag& t : p.cls)
                    for (const uint32_t c : {t.q[2], t.q[3]}) starts += ((c >> 24) & 0x7f) == 0x14 || ((c >> 24) & 0x7f) == 0x15;
                g_link.tie_skip(0x80000000u | std::min(starts, 0x7fu) << 24 | static_cast<uint32_t>(p.inst.size()));
            }
            report(kTie);
            return p.end;
        }
    } else if (!tie_parse(tadr, own, world_direct_shadow() || dump)) {
        if (dump) dump_tag(tadr, "tie?");
        return tadr;
    }
    TieParse& p = *pp;
    ++st.blocks;
    const uint32_t ntags = static_cast<uint32_t>(p.cls.size() + p.inst.size() * 3);
    if (p.irq) ++st.bad;
    if ((p.irq || p.inst.size() <= kTieKept) && !world_direct_shadow() && !dump) {  // (nothing to leave out: not even its key -- the class is
        ++st.forwarded;                                                           // learnt from a block that has)
        if (p.keyed && p.k.t == nullptr && !p.irq && !p.inst.empty() && g_tie_kind == kTie) {  // (the walk's scan keyed it: learnt from it,
                                                                                                // for the frames taken whole; chain b's not: no record of VU1's)
            ++st.unknown;
            send_key(p.key);
        }
        if (g_tie_kind == kTieB) tie_b_learn(p);
        g_let = ntags - 1;
        return tadr;
    }
    if (!p.keyed) tie_parse(tadr, p, true);
    const Known k = p.k;
    const bool native = p.native;
    const uint32_t nv = p.nv;
    if (!native && k.t != nullptr && !p.inst.empty()) ++st.bad;
    if (dump) {
        std::fprintf(stderr, "[world-dump] tie block %08x: %zu class tags, %zu instances, key %016llx, %s\n", tadr, p.cls.size(), p.inst.size(),
                     static_cast<unsigned long long>(p.key), native ? "drawn here" : k.t != nullptr ? "let through (known)" : "let through");
        for (const Tag& t : p.cls) dump_tag(t.at, "cls");
        if (!p.inst.empty())
            for (uint32_t q = 0; q < 3; ++q) dump_tag(p.inst[0] + q * 16, "ins");
    }
    if (!native || g_tie_kind == kTieB) {  // (chain b: the walk's whole, or VU1's as it is)
        ++st.forwarded;
        if (k.t == nullptr) {
            ++st.unknown;
            if (g_tie_kind == kTie) send_key(p.key);
            else tie_b_learn(p);
        }
        g_let = ntags - 1;
        return tadr;
    }
    const bool shadow = world_direct_shadow();
    if (shadow) {  // (testing: each instance's record made here and compared by the VU1 stage with its own; the block drawn as before)
        g_link.shadow_mark();
        for (const uint32_t at : p.inst) {
            alignas(16) uint32_t rec[24];
            tie_record(at, rec);
            g_link.shadow(false, k.t, k.start, rec, dma_ptr(tag_at(at + 16).data()), nv);
        }
        g_let = ntags - 1;
        return tadr;
    }
    // the class's tags go on (VU1's memory: the class unpacked as before); at the first instance's tag the plan: the records of all
    // but the last two made here, the VU1 stage told to leave them out, those two let through (their records VU1's)
    ++st.native;
    g_plan.at = p.inst[0];
    g_plan.t = k.t;
    g_plan.start = k.start;
    g_plan.nv = nv;
    g_plan.inst.assign(p.inst.begin(), p.inst.end() - kTieKept);
    g_let = static_cast<uint32_t>(p.cls.size()) - 1;
    return tadr;
}

// (the plan's turn: the DMAC at the block's first instance) where the walk goes on: the first of the instances VU1 draws
uint32_t tie_plan_run() {
    Stats& st = g_stats[kTie];
    for (const uint32_t at : g_plan.inst) {
        alignas(16) uint32_t rec[24];
        tie_record(at, rec);
        g_link.tie(g_plan.t, g_plan.start, rec, dma_ptr(tag_at(at + 16).data()), g_plan.nv);
        ++st.insts;
    }
    g_link.tie_skip(static_cast<uint32_t>(g_plan.inst.size()));
    report(kTie);
    const uint32_t on = g_plan.inst.back() + 48;
    g_plan.at = 0;
    g_let = kTieKept * 3;
    return on;
}

uint32_t shrub_plan_run();

// A shrub block of the shrub pass's chain: the class (a REF of its packet, BASE / OFFSET in its codes, then a CNT with MSCAL 0x11 or
// 0x15), then its batches: a CNT whose codes unpack the instance count, per instance the matrix's REF (5 quadwords: the rows, the
// fifth overwritten by the colours) and the colours' REF (V4-8: colour 0's alpha the instance's), a CNT with MSCALF 0x63.
uint32_t shrub_block(uint32_t tadr, bool dump) {
    const Tag c0 = tag_at(tadr);
    if (c0.id() != 3 || (c0.q[2] >> 24) != 0x03 || c0.q[3] != 0x02000000u) return tadr;
    const Tag c1 = tag_at(c0.next());
    if (c1.id() != 1 || c1.qwc() != 0 || c1.q[2] != 0 || (c1.q[3] != 0x14000011u && c1.q[3] != 0x14000015u)) return tadr;
    Stats& st = g_stats[kShrub];
    ++st.blocks;
    thread_local std::vector<uint32_t> batch;  // (each batch's count tag; its instances' matrix tags follow, two tags each)
    batch.clear();
    uint32_t a = c1.next(), ninst = 0;
    while (in_range(kShrub, a)) {
        const Tag b = tag_at(a);
        const uint32_t n = b.q[3];
        if (b.id() != 1 || b.qwc() != 0 || (b.q[2] >> 16) != 0x6001u || n == 0 || n > 64) break;
        bool ok = true;
        for (uint32_t k = 0; k < n && ok; ++k) {
            const Tag m = tag_at(a + 16 + 32 * k), c = tag_at(a + 32 + 32 * k);
            ok = m.id() == 3 && m.q[2] == 0 && (m.q[3] >> 16) == 0x6c05u && m.qwc() == 5 && c.id() == 3 && c.q[2] == 0 &&
                 (c.q[3] >> 24) == 0x6e && (c.q[3] & 0x4000u) != 0;
        }
        const Tag e = tag_at(a + 16 + 32 * n);
        if (!ok || e.id() != 1 || e.qwc() != 0 || e.q[2] != 0 || e.q[3] != 0x15000063u) break;
        batch.push_back(a);
        ninst += n;
        a = e.next();
    }
    const auto count = [](uint32_t at) { return tag_at(at).q[3]; };
    const uint32_t ntags = 2 + static_cast<uint32_t>(batch.size()) * 2 + ninst * 2;
    // the batches that may be left out: a first run of them whose records' memory a later batch of the same half (the program's
    // record areas alternate, batch after batch) writes over whole -- at least as many instances --, the last two batches left to VU1
    uint32_t skip = 0;
    while (skip + 2 < batch.size()) {
        uint32_t later = 0;
        for (size_t j = skip + 2; j < batch.size(); j += 2) later = std::max(later, count(batch[j]));
        if (count(batch[skip]) > later) break;
        ++skip;
    }
    bool irq = false;  // (a tag with IRQ: tie_block)
    for (uint32_t i = 0; i < skip && !irq; ++i)
        for (uint32_t t = 0; t < 2 + 2 * count(batch[i]); ++t) irq = irq || (tag_at(batch[i] + 16 * t).q[0] & 0x80000000u) != 0;
    if (irq) {
        ++st.bad;
        skip = 0;
    }
    const bool whole = (world_resident_mode() & 1) != 0 && !irq && !batch.empty();  // (the block taken whole: shrub_plan_run at once)
    if (whole) {
        for (uint32_t i = 0; i < batch.size() && !irq; ++i)
            for (uint32_t t = 0; t < 2 + 2 * count(batch[i]); ++t) irq = irq || (tag_at(batch[i] + 16 * t).q[0] & 0x80000000u) != 0;
        if (irq) ++st.bad;
    }
    if (skip == 0 && !(whole && !irq) && !world_direct_shadow() && !dump) {  // (nothing to leave out: not even its key)
        ++st.forwarded;
        g_let = ntags - 1;
        return tadr;
    }
    const Tag cls[2] = {c0, c1};
    // (a block of the chain's second program -- 202c265b05300479, the shrubs near the camera -- drawn with the first program's template
    // of its class, taken whole only: that program has no hand port to learn from, nor to leave its instances to)
    const bool second = g_prog_first != 0 && g_prog[kShrub] != g_prog_first;
    const bool near = (world_resident_mode() & 4) != 0;  // (the second program's blocks the walk's)
    const bool fast = world_walk_fast();
    ClassSlot* slot = fast ? &class_slot(cls, 2) : nullptr;
    const uint64_t h = fast ? slot->hash : class_hash(cls, 2);
    const uint64_t key = kind_key(h, kShrub);
    const uint64_t kk = second && whole ? kind_key_p(h, kShrub, g_prog_first) : key;
    if (fast) class_known(*slot, kk);
    const Known k = fast ? slot->k : known(kk);
    bool native = k.t != nullptr && !batch.empty() && (world_direct_mode() & 2) != 0 && k.t->verts.size() > 6 && (!second || (near && whole && !irq && g_svp_ok));
    uint32_t need = 1;  // (the colours the vertices name: B's w)
    if (native && fast) need = slot->need;
    else if (native)
        for (const TieVertex& v : k.t->verts) need = std::max(need, (v.stq[3] & 0x7fffu) + 1);
    if (native)
        for (const uint32_t b : batch)
            for (uint32_t i = 0; i < count(b) && native; ++i)
                if (((tag_at(b + 32 + 32 * i).q[3] >> 16) & 0xff) < need) {
                    native = false;
                    ++st.bad;
                }
    if (dump)
        std::fprintf(stderr, "[world-dump] shrub block %08x: %zu batches, %u instances, key %016llx, %s, %u batches left out\n", tadr, batch.size(), ninst,
                     static_cast<unsigned long long>(key), native ? "drawable" : k.t != nullptr ? "let through (known)" : "let through", skip);
    if (native && whole && !irq) {  // the whole block: every batch's records made here, nothing of it on VU1
        ++st.native;
        g_shrub_plan.at = batch[0];
        g_shrub_plan.t = k.t;
        g_shrub_plan.start = k.start;
        g_shrub_plan.batch.assign(batch.begin(), batch.end());
        g_shrub_plan.shadow = false;
        g_shrub_plan.whole = true;
        g_shrub_plan.class_start = c1.q[3] & 0xfff;
        g_shrub_plan.class_base = c0.q[2] & 0x3ff;
        g_shrub_plan.clip = second;
        return shrub_plan_run();
    }
    if (!native || (skip == 0 && !world_direct_shadow())) {
        ++st.forwarded;
        if (k.t == nullptr) {
            ++st.unknown;
            if (!second) send_key(key);
        }
        g_let = ntags - 1;
        return tadr;
    }
    const bool shadow = world_direct_shadow();
    if (shadow) g_link.shadow_mark();
    ++st.native;
    g_shrub_plan.at = batch[0];
    g_shrub_plan.t = k.t;
    g_shrub_plan.start = k.start;
    g_shrub_plan.batch.assign(batch.begin(), batch.begin() + (shadow ? batch.size() : skip));
    g_shrub_plan.shadow = shadow;
    g_shrub_plan.clip = false;
    g_shrub_plan.let = ntags - 2 - (shadow ? 0 : skip * 2);
    for (uint32_t i = 0; i < skip && !shadow; ++i) g_shrub_plan.let -= count(batch[i]) * 2;
    g_let = 1;  // (the class's two tags go on)
    return tadr;
}

// (the plan's turn: the DMAC at the block's first batch) where the walk goes on
uint32_t shrub_plan_run() {
    Stats& st = g_stats[kShrub];
    const TieTemplate* t = g_shrub_plan.t;
    const size_t nv = t->verts.size();
    thread_local std::vector<uint32_t> col, counts;
    col.resize(nv);
    counts.clear();
    // (RAC2_MRP_WALK_FAST) the colour each vertex names, a template's list once (a vertex is 52 bytes: its B's w a stride apart)
    const uint16_t* cidx = nullptr;
    if (world_walk_fast()) {
        // (the game's thread) by the template's geometry, its first template: the vertices are that one's, held once for the many
        // templates the ring of texture slots makes of it. Templates live as long as the GS
        static std::unordered_map<const TieTemplate*, std::vector<uint16_t>> lists;
        static const TieTemplate* last_t = nullptr;
        static const std::vector<uint16_t>* last = nullptr;
        if (t != last_t) {
            auto [it, fresh] = lists.try_emplace(t->geo != nullptr ? t->geo : t);
            if (fresh)
                for (const TieVertex& v : t->verts) it->second.push_back(static_cast<uint16_t>((v.stq[3] & 0x7fffu) * 4));
            last_t = t, last = &it->second;
        }
        cidx = last->data();
    }
    for (const uint32_t b : g_shrub_plan.batch) {
        const uint32_t n = tag_at(b).q[3];
        counts.push_back(n);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t at = b + 16 + 32 * i;
            const uint32_t* w = reinterpret_cast<const uint32_t*>(dma_ptr(tag_at(at).data()));
            const uint8_t* cb = dma_ptr(tag_at(at + 16).data());
            alignas(16) uint32_t rec[24];
            rec[0] = 0;      // (no morph)
            rec[1] = w[15];  // (+4.w, the fog's input: the VU1 stage works the fog out with the pass's constants, vf29 / vf30)
            if (g_shrub_plan.clip) {
                alignas(16) uint32_t m[16];
                clip_to_gs(w, m, g_svp_s, g_svp_c);
                rows(m, &rec[2]);
            } else {
                rows(w, &rec[2]);
            }
            const uint32_t alpha = static_cast<uint32_t>(cb[3]) << 24;  // (colour 0's: +5.w)
            if (cidx != nullptr)
                for (size_t j = 0; j < nv; ++j) {
                    uint32_t x;
                    std::memcpy(&x, cb + cidx[j], 4);
                    col[j] = (x & 0x00ffffffu) | alpha;
                }
            else
            for (size_t j = 0; j < nv; ++j) {
                const uint8_t* x = cb + (t->verts[j].stq[3] & 0x7fffu) * 4;
                col[j] = x[0] | static_cast<uint32_t>(x[1]) << 8 | static_cast<uint32_t>(x[2]) << 16 | alpha;
            }
            if (g_shrub_plan.shadow) g_link.shadow(true, t, g_shrub_plan.start, rec, reinterpret_cast<const uint8_t*>(col.data()), static_cast<uint32_t>(nv));
            else g_link.shrub(t, g_shrub_plan.start, rec, reinterpret_cast<const uint8_t*>(col.data()), static_cast<uint32_t>(nv));
            ++st.insts;
        }
    }
    report(kShrub);
    const uint32_t at = g_shrub_plan.at;
    g_shrub_plan.at = 0;
    if (g_shrub_plan.shadow) {  // (and drawn as before: the VU1 stage compares)
        g_let = g_shrub_plan.let - 1;
        return at;
    }
    const uint32_t last = g_shrub_plan.batch.back();
    if (g_shrub_plan.whole) {
        // (VU1 told of the class left out with its batches: the chain's BASEs alternate the class buffer as the class start swaps vi11,
        // and a class VU1 draws later must find its own where the original's would -- vu1_shrub_skip)
        counts.insert(counts.begin(), 0x80000000u | g_shrub_plan.class_start | (g_shrub_plan.class_base & 0x3ff) << 12);
        g_link.shrub_skip(counts.data(), static_cast<uint32_t>(counts.size()));
        g_shrub_plan.whole = false;
        g_let = 0;
        return last + 16 + 32 * tag_at(last).q[3] + 16;
    }
    g_link.shrub_skip(counts.data(), static_cast<uint32_t>(counts.size()));
    g_let = g_shrub_plan.let;
    return last + 16 + 32 * tag_at(last).q[3] + 16;
}

}  // namespace

uint32_t world_direct_chain(uint32_t tadr) {
    if (tadr == rc::kDmaChainEnd) {  // (the DMAC's chain stopped: a tfrag run's writes handed on before anything else reaches VU1)
        tfrag_direct_end();
        g_in = kNone;
        return tadr;
    }
    const bool dump = g_dump_at >= 0 && static_cast<long>(rc::kernel_vsyncs()) >= g_dump_at && static_cast<long>(rc::kernel_vsyncs()) <= g_dump_to;
    if (g_let != 0) {
        --g_let;
        if (dump) dump_tag(tadr, "fwd");
        return tadr;
    }
    if (g_plan.at != 0) {
        if (g_plan.at == tadr) return tie_plan_run();
        g_plan.at = 0;  // (the chain went elsewhere: the block let through as it is)
    }
    if (g_shrub_plan.at != 0) {
        if (g_shrub_plan.at == tadr) return shrub_plan_run();
        g_shrub_plan.at = 0;
    }
    // (only where the DMA's sink takes the data for the world's too -- world_chain_at: a chain sent more than 4 vsyncs after it was
    // built, past a loading pause, is drawn as any other data, on VU1 itself)
    int kind = g_link.tie != nullptr && world_chain_at(tadr & 0x03ffffffu) ? range_of(tadr) : kNone;
    if (kind == kTfrag && !tfrag_direct_on()) kind = kNone;
    if (kind == kTieB && (world_resident_mode() & 5) != 5) kind = kNone;
    if (kind != g_in) {
        if (g_in == kTfrag) tfrag_direct_end();
        if (kind == kTie || kind == kTieB) g_tie_scans[kind == kTieB].done = false;  // (the tie chain's blocks scanned anew at its first)
        if (kind == kTieB) g_vp_ok = false;  // (chain b's viewport read anew from its setup)
        if (kind == kShrub) g_prog_fresh = true, g_svp_ok = false;
        g_in = kind;
        if (g_link.key != nullptr) send_key(0);  // (no class pending past a pass's chain)
    }
    if (kind == kNone) {
        if (dump && world_chain_at(tadr & 0x03ffffffu)) dump_tag(tadr, "wld");
        return tadr;
    }
    if (kind == kTfrag) {
        if (dump) dump_tag(tadr, "tfr");
        return tfrag_direct_tag(tadr, dump);
    }
    if (g_key_out) send_key(0);  // (nor past its block)
    g_tie_kind = kind == kTieB ? kTieB : kTie;
    if (kind == kShrub) shrub_viewport(tag_at(tadr));
    const uint32_t on = kind == kTie || kind == kTieB ? tie_block(tadr, dump) : shrub_block(tadr, dump);
    if (on == tadr && g_let == 0 && kind != kTieB) note_program(kind, tadr);
    if (dump && on == tadr && g_let == 0) dump_tag(tadr, kind == kTie ? "tie" : "shr");
    return on;
}

uint32_t world_direct_shrub_fog(const VUState& s, uint32_t r3w) {
    using namespace vun;
    const auto fin1 = [](float f) { return tie_lane(tie_clampv(_mm_set1_epi32(static_cast<int>(u_of(f)))), 0); };
    const I4 c30 = cop4(ld4(s.vf[30]));
    const float lo = cop(s.vf[29].u[0]), hi = cop(s.vf[29].u[1]);
    float f = cop(fin1(cop(r3w) * f_of(tie_lane(c30, 2))));
    f = cop(fin1(f + f_of(tie_lane(c30, 3))));
    f = std::min(std::max(f, lo), hi);
    return ftoi(u_of(f), 16.0f);
}

void world_direct_mem() {
    mem_stats_tell("the world: the class packets seen", g_class_used, mem_of(g_class_slots) + mem_of(g_class_data));
    std::lock_guard<std::mutex> lock(g_known_mu);
    mem_stats_tell("the world: the templates' keys", g_known.size(), 2 * mem_of_nodes(g_known));  // (and the game's thread's copy)
}

}  // namespace rac2::mrp
