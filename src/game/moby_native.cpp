// The game's side of the MRP's native mobys (moby_native.h, runtime/mrp/moby_native.h).
//
// Per moby the draw loop drew (its observer, chained after the moby scene's): the chain's range in the packet buffer and the
// ring record. At the record's pose (the pose observer, moby_joints.cpp): the pose (the joints on the scratchpad), the light rows and flat colour,
// and the record's parts, each part's vertex data matched with its class's asset by content and resolved into slots (the VU0
// matrix each slot is skinned with, through the stores of the parts before it: rac1-native's resolve_lod). When the DMA sends
// the chain to VIF1 (rc_gpu.cpp vif1_sink), the moby's mark goes ahead of it.
#include "game/moby_draw.h"
#include "game/moby_native.h"

#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_page_filter.h>
#include <runtime/recomp/rc_kernel.h>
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

const uint8_t* ram(uint32_t a) { return ee_detail::g_ram + (a & 0x1ffffffu); }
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
    }
    std::fprintf(stderr, "[mrp-mobys] the mobys' assets: %zu parts (%zu distinct) from %zu files\n", packets, g_index.size(), g_files.size());
    g_ready.store(true, std::memory_order_release);
}

// the asset's part whose vertex data is the `qwc` quadwords at `vd` (null: none, or the index not built yet)
struct AddrEntry {
    uint32_t qwc = 0;
    uint8_t head[64] = {}, tail[16] = {};
    std::shared_ptr<const mrp::SkinPacket> pk;
    uint64_t index_head = 0;
};
std::unordered_map<uint64_t, uint64_t> g_index_head;  // a decoded part (its content's hash) -> its chunk's index block's hash
// the index block's first three quadwords as VU1 holds them (the VIF list's V4-8 UNPACK, each byte a lane, sign-extended unless
// USN; asset_check.cpp's add_moby_packet), hashed (MobyNativePart::head_hash); 0: none
uint64_t index_head(const std::vector<uint8_t>& vif) {
    for (size_t i = 0; i + 4 <= vif.size();) {
        uint32_t code;
        std::memcpy(&code, vif.data() + i, 4);
        i += 4;
        const uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd < 0x60) continue;
        static const uint8_t kSize[16] = {4, 2, 1, 0, 8, 4, 2, 0, 12, 6, 3, 0, 16, 8, 4, 2};
        const uint32_t num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff;
        const size_t nb = (kSize[cmd & 0xf] * num + 3) / 4 * 4;
        if ((cmd & 0x6f) == 0x6e && i + nb <= vif.size() && num >= 3) {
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

std::shared_ptr<const mrp::SkinPacket> part_of(uint32_t vd, uint32_t qwc, uint64_t* head = nullptr) {
    if (qwc == 0 || !g_ready.load(std::memory_order_acquire)) return nullptr;
    const uint8_t* b = ram(vd);
    const size_t n = size_t{qwc} * 16;
    const size_t nh = std::min<size_t>(64, n);
    auto it = g_by_addr.find(vd);
    if (it != g_by_addr.end() && it->second.qwc == qwc && std::memcmp(it->second.head, b, nh) == 0 && std::memcmp(it->second.tail, b + n - 16, 16) == 0) {
        if (head != nullptr) *head = it->second.index_head;
        return it->second.pk;
    }
    if (g_by_addr.size() > 65536) g_by_addr.clear();
    AddrEntry& e = g_by_addr[vd];
    e.qwc = qwc;
    std::memcpy(e.head, b, nh);
    std::memcpy(e.tail, b + n - 16, 16);
    e.pk.reset();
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
        return nullptr;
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
    e.index_head = g_index_head[h] = index_head(cs[r->second.cls].packets[r->second.packet].vif);
    if (head != nullptr) *head = e.index_head;
    return e.pk = pk;
}

// ---- a record's parts resolved (rac1-native's resolve_lod, Going Commando's records) ----

// one VU0 matrix as the skinning leaves it in VU0's memory: a joint (n 1) or a blend (n 2 / 3), row `row` of store `origin`
struct Vu0Mat {
    uint8_t n = 0, joint[3] = {}, weight[3] = {};
    int origin = -1;
    int8_t row = -1;
};

using Parts = std::vector<std::shared_ptr<const mrp::MobyNativePart>>;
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
        m = ok ? x : Vu0Mat{};
        return ok;
    };
    out.clear();
    for (const auto& pk : pks) {
        if (pk == nullptr) {  // (a part without its asset: what it stores is not known, so neither is what reads it after)
            mem = {};
            cached = {};
            out.push_back(nullptr);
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
                }
            } else {
                const int nw = sv.kind == mrp::SkinKind::TwoWay ? 2 : 3;
                Vu0Mat blend;
                blend.n = static_cast<uint8_t>(nw);
                for (int k = 0; k < nw; ++k) {
                    Vu0Mat m;
                    if (!read(sv.src[k], m) || m.n != 1) {  // (a blend of a blend: not met; counted as not resolved)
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
            if (!cached[ci]) ok = false;  // (a vertex of a record before this one)
            part->slots[s] = cache[ci];
        }
        for (uint32_t s = pk->n_slots - pk->tail; s < pk->n_slots; ++s) part->slots[s].tail = 1;
        part->ok = ok;
        out.push_back(std::move(part));
    }
}

struct RecordKey {
    std::vector<const mrp::SkinPacket*> pks;
    bool operator==(const RecordKey& o) const { return pks == o.pks; }
};
struct RecordKeyHash {
    size_t operator()(const RecordKey& k) const {
        uint64_t h = 0x84222325cbf29ce4ull;
        for (const auto* p : k.pks) h = (h ^ reinterpret_cast<uintptr_t>(p)) * 0x100000001b3ull;
        return static_cast<size_t>(h);
    }
};
std::unordered_map<RecordKey, Parts, RecordKeyHash> g_records;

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
    uint32_t end = 0, ring = 0;
    uint64_t frame = 0, vsync = 0;
    uint64_t marked = 0;  // (the vsync its chain was last sent: a frame the game does not draw sends the one before again -- a
                          // pause's -- and the host's DMA sends a chain at once, within one vsync)
    std::shared_ptr<const mrp::MobyNativeMoby> m;  // (from its skinning; null: none yet)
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
    const uint32_t b = d.chain_begin & 0x1ffffffu, e = d.chain_end & 0x1ffffffu;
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
    en.frame = g_frame;
    en.vsync = rc::kernel_vsyncs();
    g_by_ring.emplace(d.ring, b);
}

