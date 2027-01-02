// The game's side of the MRP's native mobys (moby_native.h, runtime/mrp/moby_native.h).
//
// Per moby the draw loop drew (its observer, chained after the moby scene's): the chain's range in the packet buffer and the
// ring record. At the record's pose (the pose observer, moby_joints.cpp): the pose (the joints on the scratchpad), the light rows and flat colour,
// and the record's parts, each part's vertex data matched with its class's asset by content and resolved into slots (the VU0
// matrix each slot is skinned with, through the stores of the parts before it: rac1-native's resolve_lod). When the DMA sends
// the chain to VIF1 (rc_gpu.cpp vif1_sink), the moby's mark goes ahead of it.
#include "game/ovl/moby_draw.h"
#include "game/ovl/moby_native.h"

#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_page_filter.h>
#include <runtime/mem_stats.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/mrp/moby_direct.h>
#include <runtime/mrp/moby_mrp.h>
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/texture_assets.h>
#include <runtime/vu/vu0.h>
#include <formats/mrp_mobys.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace rac2::game {

namespace {

const uint8_t* ram(uint32_t a) { return ee_detail::g_ram + (a & 0x03ffffffu); }
template <class T>
T rd_(uint32_t a) {
    T v;
    std::memcpy(&v, ram(a), sizeof v);
    return v;
}
uint64_t fnv(const uint8_t* b, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h ^ n;
}

// ---- the assets: every part's vertex data, by content ----

struct Ref {
    uint16_t file, cls, packet;
};
std::vector<std::string> g_files;
std::unordered_map<uint64_t, Ref> g_index;
std::atomic<bool> g_ready{false};
std::map<uint16_t, std::vector<formats::MobyClass>> g_loaded;  // (the game's thread only, once the index is built)
std::unordered_map<uint64_t, std::shared_ptr<const mrp::SkinPacket>> g_decoded;  // by the content's hash

void build_index(std::filesystem::path dir) {
    std::vector<std::filesystem::path> paths;
    for (int l = 0; l <= 30; ++l) paths.push_back(dir / ("level" + std::to_string(l)) / "mobys.mrpm");
    for (int k = 0; k < 64; ++k) paths.push_back(dir / "armor" / ("armor" + std::to_string(k) + ".mrpm"));
    paths.push_back(dir / "gadgets" / "gadgets.mrpm");
    size_t packets = 0;
    std::error_code ec;
    // (0.1: solid 60; RAC2_MRP_MOBYS_KEEP, 1 by default) every file's classes kept as read here, on this thread: a part first seen in
    // play once read its whole file on the game's thread (part_of: 1 .. 3 MB parsed, 7 .. 11 ms of it in page faults, level 13 at
    // vsyncs 4,977 and 5,224); 0: read there when first needed, as before
    static const bool keep = [] {
        const char* e = std::getenv("RAC2_MRP_MOBYS_KEEP");
        return e == nullptr || std::atoi(e) != 0;
    }();
    std::map<uint16_t, std::vector<formats::MobyClass>> kept;
    for (const auto& p : paths) {
        if (!std::filesystem::is_regular_file(p, ec)) continue;
        std::vector<formats::MobyClass> cs;
        std::string error;
        if (!formats::read_mobys(p.string(), cs, error)) continue;
        const auto file = static_cast<uint16_t>(g_files.size());
        g_files.push_back(p.string());
        for (size_t c = 0; c < cs.size() && c < 0xffff; ++c)
            for (size_t k = 0; k < cs[c].packets.size() && k < 0xffff; ++k) {
                const auto& v = cs[c].packets[k].vdata;
                if (v.empty()) continue;
                g_index.emplace(fnv(v.data(), v.size()), Ref{file, static_cast<uint16_t>(c), static_cast<uint16_t>(k)});
                ++packets;
            }
        if (keep) kept[file] = std::move(cs);
    }
    g_loaded = std::move(kept);  // (before g_ready: the game's thread reads it only after)
    std::fprintf(stderr, "[mrp-mobys] the mobys' assets: %zu parts (%zu distinct) from %zu files\n", packets, g_index.size(), g_files.size());
    g_ready.store(true, std::memory_order_release);
}

// the asset's part whose vertex data is the `qwc` quadwords at `vd` (null: none, or the index not built yet)
// (RAC2_MRP_MOBYS_WHY=1, testing: why slots are not resolved -- a single joint's read, a blend's, a duplicate -- and the first few)
struct Why {
    uint64_t single = 0, blend = 0, dup = 0, never = 0, partial = 0, blended = 0;
    int said = 0;
} g_why;
bool why_on() {
    static const bool on = [] {
        const bool v = std::getenv("RAC2_MRP_MOBYS_WHY") != nullptr;
        if (v)
            std::atexit([] {
                std::fprintf(stderr, "[mrp-mobys] why not resolved: single %llu, blend %llu, duplicate %llu; the matrix read never stored %llu, stored in part %llu, "
                                     "a blend %llu\n",
                             (unsigned long long)g_why.single, (unsigned long long)g_why.blend, (unsigned long long)g_why.dup, (unsigned long long)g_why.never,
                             (unsigned long long)g_why.partial, (unsigned long long)g_why.blended);
            });
        return v;
    }();
    return on;
}
// (RAC2_MRP_MOBYS_WHY) a part's vertex data not among the assets': the assets' part of its size nearest to it (by bytes differing)
void why_no_asset(const uint8_t* b, size_t n) {
    static std::unordered_map<uint64_t, int> seen;
    const uint64_t h = fnv(b, n);
    if (seen[h]++ != 0 || seen.size() > 40) return;
    size_t best = n + 1, at = 0;
    std::string where;
    for (size_t f = 0; f < g_files.size(); ++f) {
        auto& cs = g_loaded[static_cast<uint16_t>(f)];
        if (cs.empty()) {
            std::string error;
            formats::read_mobys(g_files[f], cs, error);
        }
        for (size_t c = 0; c < cs.size(); ++c)
            for (size_t k = 0; k < cs[c].packets.size(); ++k) {
                const auto& v = cs[c].packets[k].vdata;
                if (v.size() != n) continue;
                size_t d = 0, first = n;
                for (size_t i = 0; i < n; ++i)
                    if (v[i] != b[i]) {
                        ++d;
                        if (first == n) first = i;
                    }
                if (d < best) best = d, at = first, where = g_files[f] + " class " + std::to_string(c) + " part " + std::to_string(k);
            }
    }
    std::fprintf(stderr, "[mrp-mobys] why: a part of %zu quadwords not among the assets; nearest %s, %zu bytes differ from +0x%zx; its head", n / 16, where.c_str(), best, at);
    for (size_t i = 0; i < 32 && i < n; ++i) std::fprintf(stderr, "%s%02x", i % 4 == 0 ? " " : "", b[i]);
    std::fprintf(stderr, "\n");
}

struct AddrEntry {
    uint32_t qwc = 0;
    uint8_t head[64] = {}, tail[16] = {};
    std::shared_ptr<const mrp::SkinPacket> pk;
    uint64_t index_head = 0;
    uint32_t cls = 0;   // (the class packet index_head was read from, 0: the asset's)
    bool ram = false;   // (decoded from EE memory: not among the assets)
    uint64_t full = 0;  // (then its content's hash: such a part may change anywhere)
    std::vector<uint8_t> bytes;  // (fast_records: then its content, compared whole -- memcmp -- in place of the hash each frame)
};
// RAC2_MRP_MOBYS_FAST_RECORDS: 1 (the default) the game thread's bookkeeping of the frame's records cheaper -- a part decoded from EE
// memory checked by its bytes, not hashed every frame; a skipped record's moby marked in place, not copied --; 0 as before
bool fast_records() {
    static const bool on = std::getenv("RAC2_MRP_MOBYS_FAST_RECORDS") == nullptr || std::atoi(std::getenv("RAC2_MRP_MOBYS_FAST_RECORDS")) != 0;
    return on;
}
std::unordered_map<uint64_t, uint64_t> g_index_head;  // a decoded part (its content's hash) -> its chunk's index block's hash
// the index block's first three quadwords as VU1 holds them (the VIF list's V4-8 UNPACK, each byte a lane, sign-extended unless
// USN; asset_check.cpp's add_moby_packet), hashed (MobyNativePart::head_hash); 0: none
uint64_t index_head(const uint8_t* vif, size_t size) {
    for (size_t i = 0; i + 4 <= size;) {
        uint32_t code;
        std::memcpy(&code, vif + i, 4);
        i += 4;
        const uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd < 0x60) continue;
        static const uint8_t kSize[16] = {4, 2, 1, 0, 8, 4, 2, 0, 12, 6, 3, 0, 16, 8, 4, 2};
        const uint32_t num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff;
        const size_t nb = (kSize[cmd & 0xf] * num + 3) / 4 * 4;
        if ((cmd & 0x6f) == 0x6e && i + nb <= size && num >= 3) {
            const bool usn = ((code >> 14) & 1) != 0;
            uint32_t q[12];
            for (int k = 0; k < 12; ++k) {
                const uint8_t v = vif[i + static_cast<size_t>(k)];
                q[k] = usn ? v : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(v)));
            }
            return mrp::MobyNativePart::head_hash(q);
        }
        i += nb;
    }
    return 0;
}
std::unordered_map<uint32_t, AddrEntry> g_by_addr;
uint64_t g_no_asset = 0;

