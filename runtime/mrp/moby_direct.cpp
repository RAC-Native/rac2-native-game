#include <runtime/mrp/moby_direct.h>

#include <runtime/mem_stats.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/tie_mrp.h>
#include <runtime/recomp/rc_kernel.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace rac2::mrp {

void (*g_moby_direct_run)(vu1::Vu1& vu, const uint8_t* item, uint32_t qwc) = nullptr;

namespace {

MobyDirectGame g_game;
void (*g_put)(const void* item, uint32_t qwc) = nullptr;

const uint8_t* dma_ptr(uint32_t a) {
    if ((a & 0x80000000u) != 0) return ee_detail::g_spr + (a & 0x3ff0u);
    return ee_detail::g_ram + (a & 0x03fffff0u);
}

// A tag as the DMAC reads it
struct Tag {
    uint32_t at;
    uint32_t q[4];
    uint32_t qwc() const { return q[0] & 0xffff; }
    uint32_t id() const { return (q[0] >> 28) & 7; }
    // the next tag's address (cnt: past its data; next: its address; ref: the next quadword); 0 for any other
    uint32_t next() const {
        switch (id()) {
        case 1: return at + 16 + qwc() * 16;
        case 2: return q[1] & 0x7ffffff0u;
        case 3: return at + 16;
        default: return 0;
        }
    }
    uint32_t data() const { return id() == 3 ? q[1] & 0x7ffffff0u : at + 16; }
};
Tag tag_at(uint32_t a) {
    Tag t;
    t.at = a;
    std::memcpy(t.q, dma_ptr(a), 16);
    return t;
}

// A tag whose VIF codes leave VU1 as it was: waits (NOP, FLUSHE, FLUSH, FLUSHA) and GIF data (a CNT's DIRECT of its own quadwords, the
// GS's path 2: handed on in the item, in its place)
bool is_wait(uint32_t c) { return c == 0 || c == 0x10000000u || c == 0x11000000u || c == 0x13000000u; }
bool passthrough(const Tag& t) {
    if (t.id() != 1) return false;
    if (t.qwc() == 0) return is_wait(t.q[2]) && is_wait(t.q[3]);
    return is_wait(t.q[2]) && (t.q[3] >> 16) == 0x5000u && (t.q[3] & 0xffff) == t.qwc();
}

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
uint64_t mix(uint64_t h, uint64_t v) {
    h = (h ^ v) * 0x9e3779b97f4a7c15ull;
    return h ^ (h >> 31);
}

// A class packet (its REF's data: a VIF stream -- the s t q's UNPACK, the index block's, the first part's A+D list's) as a key, and
// whether it unpacks an A+D list. The packets are the classes' own, their texture words patched by the game at run time: each keeps
// the bytes it hashed last, and a comparison with them stands for the hash when nothing changed.
struct ClassSeen {
    std::vector<uint8_t> data;
    uint64_t key = 0;  // (its bytes, but its A+D lists' data words: their shape)
    struct Ad {
        uint32_t addr, num, at;  // (the UNPACK's address past TOPS, its quadwords, its data in `data`)
    };
    std::vector<Ad> ad;  // (its UNPACK V4-32s: the A+D lists the walks read beyond the index blocks)
    uint64_t head = 0;   // (its index block's first three quadwords as VU1 holds them, MobyNativePart::head_hash; 0 none)
};
std::unordered_map<uint64_t, ClassSeen> g_classes;  // (the game's thread) by address and size
const ClassSeen& class_of(uint32_t addr, uint32_t qwc) {
    ClassSeen& e = g_classes[static_cast<uint64_t>(addr) << 16 | qwc];
    const uint8_t* p = dma_ptr(addr);
    const size_t n = size_t{qwc} * 16;
    if (e.key != 0 && e.data.size() == n && std::memcmp(e.data.data(), p, n) == 0) return e;
    e.data.assign(p, p + n);
    e.ad.clear();
    e.head = 0;
    // its VIF codes: UNPACKs only (the s t q's V2-16, the index block's V4-8, the A+D lists' V4-32), each with FLG
    static const uint8_t kSize[16] = {4, 2, 1, 0, 8, 4, 2, 0, 12, 6, 3, 0, 16, 8, 4, 2};
    bool ok = true;
    for (size_t i = 0; i + 4 <= n;) {
        uint32_t code;
        std::memcpy(&code, p + i, 4);
        i += 4;
        const uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd >= 0x60) {
            const uint32_t num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff;
            const uint32_t nb = (kSize[cmd & 0xf] * num + 3) / 4 * 4;
            if ((code & 0x8000u) == 0) ok = false;
            if ((cmd & 0x6f) == 0x6c && i + nb <= n) e.ad.push_back({code & 0x3ff, num, static_cast<uint32_t>(i)});
            if ((cmd & 0x6f) == 0x6e && (code & 0x3ff) == 0x12d && num >= 3 && i + 12 <= n) {  // (the index block: V4-8, a byte a lane)
                const bool usn = (code & 0x4000u) != 0;
                uint32_t w[12];
                for (int k = 0; k < 12; ++k) w[k] = usn ? p[i + k] : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(p[i + k])));
                e.head = MobyNativePart::head_hash(w);
            }
            i += nb;
        } else if (cmd != 0) {
            ok = false;
            break;
        }
    }
    // the key: the bytes with the A+D lists' data words (each quadword's first two) as zero -- the texture addresses the game patches;
    // 0 (no key): not a class packet's shape
    thread_local std::vector<uint8_t> shape;
    shape = e.data;
    for (const ClassSeen::Ad& a : e.ad)
        for (uint32_t q = 0; q < a.num; ++q) std::memset(shape.data() + a.at + 16 * q, 0, 8);
    e.key = ok ? mix_bytes(0x243f6a8885a308d3ull ^ n, shape.data(), n) | 2 : 0;  // (bit 1: a class's)
    if (g_classes.size() > 65536) g_classes.clear();
    return e;
}

