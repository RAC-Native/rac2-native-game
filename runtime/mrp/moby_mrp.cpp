// See moby_mrp.h. skin_packet is rac1-native's (src/formats/moby_mrp.cpp), its arithmetic plain floats: it runs on the
// game's thread, whose rounding is the EE's (toward zero), as the VU0 program's port does there.
#include <runtime/mrp/moby_mrp.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::mrp {

namespace {
template <class T>
T rd(const uint8_t* b, size_t at) {
    T v;
    std::memcpy(&v, b + at, sizeof v);
    return v;
}
}  // namespace

bool skin_decode(const uint8_t* vd, uint32_t qwc, SkinPacket& p) {
    p = SkinPacket{};
    const size_t size = static_cast<size_t>(qwc) * 16;
    if (size < 16) return false;
    const uint32_t n_mt = rd<uint16_t>(vd, 0), n2 = rd<uint16_t>(vd, 2), n3 = rd<uint16_t>(vd, 4), n1 = rd<uint16_t>(vd, 6);
    const uint32_t ndup = rd<uint16_t>(vd, 8), ntr = rd<uint16_t>(vd, 10), vto = rd<uint16_t>(vd, 12);
    const uint32_t n = n2 + n3 + n1;
    if (n + ndup != ntr || ntr > 512 || vto + 16 * static_cast<size_t>(n) > size) return false;
    p.n_slots = ntr;
    p.tail = std::min<uint32_t>(rd<uint16_t>(vd, 14), ntr);
    for (uint32_t m = 0; m < n_mt; ++m) p.matrix_transfers.push_back({vd[0x10 + 2 * m], vd[0x11 + 2 * m]});
    const size_t dup_at = 0x10 + ((2 * n_mt + 6) & ~7u);
    if (dup_at + 2 * static_cast<size_t>(ndup) > size) return false;
    for (uint32_t d = 0; d < ndup; ++d) p.duplicates.push_back(static_cast<uint16_t>(rd<uint16_t>(vd, dup_at + 2 * d) >> 7));
    p.vertices.resize(n);
    for (uint32_t v = 0; v < n; ++v) {
        SkinVertex& sv = p.vertices[v];
        const size_t r = vto + 16 * static_cast<size_t>(v);
        const uint8_t* b = vd + r;
        const uint16_t h = rd<uint16_t>(vd, r);
        sv.joint = static_cast<uint8_t>(h >> 9);
        if (v < n2) {
            sv.kind = SkinKind::TwoWay;
            sv.src[0] = b[2], sv.src[1] = b[3];
            sv.weight[0] = b[4], sv.weight[1] = b[5];
            sv.store = b[6], sv.blend_store = b[7];
        } else if (v < n2 + n3) {
            sv.kind = SkinKind::ThreeWay;
            sv.src[0] = b[2], sv.src[1] = b[3], sv.src[2] = static_cast<uint8_t>((h >> 8) & 0xfe);
            sv.weight[0] = b[4], sv.weight[1] = b[5], sv.weight[2] = b[6];
            sv.blend_store = b[7];
        } else {
            sv.kind = SkinKind::Single;
            sv.src[0] = b[2], sv.store = b[3];
        }
        sv.normal[0] = b[8], sv.normal[1] = b[9];
        for (int a = 0; a < 3; ++a) sv.pos[a] = rd<int16_t>(vd, r + 10 + 2 * static_cast<size_t>(a));
        // the cache index: the low 9 bits of the record 7 places later (the skinning's pipeline)
        if (v + 7 < n) sv.cache_index = static_cast<uint16_t>(rd<uint16_t>(vd, vto + 16 * (static_cast<size_t>(v) + 7)) & 0x1ff);
    }
    if (n > 0) {
        // the tail (rac1-native's 0x1ef184): the quadwords after the records; the first ones hold an index in their first
        // halfword like a record, the last one six in its halfwords 2..7
        const int ep = static_cast<int>((size - vto) / 16) - static_cast<int>(n);
        const int first = std::max(7 - static_cast<int>(n), 0);
        size_t q = vto + 16 * static_cast<size_t>(n) + 16 * static_cast<size_t>(first);
        for (int k = first; k < ep && q + 2 <= size; ++k, q += 16) {
            const int dest = static_cast<int>(n) + k - 7;
            if (dest >= 0 && dest < static_cast<int>(n)) p.vertices[static_cast<size_t>(dest)].cache_index = static_cast<uint16_t>(rd<uint16_t>(vd, q) & 0x1ff);
        }
        if (ep > 0) {
            const size_t last = vto + 16 * (static_cast<size_t>(n) + static_cast<size_t>(ep) - 1);
            const int start = std::max(7 - static_cast<int>(n) - ep, 0);
            for (int k = start; k < 6 && last + 4 + 2 * static_cast<size_t>(k) + 2 <= size; ++k) {
                const int dest = static_cast<int>(n) + ep + k - 7;
                if (dest >= 0 && dest < static_cast<int>(n))
                    p.vertices[static_cast<size_t>(dest)].cache_index = static_cast<uint16_t>(rd<uint16_t>(vd, last + 4 + 2 * static_cast<size_t>(k)) & 0x1ff);
            }
        }
    }
    return true;
}