// (the parts not among the assets, decoded from EE memory -- the meshes the game makes or changes itself, level 7's among them --, by
// their content; at most 4096, then all forgotten. RAC2_MRP_MOBYS_RAM=0, testing: such parts left to the records, their records
// skinned on the game's thread)
std::unordered_map<uint64_t, std::shared_ptr<const mrp::SkinPacket>> g_ram_decoded;
bool ram_parts() {
    static const bool on = std::getenv("RAC2_MRP_MOBYS_RAM") == nullptr || std::atoi(std::getenv("RAC2_MRP_MOBYS_RAM")) != 0;
    return on;
}

// the part at `vd` (`qwc` quadwords): its asset's (by content), or decoded from EE memory when it is not among the assets (`from_ram`);
// null when the index is not built yet or the data is not a part. `head`: its chunk's index block's hash, 0 when not known.
std::shared_ptr<const mrp::SkinPacket> part_of(uint32_t vd, uint32_t qwc, uint64_t* head = nullptr, bool* from_ram = nullptr) {
    if (from_ram != nullptr) *from_ram = false;
    if (qwc == 0 || !g_ready.load(std::memory_order_acquire)) return nullptr;
    const uint8_t* b = ram(vd);
    const size_t n = size_t{qwc} * 16;
    const size_t nh = std::min<size_t>(64, n);
    auto it = g_by_addr.find(vd);
    if (it != g_by_addr.end() && it->second.qwc == qwc && std::memcmp(it->second.head, b, nh) == 0 && std::memcmp(it->second.tail, b + n - 16, 16) == 0 &&
        (!it->second.ram ||
         (it->second.bytes.size() == n ? std::memcmp(it->second.bytes.data(), b, n) == 0 : fnv(b, n) == it->second.full))) {
        if (head != nullptr) *head = it->second.index_head;
        if (from_ram != nullptr) *from_ram = it->second.ram;
        return it->second.pk;
    }
    if (g_by_addr.size() > 65536) g_by_addr.clear();
    AddrEntry& e = g_by_addr[vd];
    e.qwc = qwc;
    std::memcpy(e.head, b, nh);
    std::memcpy(e.tail, b + n - 16, 16);
    e.pk.reset();
    e.ram = false;
    e.index_head = 0;
    e.cls = 0;
    e.bytes.clear();
    const uint64_t h = fnv(b, n);
    auto d = g_decoded.find(h);
    if (d != g_decoded.end()) {
        e.index_head = g_index_head[h];
        if (head != nullptr) *head = e.index_head;
        return e.pk = d->second;
    }
    const auto r = g_index.find(h);
    if (r == g_index.end()) {
        ++g_no_asset;
        if (why_on()) why_no_asset(b, n);
        if (!ram_parts()) return nullptr;
        e.ram = true;
        e.full = h;
        if (fast_records()) e.bytes.assign(b, b + n);
        else e.bytes.clear();
        if (from_ram != nullptr) *from_ram = true;
        auto found = g_ram_decoded.find(h);
        if (found != g_ram_decoded.end()) return e.pk = found->second;
        auto pk = std::make_shared<mrp::SkinPacket>();
        if (!mrp::skin_decode(b, qwc, *pk)) return nullptr;
        if (g_ram_decoded.size() > 4096) g_ram_decoded.clear();  // (the records' and the addresses' entries keep theirs alive)
        g_ram_decoded.emplace(h, pk);
        return e.pk = pk;
    }
    auto& cs = g_loaded[r->second.file];
    if (cs.empty()) {
        std::string error;
        if (!formats::read_mobys(g_files[r->second.file], cs, error)) std::fprintf(stderr, "[mrp-mobys] %s\n", error.c_str());
    }
    if (r->second.cls >= cs.size() || r->second.packet >= cs[r->second.cls].packets.size()) return nullptr;
    const auto& v = cs[r->second.cls].packets[r->second.packet].vdata;
    if (v.size() != n || std::memcmp(v.data(), b, n) != 0) return nullptr;  // (a hash's collision)
    auto pk = std::make_shared<mrp::SkinPacket>();
    if (!mrp::skin_decode(v.data(), qwc, *pk)) return nullptr;
    g_decoded.emplace(h, pk);
    const auto& vif = cs[r->second.cls].packets[r->second.packet].vif;
    e.index_head = g_index_head[h] = index_head(vif.data(), vif.size());
    if (head != nullptr) *head = e.index_head;
    return e.pk = pk;
}