// (per moby, per half of the VIF's double buffer) the quadwords its class packets' A+D lists unpacked there: address past TOPS -> the
// quadword
struct Half {
    std::vector<std::pair<uint32_t, std::array<uint32_t, 4>>> q;  // (sorted by address)
    void put(uint32_t a, const uint8_t* d) {
        std::array<uint32_t, 4> w;
        std::memcpy(w.data(), d, 16);
        for (auto& x : q)
            if (x.first == a) return void(x.second = w);
        q.emplace_back(a, w);
        std::sort(q.begin(), q.end(), [](const auto& l, const auto& r) { return l.first < r.first; });
    }
    const uint32_t* at(uint32_t a) const {
        for (const auto& x : q)
            if (x.first == a) return x.second.data();
        return nullptr;
    }
    uint64_t shape() const {  // (the addresses and each quadword's last two words: its register, the list's chaining)
        uint64_t h = 0x13198a2e03707344ull;
        for (const auto& x : q) h = mix(mix(h, x.first), static_cast<uint64_t>(x.second[2]) << 32 | x.second[3]);
        return h;
    }
};

// What the VU1 stage learnt: key -> template
std::mutex g_known_mu;
std::unordered_map<uint64_t, std::shared_ptr<const MobyDirectTemplate>> g_known;
const MobyDirectTemplate* known(uint64_t key) {
    // (the game's thread's copy: a key once known stays known -- the lock only for the keys it has not seen)
    static std::unordered_map<uint64_t, const MobyDirectTemplate*> mine;
    const auto at = mine.find(key);
    if (at != mine.end()) return at->second;
    std::lock_guard<std::mutex> lock(g_known_mu);
    const auto it = g_known.find(key);
    if (it == g_known.end()) return nullptr;
    mine.emplace(key, it->second.get());
    return it->second.get();
}