void skin_packet(const SkinPacket& p, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 3>>& pos,
                 std::vector<std::array<uint8_t, 4>>& rgba) {
    auto store = [&](uint8_t at, const float* rows) {
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) st.vu0[static_cast<uint8_t>(at + r)][static_cast<size_t>(l)] = rows[4 * r + l];
        for (int r = 0; r < 4; ++r) st.written[static_cast<uint8_t>(at + r)] = true;
    };
    auto joint = [&](uint32_t j) -> const float* {
        static const float zero[16] = {};
        return j < in.joint_count ? in.joints[j] : zero;
    };
    for (const auto& mt : p.matrix_transfers) store(mt[1], joint(mt[0]));
    pos.assign(p.n_slots, {0, 0, 0});
    rgba.assign(p.n_slots, {0, 0, 0, 0});
    for (size_t v = 0; v < p.vertices.size(); ++v) {
        const SkinVertex& sv = p.vertices[v];
        float m[16];
        auto row = [&](uint8_t at, int r, int l) { return st.vu0[static_cast<uint8_t>(at + r)][static_cast<size_t>(l)]; };
        if (sv.kind == SkinKind::Single) {
            store(sv.store, joint(sv.joint));
            for (int r = 0; r < 4; ++r)
                for (int l = 0; l < 4; ++l) m[4 * r + l] = row(sv.src[0], r, l);
        } else {
            if (sv.kind == SkinKind::TwoWay) store(sv.store, joint(sv.joint));
            const int nw = sv.kind == SkinKind::TwoWay ? 2 : 3;
            float w[3];
            for (int k = 0; k < nw; ++k) w[k] = static_cast<float>(sv.weight[k]) * (1.0f / 4096.0f) * 16.0f;
            for (int r = 0; r < 4; ++r)
                for (int l = 0; l < 4; ++l) {
                    float a = row(sv.src[0], r, l) * w[0];
                    a = a + row(sv.src[1], r, l) * w[1];
                    if (nw == 3) a = a + row(sv.src[2], r, l) * w[2];
                    m[4 * r + l] = a;
                }
            store(sv.blend_store, m);
        }
        // the position: rows 0..2 by x, y, z plus row 3, truncated to integers
        float o[3];
        for (int l = 0; l < 3; ++l) {
            float a = m[0 + l] * static_cast<float>(sv.pos[0]);
            a = a + m[4 + l] * static_cast<float>(sv.pos[1]);
            a = a + m[8 + l] * static_cast<float>(sv.pos[2]);
            o[l] = a + m[12 + l];
        }
        std::array<int16_t, 3> q{};
        for (int l = 0; l < 3; ++l) q[static_cast<size_t>(l)] = static_cast<int16_t>(static_cast<int32_t>(o[l]));
        pos[v] = q;
        // the lighting (rac1-native's: the normal from the table by the matrix's rows 0..2; per light d = L . n',
        // max(d, d * -|row 6|); rows 3..5 weighted by them, over |n'|, plus row 7; the float's low halfword (x 128), times
        // the vertex colour -- none in Going Commando's data: 0x80 -- saturated, >> 7)
        {
            static const float zero2[2] = {0.0f, 0.0f};
            const float* ta = in.normal_table != nullptr ? in.normal_table[sv.normal[0]] : zero2;
            const float* te = in.normal_table != nullptr ? in.normal_table[sv.normal[1]] : zero2;
            const float nx = ta[0] * te[0], ny = ta[1] * te[0], nw = te[1];
            float n[4];
            for (int l = 0; l < 4; ++l) {
                float a = m[0 + l] * nx;
                a = a + m[4 + l] * ny;
                n[l] = a + m[8 + l] * nw;
            }
            float len2 = n[0] * n[0] + n[1] * n[1];
            len2 = len2 + n[2] * n[2];
            const float qn = len2 > 0.0f ? 1.0f / std::sqrt(len2) : 3.4028235e38f;
            float d[4], c[4];
            for (int l = 0; l < 4; ++l) {
                float a = in.light[0][l] * n[0];
                a = a + in.light[1][l] * n[1];
                d[l] = a + in.light[2][l] * n[2];
                const float k = -std::fabs(in.light[6][l]);
                d[l] = std::max(d[l], d[l] * k);
            }
            for (int l = 0; l < 4; ++l) {
                float a = in.light[3][l] * d[0];
                a = a + in.light[4][l] * d[1];
                a = a + in.light[5][l] * d[2];
                c[l] = (a == 0.0f ? 0.0f : a * qn) + in.light[7][l] * 1.0f;
            }
            std::array<uint8_t, 4> out{};
            for (int l = 0; l < 4; ++l) {
                uint32_t bits;
                std::memcpy(&bits, &c[l], 4);
                const int32_t h = static_cast<int16_t>(bits & 0xffff);
                int32_t pr = h * 0x80;
                pr = std::clamp(pr, -32768, 32767);
                out[static_cast<size_t>(l)] = static_cast<uint8_t>((pr >> 7) & 0xff);
            }
            rgba[v] = out;
        }
        st.cache_pos[sv.cache_index] = q;
        st.cache_rgba[sv.cache_index] = rgba[v];
    }
    for (size_t d = 0; d < p.duplicates.size(); ++d) {
        const size_t s = p.vertices.size() + d;
        if (s >= pos.size()) break;
        pos[s] = st.cache_pos[p.duplicates[d] & 0x1ff];
        rgba[s] = st.cache_rgba[p.duplicates[d] & 0x1ff];
    }
    // the tail: the EE fills the last colours with the record's flat one (Going Commando's; rac1's data had none)
    for (uint32_t s = p.n_slots - p.tail; s < p.n_slots; ++s) std::memcpy(rgba[s].data(), in.flat, 4);
}

// ---- The check (RAC2_MRP_MOBY=2) ----

MobyPartHook g_moby_part_hook = nullptr;

int moby_mode() {
    // (the MRP's frame, RAC2_RENDERER=mrp: 1 by default -- the reference's skinning, proved the same as the game's, cheaper
    // than the EE and VU0's emulation: the game's code 18 -> 14.5 ms a vsync on level 1)
    static const int mode = std::getenv("RAC2_MRP_MOBY") != nullptr ? std::atoi(std::getenv("RAC2_MRP_MOBY"))
                            : (std::getenv("RAC2_RENDERER") != nullptr && std::strcmp(std::getenv("RAC2_RENDERER"), "mrp") == 0) ? 1 : 0;
    return mode;
}

namespace {

struct Pending {
    bool on = false;
    uint32_t rec = 0;
    uint32_t joints = 0;
    std::vector<float> joint_rows;  // 16 a joint
    float normals[256][2] = {};
    std::array<std::array<float, 4>, 256> vu0{};
};
Pending g_pending;
SkinState g_state;  // (its vertex cache kept from record to record, as the game's)

struct Counts {
    uint64_t records = 0, parts = 0, parts_skipped = 0, slots = 0, pos_same = 0, pos_diff = 0, dup_pos_diff = 0, col_same = 0, col_diff = 0;
};
Counts g_n;
int g_printed = 0;

const uint8_t* ram(uint32_t a) { return ee_detail::g_ram + (a & 0x1ffffff); }

}  // namespace