// The index block of the chunk drawn, from its class packet (`qwc` quadwords at `cls`, as its chain sends it), for the part at `vd` found
// among the assets: two parts may have the same vertices and other triangles. Notak's mannequin, broken, draws a piece whose vertices are
// its body's part's: with that part's index block its chunk was taken for no part, and drawn from vertices never written (#28)
uint64_t chunk_head(uint32_t vd, uint32_t cls, uint32_t qwc, uint64_t asset) {
    const auto it = g_by_addr.find(vd);
    if (asset == 0 || it == g_by_addr.end() || cls == 0 || qwc == 0 || qwc > 0x400 || cls + 16 * qwc > 0x04000000u) return asset;
    AddrEntry& e = it->second;
    if (e.cls != cls) {
        const uint64_t h = index_head(ram(cls), size_t{qwc} * 16);
        if (h == 0) return asset;
        e.cls = cls;
        e.index_head = h;
    }
    return e.index_head;
}

// ---- a record's parts resolved (rac1-native's resolve_lod, Going Commando's records) ----

// one VU0 matrix as the skinning leaves it in VU0's memory: a joint (n 1) or a blend (n 2 / 3), row `row` of store `origin`
struct Vu0Mat {
    uint8_t n = 0, joint[3] = {}, weight[3] = {};
    int origin = -1;
    int8_t row = -1;
};

