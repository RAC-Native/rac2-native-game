#include <runtime/mrp/world_tfrag_direct.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/world_chain.h>
#include <runtime/mrp/world_direct.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/vu/vu1.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace rac2::mrp {

void tfrag_vif_of(const vu1::Vu1& vu, TfragVif& v) {
    v.cl = vu.cl, v.wl = vu.wl, v.mode = vu.mode, v.mask = vu.mask;
    std::memcpy(v.row, vu.row, sizeof v.row);
    std::memcpy(v.col, vu.col, sizeof v.col);
    v.base = vu.base, v.ofst = vu.ofst, v.tops = vu.tops, v.top = vu.top, v.itops = vu.itops, v.itop = vu.itop;
    v.dbf = vu.dbf ? 1u : 0u;
    v.xtop = vu.st.xtop;
}
void tfrag_vif_to(const TfragVif& v, uint32_t set, vu1::Vu1& vu) {
    if ((set & kTfragSetCycle) != 0) vu.cl = v.cl, vu.wl = v.wl;
    if ((set & kTfragSetMode) != 0) vu.mode = v.mode;
    if ((set & kTfragSetMask) != 0) vu.mask = v.mask;
    if ((set & kTfragSetRow) != 0) std::memcpy(vu.row, v.row, sizeof v.row);
    if ((set & kTfragSetCol) != 0) std::memcpy(vu.col, v.col, sizeof v.col);
    if ((set & kTfragSetBase) != 0) vu.base = v.base;
    if ((set & kTfragSetItops) != 0) vu.itops = v.itops;
    if ((set & (kTfragSetOfst | kTfragSetStart)) != 0) vu.ofst = v.ofst, vu.dbf = v.dbf != 0, vu.tops = v.tops;
    if ((set & kTfragSetStart) != 0) vu.top = v.top, vu.itop = v.itop, vu.st.xtop = v.xtop;
}

bool tfrag_direct_shadow() {
    static const bool on = std::getenv("RAC2_MRP_WORLD_TFRAG_SHADOW") != nullptr && std::atoi(std::getenv("RAC2_MRP_WORLD_TFRAG_SHADOW")) != 0;
    return on;
}
bool tfrag_direct_lean() {
    static const bool on = tfrag_mode() == 1 && !tfrag_direct_shadow() && (world_resident_mode() & 2) != 0 &&
                           !(std::getenv("RAC2_MRP_WORLD_TFRAG") != nullptr && std::atoi(std::getenv("RAC2_MRP_WORLD_TFRAG")) == 0);
    return on;
}
bool tfrag_stage_on() {
    static const bool on = tfrag_direct_lean() && (world_walk_fast_mode() & 2) != 0;
    return on;
}
bool tfrag_direct_on() {
    static const bool on = tfrag_mode() == 1 &&
                           (tfrag_direct_shadow() || tfrag_direct_lean() ||
                            (std::getenv("RAC2_MRP_WORLD_TFRAG") != nullptr && std::atoi(std::getenv("RAC2_MRP_WORLD_TFRAG")) != 0));
    return on;
}