void moby_pose(uint32_t rec) {
    if (moby_mode() != 2 || ee_detail::g_spr == nullptr) return;
    Pending& p = g_pending;
    p.on = true;
    p.rec = rec;
    p.joints = std::max<uint32_t>(1, rd<uint16_t>(ram(rec), 0x10));
    p.joints = std::min<uint32_t>(p.joints, 0x3800 / 0x40);
    p.joint_rows.resize(static_cast<size_t>(p.joints) * 16);
    std::memcpy(p.joint_rows.data(), ee_detail::g_spr, static_cast<size_t>(p.joints) * 0x40);
    std::memcpy(p.normals, ee_detail::g_spr + 0x3800, sizeof p.normals);
    std::memcpy(p.vu0.data(), vu0::global().st.mem.data(), sizeof p.vu0);
}

void moby_skinned() {
    Pending& p = g_pending;
    if (!p.on) return;
    p.on = false;
    const uint8_t* r = ram(p.rec);
    const uint32_t count = rd<uint16_t>(r, 0);
    SkinInput in;
    in.joints = reinterpret_cast<const float(*)[16]>(p.joint_rows.data());
    in.joint_count = p.joints;
    std::memcpy(in.light, r + 0x40, sizeof in.light);
    in.normal_table = p.normals;
    std::memcpy(in.flat, r + 0xac, 4);
    g_state.vu0 = p.vu0;
    ++g_n.records;
    for (uint32_t k = 0; k < count && k < 64; ++k) {
        const uint32_t w0 = rd<uint32_t>(r, 0xc0 + 8 * k), w1 = rd<uint32_t>(r, 0xc4 + 8 * k);
        const uint32_t vd = (w0 & ~0xffu) >> 4, qwc = w0 & 0xff;
        // the chain: a REF tag with UNPACK V3-16 (the positions) two quadwords before the colours, NEXT with UNPACK V4-8
        const uint8_t* tag_pos = ram(w1 - 0x20);
        const uint8_t* tag_col = ram(w1 - 0x10);
        const uint32_t vp = rd<uint32_t>(tag_pos, 12), vc = rd<uint32_t>(tag_col, 12);
        SkinPacket pk;
        if ((vp >> 24 & 0x6f) != 0x69 || (vc >> 24 & 0x6f) != 0x6e || !skin_decode(ram(vd), qwc, pk)) {
            ++g_n.parts_skipped;
            continue;
        }
        const uint32_t n = std::min<uint32_t>(pk.n_slots, (vp >> 16) & 0xff);
        std::vector<std::array<int16_t, 3>> pos;
        std::vector<std::array<uint8_t, 4>> rgba;
        skin_packet(pk, in, g_state, pos, rgba);
        ++g_n.parts;
        const uint8_t* cp = ram(rd<uint32_t>(tag_pos, 4));
        const uint8_t* cc = ram(w1);
        for (uint32_t s = 0; s < n; ++s) {
            int16_t got[3];
            std::memcpy(got, cp + 6 * static_cast<size_t>(s), 6);
            const bool same = got[0] == pos[s][0] && got[1] == pos[s][1] && got[2] == pos[s][2];
            ++g_n.slots;
            if (same) ++g_n.pos_same;
            else if (s >= pk.vertices.size()) ++g_n.dup_pos_diff;
            else {
                ++g_n.pos_diff;
                if (g_printed++ < 10)
                    std::fprintf(stderr, "[mrp-moby] record %08x part %u slot %u (of %u, %zu unique): mine %d %d %d, the game's %d %d %d\n", p.rec, k, s, n,
                                 pk.vertices.size(), pos[s][0], pos[s][1], pos[s][2], got[0], got[1], got[2]);
            }
            uint8_t col[4];
            std::memcpy(col, cc + 4 * static_cast<size_t>(s), 4);
            if (std::memcmp(col, rgba[s].data(), 4) == 0) {
                ++g_n.col_same;
            } else {
                ++g_n.col_diff;
                static int shown = 0;
                if (shown < 12 && s == 0)
                    std::fprintf(stderr, "[mrp-moby]   part %u: tail %u, slots %u, unique %zu, rec+0xac %08x\n", k, rd<uint16_t>(ram(vd), 14), pk.n_slots,
                                 pk.vertices.size(), rd<uint32_t>(r, 0xac));
                if (shown++ < 12)
                    std::fprintf(stderr, "[mrp-moby] record %08x part %u slot %u (%s): colour mine %02x %02x %02x %02x, the game's %02x %02x %02x %02x\n", p.rec, k, s,
                                 s < pk.vertices.size() ? "unique" : "duplicate", rgba[s][0], rgba[s][1], rgba[s][2], rgba[s][3], col[0], col[1], col[2], col[3]);
            }
        }
    }
}

// ---- The reference in place of the game's skinning (modes 1, 3) ----