using Parts = std::vector<std::shared_ptr<const mrp::MobyNativePart>>;
using PartsPtr = std::shared_ptr<const Parts>;
void resolve(const std::vector<std::shared_ptr<const mrp::SkinPacket>>& pks, Parts& out) {
    std::array<Vu0Mat, 256> mem{};
    int stores = 0;
    std::array<mrp::MobyNativeSlot, 512> cache{};
    std::array<bool, 512> cached{};
    auto store = [&](uint8_t at, const Vu0Mat& m) {
        ++stores;
        for (int r = 0; r < 4; ++r) {
            Vu0Mat& x = mem[static_cast<uint8_t>(at + r)];
            x = m;
            x.origin = stores;
            x.row = static_cast<int8_t>(r);
        }
    };
    auto read = [&](uint8_t at, Vu0Mat& m) {
        const Vu0Mat& x = mem[at];
        bool ok = x.n != 0 && x.row == 0;
        for (int r = 1; r < 4 && ok; ++r) ok = mem[static_cast<uint8_t>(at + r)].origin == x.origin && mem[static_cast<uint8_t>(at + r)].row == r;
        if (!ok && why_on()) ++(x.origin < 0 ? g_why.never : g_why.partial);
        m = ok ? x : Vu0Mat{};
        return ok;
    };
    size_t part_no = 0;
    out.clear();
    for (const auto& pk : pks) {
        if (pk == nullptr) {  // (a part without its asset: what it stores is not known, so neither is what reads it after)
            mem = {};
            cached = {};
            out.push_back(nullptr);
            ++part_no;
            continue;
        }
        auto part = std::make_shared<mrp::MobyNativePart>();
        part->slots.resize(pk->n_slots);
        bool ok = true;
        for (const auto& mt : pk->matrix_transfers) {
            Vu0Mat j;
            j.n = 1;
            j.joint[0] = mt[0];
            store(mt[1], j);
        }
        for (size_t v = 0; v < pk->vertices.size(); ++v) {
            const mrp::SkinVertex& sv = pk->vertices[v];
            mrp::MobyNativeSlot s;
            std::memcpy(s.pos, sv.pos, sizeof s.pos);
            s.normal[0] = sv.normal[0];
            s.normal[1] = sv.normal[1];
            if (sv.kind == mrp::SkinKind::Single || sv.kind == mrp::SkinKind::TwoWay) {
                Vu0Mat j;
                j.n = 1;
                j.joint[0] = sv.joint;
                store(sv.store, j);
            }
            if (sv.kind == mrp::SkinKind::Single) {
                Vu0Mat m;
                if (read(sv.src[0], m)) {
                    s.n = m.n;
                    std::memcpy(s.joint, m.joint, 3);
                    std::memcpy(s.weight, m.weight, 3);
                } else if (why_on()) {
                    ++g_why.single;
                    if (g_why.said++ < 30)
                        std::fprintf(stderr, "[mrp-mobys] why: part %zu of %zu, slot %zu single, src %u: origin %d row %d n %u\n", part_no, pks.size(), v, sv.src[0],
                                     mem[sv.src[0]].origin, mem[sv.src[0]].row, mem[sv.src[0]].n);
                }
            } else {
                const int nw = sv.kind == mrp::SkinKind::TwoWay ? 2 : 3;
                Vu0Mat blend;
                blend.n = static_cast<uint8_t>(nw);
                for (int k = 0; k < nw; ++k) {
                    Vu0Mat m;
                    if (!read(sv.src[k], m) || m.n != 1) {  // (a blend of a blend: not met; counted as not resolved)
                        if (why_on()) {
                            ++g_why.blend;
                            if (m.n > 1) ++g_why.blended;
                            if (g_why.said++ < 30)
                                std::fprintf(stderr, "[mrp-mobys] why: part %zu of %zu, slot %zu blend %d, src[%d] %u: origin %d row %d n %u\n", part_no, pks.size(), v,
                                             nw, k, sv.src[k], mem[sv.src[k]].origin, mem[sv.src[k]].row, mem[sv.src[k]].n);
                        }
                        blend.n = 0;
                        break;
                    }
                    blend.joint[k] = m.joint[0];
                    blend.weight[k] = sv.weight[k];
                }
                s.n = blend.n;
                std::memcpy(s.joint, blend.joint, 3);
                std::memcpy(s.weight, blend.weight, 3);
                store(sv.blend_store, blend.n != 0 ? blend : Vu0Mat{});
            }
            ok = ok && s.n != 0;
            if (v < part->slots.size()) part->slots[v] = s;
            cache[sv.cache_index & 0x1ff] = s;
            cached[sv.cache_index & 0x1ff] = s.n != 0;
        }
        for (size_t d = 0; d < pk->duplicates.size(); ++d) {
            const size_t s = pk->vertices.size() + d;
            if (s >= part->slots.size()) break;
            const uint16_t ci = pk->duplicates[d] & 0x1ff;
            if (!cached[ci]) {  // (a vertex of a record before this one)
                ok = false;
                if (why_on()) ++g_why.dup;
            }
            part->slots[s] = cache[ci];
        }
        for (uint32_t s = pk->n_slots - pk->tail; s < pk->n_slots; ++s) part->slots[s].tail = 1;
        part->ok = ok;
        out.push_back(std::move(part));
        ++part_no;
    }
}