namespace {

TfragDirectLink g_link;

const uint8_t* dma_ptr(uint32_t a) {
    if ((a & 0x80000000u) != 0) return ee_detail::g_spr + (a & 0x3ff0u);
    return ee_detail::g_ram + (a & 0x01fffff0u);
}

// The walk's VU1, and what it knows of VU1's: a run is the tfrag pass's chain, or a part of it the DMAC sent at once
struct Model {
    vu1::Vu1 vu;
    uint8_t own[0x400] = {};    // the quadword holds what VU1's does: written in this run (by the walk or by VU1), not by a program the walk did not follow
    uint8_t dirty[0x400] = {};  // written by the walk and not yet handed on
    std::vector<uint16_t> dirty_list;
    uint32_t known = 0;  // the VIF's fields set in this run (kTfragSet*: what the walk's VU1 had before is not VU1's)
    uint32_t set = 0;    // the fields the walk's codes set since the last sync
    uint32_t gen = 0;    // data_gen's rise by the walk's codes since the last sync
    // the micro memory as the chain's MPGs leave it (the tfrag chain loads the tfrag program, and later in it another program whose
    // starts write its output buffers): the tfrag program's code checked as its hand port's registration checks it (ports.cpp)
    uint32_t writer[0x400] = {};  // (the piece whose unpack wrote the quadword last: its start's count; 0 the run's view / constants)
    uint32_t piece = 1;
    uint64_t micro_ver = 1, checked_ver = 0;
    bool img_main = false, img_near = false, img_far = false;
    bool active = false, aborted = false;
    // (lean) the run's pieces begun (the walk takes their tags from the first piece's start on), the tfrag program loaded in the run,
    // another program loaded after it (the clipping program: the rest of the run VU1's, the walk not following)
    bool lean_pieces = false, lean_main = false, lean_foreign = false, lean_said = false;
};
Model& model() {
    static std::unique_ptr<Model> m = std::make_unique<Model>();
    return *m;
}

struct Stats {
    uint64_t runs = 0, aborted = 0, tags = 0, taken = 0, let = 0, records = 0, fallback = 0, syncs = 0, sync_qw = 0;
    // (the other program's starts -- the clipping program, its list 127 pieces at most: the cull drops the next ones -- per run)
    uint32_t clip_run = 0, clip_max = 0;
    uint64_t clip_full = 0;
    uint64_t own_only = 0, others = 0;  // (records reading only their piece's unpacks, the view and the constants; the others)
    // (RAC2_MRP_TFRAG_ADC_COUNT=1, testing: the far form's records, those with a vertex the guard band's ADC leaves out, those vertices)
    uint64_t far = 0, far_adc = 0, adc_verts = 0;
} g_st;
void report() {
    if ((g_st.runs & (g_st.runs - 1)) != 0 || g_st.runs < 64) return;
    std::fprintf(stderr, "[tfrag-direct] %llu runs (%llu given up), %llu tags: %llu taken, %llu let through; %llu records made here, %llu left to VU1; "
                 "%llu syncs, %llu quadwords; the clipping program's pieces at most %u a run (%llu runs with 127); records reading only their own "
                 "piece's unpacks, the view and the constants %llu, others %llu; far records %llu, with ADC %llu (%llu vertices)\n", (unsigned long long)g_st.runs, (unsigned long long)g_st.aborted,
                 (unsigned long long)g_st.tags, (unsigned long long)g_st.taken, (unsigned long long)g_st.let, (unsigned long long)g_st.records,
                 (unsigned long long)g_st.fallback, (unsigned long long)g_st.syncs, (unsigned long long)g_st.sync_qw, g_st.clip_max,
                 (unsigned long long)g_st.clip_full, (unsigned long long)g_st.own_only, (unsigned long long)g_st.others, (unsigned long long)g_st.far,
                 (unsigned long long)g_st.far_adc, (unsigned long long)g_st.adc_verts);
}

void dirty_mark(Model& m, uint32_t q) {
    q &= 0x3ff;
    m.own[q] = 1;
    if (m.dirty[q] == 0) m.dirty[q] = 1, m.dirty_list.push_back(static_cast<uint16_t>(q));
}

// What the walk wrote and set since the last sync handed on, the VIF's fields as `vif` holds them
void sync(Model& m, const TfragVif& vif, uint32_t set, uint32_t gen, bool shadow) {
    if (m.dirty_list.empty() && set == 0 && gen == 0) return;
    TfragSync s;
    s.vif = vif;
    s.set = set;
    s.gen = gen;
    s.nq = static_cast<uint32_t>(m.dirty_list.size());
    s.next_pc = m.vu.next_pc;
    thread_local std::vector<uint32_t> q;
    q.assign((s.nq + 3) / 4 * 4 + static_cast<size_t>(s.nq) * 4, 0);
    const size_t data = (s.nq + 3) / 4 * 4;
    for (uint32_t i = 0; i < s.nq; ++i) {
        const uint32_t a = m.dirty_list[i];
        q[i] = a;
        std::memcpy(&q[data + i * 4], &m.vu.st.mem[a * 16], 16);
        m.dirty[a] = 0;
    }
    m.dirty_list.clear();
    ++g_st.syncs;
    g_st.sync_qw += s.nq;
    if (g_link.sync != nullptr) g_link.sync(s, q.data(), shadow);
}

// the destinations of an UNPACK with the VU1's cycle (vu1.cpp unpack)
template <class F>
void unpack_dests(const vu1::Vu1& vu, uint32_t code, F f) {
    const uint32_t imm = code & 0xffff;
    const uint32_t num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff;
    uint32_t addr = imm & 0x3ff;
    if ((imm & 0x8000) != 0) addr += vu.tops;
    const uint32_t cl = vu.cl, wl = vu.wl == 0 ? 1 : vu.wl;
    for (uint32_t n = 0; n < num; ++n) f((wl <= cl ? addr + (n / wl) * cl + n % wl : addr + n) & 0x3ff);
}

// a start's VIF part (vu1.cpp start_program)
void start_vif(vu1::Vu1& vu, uint32_t start) {
    ++vu.st.data_gen;
    vu.top = vu.tops;
    vu.itop = vu.itops;
    vu.dbf = !vu.dbf;
    vu.tops = (vu.base + (vu.dbf ? vu.ofst : 0)) & 0x3ff;
    vu.st.xtop = vu.top;
    vu.next_pc = start;
}

// the bytes of data after VIF code `code` with the cycle (cl, wl): vu1::vif_data_bytes's
uint32_t data_bytes(uint32_t cl, uint32_t wl, uint32_t code) {
    const uint32_t cmd = (code >> 24) & 0x7f, num = (code >> 16) & 0xff;
    if (cmd == 0x20) return 4;
    if (cmd == 0x30 || cmd == 0x31) return 16;
    if (cmd == 0x4a) return (num == 0 ? 256 : num) * 8;
    if (cmd >= 0x60) {
        const uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3;
        uint32_t cnt = num == 0 ? 256 : num;
        if (wl == 0) wl = 1;
        if (wl > cl) cnt = cl * (cnt / wl) + std::min(cnt % wl, cl);
        const uint32_t bits = (vn == 3 && vl == 3) ? 16 : (32u >> vl) * (vn + 1);
        return ((cnt * bits + 31) / 32) * 4;
    }
    return 0;
}

// The codes of a tag, as the VU1 stage takes them (Gs::vif_stream): `fn(code, data, bytes)` for each VU1 code whose data are all
// there, DIRECT's skipped; false from fn stops
template <class F>
void each_code_from(uint32_t cl, uint32_t wl, const uint8_t* p, uint32_t n, uint32_t i, F fn) {
    while (i + 4 <= n) {
        uint32_t code;
        std::memcpy(&code, p + i, 4);
        i += 4;
        const uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd == 0x50 || cmd == 0x51) {
            const uint32_t q = (code & 0xffff) == 0 ? 65536 : code & 0xffff;
            i = (i + 15) & ~15u;
            if (!fn(code, nullptr, 0)) return;
            i += q * 16;
            continue;
        }
        const uint32_t nb = data_bytes(cl, wl, code);
        if (cmd == 0x01) cl = code & 0xff, wl = (code >> 8) & 0xff;
        if (nb == 0 || i + nb <= n)
            if (!fn(code, p + i, nb)) return;
        i += nb;
    }
}
template <class F>
void each_code(const vu1::Vu1& vu0, const uint8_t* p, uint32_t n, F fn) {
    each_code_from(vu0.cl, vu0.wl, p, n, 0, fn);  // (the data's sizes follow the tag's own STCYCLs)
}
// The same for the tag at `q` (its two codes) and its data `d` (`nd` bytes), the data not copied after the codes: false (nothing
// done) when the tag's first code has data of its own
template <class F>
bool each_code_tag(uint32_t cl, uint32_t wl, const uint32_t q[4], const uint8_t* d, uint32_t nd, F fn) {
    const uint32_t c2 = q[2], c3 = q[3], cmd2 = (c2 >> 24) & 0x7f, cmd3 = (c3 >> 24) & 0x7f;
    if (cmd2 == 0x50 || cmd2 == 0x51 || data_bytes(cl, wl, c2) != 0) return false;
    if (cmd2 == 0x01) cl = c2 & 0xff, wl = (c2 >> 8) & 0xff;
    if (!fn(c2, nullptr, 0)) return true;
    uint32_t i = 0;
    if (cmd3 == 0x50 || cmd3 == 0x51) {
        if (!fn(c3, nullptr, 0)) return true;
        i = ((c3 & 0xffff) == 0 ? 65536 : c3 & 0xffff) * 16;
    } else {
        const uint32_t nb = data_bytes(cl, wl, c3);
        if (cmd3 == 0x01) cl = c3 & 0xff, wl = (c3 >> 8) & 0xff;
        if (nb == 0 || nb <= nd)
            if (!fn(c3, d, nb)) return true;
        i = nb;
    }
    each_code_from(cl, wl, d, nd, i, fn);
    return true;
}

