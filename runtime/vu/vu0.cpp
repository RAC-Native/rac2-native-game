#include <runtime/vu/vu0.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_prof.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace rac2::vu0 {

namespace {
// Testing (RAC2_VU0_CHAIN=1): a hash of the VU0 state where each run stops (it waits on the EE, or ends), every 16th stop -- the
// same for two runs of the game that did the same, whichever way the program ran (the exact ports or the fast ones)
uint64_t g_chain = 0xcbf29ce484222325ull;
uint64_t g_chain_n = 0;
bool chain_on() {
    static const bool on = std::getenv("RAC2_VU0_CHAIN") != nullptr;
    return on;
}
void chain_add(const VUState& st) {
    if ((g_chain_n++ & 15) != 0) return;
    auto fnv = [](uint64_t h, const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
        return h;
    };
    uint64_t h = g_chain;
    h = fnv(h, st.vf.data(), sizeof(st.vf));
    h = fnv(h, st.vi.data(), sizeof(st.vi));
    h = fnv(h, &st.acc, sizeof(st.acc));
    h = fnv(h, &st.q, 4);
    h = fnv(h, &st.i, 4);
    h = fnv(h, &st.macflag, 12);
    h = fnv(h, st.mem.data(), 4096);
    g_chain = h;
}
uint64_t g_micro_gen = 1;  // counts the writes of the micro memory and the registered ports: port_for's memo is valid for one value
}

namespace detail {
Vu0 g_instance = [] {
    Vu0 x;
    x.st.vf[0].f[3] = 1.0f;
    return x;
}();
}  // namespace detail

namespace {
uint64_t fnv_words(const uint64_t* words, uint32_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint32_t i = 0; i < n; ++i)
        for (int b = 0; b < 8; ++b) {
            h ^= (words[i] >> (8 * b)) & 0xff;
            h *= 0x100000001b3ull;
        }
    return h;
}
// Testing (RAC2_VU0_DUMP_SETS=<dir>): every distinct MPG the game sends to VU0, one file each (the generators' input):
// <dir>/vu0set_<micro address>_<n instructions>_<fnv1a64 of them>.bin
void dump_set(uint32_t at, uint32_t num, const std::vector<uint32_t>& words, size_t i) {
    static const char* const dir = std::getenv("RAC2_VU0_DUMP_SETS");
    if (dir == nullptr || i + 2 * static_cast<size_t>(num) > words.size()) return;
    std::vector<uint64_t> w(num);
    for (uint32_t k = 0; k < num; ++k) w[k] = words[i + 2 * k] | (static_cast<uint64_t>(words[i + 2 * k + 1]) << 32);
    const uint64_t h = fnv_words(w.data(), num);
    static std::set<uint64_t> done;
    if (!done.insert(h).second) return;
    char path[512];
    std::snprintf(path, sizeof path, "%s/vu0set_%03x_%03x_%016llx.bin", dir, at, num, static_cast<unsigned long long>(h));
    if (FILE* f = std::fopen(path, "wb")) {
        std::fwrite(w.data(), 8, num, f);
        std::fclose(f);
    }
}

// Testing (RAC2_VU_FALLBACK=1): the VU0 programs that ran on the interpreter (no port registered for their code), by start
// address and the hash of the whole micro memory: starts, instructions, time; printed at exit.
struct Fallback {
    uint64_t starts = 0, insns = 0, ns = 0;
};
std::map<std::pair<uint32_t, uint64_t>, Fallback>& fallbacks() {
    static std::map<std::pair<uint32_t, uint64_t>, Fallback> m;
    return m;
}
Fallback* g_fb_cur = nullptr;  // the running program's entry while it runs on the interpreter
bool fallback_on() {
    static const bool on = std::getenv("RAC2_VU_FALLBACK") != nullptr;
    return on;
}
// a stretch of a program's run: its instructions and time added to the fallback entry, if any
struct FbScope {
    Fallback* e;
    uint64_t i0;
    std::chrono::steady_clock::time_point t0;
    explicit FbScope(const VuMicroRun& r) : e(g_fb_cur), i0(r.pipe().issued) {
        if (e != nullptr) t0 = std::chrono::steady_clock::now();
    }
    void done(const VuMicroRun& r) {
        if (e == nullptr) return;
        e->insns += r.pipe().issued - i0;
        e->ns += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
        e = nullptr;
    }
};