struct RecordKey {
    std::vector<const mrp::SkinPacket*> pks;
    std::vector<uint64_t> heads;  // (their chunks' index blocks)
    bool operator==(const RecordKey& o) const { return pks == o.pks && heads == o.heads; }
};
struct RecordKeyHash {
    size_t operator()(const RecordKey& k) const {
        uint64_t h = 0x84222325cbf29ce4ull;
        for (const auto* p : k.pks) h = (h ^ reinterpret_cast<uintptr_t>(p)) * 0x100000001b3ull;
        for (const uint64_t x : k.heads) h = (h ^ x) * 0x100000001b3ull;
        return static_cast<size_t>(h);
    }
};
// (the value keeps the key's packets alive: a packet decoded from EE memory may be forgotten, and its address reused)
struct RecordValue {
    PartsPtr parts;
    std::vector<std::shared_ptr<const mrp::SkinPacket>> pks;
};
std::unordered_map<RecordKey, RecordValue, RecordKeyHash> g_records;

// (testing, RAC2_MRP_MOBYS_CHECK=1) a record's resolved slots skinned here as the shader does it (this thread's rounding is the
// EE's) against the reference's skin_packet from VU0's memory as it is: per slot the position
struct Check {
    uint64_t records = 0, parts = 0, slots = 0, bad = 0;
    int said = 0;
} g_check;
void check_record(const mrp::MobyNativeSkin& k, const std::vector<std::shared_ptr<const mrp::SkinPacket>>& pks, const Parts& parts) {
    mrp::SkinInput in;
    in.joints = reinterpret_cast<const float(*)[16]>(k.joints.data());
    in.joint_count = static_cast<uint32_t>(k.joints.size() / 16);
    std::memcpy(in.light, k.light, sizeof in.light);
    in.normal_table = reinterpret_cast<const float(*)[2]>(k.normals->data());
    std::memcpy(in.flat, &k.flat, 4);
    static mrp::SkinState st;
    std::memcpy(st.vu0.data(), vu0::global().st.mem.data(), sizeof st.vu0);
    ++g_check.records;
    for (size_t pi = 0; pi < pks.size() && pi < parts.size(); ++pi) {
        if (pks[pi] == nullptr) continue;
        std::vector<std::array<int16_t, 3>> pos;
        std::vector<std::array<uint8_t, 4>> rgba;
        mrp::skin_packet(*pks[pi], in, st, pos, rgba);
        if (parts[pi] == nullptr || !parts[pi]->ok) continue;
        ++g_check.parts;
        const auto& sl = parts[pi]->slots;
        for (size_t s = 0; s < sl.size() && s < pos.size(); ++s) {
            const mrp::MobyNativeSlot& v = sl[s];
            auto row = [&](uint32_t j, int r, int l) { return j < in.joint_count ? in.joints[j][4 * r + l] : 0.0f; };
            float m[16];
            for (int r = 0; r < 4; ++r)
                for (int l = 0; l < 4; ++l) {
                    if (v.n == 1) {
                        m[4 * r + l] = row(v.joint[0], r, l);
                        continue;
                    }
                    float a = row(v.joint[0], r, l) * (static_cast<float>(v.weight[0]) * (1.0f / 4096.0f) * 16.0f);
                    a = a + row(v.joint[1], r, l) * (static_cast<float>(v.weight[1]) * (1.0f / 4096.0f) * 16.0f);
                    if (v.n == 3) a = a + row(v.joint[2], r, l) * (static_cast<float>(v.weight[2]) * (1.0f / 4096.0f) * 16.0f);
                    m[4 * r + l] = a;
                }
            int16_t q[3];
            for (int l = 0; l < 3; ++l) {
                float a = m[0 + l] * static_cast<float>(v.pos[0]);
                a = a + m[4 + l] * static_cast<float>(v.pos[1]);
                a = a + m[8 + l] * static_cast<float>(v.pos[2]);
                q[l] = static_cast<int16_t>(static_cast<int32_t>(a + m[12 + l]));
            }
            ++g_check.slots;
            if (q[0] != pos[s][0] || q[1] != pos[s][1] || q[2] != pos[s][2]) {
                ++g_check.bad;
                if (g_check.said++ < 20)
                    std::fprintf(stderr, "[mrp-mobys] check: part %zu of %zu, slot %zu (of %zu unique), n %u joints %u %u %u: mine %d %d %d, the reference's %d %d %d\n", pi,
                                 pks.size(), s, pks[pi]->vertices.size(), v.n, v.joint[0], v.joint[1], v.joint[2], q[0], q[1], q[2], pos[s][0], pos[s][1], pos[s][2]);
            }
        }
    }
    if ((g_check.records & 0x3fff) == 0)
        std::fprintf(stderr, "[mrp-mobys] check: %llu records, %llu parts resolved, %llu slots, %llu differing\n", static_cast<unsigned long long>(g_check.records),
                     static_cast<unsigned long long>(g_check.parts), static_cast<unsigned long long>(g_check.slots), static_cast<unsigned long long>(g_check.bad));
}

// ---- the frame's mobys, by their chain's addresses ----