enum : uint32_t { kGs = 1, kEffect = 2, kOther = 4 };
// What a tag's codes are: GS / micro memory only (DIRECT, MPG, MARK...), the walk's (the VIF's state, UNPACK, the tfrag program's
// starts), a start of another program; and its starts
uint32_t classify(const vu1::Vu1& vu, const uint8_t* p, uint32_t n, uint32_t& nstart) {
    uint32_t c = 0;
    nstart = 0;
    each_code(vu, p, n, [&](uint32_t code, const uint8_t*, uint32_t) {
        const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
        if (cmd == 0x14 || cmd == 0x15) {
            ++nstart;
            c |= tfrag_start_known(imm) ? kEffect : kOther;  // (0x000, 0x002, another program's: VU1's)
        } else if (cmd == 0x17) {
            c |= kOther;
        } else if (cmd == 0x50 || cmd == 0x51 || cmd == 0x4a || cmd == 0x06 || cmd == 0x07) {
            c |= kGs;
        } else if (cmd == 0x01 || cmd == 0x02 || cmd == 0x03 || cmd == 0x04 || cmd == 0x05 || cmd == 0x20 || cmd == 0x30 || cmd == 0x31 || cmd >= 0x60) {
            c |= kEffect;
        }
        return true;
    });
    return c;
}

uint32_t set_of(uint32_t cmd) {
    switch (cmd) {
    case 0x01: return kTfragSetCycle;
    case 0x02: return kTfragSetOfst;
    case 0x03: return kTfragSetBase;
    case 0x04: return kTfragSetItops;
    case 0x05: return kTfragSetMode;
    case 0x20: return kTfragSetMask;
    case 0x30: return kTfragSetRow;
    case 0x31: return kTfragSetCol;
    default: return 0;
    }
}