struct Stats {
    uint64_t mobys = 0, direct = 0, chunks = 0, unknown = 0, shape = 0;
    // (testing, RAC2_MRP_MOBYS_DIRECT_WHY=1) by reason: 0 a tag with IRQ or of another kind, 2 a VIF code of another shape, 3 a tag that
    // ends the chain, 4 a chunk without its start, or (a chunk not taken) its key not learnt, 5 its A+D list, 6 its vertices, 7 a part
    // the native draw would read VU1's memory for, 8 a clipping chunk handed on to VU1 (taken), 9 the moby's chain past its starts, 10 a
    // clipping chunk to hand on in a moby whose parts' index blocks VU1 tells itself
    uint64_t why[12] = {};
} g_stats;
// (testing, RAC2_MRP_MOBYS_DIRECT_WHY=1) a refused shape's reason, counted; the first codes of each kind printed
uint32_t refuse(int why, uint32_t tadr, const uint32_t* q = nullptr) {
    ++g_stats.shape;
    ++g_stats.why[why];
    static const bool dbg = std::getenv("RAC2_MRP_MOBYS_DIRECT_WHY") != nullptr;
    static int said[12] = {};
    if (dbg && q != nullptr && said[why]++ < 6) std::fprintf(stderr, "[moby-direct] refused (%d): tag %08x %08x codes %08x %08x\n", why, q[0], q[1], q[2], q[3]);
    return tadr;
}
void report(bool at_exit = false) {
    const uint64_t n = g_stats.direct;
    static const bool dbg = std::getenv("RAC2_MRP_MOBYS_DIRECT_WHY") != nullptr;
    if (at_exit && dbg) {
        std::fprintf(stderr, "[moby-direct] by reason:");
        for (int k = 0; k < 12; ++k) std::fprintf(stderr, " %d:%llu", k, static_cast<unsigned long long>(g_stats.why[k]));
        std::fprintf(stderr, "\n");
    }
    if (at_exit || ((n & (n - 1)) == 0 && n >= 1024))
        std::fprintf(stderr, "[moby-direct] %llu mobys: %llu straight from the chain (%llu chunks), %llu through VU1 (%llu with a class not learnt yet, %llu of another shape)\n",
                     static_cast<unsigned long long>(g_stats.mobys), static_cast<unsigned long long>(n), static_cast<unsigned long long>(g_stats.chunks),
                     static_cast<unsigned long long>(g_stats.unknown + g_stats.shape), static_cast<unsigned long long>(g_stats.unknown),
                     static_cast<unsigned long long>(g_stats.shape));
}

}  // namespace

bool MobyDirectTemplate::variant_ok(const uint32_t* w) const {
    for (size_t i = 0; i < ad_at.size();) {
        const uint32_t n = ad_at[i + 1];
        const uint32_t c0 = ad_at[i + 2];
        for (uint32_t k = 1; k < n; ++k) {
            const uint32_t c = ad_at[i + 2 + k];
            if (w[4 * c] != w[4 * c0] || w[4 * c + 1] != w[4 * c0 + 1]) return false;
        }
        i += 2 + n;
    }
    return true;
}

const TieTemplate* MobyDirectTemplate::variant(const uint32_t* w) const {
    bool same = true;
    for (uint32_t q = 0; q < nad && same; ++q) same = w[4 * q] == ad_seen[4 * q] && w[4 * q + 1] == ad_seen[4 * q + 1];
    if (same) return mt;
    if (!variant_ok(w)) return nullptr;
    std::vector<uint32_t> key;
    for (uint32_t q = 0; q < nad; ++q) key.insert(key.end(), {w[4 * q], w[4 * q + 1]});
    for (const auto& [k, t] : variants)
        if (k == key) return t;
    TieTemplate copy = *mt;
    copy.plan = TiePlan{};
    copy.group_tex.clear();
    copy.group_tex_found.clear();
    copy.geo = nullptr;
    mt->skel_copy(copy.skel.data());  // (its packet whole: the copy's own)
    copy.patch.clear();
    for (size_t i = 0; i < ad_at.size(); i += 2 + ad_at[i + 1]) {
        const uint32_t q = ad_at[i], c = ad_at[i + 2];
        if (q * 16 + 16 <= copy.skel.size()) std::memcpy(copy.skel.data() + q * 16, &w[4 * c], 8);
    }
    const TieTemplate* t = moby_intern(std::move(copy));
    std::erase_if(variants, [](const auto& v) { return tie_old(*v.second); });
    if (variants.size() > 64) variants.clear();
    variants.emplace_back(std::move(key), t);
    return t;
}