struct Entry {
    int o_class = -1;
    uint32_t end = 0, ring = 0;
    uint64_t frame = 0, vsync = 0;
    uint64_t marked = 0;  // (the vsync its chain was last sent: a frame the game does not draw sends the one before again -- a
                          // pause's -- and the host's DMA sends a chain at once, within one vsync)
    std::shared_ptr<const mrp::MobyNativeMoby> m;  // (from its skinning; null: none yet)
    std::vector<uint64_t> keys;  // (moby_direct.h: let through VU1, its parts' keys to learn)
};
std::map<uint32_t, Entry> g_entries;  // by the chain's first address
EePageFilter g_entry_pages;  // (the pages g_entries' chains touch)
// (the entry at() last marked, this vsync: a chain's transfers come one after the other, each asking again; forgotten when the
// entries change)
uint32_t g_marked_first = 0, g_marked_end = 0;
uint64_t g_marked_vs = 0;
std::unordered_multimap<uint32_t, uint32_t> g_by_ring;  // this frame's: ring record -> chain's first address
uint64_t g_frame = 0, g_serial = 0;
MobyDrawObserver g_prev = nullptr;
MobyPoseObserver g_prev_pose = nullptr;
void on_pose(uint32_t rec);
std::shared_ptr<const std::array<float, 512>> g_normals;

void on_draw(const MobyDraw& d) {
    if (g_prev != nullptr) g_prev(d);
    const uint32_t b = d.chain_begin & 0x03ffffffu, e = d.chain_end & 0x03ffffffu;
    if (e <= b) return;
    // (the entries this chain overlaps: a packet buffer's earlier frame)
    auto it = g_entries.lower_bound(b);
    if (it != g_entries.begin() && std::prev(it)->second.end > b) --it;
    while (it != g_entries.end() && it->first < e) it = g_entries.erase(it);
    g_marked_end = 0;
    g_entry_pages.add(b, e);
    Entry& en = g_entries[b];
    en.end = e;
    en.ring = d.ring;
    en.o_class = rd_<uint16_t>(d.moby + 0xaa);
    en.frame = g_frame;
    en.vsync = rc::kernel_vsyncs();
    g_by_ring.emplace(d.ring, b);
}

mrp::MobyNativeMoby* at(uint32_t a) {
    a &= 0x03ffffffu;
    if (!g_entry_pages.maybe(a)) return nullptr;
    const uint64_t vs = rc::kernel_vsyncs() + 1;
    if (a >= g_marked_first && a < g_marked_end && g_marked_vs == vs) return nullptr;
    auto it = g_entries.upper_bound(a);
    if (it == g_entries.begin()) return nullptr;
    --it;
    Entry& e = it->second;
    // (an entry of the frame before the last is not: the same packet buffer's, where this frame's chains are shorter -- a ref of
    // the hero's chain into that buffer's tail found a 9-part moby of two frames before, whose mark took the hero's place, the
    // hero's parts then drawn from records never skinned: a frame's flash of grey parts)
    if (a >= e.end || e.marked == vs || e.vsync + 4 < vs || e.frame + 1 < g_frame) return nullptr;
    e.marked = vs;
    g_marked_first = it->first, g_marked_end = e.end, g_marked_vs = vs;
    auto* m = e.m != nullptr ? new mrp::MobyNativeMoby(*e.m) : new mrp::MobyNativeMoby();
    m->serial = ++g_serial;
    m->direct_keys = std::move(e.keys);
    e.keys.clear();
    return m;
}

// (moby_direct.h, the DMAC's walk) the moby whose chain begins at `tadr`, not marked yet, with its pose: a skipped moby's when every
// part is resolved (drawn natively each), a moby skinned by the game's code's any (its chunks' vertices the chain's)
mrp::MobyNativeMoby* direct_at(uint32_t tadr) {
    const uint32_t a = tadr & 0x03ffffffu;
    if ((tadr & 0x80000000u) != 0 || !g_entry_pages.maybe(a)) return nullptr;
    const auto it = g_entries.find(a);
    if (it == g_entries.end()) return nullptr;
    const Entry& e = it->second;
    const uint64_t vs = rc::kernel_vsyncs() + 1;
    if (e.marked == vs || e.vsync + 4 < vs || e.frame + 1 < g_frame) return nullptr;
    const mrp::MobyNativeMoby* m = e.m.get();
    if (m == nullptr || m->skin == nullptr || m->part_count() == 0 || m->sent.size() != m->part_count()) return nullptr;
    // (a skipped moby's parts drawn natively each: their chain's vertices never written)
    if (m->skipped)
        for (size_t k = 0; k < m->part_count(); ++k)
            if (m->part(k) == nullptr || !m->part(k)->ok) return nullptr;
    auto* c = new mrp::MobyNativeMoby(*m);
    c->serial = ++g_serial;
    c->chain_first = it->first, c->chain_end = e.end;
    return c;
}
void direct_taken(uint32_t tadr) {
    const auto it = g_entries.find(tadr & 0x03ffffffu);
    if (it == g_entries.end()) return;
    it->second.marked = rc::kernel_vsyncs() + 1;
    g_marked_end = 0;
}
void direct_keys(uint32_t tadr, const std::vector<uint64_t>& keys) {
    const auto it = g_entries.find(tadr & 0x03ffffffu);
    if (it != g_entries.end()) it->second.keys = keys;
}

}  // namespace