// Testing (RAC2_VU0_CAPTURE=<dir>): the state a VU0 program starts on (registers, data and micro memory), at most 64 per
// (start, micro image), spread over the calls (every 3rd), for the oracle's proof of the ported programs. vu1.cpp's
// capture format with VU0's sizes: header 'VU0' 1, start, 0, 0; vf; vi; ACC; Q I R P; MAC status clip 0; 4 KB data; 4 KB micro.
void capture(const Vu0& v, uint32_t addr) {
    static const char* const dir = std::getenv("RAC2_VU0_CAPTURE");
    if (dir == nullptr) return;
    static std::map<std::pair<uint32_t, uint64_t>, std::pair<int, int>> seen;
    static int total = 0;
    const uint64_t h = fnv_words(v.micro.data(), static_cast<uint32_t>(v.micro.size()));
    auto& e = seen[{addr, h}];
    if (total >= 4000 || e.second >= 64 || (e.first++ % 3) != 0) return;
    ++e.second;
    char path[512];
    std::snprintf(path, sizeof path, "%s/vu0_%016llx_%03x_%04d.bin", dir, static_cast<unsigned long long>(h), addr, total++);
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return;
    const VUState& st = v.st;
    const uint32_t hdr[4] = {0x01305556u, addr, 0, 0};
    std::fwrite(hdr, 4, 4, f);
    std::fwrite(st.vf.data(), sizeof(VUVector), 32, f);
    std::fwrite(st.vi.data(), 2, 16, f);
    std::fwrite(&st.acc, sizeof(VUVector), 1, f);
    const float fr[4] = {st.q, st.i, st.r, st.p};
    std::fwrite(fr, 4, 4, f);
    const uint32_t fl[4] = {st.macflag, st.statusflag, st.clipflag, 0};
    std::fwrite(fl, 4, 4, f);
    std::fwrite(st.mem.data(), 1, 4096, f);
    std::fwrite(v.micro.data(), 8, v.micro.size(), f);
    std::fclose(f);
}
}  // namespace

void vif0_send_chain(uint32_t tadr, bool tte) {
    std::vector<uint32_t> words;
    for (int guard = 0; guard < 4096; ++guard) {
        const uint64_t tag = ee_read<uint64_t>(tadr);
        const uint32_t qwc = static_cast<uint32_t>(tag & 0xffff), id = static_cast<uint32_t>(tag >> 28) & 7;
        const uint32_t ta = static_cast<uint32_t>(tag >> 32) & 0x7ffffff0u;
        if (tte) {
            words.push_back(ee_read<uint32_t>(tadr + 8));
            words.push_back(ee_read<uint32_t>(tadr + 12));
        }
        uint32_t from = 0;
        bool end = false;
        switch (id) {
        case 0: from = ta; end = true; break;                          // refe
        case 1: from = tadr + 16; tadr += 16 + qwc * 16; break;         // cnt
        case 2: from = tadr + 16; tadr = ta; break;                     // next
        case 3: case 4: from = ta; tadr += 16; break;                   // ref / refs
        case 7: from = tadr + 16; end = true; break;                    // end
        default: end = true; break;
        }
        for (uint32_t k = 0; k < qwc * 4; ++k) words.push_back(ee_read<uint32_t>(from + 4 * k));
        if (end) break;
    }
    auto& mm = global().micro;
    for (size_t i = 0; i < words.size();) {
        const uint32_t code = words[i++];
        const uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd == 0x4a) {  // MPG
            uint32_t num = (code >> 16) & 0xff;
            if (num == 0) num = 256;
            const uint32_t at = code & 0xffff;
            dump_set(at, num, words, i);
            for (uint32_t k = 0; k < num && i + 1 < words.size(); ++k, i += 2)
                if (at + k < mm.size()) {
                    mm[at + k] = words[i] | (static_cast<uint64_t>(words[i + 1]) << 32);
                    ++g_micro_gen;
                }
        } else if (cmd != 0 && cmd != 1 && cmd != 0x10 && cmd != 0x11 && cmd != 0x13) {
            static bool once = false;
            if (!once) std::fprintf(stderr, "[vu0] VIF0 code %08x not handled\n", code);
            once = true;
            break;
        }
    }
}