namespace {

uint8_t* ram_w(uint32_t a) { return ee_detail::g_ram + (a & 0x1ffffff); }

// a record's skinning by the reference: per part its chain's positions and colours (where the game's skinning writes them),
// VU0's matrices after it, the next record; false when the reference does not do it
struct RecordResult {
    std::vector<uint32_t> pos_at, col_at;  // per part: where the positions (s16 x3) and the colours (RGBA) go
    std::vector<std::vector<std::array<int16_t, 3>>> pos;
    std::vector<std::vector<std::array<uint8_t, 4>>> rgba;
    std::array<std::array<float, 4>, 256> vu0{};
    std::array<bool, 256> written{};
    uint32_t next = 0;
    bool shadow = false;  // a shadow mesh (+0x14): its parts worked out (the vertex cache kept up), the record left to the game's skinning
};
SkinState g_live;  // (modes 1 and 3: its vertex cache kept from record to record, as the game's)

bool skin_record(uint32_t rec, RecordResult& out) {
    const uint8_t* r = ram(rec);
    const uint32_t count = rd<uint16_t>(r, 0);
    if (count == 0 || count > 64 || ee_detail::g_spr == nullptr) return false;
    out.shadow = rd<uint16_t>(r, 0x14) != 0;
    const uint32_t joints = std::min<uint32_t>(std::max<uint32_t>(1, rd<uint16_t>(r, 0x10)), 0x3800 / 0x40);
    SkinInput in;
    in.joints = reinterpret_cast<const float(*)[16]>(ee_detail::g_spr);
    in.joint_count = joints;
    std::memcpy(in.light, r + 0x40, sizeof in.light);
    in.normal_table = reinterpret_cast<const float(*)[2]>(ee_detail::g_spr + 0x3800);
    std::memcpy(in.flat, r + 0xac, 4);
    out.pos_at.clear(), out.col_at.clear(), out.pos.clear(), out.rgba.clear();
    // the parts first, all decoded (none written before the record is known to be one the reference does)
    thread_local std::vector<SkinPacket> packets;
    packets.resize(count);
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t w0 = rd<uint32_t>(r, 0xc0 + 8 * k), w1 = rd<uint32_t>(r, 0xc4 + 8 * k);
        const uint8_t* tag_pos = ram(w1 - 0x20);
        const uint8_t* tag_col = ram(w1 - 0x10);
        const uint32_t vp = rd<uint32_t>(tag_pos, 12), vc = rd<uint32_t>(tag_col, 12);
        if ((vp >> 24 & 0x6f) != 0x69 || (vc >> 24 & 0x6f) != 0x6e || !skin_decode(ram((w0 & ~0xffu) >> 4), w0 & 0xff, packets[k])) return false;
        if (((vp >> 16) & 0xff) != packets[k].n_slots || ((vc >> 16) & 0xff) != packets[k].n_slots) return false;
        if (g_moby_part_hook != nullptr && ((w0 & ~0xffu) >> 4) + 16u * (w0 & 0xff) <= 0x2000000u) g_moby_part_hook(ram((w0 & ~0xffu) >> 4), w0 & 0xff);
        out.pos_at.push_back(rd<uint32_t>(tag_pos, 4));
        out.col_at.push_back(w1);
    }
    SkinState& st = g_live;
    std::memcpy(st.vu0.data(), vu0::global().st.mem.data(), sizeof st.vu0);
    st.written.fill(false);
    out.pos.resize(count), out.rgba.resize(count);
    for (uint32_t k = 0; k < count; ++k) skin_packet(packets[k], in, st, out.pos[k], out.rgba[k]);
    out.vu0 = st.vu0;
    out.written = st.written;
    out.next = rec + 0x40 + 16 * ((count >> 1) + 9);
    return true;
}

struct VerifyCounts {
    uint64_t records = 0, refused = 0, same = 0, chain_diff = 0, vu0_diff = 0, next_diff = 0, scratch_qw = 0;
};
VerifyCounts g_v;
bool g_v_on = false;
RecordResult g_v_res;

}  // namespace

// What the game's skinning writes after a block, to its quadword's end (it moves whole quadwords; the VIF reads the words after
// the data as its codes): zeros, but the first byte after the positions 1. (That byte is what the game's packing left in
// its scratchpad buffer: 1 in 99.8 % of the parts, 0 in a few whose positions end on a word; either way the VIF reads a
// NOP there, whose immediate it ignores.)
void pad_after(uint32_t at, size_t bytes, bool positions) {
    const size_t pad = (16 - bytes % 16) % 16;
    uint8_t* p = ram_w(at + static_cast<uint32_t>(bytes));
    std::memset(p, 0, pad);
    if (positions && pad >= 2) p[0] = 1;
}

void moby_skin_pads(uint32_t rec) {
    const uint8_t* r = ram(rec);
    const uint32_t count = rd<uint16_t>(r, 0);
    for (uint32_t k = 0; k < count && k < 255; ++k) {
        const uint32_t w1 = rd<uint32_t>(r, 0xc4 + 8 * k);
        const uint8_t* tag_pos = ram(w1 - 0x20);
        const uint32_t vp = rd<uint32_t>(tag_pos, 12), vc = rd<uint32_t>(ram(w1 - 0x10), 12);
        if ((vp >> 24 & 0x6f) != 0x69 || (vc >> 24 & 0x6f) != 0x6e) continue;
        const uint32_t np = ((vp >> 16) & 0xff) != 0 ? (vp >> 16) & 0xff : 256, nc = ((vc >> 16) & 0xff) != 0 ? (vc >> 16) & 0xff : 256;
        pad_after(rd<uint32_t>(tag_pos, 4), size_t{np} * 6, true);
        pad_after(w1, size_t{nc} * 4, false);
    }
}

bool moby_skin_record(uint32_t rec, uint32_t* next) {
    thread_local RecordResult res;
    if (!skin_record(rec, res)) return false;
    uint32_t shadow_next = 0;
    // (RAC2_MRP_SHADOW=0, testing: the records with a shadow mesh left to the game's skinning, as before)
    static const bool shadows = std::getenv("RAC2_MRP_SHADOW") == nullptr || std::atoi(std::getenv("RAC2_MRP_SHADOW")) != 0;
    if (res.shadow && (!shadows || !moby_shadow_prepare(rec, res.next, &shadow_next))) return false;
    for (size_t k = 0; k < res.pos.size(); ++k) {
        std::memcpy(ram_w(res.pos_at[k]), res.pos[k].data(), res.pos[k].size() * 6);
        pad_after(res.pos_at[k], res.pos[k].size() * 6, true);
        std::memcpy(ram_w(res.col_at[k]), res.rgba[k].data(), res.rgba[k].size() * 4);
        pad_after(res.col_at[k], res.rgba[k].size() * 4, false);
    }
    std::memcpy(vu0::global().st.mem.data(), res.vu0.data(), sizeof res.vu0);
    if (res.shadow) moby_shadow_commit();
    *next = res.shadow ? shadow_next : res.next;
    return true;
}