namespace {
// (RAC2_MEM_STATS, runtime/mem_stats.h)
void mem_tell() {
    std::size_t bytes = mem_of_nodes(g_by_addr);
    for (const auto& [vd, e] : g_by_addr) bytes += mem_of(e.bytes);
    mem_stats_tell("mobys: parts by address", g_by_addr.size(), bytes);
    bytes = mem_of_nodes(g_decoded) + mem_of_nodes(g_index_head);
    for (const auto& [h, pk] : g_decoded) bytes += mrp::skin_packet_bytes(*pk);
    mem_stats_tell("mobys: parts decoded from the assets", g_decoded.size(), bytes);
    bytes = mem_of_nodes(g_ram_decoded);
    for (const auto& [h, pk] : g_ram_decoded) bytes += mrp::skin_packet_bytes(*pk);
    mem_stats_tell("mobys: parts decoded from the game's memory", g_ram_decoded.size(), bytes);
    bytes = mem_of_nodes(g_records);
    for (const auto& [k, r] : g_records) {
        bytes += mem_of(k.pks) + mem_of(k.heads) + mem_of(r.pks) + sizeof(Parts) + mem_of(*r.parts);
        for (const auto& p : *r.parts)
            if (p != nullptr) bytes += sizeof *p + mem_of(p->slots);
    }
    mem_stats_tell("mobys: records' parts resolved", g_records.size(), bytes);
}
}  // namespace

void moby_native_init() {
    mem_stats_caches(mem_tell);
    if (!mrp::moby_native_on()) return;
    const std::filesystem::path dir = mrp::assets_dir();
    if (dir.empty()) {
        std::fprintf(stderr, "[mrp-mobys] no MRP assets: the mobys drawn from the records\n");
        return;
    }
    std::thread(build_index, dir).detach();
    g_prev = g_moby_draw_observer;
    g_moby_draw_observer = on_draw;
    g_prev_pose = g_moby_pose_observer;
    g_moby_pose_observer = on_pose;
    mrp::g_moby_native_at = at;
    if (mrp::moby_direct_on()) {  // (the mobys straight from the chain: mrp/moby_direct.h)
        mrp::MobyDirectGame g;
        g.at = direct_at;
        g.taken = direct_taken;
        g.keys = direct_keys;
        mrp::moby_direct_install_game(g);
    }
}

namespace {

// A record's parts resolved, once a frame by its place in the ring (the skip asks for a record and the one after it, the pose observer
// for each): null when a part has no asset (or the index is not built yet). `drawable`: every part resolved
struct RecordParts {
    uint32_t w0 = 0, count = 0;  // (the record's first part word and part count: the place's content this frame)
    PartsPtr parts;
    bool drawable = false;
    std::vector<std::shared_ptr<const mrp::SkinPacket>> pks;  // (RAC2_MRP_MOBYS_CHECK)
};
std::unordered_map<uint32_t, RecordParts> g_frame_records;

const RecordParts* record_parts(uint32_t rec) {
    if (!g_ready.load(std::memory_order_acquire)) return nullptr;
    const uint32_t count = rd_<uint16_t>(rec);
    if (count == 0 || count > 255) return nullptr;
    const uint32_t w0 = rd_<uint32_t>(rec + 0xc0);
    RecordParts& e = g_frame_records[rec];
    if (e.parts != nullptr && e.count == count && e.w0 == w0) return &e;
    e = RecordParts{};
    e.w0 = w0, e.count = count;
    static const bool check = std::getenv("RAC2_MRP_MOBYS_CHECK") != nullptr;
    thread_local RecordKey key;
    thread_local std::vector<std::shared_ptr<const mrp::SkinPacket>> pks;
    key.pks.clear(), key.heads.clear(), pks.clear();
    // (a record with a shadow mesh: its parts must be told from the shadow's chunks by their index blocks, which a part decoded from EE
    // memory does not have -- such a part is left to its record)
    const bool shadow = rd_<uint32_t>(rec + 0x14) != 0;
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t w = rd_<uint32_t>(rec + 0xc0 + 8 * k);
        uint64_t hd = 0;
        bool from_ram = false;
        const uint32_t vd = (w & ~0xffu) >> 4;
        pks.push_back(part_of(vd, w & 0xff, &hd, &from_ram));
        // (the chain: the positions' tag, the colours' whose next is the class packet's REF)
        const uint32_t ref = rd_<uint32_t>(rd_<uint32_t>(rec + 0xc4 + 8 * k) - 0x20 + 0x14);
        hd = chunk_head(vd, rd_<uint32_t>(ref + 4) & 0x03ffffffu, rd_<uint16_t>(ref), hd);
        if (from_ram && shadow) pks.back() = nullptr;
        key.heads.push_back(hd);
        key.pks.push_back(pks.back().get());
    }
    auto r = g_records.find(key);
    if (r == g_records.end()) {
        if (g_records.size() > 8192) g_records.clear();  // (the frame's entries keep theirs)
        auto parts = std::make_shared<Parts>();
        resolve(pks, *parts);
        for (size_t k = 0; k < parts->size() && k < key.heads.size(); ++k)
            if ((*parts)[k] != nullptr) const_cast<mrp::MobyNativePart*>((*parts)[k].get())->head = key.heads[k];
        r = g_records.emplace(key, RecordValue{std::move(parts), pks}).first;
    }
    e.parts = r->second.parts;
    e.drawable = true;
    for (const auto& p : *e.parts)
        if (p == nullptr || !p->ok) e.drawable = false;
    if (check) e.pks = pks;
    return &e;
}

}  // namespace