namespace {
struct Port {
    uint32_t addr, n;
    uint64_t hash;
    VuNativeStep step;
    const char* name;
};
std::vector<Port>& ports() {
    static std::vector<Port> p;
    return p;
}
uint64_t code_hash(const uint64_t* words, uint32_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint32_t i = 0; i < n; ++i)
        for (int b = 0; b < 8; ++b) {
            h ^= (words[i] >> (8 * b)) & 0xff;
            h *= 0x100000001b3ull;
        }
    return h;
}
// the port for the code at each pc of the micro memory, found on demand, valid while the micro memory and the registered ports stay as
// they are (g_micro_gen)
VuNativeStep port_for(uint32_t addr) {
    static const bool interp = std::getenv("RAC2_VU0_INTERP") != nullptr;  // testing: the interpreter always
    if (interp) return nullptr;
    static uint64_t gen = 0;
    static std::array<VuNativeStep, 512> step{};
    static std::array<bool, 512> known{};
    if (gen != g_micro_gen) {
        gen = g_micro_gen;
        known.fill(false);
    }
    addr &= 0x1ff;
    if (!known[addr]) {
        const auto& m = global().micro;
        const Port* found = nullptr;
        for (const Port& p : ports())
            if (addr >= p.addr && addr < p.addr + p.n && p.addr + p.n <= m.size() && code_hash(m.data() + p.addr, p.n) == p.hash) {
                found = &p;
                break;
            }
        if (found != nullptr)
            for (uint32_t k = found->addr; k < found->addr + found->n; ++k) {
                step[k] = found->step;
                known[k] = true;
            }
        step[addr] = found != nullptr ? found->step : nullptr;
        known[addr] = true;
    }
    return step[addr];
}
}  // namespace

