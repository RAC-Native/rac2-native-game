#include <runtime/vu/vu0.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_prof.h>
#include <runtime/ee/ps2_fpu.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstddef>
#include <string>
#include <memory>
#include <algorithm>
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
                    const uint64_t w = words[i] | (static_cast<uint64_t>(words[i + 1]) << 32);
                    if (mm[at + k] != w) {  // (the same code loaded again keeps port_for's memo)
                        mm[at + k] = w;
                        ++g_micro_gen;
                    }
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
uint64_t micro_gen() { return g_micro_gen; }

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

namespace {
// A step that ran `n` instructions from pc t straight on and jumped back to t, through code that writes nothing but the pc (NOPs and
// branches, the tests of the branches it passed false with the registers as they are now): the registers are as they were before the
// step, the program spins on them waiting for the EE (the loop at 0x01e of the skinning program: `ibeq vi0, vi1, 0x022; nop; b 0x01e; nop`)
bool spin_iteration(const Vu0& v, uint32_t t, uint64_t n) {
    if (n < 2 || n > 16 || t + n > v.micro.size()) return false;
    for (uint32_t k = 0; k < n; ++k) {
        const uint64_t w = v.micro[t + k];
        const uint32_t lo = static_cast<uint32_t>(w), up = static_cast<uint32_t>(w >> 32);
        if (up != 0x2ffu) return false;  // (upper NOP, no I / E / M / D / T bit)
        if (lo == 0x8000033cu) {  // lower NOP
            if (k == n - 2) return false;
            continue;
        }
        if ((lo & 0x80000000u) != 0 || k == n - 1) return false;  // (no other lower op; no branch in the last delay slot)
        const uint32_t op = (lo >> 25) & 0x7f;
        int32_t imm = static_cast<int32_t>(lo & 0x7ff);
        if (imm & 0x400) imm -= 0x800;
        const uint32_t target = static_cast<uint32_t>(static_cast<int32_t>(t + k) + 1 + imm) & 0xffff;
        const int16_t a = v.st.vi[(lo >> 11) & 15], b = v.st.vi[(lo >> 16) & 15];
        bool taken;
        switch (op) {
        case 0x20: taken = true; break;
        case 0x28: taken = a == b; break;
        case 0x29: taken = a != b; break;
        case 0x2c: taken = a < 0; break;
        case 0x2d: taken = a > 0; break;
        case 0x2e: taken = a <= 0; break;
        case 0x2f: taken = a >= 0; break;
        default: return false;
        }
        if (k == n - 2) return taken && target == t;  // the jump back
        if (taken) return false;
    }
    return false;
}
}  // namespace

namespace {
// Testing: the releases of the VU0 program (each run_until_blocked: the state it starts from and the one it leaves), recorded
// (RAC2_VU0_RECORD=<file>:<skip>: 4000 of them after the first <skip>) and run again (replay_releases): a fixed benchmark of the VU0
// ports, checked against the run that recorded them.
constexpr size_t kRegBytes = offsetof(VUState, mem);
constexpr uint32_t kRecords = 4000;
void put_state(FILE* f, const VUState& st, const VuPipe& p) {
    std::fwrite(&st, 1, kRegBytes, f);
    std::fwrite(st.mem.data(), 1, 4096, f);
    std::fwrite(&p, sizeof p, 1, f);
}
bool get_state(FILE* f, VUState& st, VuPipe& p) {
    return std::fread(&st, 1, kRegBytes, f) == kRegBytes && std::fread(st.mem.data(), 1, 4096, f) == 4096 && std::fread(&p, sizeof p, 1, f) == 1;
}
struct Recorder {
    FILE* f = nullptr;
    uint64_t skip = 0, n = 0;
    uint32_t written = 0;
    Recorder() {
        const char* e = std::getenv("RAC2_VU0_RECORD");
        if (e == nullptr) return;
        std::string path(e);
        if (const size_t c = path.rfind(':'); c != std::string::npos) {
            skip = std::strtoull(path.c_str() + c + 1, nullptr, 10);
            path.resize(c);
        }
        f = std::fopen(path.c_str(), "wb");
    }
};
Recorder& recorder() {
    static Recorder r;
    return r;
}
}  // namespace

void run_until_blocked_impl();
void run_until_blocked() {
    Recorder& rec = recorder();
    if (rec.f == nullptr || rec.n++ < rec.skip) {
        run_until_blocked_impl();
        return;
    }
    Vu0& v = global();
    std::fwrite(v.micro.data(), 8, v.micro.size(), rec.f);
    put_state(rec.f, v.st, v.run.pipe());
    run_until_blocked_impl();
    put_state(rec.f, v.st, v.run.pipe());
    if (++rec.written == kRecords) {
        std::fclose(rec.f);
        rec.f = nullptr;
        std::fprintf(stderr, "[vu0] %u releases recorded\n", kRecords);
    }
}