// (testing) what the game's skinning writes around the parts' data: the two quadwords before the colours (the tags and
// VIF codes), the bytes after each block to its quadword's end
std::vector<std::vector<uint8_t>> g_v_before;
uint64_t g_v_tag_changed = 0, g_v_pad_changed = 0, g_v_tag_parts = 0;
void around(std::vector<std::vector<uint8_t>>& out) {
    out.clear();
    for (size_t k = 0; k < g_v_res.pos.size(); ++k) {
        const size_t np = g_v_res.pos[k].size() * 6, nc = g_v_res.rgba[k].size() * 4;
        std::vector<uint8_t> b(0x20 + 16 + 16);
        std::memcpy(b.data(), ram(g_v_res.col_at[k] - 0x20), 0x20);
        std::memcpy(b.data() + 0x20, ram(g_v_res.col_at[k] + static_cast<uint32_t>(nc)), 16);
        std::memcpy(b.data() + 0x30, ram(g_v_res.pos_at[k] + static_cast<uint32_t>(np)), 16);
        out.push_back(std::move(b));
    }
}

void moby_skin_verify_begin(uint32_t rec) {
    g_v_on = skin_record(rec, g_v_res);  // (a shadow mesh's record too: its parts; its second phase RAC2_MRP_SHADOW_CHECK's)
    ++g_v.records;
    if (!g_v_on) ++g_v.refused;
    else around(g_v_before);
}

void moby_skin_verify_end(uint32_t next) {
    if (!g_v_on) return;
    g_v_on = false;
    bool chain = true;
    for (size_t k = 0; k < g_v_res.pos.size(); ++k) {
        chain = chain && std::memcmp(ram(g_v_res.pos_at[k]), g_v_res.pos[k].data(), g_v_res.pos[k].size() * 6) == 0;
        chain = chain && std::memcmp(ram(g_v_res.col_at[k]), g_v_res.rgba[k].data(), g_v_res.rgba[k].size() * 4) == 0;
    }
    // VU0's matrices (the quadwords the reference stored: what the next records read); the program's other quadwords (its
    // working memory) counted, not checked
    bool vu0 = true;
    for (int q = 0; q < 256; ++q) {
        const bool eq = std::memcmp(vu0::global().st.mem.data() + 16 * q, g_v_res.vu0[static_cast<size_t>(q)].data(), 16) == 0;
        if (g_v_res.written[static_cast<size_t>(q)]) vu0 = vu0 && eq;
        else if (!eq) ++g_v.scratch_qw;
    }
    const bool nx = g_v_res.shadow || next == g_v_res.next;
    if (chain && vu0 && nx) ++g_v.same;
    if (!chain) ++g_v.chain_diff;
    if (!vu0) ++g_v.vu0_diff;
    if (!nx) ++g_v.next_diff;
    {
        std::vector<std::vector<uint8_t>> after;
        around(after);
        for (size_t k = 0; k < after.size(); ++k) {
            ++g_v_tag_parts;
            const size_t np = g_v_res.pos[k].size() * 6, nc = g_v_res.rgba[k].size() * 4;
            if (std::memcmp(after[k].data(), g_v_before[k].data(), 0x20) != 0) {
                if (g_v_tag_changed++ < 3) {
                    std::fprintf(stderr, "[mrp-moby] part tags before:");
                    for (int i = 0; i < 8; ++i) std::fprintf(stderr, " %08x", rd<uint32_t>(g_v_before[k].data(), 4 * i));
                    std::fprintf(stderr, "\n[mrp-moby]           after: ");
                    for (int i = 0; i < 8; ++i) std::fprintf(stderr, " %08x", rd<uint32_t>(after[k].data(), 4 * i));
                    std::fprintf(stderr, "\n");
                }
            }
            const size_t pc = (16 - nc % 16) % 16, pp = (16 - np % 16) % 16;
            uint8_t want_c[16] = {}, want_p[16] = {};
            if (pp >= 2) want_p[0] = 1;
            if (std::memcmp(after[k].data() + 0x20, want_c, pc) != 0 || std::memcmp(after[k].data() + 0x30, want_p, pp) != 0)
            {
                ++g_v_pad_changed;
                static int shown = 0;
                if (shown++ < 6) {
                    std::fprintf(stderr, "[mrp-moby] part of %zu slots: after the colours (%zu bytes) the game's", g_v_res.pos[k].size(), pc);
                    for (size_t i = 0; i < pc; ++i) std::fprintf(stderr, " %02x", after[k][0x20 + i]);
                    std::fprintf(stderr, "; after the positions (%zu bytes)", pp);
                    for (size_t i = 0; i < pp; ++i) std::fprintf(stderr, " %02x", after[k][0x30 + i]);
                    std::fprintf(stderr, "\n");
                }
            }
        }
    }
    // (the game's result kept: the next record's reference starts from VU0's real matrices)
}

void moby_check_report() {
    if (g_v.records != 0)
        std::fprintf(stderr, "[mrp-moby] skip check: %llu records, %llu not the reference's (shadow meshes), %llu the same; chain data differing %llu, "
                             "VU0's matrices %llu, the next record %llu (VU0's other quadwords: %llu differing, the program's working memory)\n",
                     (unsigned long long)g_v.records, (unsigned long long)g_v.refused, (unsigned long long)g_v.same, (unsigned long long)g_v.chain_diff,
                     (unsigned long long)g_v.vu0_diff, (unsigned long long)g_v.next_diff, (unsigned long long)g_v.scratch_qw);
    if (g_v_tag_parts != 0)
        std::fprintf(stderr, "[mrp-moby] skip check: of %llu parts, the game's skinning changed the tags before the data in %llu; the padding after it "
                             "differs from the reference's in %llu\n",
                     (unsigned long long)g_v_tag_parts, (unsigned long long)g_v_tag_changed, (unsigned long long)g_v_pad_changed);
    if (g_n.records == 0) return;
    std::fprintf(stderr,
                 "[mrp-moby] %llu records, %llu parts (%llu skipped): %llu slots, positions %llu the same, %llu differing (+%llu duplicates "
                 "differing), colours %llu the same, %llu differing\n",
                 (unsigned long long)g_n.records, (unsigned long long)g_n.parts, (unsigned long long)g_n.parts_skipped, (unsigned long long)g_n.slots,
                 (unsigned long long)g_n.pos_same, (unsigned long long)g_n.pos_diff, (unsigned long long)g_n.dup_pos_diff, (unsigned long long)g_n.col_same,
                 (unsigned long long)g_n.col_diff);
}

}  // namespace rac2::mrp