namespace {
// Testing (RAC2_VU0_DUMP_IMAGES=<dir>): each micro image a program ran on the interpreter on (img_<hash>.bin, 512 instructions),
// its starts (starts.txt) and the code the runs went through (cover_<hash>.txt: x a pc run, j a pc a taken jump landed on): the input of
// tools/codegen/gen_vu.py
const char* dump_dir() {
    static const char* const d = std::getenv("RAC2_VU0_DUMP_IMAGES");
    return d;
}
struct Cover {
    std::set<uint32_t> ran, jumps;
    bool grew = false;
};
std::map<uint64_t, Cover>& covers() {
    static std::map<uint64_t, Cover> m;
    return m;
}
Cover* g_cover = nullptr;  // the running program's, while it runs on the interpreter
uint64_t g_cover_hash = 0;
void dump_start(const Vu0& v, uint32_t addr) {
    g_cover = nullptr;
    if (dump_dir() == nullptr) return;
    const uint64_t h = fnv_words(v.micro.data(), static_cast<uint32_t>(v.micro.size()));
    static std::set<uint64_t> written;
    static std::set<std::pair<uint64_t, uint32_t>> starts;
    char path[512];
    if (written.insert(h).second) {
        std::snprintf(path, sizeof path, "%s/img_%016llx.bin", dump_dir(), static_cast<unsigned long long>(h));
        if (FILE* f = std::fopen(path, "wb")) { std::fwrite(v.micro.data(), 8, v.micro.size(), f); std::fclose(f); }
    }
    if (starts.insert({h, addr}).second) {
        std::snprintf(path, sizeof path, "%s/starts.txt", dump_dir());
        if (FILE* f = std::fopen(path, "a")) { std::fprintf(f, "%016llx %03x\n", static_cast<unsigned long long>(h), addr); std::fclose(f); }
    }
    g_cover = &covers()[h];
    g_cover_hash = h;
    g_cover->ran.insert(addr);
}
void dump_flush() {
    if (g_cover == nullptr || !g_cover->grew) return;
    g_cover->grew = false;
    char path[512];
    std::snprintf(path, sizeof path, "%s/cover_%016llx.txt", dump_dir(), static_cast<unsigned long long>(g_cover_hash));
    if (FILE* f = std::fopen(path, "w")) {
        for (uint32_t pc : g_cover->ran) std::fprintf(f, "x %03x\n", pc);
        for (uint32_t pc : g_cover->jumps) std::fprintf(f, "j %03x\n", pc);
        std::fclose(f);
    }
}
// one step of the running program; testing: the coverage (above), and (RAC2_VU0_VERIFY=1) a port's step checked against the
// interpreter from the same state
bool step_once(Vu0& v) {
    static const bool verify = std::getenv("RAC2_VU0_VERIFY") != nullptr;
    if (verify && v.run.ported()) {
        static VUState* shadow_st = new VUState();
        *shadow_st = v.st;
        VuMicroRun sh = v.run.shadow(*shadow_st);
        std::vector<uint32_t> kicks;
        const uint32_t pc0 = v.run.pc();
        const bool r = v.run.step();
        bool rs = true;
        while (sh.pipe().issued < v.run.pipe().issued && (rs = sh.step())) {
        }
        static uint64_t steps = 0, bad = 0;
        ++steps;
        const bool same = sh.pc() == v.run.pc() && std::memcmp(shadow_st->vf.data(), v.st.vf.data(), sizeof v.st.vf) == 0 && shadow_st->vi == v.st.vi &&
                          std::memcmp(&shadow_st->acc, &v.st.acc, 16) == 0 && std::memcmp(&shadow_st->q, &v.st.q, 4) == 0 &&
                          shadow_st->macflag == v.st.macflag && shadow_st->statusflag == v.st.statusflag && shadow_st->clipflag == v.st.clipflag &&
                          std::memcmp(shadow_st->mem.data(), v.st.mem.data(), 4096) == 0;
        if (!same && bad++ < 10) {
            std::fprintf(stderr, "[vu0-verify] the step from pc %03x differs: pc %03x / %03x\n", pc0, sh.pc(), v.run.pc());
            for (int k = 0; k < 32; ++k)
                if (std::memcmp(&shadow_st->vf[k], &v.st.vf[k], 16) != 0)
                    std::fprintf(stderr, "[vu0-verify]   vf%d %08x %08x %08x %08x / %08x %08x %08x %08x\n", k, shadow_st->vf[k].u[0], shadow_st->vf[k].u[1],
                                 shadow_st->vf[k].u[2], shadow_st->vf[k].u[3], v.st.vf[k].u[0], v.st.vf[k].u[1], v.st.vf[k].u[2], v.st.vf[k].u[3]);
            for (int k = 0; k < 16; ++k)
                if (shadow_st->vi[k] != v.st.vi[k]) std::fprintf(stderr, "[vu0-verify]   vi%d %04x / %04x\n", k, static_cast<uint16_t>(shadow_st->vi[k]), static_cast<uint16_t>(v.st.vi[k]));
        }
        if ((steps & 0xfffff) == 0) std::fprintf(stderr, "[vu0-verify] %llu port steps compared, %llu differ\n", static_cast<unsigned long long>(steps), static_cast<unsigned long long>(bad));
        (void)rs;
        return r;
    }
    if (g_cover == nullptr) return v.run.step();
    const uint32_t pc = v.run.pc();
    const bool r = v.run.step();
    const uint32_t to = v.run.pc();
    if (to < 512) {
        if (g_cover->ran.insert(to).second) g_cover->grew = true;
        if (to != pc + 1 && g_cover->jumps.insert(to).second) g_cover->grew = true;
    }
    return r;
}
}  // namespace