bool moby_direct_on() {
    static const bool on = std::getenv("RAC2_MRP_MOBYS_DIRECT") == nullptr || std::atoi(std::getenv("RAC2_MRP_MOBYS_DIRECT")) != 0;
    return on;
}

namespace {
std::mutex g_cull_mu;
std::unordered_map<uint64_t, std::shared_ptr<const std::vector<uint8_t>>> g_cull;
}  // namespace

void moby_direct_learn_cull(uint64_t key, std::shared_ptr<const std::vector<uint8_t>> rule) {
    if (key == 0 || rule == nullptr) return;
    std::lock_guard<std::mutex> lock(g_cull_mu);
    g_cull.emplace(key, std::move(rule));
}

const std::vector<uint8_t>* moby_direct_cull(uint64_t key) {
    static std::unordered_map<uint64_t, const std::vector<uint8_t>*> mine;  // (the game's thread's copy, as known()'s)
    const auto at = mine.find(key);
    if (at != mine.end()) return at->second;
    std::lock_guard<std::mutex> lock(g_cull_mu);
    const auto it = g_cull.find(key);
    if (it == g_cull.end()) return nullptr;
    mine.emplace(key, it->second.get());
    return it->second.get();
}

bool moby_direct_backface_on() {
    static const bool on = std::getenv("RAC2_MRP_MOBYS_BACKFACE") != nullptr && std::atoi(std::getenv("RAC2_MRP_MOBYS_BACKFACE")) != 0;
    return on;
}

bool moby_direct_clip_on() {
    static const bool on = std::getenv("RAC2_MRP_MOBYS_CLIP_DIRECT") == nullptr || std::atoi(std::getenv("RAC2_MRP_MOBYS_CLIP_DIRECT")) != 0;
    return on;
}

void moby_direct_install_game(const MobyDirectGame& g) { g_game = g; }
void moby_direct_install_put(void (*put)(const void* item, uint32_t qwc)) { g_put = put; }

void moby_direct_learn(uint64_t key, std::shared_ptr<const MobyDirectTemplate> t) {
    if (key == 0 || t == nullptr) return;
    std::lock_guard<std::mutex> lock(g_known_mu);
    g_known.emplace(key, std::move(t));
}

void moby_direct_mem() {
    std::size_t bytes = mem_of_nodes(g_classes);
    for (const auto& [k, e] : g_classes) bytes += mem_of(e.data) + mem_of(e.ad);
    mem_stats_tell("mobys: the class packets seen, by address", g_classes.size(), bytes);
    std::lock_guard<std::mutex> lock(g_known_mu);
    bytes = mem_of_nodes(g_known);
    // (its variants and mv_made are the VU1 stage's: mv_made's size is known, eight words an occurrence)
    for (const auto& [k, t] : g_known)
        bytes += sizeof *t + mem_of(t->vert) + mem_of(t->flags) + mem_of(t->stq) + mem_of(t->ad_seen) + mem_of(t->ad_at) + t->vert.size() * 32;
    mem_stats_tell("mobys: the chunks' templates learnt", g_known.size(), bytes);
}

