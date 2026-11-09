#include <runtime/mrp/moby_direct.h>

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
    return ee_detail::g_ram + (a & 0x01fffff0u);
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
};
std::unordered_map<uint64_t, ClassSeen> g_classes;  // (the game's thread) by address and size
const ClassSeen& class_of(uint32_t addr, uint32_t qwc) {
    ClassSeen& e = g_classes[static_cast<uint64_t>(addr) << 16 | qwc];
    const uint8_t* p = dma_ptr(addr);
    const size_t n = size_t{qwc} * 16;
    if (e.key != 0 && e.data.size() == n && std::memcmp(e.data.data(), p, n) == 0) return e;
    e.data.assign(p, p + n);
    e.ad.clear();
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
    uint64_t why[8] = {};  // (testing: the shapes refused, by reason)
} g_stats;
// (testing, RAC2_MRP_MOBYS_DIRECT_WHY=1) a refused shape's reason, counted; the first codes of each kind printed
uint32_t refuse(int why, uint32_t tadr, const uint32_t* q = nullptr) {
    ++g_stats.shape;
    ++g_stats.why[why];
    static const bool dbg = std::getenv("RAC2_MRP_MOBYS_DIRECT_WHY") != nullptr;
    static int said[8] = {};
    if (dbg && q != nullptr && said[why]++ < 6) std::fprintf(stderr, "[moby-direct] refused (%d): tag %08x %08x codes %08x %08x\n", why, q[0], q[1], q[2], q[3]);
    return tadr;
}
void report(bool at_exit = false) {
    const uint64_t n = g_stats.direct;
    if (at_exit) {
        std::fprintf(stderr, "[moby-direct] shapes refused:");
        for (int k = 0; k < 8; ++k) std::fprintf(stderr, " %d:%llu", k, static_cast<unsigned long long>(g_stats.why[k]));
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
    for (size_t i = 0; i < ad_at.size(); i += 2 + ad_at[i + 1]) {
        const uint32_t q = ad_at[i], c = ad_at[i + 2];
        if (q * 16 + 16 <= copy.skel.size()) std::memcpy(copy.skel.data() + q * 16, &w[4 * c], 8);
    }
    const TieTemplate* t = moby_intern(std::move(copy));
    if (variants.size() > 64) variants.clear();
    variants.emplace_back(std::move(key), t);
    return t;
}

bool moby_direct_on() {
    static const bool on = std::getenv("RAC2_MRP_MOBYS_DIRECT") == nullptr || std::atoi(std::getenv("RAC2_MRP_MOBYS_DIRECT")) != 0;
    return on;
}

void moby_direct_install_game(const MobyDirectGame& g) { g_game = g; }
void moby_direct_install_put(void (*put)(const void* item, uint32_t qwc)) { g_put = put; }

void moby_direct_learn(uint64_t key, std::shared_ptr<const MobyDirectTemplate> t) {
    if (key == 0 || t == nullptr) return;
    std::lock_guard<std::mutex> lock(g_known_mu);
    g_known.emplace(key, std::move(t));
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
    thread_local std::vector<MobyDirectChunk> chunks;
    thread_local std::vector<uint64_t> keys;
    chunks.assign(parts, MobyDirectChunk{});
    keys.assign(parts, 0);
    // the item's entries after its header: per entry a quadword (its kind -- 0 a chunk, 1 VIF codes and data handed on --, its
    // quadwords), then those: a chunk (MobyDirectChunk), or the tag's quadword (its two codes) and its data
    thread_local std::vector<uint8_t> item;
    item.assign(16, 0);
    uint32_t entries = 0;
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
    auto add_chunk = [&](const MobyDirectChunk& ch, const std::vector<uint32_t>& ad) {
        const uint32_t h[4] = {0, static_cast<uint32_t>(sizeof(MobyDirectChunk) / 16 + ad.size() / 4), 0, 0};
        const size_t at = item.size();
        item.resize(at + 16 + sizeof ch + ad.size() * 4);
        std::memcpy(item.data() + at, h, 16);
        std::memcpy(item.data() + at + 16, &ch, sizeof ch);
        if (!ad.empty()) std::memcpy(item.data() + at + 16 + sizeof ch, ad.data(), ad.size() * 4);
        ++entries;
    };
    // (per half of the VIF's double buffer, relative to the moby's first chunk: the rows its last CNT unpacked there, the A+D lists its
    // class packets unpacked there)
    const uint32_t* rows[2] = {nullptr, nullptr};
    thread_local Half halves[2];
    halves[0].q.clear(), halves[1].q.clear();
    bool all = true;
    uint32_t a = tadr;
    for (size_t i = 0; i < parts; ++i) {
        const int half = static_cast<int>(i & 1);
        uint32_t nverts = 0, cls = 0, cls_qwc = 0, start = 0;
        bool pos = false, col = false;
        for (int n = 0; n < 12 && start == 0; ++n) {
            const Tag t = tag_at(a);
            const uint32_t c2 = t.q[2], c3 = t.q[3], id = t.id();
            if ((t.q[0] & 0x80000000u) != 0 || (id != 1 && id != 2 && id != 3)) return refuse(0, tadr, t.q);  // (IRQ: the DMAC stops there)
            if (c2 == 0x01000404u && c3 == 0x6c048129u && id == 1 && t.qwc() == 4) {
                rows[half] = reinterpret_cast<const uint32_t*>(dma_ptr(t.data()));
            } else if (c2 == 0 && (c3 & 0xff00ffffu) == 0x69008000u) {  // (the positions: UNPACK V3-16 at 0)
                if (i >= m->part_tags.size() || (t.at & 0x1ffffff0u) != (m->part_tags[i] & 0x1ffffff0u)) return refuse(1, tadr, t.q);
                nverts = (c3 >> 16) & 0xff;
                pos = true;
            } else if (c2 == 0 && (c3 & 0xff00ffffu) == 0x6e00c061u && ((c3 >> 16) & 0xff) == nverts) {  // (the colours: V4-8 at 0x61)
                col = true;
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
        if (start == 0 || !pos || !col || cls == 0 || rows[half] == nullptr) return refuse(start == 0 ? 4 : rows[half] == nullptr ? 5 : 6, tadr);
        const ClassSeen& c = class_of(cls, cls_qwc);
        if (c.key == 0) return refuse(6, tadr);
        Half& hf = halves[half];
        for (const ClassSeen::Ad& u : c.ad)
            for (uint32_t q = 0; q < u.num; ++q) hf.put((u.addr + q) & 0x3ff, c.data.data() + u.at + 16 * q);
        // the chunk's key: its class packet's shape, its half's A+D lists' shape, its start
        const uint64_t key = mix(mix(mix(0x452821e638d01377ull, c.key), hf.shape()), start);
        keys[i] = key;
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
        if (dt == nullptr || !ad_ok || dt->max_vert > nverts || (i < m->sent.size() && dt->max_vert > m->sent[i])) {
            ++g_stats.why[dt == nullptr ? 4 : !ad_ok ? 5 : 6];  // (testing: a chunk not taken -- its key, its A+D list, its vertices)
            all = false;
            continue;
        }
        MobyDirectChunk& ch = chunks[i];
        ch.t = reinterpret_cast<uintptr_t>(dt);
        ch.start = start;
        ch.part = static_cast<uint32_t>(i);
        std::memcpy(ch.rows, rows[half], sizeof ch.rows);
        ch.nad = dt->ad ? dt->nad : 0;
        add_chunk(ch, adw);
    }
    // (after the last part's start, within the moby's chain: tags that leave VU1 as it was)
    for (int n = 0; n < 8 && (a & 0x1ffffff0u) >= m->chain_first && (a & 0x1ffffff0u) < m->chain_end; ++n) {
        const Tag t = tag_at(a);
        if (!passthrough(t) || (t.q[0] & 0x80000000u) != 0) break;
        if (t.qwc() != 0) add_vif(t);
        a = t.next();
    }
    // (the moby's chain ends after its last part's start: chunks after it -- a second pass, an effect's -- read what the parts' left in
    // VU1's memory)
    if ((a & 0x1ffffff0u) >= m->chain_first && (a & 0x1ffffff0u) < m->chain_end) return refuse(7, tadr, tag_at(a).q);
    if (all && max_direct >= 0 && g_stats.direct >= static_cast<uint64_t>(max_direct)) return tadr;
    if (!all) {
        ++g_stats.unknown;
        static const bool why = std::getenv("RAC2_MRP_MOBYS_DIRECT_WHY") != nullptr;
        if (why) {
            static std::unordered_map<uint64_t, uint64_t> seen;
            static const bool once = (std::atexit([] {
                                          uint64_t once_ = 0;
                                          for (const auto& [k, n] : seen) once_ += n == 1;
                                          std::fprintf(stderr, "[moby-direct] unknown keys: %zu distinct, %llu met once\n", seen.size(), (unsigned long long)once_);
                                      }),
                                      true);
            (void)once;
            for (size_t i = 0; i < parts; ++i)
                if (chunks[i].t == 0) ++seen[keys[i]];
        }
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
    g_stats.chunks += parts;
    report();
    return a;
}

}  // namespace rac2::mrp