bool moby_native_record_drawable(uint32_t rec) {
    if (mrp::g_moby_native_at != at) return false;
    const RecordParts* p = record_parts(rec);
    return p != nullptr && p->drawable;
}

void moby_native_skipped(uint32_t rec) {
    const auto range = g_by_ring.equal_range(rec);
    for (auto it = range.first; it != range.second; ++it) {
        auto e = g_entries.find(it->second);
        if (e == g_entries.end() || e->second.ring != rec || e->second.m == nullptr) continue;
        if (fast_records()) {  // (made by on_pose for this record just now, held by this frame's entries only: the walk and at() copy it)
            const_cast<mrp::MobyNativeMoby*>(e->second.m.get())->skipped = true;
            continue;
        }
        auto m = std::make_shared<mrp::MobyNativeMoby>(*e->second.m);
        m->skipped = true;
        e->second.m = std::move(m);
    }
}

void moby_native_begin_frame() {
    if (mrp::g_moby_native_at != at) return;
    ++g_frame;
    g_by_ring.clear();
    g_frame_records.clear();
    for (auto it = g_entries.begin(); it != g_entries.end();) it = it->second.frame + 2 < g_frame ? g_entries.erase(it) : std::next(it);
    g_marked_end = 0;
    g_entry_pages.clear();
    for (const auto& [first, e] : g_entries) g_entry_pages.add(first, e.end);
}

namespace {

// the pose observer (moby_joints.cpp): record `rec`'s joints just posed on the scratchpad, before its skinning (run or skipped)
void on_pose(uint32_t rec) {
    if (g_prev_pose != nullptr) g_prev_pose(rec);
    if (ee_detail::g_spr == nullptr) return;
    const auto range = g_by_ring.equal_range(rec);
    if (range.first == range.second) return;
    auto m = std::make_shared<mrp::MobyNativeMoby>();
    const uint32_t count = rd_<uint16_t>(rec);
    m->shadow = rd_<uint16_t>(rec + 0x14) | static_cast<uint32_t>(rd_<uint16_t>(rec + 0x16)) << 16;
    // (a record with a shadow mesh, +0x14: its shadow's chunks come between its parts' -- told apart by their index blocks,
    // MobyNativePart::head -- and are drawn from the records, the game's skinning running for those records with the skip too)
    // (the reference stops at 64 parts: level 22's boss has 67, skinned by the game's code)
    if (count != 0 && count <= 255) {
        auto skin = std::make_shared<mrp::MobyNativeSkin>();
        for (auto it = range.first; it != range.second; ++it) {
            const auto e = g_entries.find(it->second);
            if (e != g_entries.end() && e->second.ring == rec) {
                skin->o_class = e->second.o_class;
                break;
            }
        }
        const uint32_t joints = std::min<uint32_t>(std::max<uint32_t>(1, rd_<uint16_t>(rec + 0x10)), 0x3800 / 0x40);
        skin->joints.resize(size_t{joints} * 16);
        std::memcpy(skin->joints.data(), ee_detail::g_spr, size_t{joints} * 0x40);
        std::memcpy(skin->light, ram(rec + 0x40), sizeof skin->light);
        skin->flat = rd_<uint32_t>(rec + 0xac);
        if (g_normals == nullptr || std::memcmp(g_normals->data(), ee_detail::g_spr + 0x3800, 0x800) != 0) {
            auto n = std::make_shared<std::array<float, 512>>();
            std::memcpy(n->data(), ee_detail::g_spr + 0x3800, 0x800);
            g_normals = n;
        }
        skin->normals = g_normals;
        m->skin = skin;
        m->sent.reserve(count);
        m->part_tags.reserve(count);
        for (uint32_t k = 0; k < count; ++k) {
            // (the chain: the positions' REF tag with its UNPACK V3-16 two quadwords before the colours)
            const uint32_t vp = rd_<uint32_t>(rd_<uint32_t>(rec + 0xc4 + 8 * k) - 0x20 + 12);
            m->sent.push_back(static_cast<uint16_t>(((vp >> 24) & 0x6f) == 0x69 ? (((vp >> 16) & 0xff) != 0 ? (vp >> 16) & 0xff : 256) : 0));
            m->part_tags.push_back(rd_<uint32_t>(rec + 0xc4 + 8 * k) - 0x20);
        }
        const RecordParts* rp = record_parts(rec);
        m->parts = rp != nullptr ? rp->parts : std::make_shared<Parts>(count);  // (the index not built yet: each part drawn from its record)
        static const bool check = std::getenv("RAC2_MRP_MOBYS_CHECK") != nullptr;
        if (check && rp != nullptr) check_record(*skin, rp->pks, *m->parts);
    }
    for (auto it = range.first; it != range.second; ++it) {
        auto e = g_entries.find(it->second);
        if (e != g_entries.end() && e->second.ring == rec) e->second.m = m;
    }
}

}  // namespace

}  // namespace rac2::game