void register_program(uint32_t addr, uint32_t n, uint64_t hash, VuNativeStep step, const char* name) {
    for (const Port& p : ports())
        if (p.step == step) return;
    ports().push_back(Port{addr, n, hash, step, name});
    ++g_micro_gen;
}

bool running() { return global().run.running(); }

uint64_t chain_hash() { return g_chain; }

void fallback_report() {
    if (!fallback_on()) return;
    for (const auto& kv : fallbacks())
        std::fprintf(stderr, "[vu-fallback] vu0 start %03x micro %016llx: %llu starts, %llu instructions, %.1f ms on the interpreter\n", kv.first.first,
                     static_cast<unsigned long long>(kv.first.second), static_cast<unsigned long long>(kv.second.starts), static_cast<unsigned long long>(kv.second.insns),
                     static_cast<double>(kv.second.ns) / 1e6);
    if (fallbacks().empty()) std::fprintf(stderr, "[vu-fallback] vu0: every program ran as a port\n");
}

void drain() {
    Vu0& v = global();
    if (!v.run.running()) return;
    vuprof::Scope prof(0);
    FbScope fb(v.run);
    const uint64_t i0 = v.run.pipe().issued;
    for (uint64_t n = 0; n < 50'000'000 && step_once(v); ++n) {
    }
    v.run.finish();
    dump_flush();
    prof.insns = v.run.pipe().issued - i0;
    fb.done(v.run);
}

void run_until_blocked() {
    Vu0& v = global();
    vuprof::Scope prof(0);
    const uint64_t i0 = v.run.pipe().issued;
    FbScope fb(v.run);
    struct Done {
        Vu0& v;
        vuprof::Scope& p;
        uint64_t i0;
        FbScope& fb;
        ~Done() {
            p.insns = v.run.pipe().issued - i0;
            fb.done(v.run);
            if (chain_on()) chain_add(v.st);
            dump_flush();
        }
    } done{v, prof, i0, fb};
    // a backward jump that finds the registers (vi, vf, ACC) as they were the last time it was
    // taken: the program spins waiting for the EE
    struct Seen {
        uint32_t target;
        std::array<int16_t, 16> vi;
        std::array<VUVector, 32> vf;
        VUVector acc;
    };
    static Seen seen[8];
    int nseen = 0;
    for (uint64_t n = 0; n < 50'000'000 && v.run.running(); ++n) {
        const uint32_t before = v.run.pc();
        const bool stepped = [&] {
            if (!vuprof::enabled()) return step_once(v);
            const uint64_t t0 = rac2_cycle_counter(), i0 = v.run.pipe().issued;
            const bool r = v.run.step();
            vuprof::counter(3).ns += rac2_cycle_counter() - t0;  // (TSC ticks here)
            ++vuprof::counter(3).runs;
            if (v.run.pipe().issued - i0 == 1) ++vuprof::counter(5).runs;  // (a call that ran one instruction: the exact step function)
            return r;
        }();
        if (!stepped) {
            v.run.finish();
            return;
        }
        const uint32_t after = v.run.pc();
        if (after < before || v.run.pipe().back_jump) {  // (a fast port runs on to its backward jump: it says so)
            int k = 0;
            while (k < nseen && seen[k].target != after) ++k;
            if (k < nseen && seen[k].vi == v.st.vi && std::memcmp(seen[k].vf.data(), v.st.vf.data(), sizeof(seen[k].vf)) == 0 &&
                std::memcmp(&seen[k].acc, &v.st.acc, sizeof(VUVector)) == 0)
                return;
            if (k == nseen) {
                if (nseen == 8) k = 0;  // (more loops than slots: the oldest reused)
                else ++nseen;
            }
            seen[k].target = after;
            seen[k].vi = v.st.vi;
            seen[k].vf = v.st.vf;
            seen[k].acc = v.st.acc;
        }
    }
}