void register_generated_programs();

int replay_releases(const char* path) {
    register_generated_programs();
    ps2fpu::enter_ee_rounding();  // (the EE thread's float mode, which the VU0 programs run in)
    struct Rec {
        std::array<uint64_t, 512> micro;
        VUState st0, st1;
        VuPipe p0, p1;
    };
    std::vector<std::unique_ptr<Rec>> recs;
    if (FILE* f = std::fopen(path, "rb")) {
        for (;;) {
            auto r = std::make_unique<Rec>();
            if (std::fread(r->micro.data(), 8, 512, f) != 512 || !get_state(f, r->st0, r->p0) || !get_state(f, r->st1, r->p1)) break;
            recs.push_back(std::move(r));
        }
        std::fclose(f);
    }
    if (recs.empty()) return 1;
    Vu0& v = global();
    uint64_t bad = 0;
    double best = 1e30;
    double best_setup = 1e30;
    const int reps = std::getenv("RAC2_VU0_REPLAY_REPS") != nullptr ? std::atoi(std::getenv("RAC2_VU0_REPLAY_REPS")) : 60;
    const bool run_only = std::getenv("RAC2_VU0_REPLAY_REPS") != nullptr;  // (profiling: no setup-only passes)
    for (int rep = 0; rep < reps; ++rep) {
        const bool setup_only = !run_only && (rep & 1) != 0;  // (every other pass: the restoring alone, subtracted)
        const auto t0 = std::chrono::steady_clock::now();
        for (const auto& r : recs) {
            if (v.micro != r->micro) {
                v.micro = r->micro;
                ++g_micro_gen;
            }
            std::memcpy(static_cast<void*>(&v.st), &r->st0, kRegBytes);
            std::memcpy(v.st.mem.data(), r->st0.mem.data(), 4096);
            v.run.start(v.st, v.micro.data(), v.micro.size(), r->p0.pc, port_for(r->p0.pc));
            v.run.set_resolver(port_for);
            v.run.set_pipe(r->p0);
            if (setup_only) continue;
            run_until_blocked_impl();
            if (rep == 0) {
                const VuPipe& a = v.run.pipe();
                const VuPipe& b = r->p1;
                const bool same = std::memcmp(&v.st, &r->st1, offsetof(VUState, mac_visible)) == 0 && std::memcmp(v.st.mem.data(), r->st1.mem.data(), 4096) == 0 &&
                                  a.pc == b.pc && a.issued == b.issued && a.cycle == b.cycle && a.halted == b.halted && a.q_pending == b.q_pending &&
                                  a.q_ready == b.q_ready && a.vi_hz_reg == b.vi_hz_reg && std::memcmp(a.ring_cycle, b.ring_cycle, sizeof a.ring_cycle) == 0 &&
                                  [&] {  // (a lane's landing cycle as far as it can still stall: one in the past is any one in the past)
                                      for (int k = 0; k < 32; ++k)
                                          for (int l = 0; l < 4; ++l)
                                              if (std::max(a.vf_ready[k][l], a.cycle) != std::max(b.vf_ready[k][l], b.cycle)) return false;
                                      return true;
                                  }();
                if (!same && bad++ < 5) std::fprintf(stderr, "[vu0-replay] release %zu differs (pc %03x / %03x, issued %llu / %llu)\n", static_cast<size_t>(&r - &recs[0]), a.pc, b.pc,
                                                      static_cast<unsigned long long>(a.issued), static_cast<unsigned long long>(b.issued));
            }
        }
        const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / static_cast<double>(recs.size());
        double& b = setup_only ? best_setup : best;
        if (ns < b) b = ns;
    }
    if (vuprof::enabled()) vuprof::report();
    std::printf("vu0 replay: %zu releases, %llu differ, %.1f ns per release (%.1f with restoring the state)\n", recs.size(), static_cast<unsigned long long>(bad),
                best - best_setup, best);
    return bad == 0 ? 0 : 1;
}