mrp::MobyNativeMoby* at(uint32_t a) {
    a &= 0x1ffffffu;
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
    return m;
}

}  // namespace

void moby_native_init() {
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
}

bool moby_native_record_drawable(uint32_t rec) {
    if (mrp::g_moby_native_at != at || !g_ready.load(std::memory_order_acquire)) return false;
    const uint32_t count = rd_<uint16_t>(rec);
    if (count == 0 || count > 255) return false;
    RecordKey key;
    std::vector<std::shared_ptr<const mrp::SkinPacket>> pks;
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t w0 = rd_<uint32_t>(rec + 0xc0 + 8 * k);
        pks.push_back(part_of((w0 & ~0xffu) >> 4, w0 & 0xff));
        if (pks.back() == nullptr) return false;
        key.pks.push_back(pks.back().get());
    }
    auto r = g_records.find(key);
    if (r == g_records.end()) {
        Parts parts;
        resolve(pks, parts);
        r = g_records.emplace(std::move(key), std::move(parts)).first;
    }
    for (const auto& p : r->second)
        if (p == nullptr || !p->ok) return false;
    return true;
}

void moby_native_skipped(uint32_t rec) {
    const auto range = g_by_ring.equal_range(rec);
    for (auto it = range.first; it != range.second; ++it) {
        auto e = g_entries.find(it->second);
        if (e == g_entries.end() || e->second.ring != rec || e->second.m == nullptr) continue;
        auto m = std::make_shared<mrp::MobyNativeMoby>(*e->second.m);
        m->skipped = true;
        e->second.m = std::move(m);
    }
}

void moby_native_begin_frame() {
    if (mrp::g_moby_native_at != at) return;
    ++g_frame;
    g_by_ring.clear();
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
        RecordKey key;
        std::vector<std::shared_ptr<const mrp::SkinPacket>> pks;
        std::vector<uint64_t> heads;
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t w0 = rd_<uint32_t>(rec + 0xc0 + 8 * k);
            // (the chain: the positions' REF tag with its UNPACK V3-16 two quadwords before the colours)
            const uint32_t vp = rd_<uint32_t>(rd_<uint32_t>(rec + 0xc4 + 8 * k) - 0x20 + 12);
            m->sent.push_back(static_cast<uint16_t>(((vp >> 24) & 0x6f) == 0x69 ? (((vp >> 16) & 0xff) != 0 ? (vp >> 16) & 0xff : 256) : 0));
            uint64_t hd = 0;
            pks.push_back(part_of((w0 & ~0xffu) >> 4, w0 & 0xff, &hd));
            heads.push_back(hd);
            key.pks.push_back(pks.back().get());
        }
        auto r = g_records.find(key);
        if (r == g_records.end()) {
            if (g_records.size() > 8192) g_records.clear();
            Parts parts;
            resolve(pks, parts);
            for (size_t k = 0; k < parts.size() && k < heads.size(); ++k)
                if (parts[k] != nullptr) const_cast<mrp::MobyNativePart*>(parts[k].get())->head = heads[k];
            r = g_records.emplace(std::move(key), std::move(parts)).first;
        }
        m->parts = r->second;
        static const bool check = std::getenv("RAC2_MRP_MOBYS_CHECK") != nullptr;
        if (check) check_record(*skin, pks, m->parts);
    }
    for (auto it = range.first; it != range.second; ++it) {
        auto e = g_entries.find(it->second);
        if (e != g_entries.end() && e->second.ring == rec) e->second.m = m;
    }
}

}  // namespace

}  // namespace rac2::game