void call(uint32_t addr) {
    Vu0& v = global();
    drain();
    if (vuprof::enabled()) ++vuprof::starts()[addr];
    const uint64_t t0 = vuprof::enabled() ? rac2_cycle_counter() : 0;
    const VuNativeStep port = port_for(addr);
    if (vuprof::enabled()) {
        vuprof::counter(4).ns += rac2_cycle_counter() - t0;
        ++vuprof::counter(4).runs;
    }
    capture(v, addr);
    g_fb_cur = nullptr;
    if (port == nullptr && fallback_on()) {
        Fallback& e = fallbacks()[{addr, fnv_words(v.micro.data(), static_cast<uint32_t>(v.micro.size()))}];
        ++e.starts;
        g_fb_cur = &e;
    }
    if (port == nullptr) dump_start(v, addr);
    else g_cover = nullptr;
    v.run.start(v.st, v.micro.data(), v.micro.size(), addr, port);
    v.run.set_resolver(port_for);
    run_until_blocked();
}

// VIF0's registers (cycle, mode, mask, row, column; VU0 has no double buffer): kept in a Vu1 so that VU1's UNPACK
// code serves both (its data memory a scratch copy of VU0's 4 KB around each UNPACK)
namespace {
vu1::Vu1& vif0_regs() {
    static vu1::Vu1* r = new vu1::Vu1();
    return *r;
}
std::vector<uint8_t> g_vif0_pending;  // a code whose data the next packet completes

// The bytes a VIF0 code and its data take (0: the data not all here yet).
uint32_t vif0_one(const uint8_t* p, uint32_t n) {
    uint32_t code;
    std::memcpy(&code, p, 4);
    const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff, num = (code >> 16) & 0xff;
    vu1::Vu1& r = vif0_regs();
    uint32_t nb = vu1::vif_data_bytes(r, code);
    if (4 + nb > n) return 0;
    const uint8_t* d = p + 4;
    Vu0& v = global();
    switch (cmd) {
    case 0x14: case 0x15: call(imm); r.next_pc = imm; break;  // MSCAL / MSCALF
    case 0x17: call(r.next_pc); break;                          // MSCNT
    case 0x10: case 0x11: case 0x13: drain(); break;            // FLUSHE / FLUSH / FLUSHA: the program's end
    case 0x4a: {                                                // MPG
        const uint32_t cnt = num == 0 ? 256 : num;
        drain();
        for (uint32_t i = 0; i < cnt; ++i) std::memcpy(&v.micro[(imm + i) & 0x1ff], d + 8 * i, 8);
        ++g_micro_gen;
        break;
    }
    default:
        if (cmd >= 0x60) {  // UNPACK into VU0's data memory
            drain();
            std::memcpy(r.st.mem.data(), v.st.mem.data(), 4096);
            vu1::vif1_command(r, code & ~0x8000u /* (no double buffer) */, d, {});
            std::memcpy(v.st.mem.data(), r.st.mem.data(), 4096);
        } else {
            // STCYCL / STMOD / STMASK / STROW / STCOL; NOP, MARK and the rest without effect here
            vu1::vif1_command(r, code, d, {});
        }
        break;
    }
    return 4 + nb;
}
}  // namespace

void vif0_packet(const uint8_t* p, uint32_t n) {
    std::vector<uint8_t>& q = g_vif0_pending;
    if (!q.empty()) {
        q.insert(q.end(), p, p + n);
        std::vector<uint8_t> all;
        all.swap(q);
        vif0_packet_fresh(all.data(), static_cast<uint32_t>(all.size()));
        return;
    }
    vif0_packet_fresh(p, n);
}

void vif0_packet_fresh(const uint8_t* p, uint32_t n) {
    uint32_t i = 0;
    while (i + 4 <= n) {
        const uint32_t used = vif0_one(p + i, n - i);
        if (used == 0) {  // its data in the next packet
            g_vif0_pending.assign(p + i, p + n);
            return;
        }
        i += used;
    }
}

}  // namespace rac2::vu0