// an MPG into the walk's micro memory (not vif1_command's: g_micro_gen is the VU1 stage's ports' -- the walk's VU1 runs no port)
void mpg(Model& m, uint32_t code, const uint8_t* d) {
    const uint32_t imm = code & 0xffff, num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff;
    bool changed = false;
    for (uint32_t i = 0; i < num; ++i) {
        uint64_t w;
        std::memcpy(&w, d + 8 * i, 8);
        uint64_t& at = m.vu.micro[(imm + i) & 0x7ff];
        changed |= at != w;
        at = w;
    }
    if (changed) ++m.micro_ver;
}
// whether the micro memory holds the tfrag program (its generated port's range and the hand port's emitters, src/game/ports.cpp)
void image_check(Model& m) {
    if (m.checked_ver == m.micro_ver) return;
    m.checked_ver = m.micro_ver;
    const uint64_t* mc = m.vu.micro.data();
    m.img_main = vu1::code_hash(mc, 898) == 0xf42c16b8b9f7e9f8ull;
    m.img_near = m.img_main && vu1::code_hash(mc + 0x45d, 192) == 0x8c2ea778b9cb01ceull;
    m.img_far = m.img_main && vu1::code_hash(mc + 0x5fd, 334) == 0x1618b07132bac539ull;
}
bool tfrag_far(uint32_t start) { return start == 0x006 || start == 0x00c || start == 0x014; }

// A code VU1 takes itself (the tag let through): the walk's VU1 follows it, its writes known, not the walk's to hand on
void follow(Model& m, uint32_t code, const uint8_t* d) {
    const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
    vu1::Vu1& vu = m.vu;
    if (cmd == 0x14 || cmd == 0x15) {
        start_vif(vu, imm);
        m.known |= kTfragSetStart;
        image_check(m);
        // (the tfrag program's 0x000 and 0x002 write no memory -- vi14, vi1, vf3 set and vf4 loaded from 0x298, or vi14 and vf4: VU1's
        // registers --; its other starts write the half they read -- the view's rows they do not --; another program: nothing known)
        if (m.img_main && (imm == 0x000 || imm == 0x002)) return;
        if (!m.img_main && imm == 0x002) ++g_st.clip_run;
        if (m.img_main && tfrag_start_known(imm)) {
            if (tfrag_direct_shadow() && g_link.record != nullptr) {  // (the shadow's comparison kept in step: VU1's record not compared)
                thread_local TfragRecord none;
                none.start = 0xfff;
                g_link.record(none, m.own, true);
            }
            const uint32_t b = vu.st.xtop & 0x3ff;
            for (uint32_t q = 0; q < kTfragImageQw; ++q)
                if (q < 5 || q > 8) m.own[(b + q) & 0x3ff] = 0;
        } else {
            std::memset(m.own, 0, sizeof m.own);
        }
        return;
    }
    if (cmd == 0x4a) {
        mpg(m, code, d);
        return;
    }
    if (cmd == 0x17 || cmd == 0x50 || cmd == 0x51) return;  // (MSCNT: never in the tfrag chain)
    if (cmd >= 0x60) unpack_dests(vu, code, [&](uint32_t q) { m.own[q] = 1; });
    vu1::vif1_command(vu, code, d, {});
    m.known |= set_of(cmd);
}

// The tfrag program's start `start` on the walk's VU1: false when its record reads what the run did not write (VU1 then)
bool tfrag_start(Model& m, uint32_t start, bool shadow) {
    vu1::Vu1& vu = m.vu;
    const uint32_t base = vu.tops & 0x3ff;  // (the start's XTOP)
    static int said = 0;
    thread_local TfragRecord rec, after;
    if (tfrag_direct_lean()) {  // (the world off VU1: a record reads only its piece's unpacks, the view and the constants -- the
                                // reads checked by the model below, docs/mrp-world.md -- and nothing reads what the start leaves)
        if (base != 0 && base != kTfragImageQw) return false;
        ++m.piece;
        if (!tfrag_stage_on() && g_link.record_raw != nullptr) g_link.record_raw(start, base, vu.st.mem.data());
        start_vif(vu, start);
        ++m.gen;
        m.set |= kTfragSetStart;
        m.known |= kTfragSetStart;
        ++g_st.records;
        return true;
    }
    rec.start = start;
    rec.base = base;
    std::memcpy(rec.image, &vu.st.mem[base * 16], sizeof rec.image);
    std::memcpy(rec.consts, &vu.st.mem[0x290 * 16], sizeof rec.consts);
    uint8_t touched[0x400];
    if ((base != 0 && base != kTfragImageQw) || !tfrag_after_reads(rec, after.image, touched)) {
        if (said++ < 8) std::fprintf(stderr, "[tfrag-direct] start %03x base %03x: no record\n", start, base);
        return false;
    }
    for (uint32_t q = 0; q < 0x400; ++q)
        if (touched[q] != 0) {
            const bool in = (q >= base && q < base + kTfragImageQw) || (q >= 0x290 && q < 0x290 + kTfragConstQw);
            if (!in || m.own[q] == 0) {
                if (said++ < 8) std::fprintf(stderr, "[tfrag-direct] start %03x base %03x: reads %03x (%s)\n", start, base, q, in ? "not written" : "outside");
                return false;
            }
        }
    bool self = true;
    for (uint32_t q = 0; q < 0x400 && self; ++q)
        if (touched[q] != 0 && q < 0x290 && !(q >= base + 5 && q < base + 9)) self = m.writer[q] == m.piece;
    ++(self ? g_st.own_only : g_st.others);
    static const bool adc_count = std::getenv("RAC2_MRP_TFRAG_ADC_COUNT") != nullptr;
    if (adc_count && tfrag_far(start)) {
        thread_local std::vector<TfragPacket> pk;
        uint64_t n = 0;
        if (tfrag_expand(rec, pk))
            for (const TfragPacket& p : pk)
                for (size_t i = 0; i < p.part.size(); ++i)
                    if (p.part[i] == 4 && ((p.q[i * 4 + 3] >> 15) & 1) != 0) ++n;
        ++g_st.far;
        g_st.far_adc += n != 0;
        g_st.adc_verts += n;
    }
    ++m.piece;
    start_vif(vu, start);
    ++m.gen;
    m.set |= kTfragSetStart;
    m.known |= kTfragSetStart;
    uint8_t own[kTfragImageQw];
    for (uint32_t q = 0; q < kTfragImageQw; ++q) own[q] = m.own[(base + q) & 0x3ff];
    ++g_st.records;
    if (g_link.record != nullptr) g_link.record(rec, own, shadow);
    for (uint32_t q = 0; q < kTfragImageQw; ++q)
        if (std::memcmp(&after.image[q * 4], &rec.image[q * 4], 16) != 0) {
            std::memcpy(&vu.st.mem[(base + q) * 16], &after.image[q * 4], 16);
            dirty_mark(m, base + q);
            m.writer[(base + q) & 0x3ff] = m.piece - 1;
        }
    return true;
}