// ---- The shadow mesh (a record's +0x14 / +0x16): the skinning's second phase ----
//
// The game's skinning (L1 0x2d3870 .., after the parts): the shadow's header, +0x16 quadwords right after the record (at its
// `next`), to the scratchpad's 0x1c00 -- its first three quadwords the rows VU0 takes as vf22..vf24 --, then from its +0x40 a list
// of entries (8 bytes: (data >> 4) << 8 | quadwords, the chain address the result goes to; a zero data word ends it). Each
// entry's data: +0 the vertex count n, +4 / +8 the positions' and the colours' offsets in the output (from the scratchpad's
// 0x3000), +0xc its size (bytes); from +0x10 the vertices, 16 bytes each: x y z (s16), the two normal angle bytes (+6, +7: the
// normal table at 0x3800, as the parts'), the joints (+8 .. +0xa; +0xb: 0 / 1 one joint, 2 two, more three), the weights
// (+0xc ..). Per vertex VU0's program (micro 0x121 two joints, 0x12d one, 0x111 three: never met) blends the joints' matrices
// (the scratchpad's 0x40 each), transforms the position (truncated to integers) and the normal, lights it by the record's
// rows (+0x40 .. +0x60 as vf25..vf27, +0x70 .. +0x90 times 0.25 as vf28..vf30, vf31 = 65536.875 x 3, w 65536.0078) and
// takes the header's rows by the normal (vf3.xy + 1, FTOI12). Written: the position (3 x s16), the colour (the low bytes of
// the light's floats; alpha the record's +0x14 low byte), a word of vf3's x y halved (s16 each, from the output's start).
// Each entry's output then goes to the chain by fromSPR (its size, from 0x3000).
namespace rac2::mrp {

namespace {

struct ShadowEntry {
    uint32_t dest = 0, bytes = 0;
    std::vector<uint8_t> out;    // the output as the game's skinning leaves it on the scratchpad
    std::vector<uint8_t> known;  // (per byte) written by it: 1; else the scratchpad's stale bytes there
};

inline float f_at(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
inline uint32_t u_of_f(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

// one vertex by VU0's program: false for three joints (0x111, never met)
// VU0's registers the phase leaves (after its last vertex: each entry ends with a vertex of zeros)
struct ShadowRegs {
    float vf1[4], vf2[4], vf3[4], vf4[4], vf5z, vf7[4], vf8[4], vf9[4], vf10[4][4], vf14[4][4], vf18[4][4], acc[4];
    bool two = false;  // (vf9, vf14..17: a vertex of two joints met)
    int16_t vi11 = 0;
};

bool shadow_vertex(const uint8_t* v, const float lr[3][4], const float lc[3][4], const float l31[4], const float hdr[3][4], uint8_t alpha,
                   int16_t pos[3], uint8_t rgba[4], uint32_t& third, ShadowRegs* regs = nullptr) {
    const uint8_t* spr = ee_detail::g_spr;
    const uint8_t b3 = v[0xb];
    float m[4][4];  // vf18..vf21
    auto joint = [&](uint8_t j, int r, int l) { return f_at(spr + 64u * j + 16u * static_cast<uint32_t>(r) + 4u * static_cast<uint32_t>(l)); };
    if (b3 < 2) {
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) m[r][l] = joint(v[8], r, l);
        if (regs != nullptr) regs->vi11 = 0x12d;
    } else if (b3 == 2) {
        float w[4];
        for (int l = 0; l < 4; ++l) w[l] = static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>(v[0xc + l]) << 4)) * (1.0f / 4096.0f);
        const float w0 = w[0], w1 = w[1];
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) m[r][l] = joint(v[8], r, l) * w0 + joint(v[9], r, l) * w1;
        if (regs != nullptr) {
            regs->two = true, regs->vi11 = 0x121;
            std::memcpy(regs->vf9, w, sizeof w);
            for (int r = 0; r < 4; ++r)
                for (int l = 0; l < 4; ++l) regs->vf14[r][l] = joint(v[9], r, l);
        }
    } else {
        return false;
    }
    if (regs != nullptr)
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) regs->vf10[r][l] = joint(v[8], r, l), regs->vf18[r][l] = m[r][l];
    // the normal: the table's two entries (x0 y0, x1 y1): (x0 x1, y0 x1, y1)
    const float* ta = reinterpret_cast<const float*>(spr + 0x3800 + 8u * v[6]);
    const float* te = reinterpret_cast<const float*>(spr + 0x3800 + 8u * v[7]);
    const float n0 = ta[0] * te[0], n1 = ta[1] * te[0], n2 = 0.0f + te[1];
    float n[4], p[4];
    const float x = static_cast<float>(static_cast<int16_t>(v[0] | v[1] << 8)), y = static_cast<float>(static_cast<int16_t>(v[2] | v[3] << 8));
    const float z = static_cast<float>(static_cast<int16_t>(v[4] | v[5] << 8));
    for (int l = 0; l < 4; ++l) {
        n[l] = (m[0][l] * n0 + m[1][l] * n1) + m[2][l] * n2;
        p[l] = ((m[0][l] * x + m[1][l] * y) + m[2][l] * z) + m[3][l] * 1.0f;
    }
    float c[4], h[4];
    for (int l = 0; l < 3; ++l) c[l] = std::max((lr[0][l] * n[0] + lr[1][l] * n[1]) + lr[2][l] * n[2], 0.0f);
    for (int l = 0; l < 4; ++l) h[l] = (hdr[0][l] * n[0] + hdr[1][l] * n[1]) + hdr[2][l] * n[2];
    for (int l = 0; l < 4; ++l) {  // (w: the record's alpha in the output)
        const float acc = (l31[l] * 1.0f + lc[0][l] * c[0]) + lc[1][l] * c[1];
        const float a = acc + lc[2][l] * c[2];
        if (l < 3) rgba[l] = static_cast<uint8_t>(u_of_f(a) & 0xff);
        if (regs != nullptr) regs->acc[l] = acc, regs->vf2[l] = a;
    }
    if (regs != nullptr) {
        regs->vf5z = n2;
        for (int l = 0; l < 4; ++l) {
            regs->vf4[l] = n[l];
            regs->vf8[l] = l == 0 ? ta[0] : l == 1 ? ta[1] : l == 2 ? te[0] : te[1];
            int32_t pi = static_cast<int32_t>(p[l]);
            std::memcpy(&regs->vf1[l], &pi, 4);
            const int32_t vi = static_cast<int16_t>(v[2 * l] | v[2 * l + 1] << 8);
            std::memcpy(&regs->vf7[l], &vi, 4);
            float h3 = h[l];
            if (l < 2) {
                const int32_t ti = static_cast<int32_t>((h[l] + 1.0f) * 4096.0f);
                std::memcpy(&h3, &ti, 4);
            }
            regs->vf3[l] = h3;
        }
    }
    rgba[3] = alpha;
    for (int l = 0; l < 3; ++l) pos[l] = static_cast<int16_t>(static_cast<int32_t>(p[l]));
    int32_t t[2];
    for (int l = 0; l < 2; ++l) t[l] = static_cast<int32_t>((h[l] + 1.0f) * 4096.0f);
    third = (static_cast<uint32_t>(t[0] >> 1) & 0xffff) | (static_cast<uint32_t>(t[1] >> 1) & 0xffff) << 16;
    return true;
}