uint32_t moby_direct_chain(uint32_t tadr) {
    if (g_game.at == nullptr || g_put == nullptr) return tadr;
    std::unique_ptr<MobyNativeMoby> m(g_game.at(tadr));
    if (m == nullptr) return tadr;
    static const bool once = (std::atexit([] { report(true); }), true);
    (void)once;
    ++g_stats.mobys;
    // (testing, RAC2_MRP_MOBYS_DIRECT_MAX=<n>: at most n mobys straight from the chain, the first n met)
    static const long max_direct = std::getenv("RAC2_MRP_MOBYS_DIRECT_MAX") != nullptr ? std::atol(std::getenv("RAC2_MRP_MOBYS_DIRECT_MAX")) : -1;
    const size_t parts = m->part_count();
    thread_local std::vector<uint64_t> keys;
    keys.clear();
    // the item's entries after its header: per entry a quadword (its kind -- 0 a chunk, 1 VIF codes and data handed on --, its
    // quadwords), then those: a chunk (MobyDirectChunk, its A+D list, its vertices), or the tag's quadword (its two codes) and its data
    thread_local std::vector<uint8_t> item;
    item.assign(16, 0);
    uint32_t entries = 0, nchunks = 0;
    auto add_vif = [&](const Tag& t) {
        const uint32_t h[4] = {1, 1 + t.qwc(), 0, 0};
        const size_t at = item.size();
        item.resize(at + 32 + size_t{t.qwc()} * 16);
        std::memcpy(item.data() + at, h, 16);
        const uint32_t codes[4] = {0, 0, t.q[2], t.q[3]};
        std::memcpy(item.data() + at + 16, codes, 16);
        std::memcpy(item.data() + at + 32, dma_ptr(t.data()), size_t{t.qwc()} * 16);
        ++entries;
    };
    auto add_chunk = [&](const MobyDirectChunk& ch, const std::vector<uint32_t>& ad, const std::vector<uint32_t>& verts) {
        const uint32_t h[4] = {0, static_cast<uint32_t>(sizeof(MobyDirectChunk) / 16 + ad.size() / 4 + verts.size() / 4), 0, 0};
        const size_t at = item.size();
        item.resize(at + 16 + sizeof ch + ad.size() * 4 + verts.size() * 4);
        std::memcpy(item.data() + at, h, 16);
        std::memcpy(item.data() + at + 16, &ch, sizeof ch);
        if (!ad.empty()) std::memcpy(item.data() + at + 16 + sizeof ch, ad.data(), ad.size() * 4);
        if (!verts.empty()) std::memcpy(item.data() + at + 16 + sizeof ch + ad.size() * 4, verts.data(), verts.size() * 4);
        ++entries;
    };
    // (per half of the VIF's double buffer, relative to the moby's first chunk: the rows its last CNT unpacked there, the A+D lists its
    // class packets unpacked there)
    const uint32_t* rows[2] = {nullptr, nullptr};
    thread_local Half halves[2];
    halves[0].q.clear(), halves[1].q.clear();
    // (part_of_chunk's, vu1_moby.cpp, as the VU1 stage would tell the chunks: the next part, the index blocks seen of the parts whose own
    // is not known)
    uint32_t next_part = 0;
    thread_local std::vector<uint64_t> heads_seen;
    heads_seen.assign(parts, 0);
    bool all = true;
    uint32_t a = tadr;
    auto in_chain = [&](uint32_t x) { return (x & 0x1ffffff0u) >= m->chain_first && (x & 0x1ffffff0u) < m->chain_end; };
    thread_local std::vector<Tag> chunk_tags;  // (the chunk's tags, to hand on to VU1 as they are)
    for (uint32_t i = 0; in_chain(a); ++i) {
        const int half = static_cast<int>(i & 1);
        uint32_t nverts = 0, cls = 0, cls_qwc = 0, start = 0, pos_at = 0, col_at = 0, stq_at = 0;
        int pos_tag = -1, col_tag = -1;  // (their tags, of chunk_tags)
        bool pos = false, col = false, stq = false;
        const size_t item_before = item.size();
        const uint32_t entries_before = entries;
        chunk_tags.clear();
        for (int n = 0; n < 12 && start == 0 && in_chain(a); ++n) {
            const Tag t = tag_at(a);
            chunk_tags.push_back(t);
            const uint32_t c2 = t.q[2], c3 = t.q[3], id = t.id();
            if ((t.q[0] & 0x80000000u) != 0 || (id != 1 && id != 2 && id != 3)) return refuse(0, tadr, t.q);  // (IRQ: the DMAC stops there)
            if (c2 == 0x01000404u && c3 == 0x6c048129u && id == 1 && t.qwc() == 4) {
                rows[half] = reinterpret_cast<const uint32_t*>(dma_ptr(t.data()));
            } else if (c2 == 0 && (c3 & 0xff00ffffu) == 0x69008000u && !pos) {  // (the positions: UNPACK V3-16 at 0)
                nverts = (c3 >> 16) & 0xff;
                pos = true;
                pos_at = t.data();
                pos_tag = static_cast<int>(chunk_tags.size()) - 1;
            } else if (c2 == 0 && (c3 & 0xff00ffffu) == 0x6e00c061u && ((c3 >> 16) & 0xff) == nverts && !col) {  // (the colours: V4-8 at 0x61)
                col = true;
                col_at = t.data();
                col_tag = static_cast<int>(chunk_tags.size()) - 1;
            } else if (c2 == 0 && (c3 & 0xff00ffffu) == 0x750080c2u && ((c3 >> 16) & 0xff) == nverts && pos && !stq) {  // (s t: masked V2-16 at 0xc2)
                stq = true;
                stq_at = t.data();
            } else if (c2 == 0 && c3 == 0 && id == 3 && t.qwc() != 0) {
                cls = t.data(), cls_qwc = t.qwc();
            } else if (passthrough(t)) {
                if (t.qwc() != 0) add_vif(t);
            } else if (c2 == 0 && (c3 == 0x1400000eu || c3 == 0x1400000au) && id == 1 && t.qwc() == 0) {
                start = c3 & 0xfff;
            } else {
                return refuse(2, tadr, t.q);
            }
            a = t.next();
            if (a == 0) return refuse(3, tadr, t.q);
        }
        if (start == 0 && !pos && !col && cls == 0) break;  // (the chain's end: tags that leave VU1 as it was)
        if (start == 0 || !pos || !col || cls == 0 || rows[half] == nullptr) return refuse(start == 0 ? 4 : rows[half] == nullptr ? 5 : 6, tadr);
        const ClassSeen& c = class_of(cls, cls_qwc);
        if (c.key == 0) return refuse(6, tadr);
        Half& hf = halves[half];
        for (const ClassSeen::Ad& u : c.ad)
            for (uint32_t q = 0; q < u.num; ++q) hf.put((u.addr + q) & 0x3ff, c.data.data() + u.at + 16 * q);
        // which part the VU1 stage would take the chunk for (part_of_chunk), and whether the native draw would draw it (native())
        int pk = -1;
        bool repeat = false;
        if (next_part < parts && m->part(next_part) == nullptr) {
            pk = static_cast<int>(next_part);
        } else if (next_part < parts && m->part(next_part)->head == 0) {
            heads_seen[next_part] = c.head;
            pk = static_cast<int>(next_part);
        } else if (next_part < parts && m->part(next_part)->head == c.head) {
            pk = static_cast<int>(next_part);
        } else {
            for (uint32_t k = 0; k < parts && k < next_part && pk < 0; ++k)
                if (m->part(k) != nullptr && (m->part(k)->head != 0 ? m->part(k)->head == c.head : heads_seen[k] == c.head)) pk = static_cast<int>(k), repeat = true;
        }
        if (pk >= 0 && !repeat) ++next_part;
        // the chunk's key: its class packet's shape, its half's A+D lists' shape, its start
        const uint64_t key = mix(mix(mix(0x452821e638d01377ull, c.key), hf.shape()), start);
        keys.push_back(key);
        ++nchunks;
        const MobyDirectTemplate* dt = known(key);
        // (its template's A+D list: each quadword this moby's -- one VU1's memory held from before is not known here)
        bool ad_ok = dt != nullptr;
        for (uint32_t q = 0; ad_ok && dt->ad && q < dt->nad; ++q) ad_ok = hf.at((dt->ad0 + q) & 0x3ff) != nullptr;
        thread_local std::vector<uint32_t> adw;
        adw.clear();
        for (uint32_t q = 0; ad_ok && dt->ad && q < dt->nad; ++q) {
            const uint32_t* x = hf.at((dt->ad0 + q) & 0x3ff);
            adw.insert(adw.end(), x, x + 4);
        }
        if (ad_ok && dt->ad) ad_ok = dt->variant_ok(adw.data());
        if (dt == nullptr || !ad_ok || dt->max_vert > nverts || (stq && !dt->q_same)) {
            ++g_stats.why[dt == nullptr ? 4 : !ad_ok ? 5 : 6];  // (testing: a chunk not taken -- its key, its A+D list, its vertices)
            all = false;
            continue;
        }
        MobyDirectChunk ch{};
        ch.t = reinterpret_cast<uintptr_t>(dt);
        ch.start = start;
        ch.part = pk >= 0 ? static_cast<uint32_t>(pk) : 0;
        ch.repeat = repeat ? 1 : 0;
        std::memcpy(ch.rows, rows[half], sizeof ch.rows);
        ch.nad = dt->ad ? dt->nad : 0;
        // the native draw's (native()): a part resolved whose slots the occurrences name, sent by its chunk; else the record's vertices
        const MobyNativePart* p = pk >= 0 ? m->part(static_cast<size_t>(pk)) : nullptr;
        const bool native = m->skin != nullptr && p != nullptr && p->ok && dt->max_vert <= p->slots.size();
        if (native && static_cast<size_t>(pk) < m->sent.size() && dt->max_vert > m->sent[static_cast<size_t>(pk)]) return refuse(7, tadr);  // (VU1's memory's)
        ch.kind = native ? kDirectPart : pk >= 0 && m->skipped ? kDirectDropped : kDirectData;
        // (a clipping start not drawn natively -- a shadow mesh's chunk, a record the game's code skins --: drawn from the chain's
        // vertices as 0x00e's are, as 0x00a draws them (moby_direct_clip_on), when its winding never culls by facing; else the generated
        // program clips it on VU1 -- the chunk handed on as the chain has it, the VU1 stage's cursor set before it as the moby's mark and
        // its starts before would have left it)
        const bool backface = static_cast<int16_t>(dt->winding) >= 0;  // (0x00a culls its back faces: its rule learnt, or VU1's)
        // (RAC2_MRP_MOBYS_CULL_CHECK=1, testing: every such chunk handed on to VU1, its rule checked against the run's there)
        static const bool cull_check = std::getenv("RAC2_MRP_MOBYS_CULL_CHECK") != nullptr;
        const std::vector<uint8_t>* rule = backface && moby_direct_backface_on() && !cull_check ? moby_direct_cull(key) : nullptr;
        if (start == 0x00a && ch.kind == kDirectData && (!moby_direct_clip_on() || (backface && rule == nullptr))) {
            if (++g_stats.why[8], m->has_ram_head()) return refuse(10, tadr);  // (part_of_chunk's index blocks seen: VU1's own)
            item.resize(item_before);
            entries = entries_before;
            const uint64_t lk = backface && moby_direct_clip_on() && (moby_direct_backface_on() || cull_check) ? key : 0;  // (to learn its rule from)
            const uint32_t cur[8] = {2, 1, 0, 0, next_part, i, static_cast<uint32_t>(lk), static_cast<uint32_t>(lk >> 32)};
            const size_t at = item.size();
            item.resize(at + 32);
            std::memcpy(item.data() + at, cur, 32);
            ++entries;
            for (const Tag& t : chunk_tags) add_vif(t);
            continue;
        }
        // (a clipping chunk drawn from the chain's vertices: VU1's memory as before, when VU1 drew it -- its positions and colours unpacked
        // there, which a moby after it through VU1 reads for a vertex its part does not send, MobyNativeSlot::kFromMemory)
        const bool clip_data = start == 0x00a && ch.kind == kDirectData;
        if (clip_data && backface) ch.cull = reinterpret_cast<uintptr_t>(rule);
        if (clip_data) {
            if (m->has_ram_head()) return refuse(10, tadr);  // (part_of_chunk's index blocks seen: VU1's own, as before)
            add_vif(chunk_tags[static_cast<size_t>(pos_tag)]);
            add_vif(chunk_tags[static_cast<size_t>(col_tag)]);
        }
        thread_local std::vector<uint32_t> verts;
        verts.clear();
        if (ch.kind == kDirectData || (ch.kind == kDirectPart && !m->skipped)) {
            // its vertices as the chain has them (the skinning's, or the reference's for a shadow mesh): V3-16 positions, V4-8 colours
            ch.nverts = nverts;
            const uint8_t* pp = dma_ptr(pos_at);
            const uint8_t* cp = dma_ptr(col_at);
            verts.resize(size_t{nverts} * 4);
            for (uint32_t v = 0; v < nverts; ++v) {
                int16_t xyz[3];
                std::memcpy(xyz, pp + v * 6, 6);
                verts[v * 4] = static_cast<uint32_t>(static_cast<int32_t>(xyz[0]));
                verts[v * 4 + 1] = static_cast<uint32_t>(static_cast<int32_t>(xyz[1]));
                verts[v * 4 + 2] = static_cast<uint32_t>(static_cast<int32_t>(xyz[2]));
                std::memcpy(&verts[v * 4 + 3], cp + v * 4, 4);
            }
        }
        if (stq) {  // (its s t's: V2-16, signed)
            ch.nstq = nverts;
            const uint8_t* sp = dma_ptr(stq_at);
            const size_t at = verts.size();
            verts.resize(at + (size_t{nverts} * 2 + 3) / 4 * 4);
            for (uint32_t v = 0; v < nverts; ++v) {
                int16_t st[2];
                std::memcpy(st, sp + v * 4, 4);
                verts[at + v * 2] = static_cast<uint32_t>(static_cast<int32_t>(st[0]));
                verts[at + v * 2 + 1] = static_cast<uint32_t>(static_cast<int32_t>(st[1]));
            }
        }
        // its class packet's A+D lists, unpacked into VU1's memory (a chunk handed on to VU1 may read them): addresses, then quadwords
        uint32_t nown = 0;
        for (const ClassSeen::Ad& u : c.ad) nown += u.num;
        if (nown != 0) {
            ch.nown = nown;
            const size_t at = verts.size();
            verts.resize(at + (size_t{nown} + 3) / 4 * 4 + size_t{nown} * 4);
            size_t k = 0;
            for (const ClassSeen::Ad& u : c.ad)
                for (uint32_t q = 0; q < u.num; ++q, ++k) {
                    verts[at + k] = (u.addr + q) & 0x3ff;
                    std::memcpy(&verts[at + (size_t{nown} + 3) / 4 * 4 + k * 4], c.data.data() + u.at + 16 * q, 16);
                }
        }
        add_chunk(ch, adw, verts);
        // (and the VU1 stage's moby cursor after it as VU1's start of it left it: the starts after the moby through VU1 -- the effects the
        // draw lists send through the moby program -- are told by it)
        if (clip_data) {
            const uint32_t cur[8] = {2, 1, 0, 0, next_part, i + 1, 0, 0};
            const size_t at = item.size();
            item.resize(at + 32);
            std::memcpy(item.data() + at, cur, 32);
            ++entries;
        }
    }
    if (in_chain(a)) return refuse(9, tadr, tag_at(a).q);
    if (all && max_direct >= 0 && g_stats.direct >= static_cast<uint64_t>(max_direct)) return tadr;
    if (!all) {
        ++g_stats.unknown;
        if (g_game.keys != nullptr) g_game.keys(tadr, keys);
        return tadr;
    }
    // the item's header: the mark, the entries' count
    const uint64_t mp = reinterpret_cast<uintptr_t>(m.release());
    const uint32_t n = entries;
    std::memcpy(item.data(), &mp, 8);
    std::memcpy(item.data() + 8, &n, 4);
    // (testing, RAC2_MRP_MOBYS_DIRECT_SHADOW=1: the item's records made and kept by the VU1 stage, the moby let through VU1 as before,
    // each of its records compared with the item's)
    static const bool shadow = std::getenv("RAC2_MRP_MOBYS_DIRECT_SHADOW") != nullptr;
    if (shadow) {
        const uint32_t flag = 1;
        std::memcpy(item.data() + 12, &flag, 4);
        g_put(item.data(), static_cast<uint32_t>(item.size() / 16));
        ++g_stats.direct;
        return tadr;
    }
    g_put(item.data(), static_cast<uint32_t>(item.size() / 16));
    if (g_game.taken != nullptr) g_game.taken(tadr);
    ++g_stats.direct;
    g_stats.chunks += nchunks;
    report();
    return a;
}

}  // namespace rac2::mrp