// (the run's state unknown to the walk: what it wrote before the tag `before` was handed on, the rest VU1's)
void give_up(Model& m, const TfragVif& before, uint32_t set, uint32_t gen, bool shadow) {
    sync(m, before, set, gen, shadow);
    m.set = m.gen = 0;
    m.aborted = true;
    ++g_st.aborted;
}

// (lean) an UNPACK of the pieces' formats -- no mask, STMOD 0 or 1 (the row added), the cycle not filling, not V4-5 -- into the walk's
// VU1, the words vu1.cpp's `unpack` writes, one loop per format; false: anything else (vif1_command's)
template <uint32_t VN, uint32_t EB, bool USN, bool ADD>
void fast_unpack_t(vu1::Vu1& vu, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    for (uint32_t n = 0; n < num; ++n) {
        uint32_t e[4] = {0, 0, 0, 0};
        for (uint32_t k = 0; k <= VN; ++k, d += EB) {
            if constexpr (EB == 4) std::memcpy(&e[k], d, 4);
            else if constexpr (EB == 2) {
                uint16_t h;
                std::memcpy(&h, d, 2);
                e[k] = USN ? h : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(h)));
            } else {
                e[k] = USN ? *d : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(*d)));
            }
        }
        uint32_t v[4];
        if constexpr (VN == 0) v[0] = v[1] = v[2] = v[3] = e[0];
        else if constexpr (VN == 1) v[0] = e[0], v[1] = e[1], v[2] = e[0], v[3] = e[1];
        else if constexpr (VN == 2) v[0] = e[0], v[1] = e[1], v[2] = e[2], v[3] = e[0];
        else v[0] = e[0], v[1] = e[1], v[2] = e[2], v[3] = e[3];
        if constexpr (ADD)
            for (int c = 0; c < 4; ++c) v[c] += vu.row[c];
        const uint32_t dest = (addr + (n / wl) * cl + n % wl) & 0x3ff;
        std::memcpy(&vu.st.mem[dest * 16], v, 16);
    }
}
template <uint32_t VN, uint32_t EB>
void fast_unpack_f(vu1::Vu1& vu, bool usn, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    if (vu.mode == 1) {
        if (usn) fast_unpack_t<VN, EB, true, true>(vu, addr, num, wl, cl, d);
        else fast_unpack_t<VN, EB, false, true>(vu, addr, num, wl, cl, d);
    } else {
        if (usn) fast_unpack_t<VN, EB, true, false>(vu, addr, num, wl, cl, d);
        else fast_unpack_t<VN, EB, false, false>(vu, addr, num, wl, cl, d);
    }
}
// (tfrag_stage_on) fast_unpack's test and its VIF part, no memory written: the VU1 stage unpacks the tag (tfrag_stage_tag)
bool fast_unpack_regs(vu1::Vu1& vu, uint32_t code, const uint8_t* d) {
    const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
    const uint32_t vl = cmd & 3, wl = vu.wl == 0 ? 1 : vu.wl;
    if ((cmd & 0x10) != 0 || vu.mode > 1 || vl == 3 || wl > vu.cl || d == nullptr) return false;
    if ((imm & 0x8000) == 0) ++vu.st.data_gen;
    return true;
}
bool fast_unpack(vu1::Vu1& vu, uint32_t code, const uint8_t* d) {
    const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
    const uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3;
    const uint32_t cl = vu.cl, wl = vu.wl == 0 ? 1 : vu.wl;
    if ((cmd & 0x10) != 0 || vu.mode > 1 || vl == 3 || wl > cl || d == nullptr) return false;
    const uint32_t num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff;
    const bool usn = (imm & 0x4000) != 0;
    uint32_t addr = imm & 0x3ff;
    if ((imm & 0x8000) != 0) addr += vu.tops;
    else ++vu.st.data_gen;
    static void (*const fns[4][3])(vu1::Vu1&, bool, uint32_t, uint32_t, uint32_t, uint32_t, const uint8_t*) = {
        {fast_unpack_f<0, 4>, fast_unpack_f<0, 2>, fast_unpack_f<0, 1>}, {fast_unpack_f<1, 4>, fast_unpack_f<1, 2>, fast_unpack_f<1, 1>},
        {fast_unpack_f<2, 4>, fast_unpack_f<2, 2>, fast_unpack_f<2, 1>}, {fast_unpack_f<3, 4>, fast_unpack_f<3, 2>, fast_unpack_f<3, 1>}};
    fns[vn][vl](vu, usn, addr, num, wl, cl, d);
    return true;
}