namespace {
// The length of the loop at t that jumps back to t (0: none within 16 instructions).
uint32_t spin_length(const Vu0& v, uint32_t t) {
    for (uint32_t k = 0; k < 15 && t + k < v.micro.size(); ++k) {
        const uint32_t lo = static_cast<uint32_t>(v.micro[t + k]);
        if ((v.micro[t + k] >> 63) != 0 || (lo & 0x80000000u) != 0) continue;  // (an I bit: no lower op; a special lower op)
        const uint32_t op = (lo >> 25) & 0x7f;
        if (op != 0x20 && op != 0x28 && op != 0x29 && (op < 0x2c || op > 0x2f)) continue;
        int32_t imm = static_cast<int32_t>(lo & 0x7ff);
        if (imm & 0x400) imm -= 0x800;
        if (static_cast<uint32_t>(static_cast<int32_t>(t + k) + 1 + imm) == t) return k + 2;
    }
    return 0;
}
// A turn of the spin loop of `len` instructions at the pipeline's pc, as the ports and the interpreter leave the pipeline: `len` more
// instructions and cycles (no stall: nothing in it reads a VF register or Q), the cycles and the flags of the last four instructions in the
// rings, Q landed if due by the end, the turn's backward jump taken.
void spin_turn(const Vu0& v, VuPipe& p, float& q, uint32_t len) {
    const uint64_t iss = p.issued, c0 = p.cycle;
    uint64_t cyc[4 + 16];
    for (uint32_t a = 0; a < 4; ++a) cyc[a] = p.ring_cycle[(iss + a) & 3];
    for (uint32_t a = 0; a < len; ++a) cyc[4 + a] = c0 + a;
    for (uint32_t a = 0; a < 4; ++a) {
        const size_t at = (iss + len + a) & 3;
        p.ring_cycle[at] = cyc[len + a];
        if (len + a >= 4) {
            p.mac_ring[at] = v.st.macflag;
            p.status_ring[at] = v.st.statusflag;
            p.clip_ring[at] = v.st.clipflag;
        }
    }
    p.cycle = c0 + len;
    p.issued = iss + len;
    if (p.q_pending && p.cycle > p.q_ready) {
        q = p.q_next;
        p.q_pending = false;
    }
    p.back_jump = true;
}
// (testing, RAC2_VU0_SPIN_CHECK=1) the turn done as above, then run: the same pipeline?
bool spin_check_pending = false;
VuPipe spin_expect;
float spin_expect_q = 0.0f;
void spin_check_after(const Vu0& v, uint32_t after) {
    spin_check_pending = false;
    const VuPipe& a = v.run.pipe();
    const VuPipe& b = spin_expect;
    const bool same = a.pc == b.pc && after == b.pc && a.issued == b.issued && a.cycle == b.cycle && a.q_pending == b.q_pending && v.st.q == spin_expect_q &&
                      std::memcmp(a.ring_cycle, b.ring_cycle, sizeof a.ring_cycle) == 0 && a.vi_hz_reg == b.vi_hz_reg && a.back_jump == b.back_jump;
    static uint64_t n_ok = 0, n_bad = 0;
    ++(same ? n_ok : n_bad);
    if ((!same && n_bad < 10) || ((n_ok + n_bad) & 0xfffff) == 0)
        std::fprintf(stderr, "[vu0-spin] %llu spin turns as run, %llu not (pc %03x: issued %llu / %llu, cycle %llu / %llu)\n", static_cast<unsigned long long>(n_ok),
                     static_cast<unsigned long long>(n_bad), a.pc, static_cast<unsigned long long>(a.issued), static_cast<unsigned long long>(b.issued),
                     static_cast<unsigned long long>(a.cycle), static_cast<unsigned long long>(b.cycle));
}
}  // namespace

void run_until_blocked_impl() {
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
    spin_check_pending = false;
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
        if (spin_check_pending) spin_check_after(v, after);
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
            // the jump went back into a loop that only spins (NOPs and branches, its exits not taken with these registers): its next
            // turn ends here again with the registers as just recorded, which the search above then finds -- that turn's effect
            // on the pipeline (the instruction and cycle counts) done without running it
            if (const uint32_t len = spin_length(v, after); len != 0 && v.run.pipe().vi_hz_reg < 0 && !v.run.pipe().branch_pending &&
                v.run.pipe().kick_delay == 0 && !v.run.pipe().halt_pending && spin_iteration(v, after, len)) {
                static const bool check = std::getenv("RAC2_VU0_SPIN_CHECK") != nullptr;  // testing: the turn run, compared
                if (check) {
                    spin_check_pending = true;
                    spin_expect = v.run.pipe();
                    spin_expect_q = v.st.q;
                    spin_turn(v, spin_expect, spin_expect_q, len);
                    continue;
                }
                spin_turn(v, v.run.pipe_mut(), v.st.q, len);
                return;
            }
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

struct Saved {
    Vu0 vu;
    vu1::Vu1 vif0;
    std::vector<uint8_t> vif0_pending;
};

std::shared_ptr<Saved> save() {
    auto s = std::make_shared<Saved>();
    s->vu = global();
    s->vif0 = vif0_regs();
    s->vif0_pending = g_vif0_pending;
    return s;
}

void restore(const Saved& s) {
    global() = s.vu;  // (a running program's registers are the global ones: its run's pointer to them stays right)
    vif0_regs() = s.vif0;
    g_vif0_pending = s.vif0_pending;
    ++g_micro_gen;  // (the micro memory may have changed: port_for's memo)
}

const Vu0& saved_vu(const Saved& s) { return s.vu; }

}  // namespace rac2::vu0