// a record's shadow mesh by the reference: its entries' outputs, the record after it; false: not one it does
bool shadow_record(uint32_t rec, uint32_t at, std::vector<ShadowEntry>& out, uint32_t& next, ShadowRegs* regs = nullptr) {
    const uint8_t* r = ram(rec);
    const uint32_t w14 = rd<uint32_t>(r, 0x14);
    const uint32_t hq = w14 >> 16;
    if (hq < 5 || hq > 0x80) return false;
    const uint8_t* h = ram(at);
    float hdr[3][4], lr[3][4], lc[3][4], l31[4];
    for (int i = 0; i < 3; ++i)
        for (int l = 0; l < 4; ++l) {
            hdr[i][l] = f_at(h + 16 * i + 4 * l);
            lr[i][l] = f_at(r + 0x40 + 16 * i + 4 * l);
            lc[i][l] = l < 3 ? f_at(r + 0x70 + 16 * i + 4 * l) * 0.25f : f_at(r + 0x70 + 16 * i + 4 * l);  // (MULx.xyz)
        }
    {
        const float k = f_at(reinterpret_cast<const uint8_t*>("\x70\x00\x80\x47"));  // 0x47800070
        l31[0] = l31[1] = l31[2] = 0.0f + k;
        l31[3] = f_at(reinterpret_cast<const uint8_t*>("\x80\x00\x80\x47"));  // 0x47800080
    }
    out.clear();
    for (uint32_t e = 0; 0x40 + 8 * e + 8 <= hq * 16; ++e) {
        const uint32_t w0 = rd<uint32_t>(h, 0x40 + 8 * e), dest = rd<uint32_t>(h, 0x44 + 8 * e);
        if (w0 == 0) break;
        const uint8_t* d = ram((w0 >> 8) << 4);
        const uint32_t n = rd<uint32_t>(d, 0), po = rd<uint32_t>(d, 4), co = rd<uint32_t>(d, 8), size = rd<uint32_t>(d, 12);
        if (size == 0 || size > 0x800 || (size & 15) != 0 || n > 0x100 || 16 * (n + 1) > 16 * (w0 & 0xff) || po < 16 || co < 16 || po + 6 * n > size || co + 4 * n > size || 4 * n > size)
            return false;
        ShadowEntry se;
        se.dest = dest, se.bytes = size;
        se.out.assign(size, 0), se.known.assign(size, 0);
        auto zero_qw = [&](uint32_t o) {
            for (uint32_t k = 0; k < 16 && o + k < size; ++k) se.out[o + k] = 0, se.known[o + k] = 1;
        };
        zero_qw(po - 16), zero_qw(co - 16), zero_qw(size - 16);
        for (uint32_t i = 0; i < n; ++i) {
            int16_t p[3];
            uint8_t c[4];
            uint32_t t;
            if (!shadow_vertex(d + 0x10 + 16 * i, lr, lc, l31, hdr, static_cast<uint8_t>(w14 & 0xff), p, c, t, regs)) return false;
            std::memcpy(&se.out[po + 6 * i], p, 6);
            std::memcpy(&se.out[co + 4 * i], c, 4);
            std::memcpy(&se.out[4 * i], &t, 4);
            for (uint32_t k = 0; k < 6; ++k) se.known[po + 6 * i + k] = 1;
            for (uint32_t k = 0; k < 4; ++k) se.known[co + 4 * i + k] = 1, se.known[4 * i + k] = 1;
        }
        if (regs != nullptr) {  // (the vertex of zeros after the entry's: VU0's registers as it leaves them)
            static const uint8_t zeros[16] = {};
            int16_t p[3];
            uint8_t c[4];
            uint32_t t;
            shadow_vertex(zeros, lr, lc, l31, hdr, 0, p, c, t, regs);
        }
        out.push_back(std::move(se));
        if (rd<uint32_t>(h, 0x48 + 8 * e) == 0) break;
    }
    next = at + 16 * hq;
    return !out.empty();
}