// (lean, tfrag_direct_lean) a tag of the tfrag chain: until the run's first piece starts, VU1's and followed (the textures, the view,
// the MPG and start 0x000, the constants: the clipping program later reads what VU1 has of them); then the pieces' tags the walk's
// alone -- their unpacks into the walk's VU1, a start's record straight from its memory -- with the VIF's state handed on before
// anything VU1 takes; from an MPG of another program on (the clipping program), VU1's, not followed. Nothing of the pieces' memory
// is handed on: nothing reads it (docs/mrp-world.md, "The world off VU1").
uint32_t lean_tag(Model& m, uint32_t tadr, bool dump) {
    uint32_t q[4];
    std::memcpy(q, dma_ptr(tadr), 16);
    const uint32_t qwc = q[0] & 0xffff, id = (q[0] >> 28) & 7;
    const uint8_t* d = (id == 1 || id == 3) && qwc != 0 ? dma_ptr(id == 1 ? tadr + 16 : q[1]) : nullptr;
    const uint32_t nd = d != nullptr ? qwc * 16 : 0;
    const uint32_t next = id == 1 ? tadr + 16 + qwc * 16 : id == 3 ? tadr + 16 : id == 2 ? q[1] : 0;
    ++g_st.tags;
    if (dump) std::fprintf(stderr, "[tfrag-direct] lean tag %08x id %u qwc %u%s\n", tadr, id, qwc, m.lean_foreign ? " (another program's)" : "");
    if (m.lean_foreign) {
        ++g_st.let;
        return tadr;
    }
    uint32_t c = 0, nstart = 0;
    bool piece = false, mpg_in = false;
    const bool split = each_code_tag(m.vu.cl, m.vu.wl, q, d, nd, [&](uint32_t code, const uint8_t*, uint32_t) {
        const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
        if (cmd == 0x14 || cmd == 0x15) {
            ++nstart;
            if (tfrag_start_known(imm)) piece = true, c |= kEffect;
            else c |= kOther;
        } else if (cmd == 0x17) {
            c |= kOther;
        } else if (cmd == 0x4a) {
            mpg_in = true, c |= kGs;
        } else if (cmd == 0x50 || cmd == 0x51 || cmd == 0x06 || cmd == 0x07) {
            c |= kGs;
        } else if (cmd == 0x01 || cmd == 0x02 || cmd == 0x03 || cmd == 0x04 || cmd == 0x05 || cmd == 0x20 || cmd == 0x30 || cmd == 0x31 || cmd >= 0x60) {
            c |= kEffect;
        }
        return true;
    });
    if (piece && !m.lean_pieces && split && nstart == 1 && (c & (kGs | kOther)) == 0) {
        image_check(m);
        m.lean_pieces = m.img_near && m.img_far;  // (the tfrag program in the micro memory: the pieces the walk's from here)
        if (!m.lean_pieces && !m.lean_said) {
            m.lean_said = true;
            std::fprintf(stderr, "[tfrag-direct] a piece starts without the tfrag program loaded: the run left to VU1\n");
        }
    }
    const bool take = m.lean_pieces && split && (c & (kGs | kOther)) == 0 && nstart <= 1 && next != 0;
    if (!take) {  // VU1's: the walk's VIF state handed on first, the tag followed
        TfragVif v;
        tfrag_vif_of(m.vu, v);
        sync(m, v, m.set, m.gen, false);
        m.set = m.gen = 0;
        if ((c & (kEffect | kOther)) != 0 || mpg_in || !split) {
            thread_local std::vector<uint8_t> buf;
            buf.resize(16 + nd);
            std::memset(buf.data(), 0, 8);
            std::memcpy(buf.data() + 8, &q[2], 8);
            if (nd != 0) std::memcpy(buf.data() + 16, d, nd);
            if (tfrag_stage_on() && g_link.raw != nullptr && !m.lean_foreign) g_link.raw(v, 1, buf.data(), static_cast<uint32_t>(buf.size()));
            each_code(m.vu, buf.data(), static_cast<uint32_t>(buf.size()), [&](uint32_t code, const uint8_t* dd, uint32_t) {
                follow(m, code, dd);
                return true;
            });
            if (mpg_in) {
                image_check(m);
                if (m.img_main) m.lean_main = true;
                else if (m.lean_main) m.lean_foreign = true;  // (another program after the tfrag program's: the clipping program)
            }
        }
        ++g_st.let;
        return tadr;
    }
    const bool stage = tfrag_stage_on() && g_link.raw != nullptr;
    TfragVif v0;
    if (stage) tfrag_vif_of(m.vu, v0);
    const uint64_t records0 = g_st.records;
    each_code_tag(m.vu.cl, m.vu.wl, q, d, nd, [&](uint32_t code, const uint8_t* dd, uint32_t) {
        const uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd == 0x14 || cmd == 0x15) {
            if (!tfrag_start(m, code & 0xffff, false)) {
                static int said = 0;
                if (said++ < 4) std::fprintf(stderr, "[tfrag-direct] lean: start %03x at base %03x: no record\n", code & 0xffff, m.vu.tops);
                start_vif(m.vu, code & 0xffff);
            }
            return true;
        }
        if (!(cmd >= 0x60 && (stage ? fast_unpack_regs(m.vu, code, dd) : fast_unpack(m.vu, code, dd)))) vu1::vif1_command(m.vu, code, dd, {});
        m.set |= set_of(cmd);
        if (cmd >= 0x60 && (code & 0x8000) == 0) ++m.gen;
        return true;
    });
    if (stage) {  // (the tag as it is, with the VIF's state before it: the VU1 stage unpacks it and makes its record -- the tag's start
                  // a record or not as here, the world's mark before it as record_raw's)
        thread_local std::vector<uint8_t> raw;
        raw.resize(16 + nd);
        std::memcpy(raw.data(), q, 16);
        if (nd != 0) std::memcpy(raw.data() + 16, d, nd);
        g_link.raw(v0, g_st.records != records0 ? 2u : 0u, raw.data(), static_cast<uint32_t>(raw.size()));
    }
    ++g_st.taken;
    return next;
}

}  // namespace

void tfrag_direct_install(const TfragDirectLink& link) { g_link = link; }

void tfrag_stage_tag(const uint8_t* d, uint32_t qwc, bool follow, void (*emit)(uint32_t start, uint32_t base, const uint8_t* mem)) {
    static std::unique_ptr<vu1::Vu1> own = std::make_unique<vu1::Vu1>();  // (the VU1 stage's thread)
    vu1::Vu1& vu = *own;
    TfragVif v;
    std::memcpy(&v, d, sizeof v);
    tfrag_vif_to(v, 0x1ff, vu);
    const uint8_t* p = d + sizeof v;
    const uint32_t n = qwc * 16 - static_cast<uint32_t>(sizeof v);
    // a code on that VU1: an unpack fast_unpack's (the words vif1_command's unpack writes, without its hook -- vu1::g_unpack_hook, the
    // mobys' jobs, keeps state of the VU1 stage's own unpacks: it must not see these), the rest vif1_command's
    static uint64_t slow = 0;
    const auto replay = [&](uint32_t code, const uint8_t* dd) {
        if (((code >> 24) & 0x7f) >= 0x60) {
            if (fast_unpack(vu, code, dd)) return;
            if ((++slow & (slow - 1)) == 0) std::fprintf(stderr, "[tfrag-stage] %llu unpacks through vif1_command\n", static_cast<unsigned long long>(slow));
        }
        vu1::vif1_command(vu, code, dd, {});
    };
    if (follow) {  // (follow's codes on the VU1: its unpacks and starts)
        each_code(vu, p, n, [&](uint32_t code, const uint8_t* dd, uint32_t) {
            const uint32_t cmd = (code >> 24) & 0x7f;
            if (cmd == 0x14 || cmd == 0x15) start_vif(vu, code & 0xffff);
            else if (cmd != 0x4a && cmd != 0x17 && cmd != 0x50 && cmd != 0x51) replay(code, dd);
            return true;
        });
        return;
    }
    uint32_t q[4];  // (lean_tag's codes, each start's record as tfrag_start's)
    std::memcpy(q, p, 16);
    each_code_tag(vu.cl, vu.wl, q, n > 16 ? p + 16 : nullptr, n - 16, [&](uint32_t code, const uint8_t* dd, uint32_t) {
        const uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd == 0x14 || cmd == 0x15) {
            const uint32_t base = vu.tops & 0x3ff;
            if (base == 0 || base == kTfragImageQw) emit(code & 0xffff, base, vu.st.mem.data());
            start_vif(vu, code & 0xffff);
            return true;
        }
        replay(code, dd);
        return true;
    });
}