struct ShadowCheck {
    uint64_t records = 0, refused = 0, same = 0, bytes = 0, bytes_diff = 0, unknown = 0, unknown_zero = 0, next_diff = 0;
} g_sc;
std::vector<ShadowEntry> g_sc_entries;
ShadowRegs g_sc_regs;
uint32_t g_sc_next = 0;
uint64_t g_sc_regs_same = 0, g_sc_regs_diff = 0;
bool g_sc_on = false;

}  // namespace

namespace {
std::vector<ShadowEntry> g_prepared;
ShadowRegs g_prepared_regs;
int shadow_regs(const ShadowRegs& r, bool apply);
}  // namespace

bool moby_shadow_prepare(uint32_t rec, uint32_t at, uint32_t* next) {
    g_prepared_regs.two = false;
    return shadow_record(rec, at, g_prepared, *next, &g_prepared_regs);
}

void moby_shadow_commit() {
    for (const ShadowEntry& se : g_prepared) {
        uint8_t* c = ram_w(se.dest);
        for (uint32_t k = 0; k < se.bytes; ++k)
            if (se.known[k] != 0) c[k] = se.out[k];
    }
    g_prepared.clear();
    shadow_regs(g_prepared_regs, true);  // (VU0's registers as the game's skinning leaves them: the next frame's code reads some)
}

uint32_t moby_record_parts_end(uint32_t rec) { return rec + 0x40 + 16 * ((rd<uint16_t>(ram(rec), 0) >> 1) + 9); }

void moby_shadow_verify_begin(uint32_t rec, uint32_t at) {
    g_sc_on = rd<uint16_t>(ram(rec), 0x14) != 0 || rd<uint16_t>(ram(rec), 0x16) != 0;
    if (!g_sc_on) return;
    ++g_sc.records;
    g_sc_regs.two = false;
    if (!shadow_record(rec, at, g_sc_entries, g_sc_next, &g_sc_regs)) {
        ++g_sc.refused;
        g_sc_on = false;
    }
}

namespace {
// VU0's registers the reference models (`apply`: written; else compared with the game's skinning's, the number differing)
int shadow_regs(const ShadowRegs& r, bool apply) {
    VUState& s = vu0::global().st;
    int diff = 0;
    auto lanes = [&](int vf, const float* f, int mask) {
        for (int l = 0; l < 4; ++l) {
            if (((mask >> l) & 1) == 0) continue;
            const uint32_t u = u_of_f(f[l]);
            if (apply) s.vf[static_cast<size_t>(vf)].u[l] = u;
            else if (s.vf[static_cast<size_t>(vf)].u[l] != u) ++diff;
        }
    };
    lanes(1, r.vf1, 15), lanes(2, r.vf2, 15), lanes(3, r.vf3, 15), lanes(4, r.vf4, 15), lanes(7, r.vf7, 15), lanes(8, r.vf8, 15);
    lanes(5, &r.vf5z - 2, 4);
    for (int k = 0; k < 4; ++k) lanes(10 + k, r.vf10[k], 15), lanes(18 + k, r.vf18[k], 15);
    if (r.two) {
        lanes(9, r.vf9, 15);
        for (int k = 0; k < 4; ++k) lanes(14 + k, r.vf14[k], 15);
    }
    for (int l = 0; l < 4; ++l) {
        const uint32_t u = u_of_f(r.acc[l]);
        if (apply) s.acc.u[l] = u;
        else if (s.acc.u[l] != u) ++diff;
    }
    return diff;
}
}  // namespace

void moby_shadow_verify_end(uint32_t next) {
    if (!g_sc_on) return;
    g_sc_on = false;
    if (const int d = shadow_regs(g_sc_regs, false); d == 0) ++g_sc_regs_same;
    else if (g_sc_regs_diff++ < 8) {
        const VUState& vs = vu0::global().st;
        std::fprintf(stderr, "[mrp-shadow] VU0's registers: %d lanes differ (vf1 %08x/%08x vf2 %08x/%08x vf4 %08x/%08x acc %08x/%08x)\n", d,
                     vs.vf[1].u[0], u_of_f(g_sc_regs.vf1[0]), vs.vf[2].u[0], u_of_f(g_sc_regs.vf2[0]), vs.vf[4].u[0], u_of_f(g_sc_regs.vf4[0]),
                     vs.acc.u[0], u_of_f(g_sc_regs.acc[0]));
    }
    bool same = true;
    for (const ShadowEntry& se : g_sc_entries) {
        const uint8_t* c = ram(se.dest);
        for (uint32_t k = 0; k < se.bytes; ++k) {
            if (se.known[k] == 0) {
                ++g_sc.unknown;
                if (c[k] == 0) ++g_sc.unknown_zero;
                continue;
            }
            ++g_sc.bytes;
            if (c[k] != se.out[k]) {
                same = false;
                if (g_sc.bytes_diff++ < 12)
                    std::fprintf(stderr, "[mrp-shadow] chain %08x +%x: game %02x, reference %02x\n", se.dest, k, c[k], se.out[k]);
            }
        }
    }
    if (next != g_sc_next) {
        same = false;
        if (g_sc.next_diff++ < 5) std::fprintf(stderr, "[mrp-shadow] next: game %08x, reference %08x\n", next, g_sc_next);
    }
    if (same) ++g_sc.same;
    static bool once = [] {
        std::atexit([] {
            std::fprintf(stderr, "[mrp-shadow] check: %llu records with a shadow mesh, %llu refused, %llu the same; bytes %llu, differing %llu; not "
                         "written %llu (zero in the chain %llu); next differing %llu; VU0's registers as the game's %llu, other %llu\n",
                         (unsigned long long)g_sc.records, (unsigned long long)g_sc.refused, (unsigned long long)g_sc.same, (unsigned long long)g_sc.bytes,
                         (unsigned long long)g_sc.bytes_diff, (unsigned long long)g_sc.unknown, (unsigned long long)g_sc.unknown_zero,
                         (unsigned long long)g_sc.next_diff, (unsigned long long)g_sc_regs_same, (unsigned long long)g_sc_regs_diff);
        });
        return true;
    }();
    (void)once;
}

}  // namespace rac2::mrp