uint32_t tfrag_direct_tag(uint32_t tadr, bool dump) {
    Model& m = model();
    const bool shadow = tfrag_direct_shadow();
    if (!m.active) {
        m.active = true;
        m.aborted = false;
        ++g_st.runs;
        std::memset(m.own, 0, sizeof m.own);
        m.known = 0;
        m.set = m.gen = 0;
        m.vu.mode = 0;  // (the tfrag chain's first unpacks expect no row added: VU1's checked at the begin item)
        m.lean_pieces = m.lean_main = m.lean_foreign = false;
        TfragVif v;
        tfrag_vif_of(m.vu, v);
        if (g_link.begin != nullptr) g_link.begin(v);
    }
    if (tfrag_direct_lean()) return lean_tag(m, tadr, dump);
    uint32_t q[4];
    std::memcpy(q, dma_ptr(tadr), 16);
    const uint32_t qwc = q[0] & 0xffff, id = (q[0] >> 28) & 7;
    thread_local std::vector<uint8_t> buf;
    const size_t nd = id == 1 || id == 3 ? static_cast<size_t>(qwc) * 16 : 0;
    buf.resize(16 + nd);
    std::memset(buf.data(), 0, 8);
    std::memcpy(buf.data() + 8, &q[2], 8);
    if (nd != 0) std::memcpy(buf.data() + 16, dma_ptr(id == 1 ? tadr + 16 : q[1]), nd);
    const uint8_t* p = buf.data();
    const uint32_t n = static_cast<uint32_t>(buf.size());
    ++g_st.tags;
    if (dump) std::fprintf(stderr, "[tfrag-direct] tag %08x id %u qwc %u\n", tadr, id, qwc);
    uint32_t nstart = 0;
    const uint32_t c = classify(m.vu, p, n, nstart);
    const uint32_t next = id == 1 ? tadr + 16 + qwc * 16 : id == 3 ? tadr + 16 : id == 2 ? q[1] : 0;
    // (VU1's: a run given up, a tag with something besides the walk's codes, more than one start, a start of another program, a tag
    // that does not go on to another)
    const bool vu1 = m.aborted || (c & kOther) != 0 || ((c & kGs) != 0 && (c & kEffect) != 0) || nstart > 1 || next == 0;
    if ((c & kEffect) == 0 || vu1) {
        if ((c & kEffect) == 0 && (c & kGs) != 0)  // (an MPG's code kept)
            each_code(m.vu, p, n, [&](uint32_t code, const uint8_t* d, uint32_t) {
                if (((code >> 24) & 0x7f) == 0x4a) mpg(m, code, d);
                return true;
            });
        if ((c & (kEffect | kOther)) != 0) {
            TfragVif v;
            tfrag_vif_of(m.vu, v);
            sync(m, v, m.set, m.gen, shadow);
            m.set = m.gen = 0;
            each_code(m.vu, p, n, [&](uint32_t code, const uint8_t* d, uint32_t) {
                follow(m, code, d);
                return true;
            });
        }
        ++g_st.let;
        return tadr;
    }
    // the walk's: its codes on the walk's VU1; at a start of the tfrag program its record, unless it reads what the run did not write
    TfragVif before;
    tfrag_vif_of(m.vu, before);
    const uint32_t set_before = m.set, gen_before = m.gen;
    bool to_vu1 = false;
    each_code(m.vu, p, n, [&](uint32_t code, const uint8_t* d, uint32_t) {
        const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
        if (dump) std::fprintf(stderr, "[tfrag-direct]   %08x\n", code);
        if (to_vu1) {
            follow(m, code, d);
            return true;
        }
        if (cmd == 0x14 || cmd == 0x15) {
            if ((m.known & kTfragSetBase) == 0 || (m.known & (kTfragSetOfst | kTfragSetStart)) == 0) {
                give_up(m, before, set_before, gen_before, shadow);
                return false;
            }
            image_check(m);
            if ((tfrag_far(imm) ? m.img_far : m.img_near) && tfrag_start(m, imm, shadow)) return true;
            // VU1 runs the start: what the walk wrote before this tag handed on, the tag let through
            ++g_st.fallback;
            sync(m, before, set_before, gen_before, shadow);
            m.set = m.gen = 0;
            to_vu1 = true;
            follow(m, code, d);
            return true;
        }
        if (cmd >= 0x60) {
            const bool masked = (cmd & 0x10) != 0, flg = (imm & 0x8000) != 0;
            if ((m.known & kTfragSetCycle) == 0 || (masked && (m.known & (kTfragSetMask | kTfragSetCol)) != (kTfragSetMask | kTfragSetCol)) ||
                (m.vu.mode != 0 && (m.known & kTfragSetRow) == 0) ||
                (flg && ((m.known & kTfragSetBase) == 0 || (m.known & (kTfragSetOfst | kTfragSetStart)) == 0))) {
                give_up(m, before, set_before, gen_before, shadow);
                return false;
            }
            if (!flg) ++m.gen;
            unpack_dests(m.vu, code, [&](uint32_t q) {
                dirty_mark(m, q);
                m.writer[q] = flg ? m.piece : 0;
            });
        }
        vu1::vif1_command(m.vu, code, d, {});
        m.set |= set_of(cmd);
        m.known |= set_of(cmd);
        return true;
    });
    if (m.aborted) {
        ++g_st.let;
        return tadr;
    }
    if (to_vu1 || shadow) {
        ++g_st.let;
        return tadr;
    }
    ++g_st.taken;
    return next;
}

void tfrag_direct_end() {
    Model& m = model();
    if (!m.active) return;
    m.active = false;
    TfragVif v;
    tfrag_vif_of(m.vu, v);
    sync(m, v, m.set, m.gen, tfrag_direct_shadow());
    m.set = m.gen = 0;
    g_st.clip_max = std::max(g_st.clip_max, g_st.clip_run);
    g_st.clip_full += g_st.clip_run >= 127;
    g_st.clip_run = 0;
    report();
}

}  // namespace rac2::mrp
