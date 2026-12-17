// VU1 behind VIF1 (see vu1.h). Hardware layer: no game logic; the programs are the game's own
// (uploaded by MPG from its packets) or their registered ports.
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu1_instead.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace rac2::vu1 {

namespace {

struct Registered {
    uint32_t addr, n;
    uint64_t hash;
    ProgramFn fn;
    const char* name;
    VuNativeStep fast = nullptr, exact = nullptr;
};
std::vector<Registered>& registry() {
    static std::vector<Registered> r;
    return r;
}

uint32_t r32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

uint32_t* mem_word(VUState& st, uint32_t qw, uint32_t lane) {
    return reinterpret_cast<uint32_t*>(&st.mem[((qw & 0x3ff) << 4) + (lane << 2)]);
}

// UNPACK without mask, row mode or filling, one format: the same words as unpack()'s general loop
template <uint32_t VN, uint32_t EBYTES, bool USN>
void unpack_plain_t(Vu1& vu, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    uint32_t pos = 0, row = addr;  // (dest = addr + (n / wl) * cl + n % wl, without the divisions)
    for (uint32_t n = 0; n < num; ++n) {
        const uint32_t dest = row + pos;
        if (++pos == wl) {
            pos = 0;
            row += cl;
        }
        uint8_t* out = &vu.st.mem[(dest & 0x3ff) << 4];
        const uint8_t* p = d + static_cast<size_t>(n) * (VN + 1) * EBYTES;
        uint32_t e[4];
        for (uint32_t k = 0; k <= VN; ++k) {
            if constexpr (EBYTES == 4) {
                std::memcpy(&e[k], p + 4 * k, 4);
            } else if constexpr (EBYTES == 2) {
                uint16_t h;
                std::memcpy(&h, p + 2 * k, 2);
                e[k] = USN ? h : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(h)));
            } else {
                e[k] = USN ? p[k] : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(p[k])));
            }
        }
        uint32_t val[4];
        if constexpr (VN == 0) val[0] = val[1] = val[2] = val[3] = e[0];
        else if constexpr (VN == 1) { val[0] = e[0]; val[1] = e[1]; val[2] = e[0]; val[3] = e[1]; }  // V2: (x, y, x, y)
        else if constexpr (VN == 2) { val[0] = e[0]; val[1] = e[1]; val[2] = e[2]; val[3] = e[0]; }  // V3: w (undefined) x
        else { val[0] = e[0]; val[1] = e[1]; val[2] = e[2]; val[3] = e[3]; }
        std::memcpy(out, val, 16);
    }
}
template <uint32_t VN, uint32_t EBYTES>
void unpack_plain_s(Vu1& vu, bool usn, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    if (usn) unpack_plain_t<VN, EBYTES, true>(vu, addr, num, wl, cl, d);
    else unpack_plain_t<VN, EBYTES, false>(vu, addr, num, wl, cl, d);
}
template <uint32_t VN>
void unpack_plain_v(Vu1& vu, uint32_t vl, bool usn, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    if (vl == 0) unpack_plain_s<VN, 4>(vu, usn, addr, num, wl, cl, d);
    else if (vl == 1) unpack_plain_s<VN, 2>(vu, usn, addr, num, wl, cl, d);
    else unpack_plain_s<VN, 1>(vu, usn, addr, num, wl, cl, d);
}
void unpack_plain(Vu1& vu, uint32_t vn, uint32_t vl, bool usn, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    switch (vn) {
    case 0: unpack_plain_v<0>(vu, vl, usn, addr, num, wl, cl, d); break;
    case 1: unpack_plain_v<1>(vu, vl, usn, addr, num, wl, cl, d); break;
    case 2: unpack_plain_v<2>(vu, vl, usn, addr, num, wl, cl, d); break;
    default: unpack_plain_v<3>(vu, vl, usn, addr, num, wl, cl, d); break;
    }
}

// UNPACK: `num` vectors (0 = 256) of the format vn / vl into data memory from `imm`'s address
// (+ TOPS with FLG), with the write cycle (CL / WL: skipping or filling), the mode (offset /
// difference with the row) and, with the M bit, the mask (data / row / column / protected).
void unpack(Vu1& vu, uint32_t code, const uint8_t* d) {
    const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
    const uint32_t num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff;
    const uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3;
    const bool masked = (cmd & 0x10) != 0, usn = (imm & 0x4000) != 0;
    uint32_t addr = imm & 0x3ff;
    if ((imm & 0x8000) != 0) addr += vu.tops;
    else ++vu.st.data_gen;
    const bool v45 = vn == 3 && vl == 3;
    const uint32_t ebits = 32u >> vl;
    uint64_t bitpos = 0;
    auto element = [&]() -> uint32_t {
        const uint32_t byte = static_cast<uint32_t>(bitpos >> 3);
        uint32_t v = 0;
        if (ebits == 32) v = r32(d + byte);
        else if (ebits == 16) {
            uint16_t h;
            std::memcpy(&h, d + byte, 2);
            v = usn ? h : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(h)));
        } else {
            const uint8_t b = d[byte];
            v = usn ? b : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(b)));
        }
        bitpos += ebits;
        return v;
    };
    const uint32_t cl = vu.cl, wl = vu.wl == 0 ? 1 : vu.wl;
    // the common case: no mask, no row mode, no filling (every vector has data and is written whole): the same
    // words as the general loop below, without its per-lane decisions, one loop per format
    if (!masked && vu.mode == 0 && wl <= cl && vl != 3) {
        unpack_plain(vu, vn, vl, usn, addr, num, wl, cl, d);
        return;
    }
    for (uint32_t n = 0; n < num; ++n) {
        const uint32_t pos = n % wl;
        const uint32_t dest = wl <= cl ? addr + (n / wl) * cl + pos : addr + n;
        const bool has_data = wl <= cl || pos < cl;
        uint32_t val[4] = {0, 0, 0, 0};
        if (has_data) {
            if (v45) {
                uint16_t h;
                std::memcpy(&h, d + (bitpos >> 3), 2);
                bitpos += 16;
                val[0] = (h & 0x1fu) << 3;
                val[1] = ((h >> 5) & 0x1fu) << 3;
                val[2] = ((h >> 10) & 0x1fu) << 3;
                val[3] = (h >> 15) << 7;
            } else {
                uint32_t e[4] = {0, 0, 0, 0};
                for (uint32_t k = 0; k <= vn; ++k) e[k] = element();
                // S: x everywhere; V2: (x, y, x, y); V3: w undefined in hardware (here x)
                if (vn == 0) val[0] = val[1] = val[2] = val[3] = e[0];
                else if (vn == 1) { val[0] = e[0]; val[1] = e[1]; val[2] = e[0]; val[3] = e[1]; }
                else if (vn == 2) { val[0] = e[0]; val[1] = e[1]; val[2] = e[2]; val[3] = e[0]; }
                else for (int k = 0; k < 4; ++k) val[k] = e[k];
            }
        }
        const uint32_t cyc = std::min(pos, 3u);
        for (uint32_t c = 0; c < 4; ++c) {
            uint32_t mk = masked ? (vu.mask >> (cyc * 8 + c * 2)) & 3 : 0;
            if (!has_data && mk == 0) mk = 1;  // filling without data: the row
            uint32_t v;
            if (mk == 0) {
                v = val[c];
                if (vu.mode == 1) v += vu.row[c];
                else if (vu.mode == 2) v = vu.row[c] += val[c];
            } else if (mk == 1) v = vu.row[c];
            else if (mk == 2) v = vu.col[cyc];
            else continue;
            *mem_word(vu.st, dest, c) = v;
        }
    }
}

// Testing (RAC2_VU1_CAPTURE=<dir>): the state a program starts on (registers, data and micro
// memory), the first few starts of each address, for the oracle's proof of the ported programs.
void write_state(const Vu1& vu, uint32_t start, const char* path);

void capture(const Vu1& vu, uint32_t start, const char* dir) {
    static std::map<uint32_t, int> count;
    static int total = 0;
    // RAC2_VU1_CAPTURE_ALL=<n>: every program image (the whole micro memory's hash), n states per start of each, spread over the calls
    // (the world's tfrag / tie / shrub programs)
    static const char* const all_env = std::getenv("RAC2_VU1_CAPTURE_ALL");
    char path[512];
    if (all_env != nullptr) {
        static std::map<std::pair<uint64_t, uint32_t>, std::pair<int, int>> seen;  // (image, start) -> (calls, saved)
        const int per = std::max(1, std::atoi(all_env));
        if (start >= 0x800 || total >= 4000) return;  // (garbage starts of the loading screen)
        auto& e = seen[{code_hash(vu.micro.data(), static_cast<uint32_t>(vu.micro.size())), start}];
        if (e.second >= per || (e.first++ % 7) != 0) return;
        ++e.second;
        std::snprintf(path, sizeof path, "%s/vu1w_%016llx_%03x_%03d.bin", dir,
                      static_cast<unsigned long long>(code_hash(vu.micro.data(), static_cast<uint32_t>(vu.micro.size()))), start, total++);
    } else {
        if (start >= 0x508) return;  // (the moby programs only: the loading screen starts garbage addresses)
        if (total >= 600 || count[start] >= 40) return;
        static int frame_skip = 0;
        if (++frame_skip % 13 != 0) return;  // (spread over the frames)
        ++count[start];
        std::snprintf(path, sizeof path, "%s/vu1_%03x_%03d.bin", dir, start, total++);
    }
    write_state(vu, start, path);
}

// A program's starting state as a file (the captures' format): header 'vVU1', start, xtop, 0; vf; vi; ACC; Q I R P; MAC status clip 0;
// the data memory; the micro memory.
void write_state(const Vu1& vu, uint32_t start, const char* path) {
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return;
    const VUState& st = vu.st;
    const uint32_t hdr[4] = {0x31555676u, start, st.xtop, 0};
    std::fwrite(hdr, 4, 4, f);
    std::fwrite(st.vf.data(), sizeof(VUVector), 32, f);
    std::fwrite(st.vi.data(), 2, 16, f);
    std::fwrite(&st.acc, sizeof(VUVector), 1, f);
    const float fr[4] = {st.q, st.i, st.r, st.p};
    std::fwrite(fr, 4, 4, f);
    const uint32_t fl[4] = {st.macflag, st.statusflag, st.clipflag, 0};
    std::fwrite(fl, 4, 4, f);
    std::fwrite(st.mem.data(), 1, st.mem.size(), f);
    std::fwrite(vu.micro.data(), 8, vu.micro.size(), f);
    std::fclose(f);
}

}  // namespace

std::unique_ptr<Vu1> g_badcap;  // (testing, RAC2_VU1_BADCAP)
uint32_t g_badcap_start = 0;

bool badcap_save(const char* path) {
    if (!g_badcap) return false;
    write_state(*g_badcap, g_badcap_start, path);
    return true;
}

int replay(const char* path) {
    FILE* f = std::fopen(path, "rb");
    if (f == nullptr) return 1;
    auto vu = std::make_unique<Vu1>();
    VUState& st = vu->st;
    uint32_t hdr[4] = {}, fl[4] = {};
    float fr[4] = {};
    bool ok = std::fread(hdr, 4, 4, f) == 4 && std::fread(st.vf.data(), sizeof(VUVector), 32, f) == 32 && std::fread(st.vi.data(), 2, 16, f) == 16 &&
              std::fread(&st.acc, sizeof(VUVector), 1, f) == 1 && std::fread(fr, 4, 4, f) == 4 && std::fread(fl, 4, 4, f) == 4 &&
              std::fread(st.mem.data(), 1, st.mem.size(), f) == st.mem.size() && std::fread(vu->micro.data(), 8, vu->micro.size(), f) == vu->micro.size();
    std::fclose(f);
    if (!ok || hdr[0] != 0x31555676u) return 1;
    st.xtop = hdr[2];
    st.q = fr[0]; st.i = fr[1]; st.r = fr[2]; st.p = fr[3];
    st.macflag = fl[0]; st.statusflag = fl[1]; st.clipflag = fl[2];
    // the kicked packets: each vertex (XYZ2 / XYZF2 packed: pixels from the GS's 2048, ADC) and PRIM
    run_interpreter(*vu, hdr[1], [&st](uint32_t addr) {
        const uint32_t qwc = gif_packet_qwc(st, addr);
        std::printf("kick %03x qwc %u\n", addr, qwc);
        uint32_t q = 0;
        while (q < qwc) {
            const uint8_t* t = &st.mem[((addr + q) & 0x3ff) << 4];
            uint64_t lo, hi;
            std::memcpy(&lo, t, 8);
            std::memcpy(&hi, t + 8, 8);
            const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg = ((lo >> 60) & 15) ? ((lo >> 60) & 15) : 16;
            if ((lo >> 46) & 1) std::printf(" prim %llx\n", static_cast<unsigned long long>((lo >> 47) & 0x7ff));
            ++q;
            if (flg != 0) { q += flg == 1 ? (nloop * nreg + 1) / 2 : nloop; continue; }
            for (uint32_t n = 0; n < nloop; ++n)
                for (uint32_t r = 0; r < nreg; ++r, ++q) {
                    const uint32_t* w = reinterpret_cast<const uint32_t*>(&st.mem[((addr + q) & 0x3ff) << 4]);
                    const uint32_t d = (hi >> (4 * r)) & 15;
                    if (d == 4 || d == 5)
                        std::printf(" v %.2f %.2f z %x adc %u\n", (w[0] & 0xffff) / 16.0 - 2048, (w[1] & 0xffff) / 16.0 - 2048, d == 5 ? w[2] : (w[2] >> 4),
                                    (w[3] >> 15) & 1);
                    else if (d == 0) std::printf(" prim %x\n", w[0] & 0x7ff);
                }
        }
    });
    // (RAC2_VU1_REPLAY_OUT=<path>: the state the run left, in the same format)
    if (const char* out = std::getenv("RAC2_VU1_REPLAY_OUT")) write_state(*vu, hdr[1], out);
    return 0;
}

bool g_force_interpreter = false;
bool g_interpreter_fallback = false;
thread_local uint32_t g_last_start = 0;
thread_local uint32_t g_last_prog = 0;
uint64_t g_prog_ns[kStatProgs], g_prog_runs[kStatProgs];
std::atomic<uint64_t> g_layers_hidden{0};
std::atomic<uint64_t> g_layer_starts[kLayerProgs];
uint32_t program_count() { return static_cast<uint32_t>(registry().size()); }
KickSink g_kick_tap;
StartHook g_start_hook;
UnpackHook g_unpack_hook = nullptr;

namespace {
// (atomic, and the start memo below per thread: the MRP world's scene walker runs its private VU1 on a worker thread
// while the host runs the replica's)
std::atomic<uint64_t> g_micro_gen{1};  // counts the writes of the micro memory and the registered ports: the hash check of a program start holds until it changes
bool trace_on() {
    static const bool on = std::getenv("RAC2_VU1_TRACE") != nullptr;
    return on;
}
// testing (RAC2_VU_FALLBACK): (start, micro image hash) -> (starts, ns); the replica's VU1 and the MRP walker's private one
// run on two threads
std::map<std::pair<uint32_t, uint64_t>, std::pair<uint64_t, uint64_t>>& vu1_fallbacks() {
    static std::map<std::pair<uint32_t, uint64_t>, std::pair<uint64_t, uint64_t>> m;
    return m;
}
std::mutex g_fb_mutex;
}  // namespace

void fallback_report() {
    if (std::getenv("RAC2_VU_FALLBACK") == nullptr) return;
    const bool interp = std::getenv("RAC2_VU1_INTERP") != nullptr;
    std::lock_guard<std::mutex> lock(g_fb_mutex);
    for (const auto& kv : vu1_fallbacks())
        std::fprintf(stderr, "[vu-fallback] vu1 start %03x micro %016llx: %llu starts %s, %.1f ms\n", kv.first.first, static_cast<unsigned long long>(kv.first.second),
                     static_cast<unsigned long long>(kv.second.first), interp ? "on the interpreter" : "skipped (no port)", static_cast<double>(kv.second.second) / 1e6);
    if (vu1_fallbacks().empty()) std::fprintf(stderr, "[vu-fallback] vu1: every program ran as a port\n");
}

namespace {
thread_local Vu1* g_vu1_instead = nullptr;  // (vu1_instead.h)
}
void set_vu1_instead(Vu1* vu) { g_vu1_instead = vu; }

Vu1& vu1_global() {
    if (g_vu1_instead != nullptr) return *g_vu1_instead;
    static Vu1 vu = [] {
        Vu1 v;
        v.st.vf[0].f[3] = 1.0f;  // vf0 = (0, 0, 0, 1)
        return v;
    }();
    return vu;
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

namespace {
// code_hash(words, n) == hash, the code met once with that hash kept (per thread) and compared as bytes after that: the hash's
// byte loop over a program's thousands of words, at every change of the micro memory, was about a tenth of the VU1 stage
bool code_is(const uint64_t* words, uint32_t n, uint64_t hash) {
    thread_local std::unordered_map<uint64_t, std::vector<uint64_t>> known;
    const uint64_t key = hash ^ (static_cast<uint64_t>(n) * 0x9e3779b97f4a7c15ull);
    auto it = known.find(key);
    if (it != known.end() && it->second.size() == n) return std::memcmp(it->second.data(), words, 8ull * n) == 0;
    if (code_hash(words, n) != hash) return false;
    known[key].assign(words, words + n);
    return true;
}
}  // namespace

void register_program(uint32_t addr, uint32_t n, uint64_t hash, ProgramFn fn, const char* name) {
    registry().push_back({addr, n, hash, fn, name});
    ++g_micro_gen;
}

namespace {
// the port for the code at each pc of the micro memory, found on demand, valid while the micro memory and the registered ports
// stay as they are (g_micro_gen); per thread, as the memo it replaces, and per VU1 -- the MRP's world has one of its own
// (set_vu1_instead), with other code at the same addresses (the tfrag program's starts 0x00a / 0x00e are the mobys'), and an MPG
// of the same code does not count as a change: a table shared by the two sent a frame's mobys to the tfrag port, none drawn
const Registered* port_at(const Vu1& vu, uint32_t pc) {
    struct Table {
        const Vu1* vu = nullptr;
        uint64_t gen = 0;
        std::array<const Registered*, 2048> port{};
        std::array<bool, 2048> known{};
    };
    thread_local Table tables[2];
    Table& t = tables[0].vu == &vu || (tables[1].vu != &vu && tables[1].vu != nullptr) ? tables[0] : tables[1];  // (a third VU1: the first's)
    const uint64_t gen = g_micro_gen.load(std::memory_order_relaxed);
    if (t.gen != gen || t.vu != &vu) {
        t.vu = &vu;
        t.gen = gen;
        t.known.fill(false);
    }
    pc &= 0x7ff;
    if (!t.known[pc]) {
        const Registered* found = nullptr;
        for (const Registered& r : registry())
            if (pc >= r.addr && pc < r.addr + r.n && r.addr + r.n <= vu.micro.size() && code_is(vu.micro.data() + r.addr, r.n, r.hash)) {
                found = &r;
                break;
            }
        // (every pc of the port's range shares the answer)
        if (found != nullptr)
            for (uint32_t k = found->addr; k < found->addr + found->n; ++k) {
                t.port[k] = found;
                t.known[k] = true;
            }
        t.port[pc] = found;
        t.known[pc] = true;
    }
    return t.port[pc];
}
}  // namespace

VuNativeStep port_step_at(uint32_t pc) {
    const Registered* r = port_at(vu1_global(), pc);
    return r != nullptr ? r->fast : nullptr;
}

void register_program_steps(uint64_t hash, VuNativeStep fast, VuNativeStep exact) {
    for (Registered& r : registry())
        if (r.hash == hash) { r.fast = fast; r.exact = exact; }
}

uint32_t vif_data_bytes(const Vu1& vu, uint32_t code) {
    const uint32_t cmd = (code >> 24) & 0x7f, num = (code >> 16) & 0xff;
    if (cmd == 0x20) return 4;                       // STMASK
    if (cmd == 0x30 || cmd == 0x31) return 16;       // STROW / STCOL
    if (cmd == 0x4a) return (num == 0 ? 256 : num) * 8;  // MPG
    if (cmd >= 0x60) {                               // UNPACK
        const uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3;
        uint32_t cnt = num == 0 ? 256 : num;
        const uint32_t wl = vu.wl == 0 ? 1 : vu.wl;
        if (wl > vu.cl) cnt = vu.cl * (cnt / wl) + std::min(cnt % wl, vu.cl);
        const uint32_t bits = (vn == 3 && vl == 3) ? 16 : (32u >> vl) * (vn + 1);
        return ((cnt * bits + 31) / 32) * 4;
    }
    return 0;
}

uint32_t gif_packet_qwc(const VUState& st, uint32_t addr) {
    uint32_t total = 0;
    for (int guard = 0; guard < 1024; ++guard) {
        uint64_t tag;
        std::memcpy(&tag, &st.mem[((addr + total) & 0x3ff) << 4], 8);
        const uint32_t nloop = tag & 0x7fff, flg = (tag >> 58) & 3;
        const uint32_t nreg = ((tag >> 60) & 0xf) == 0 ? 16 : (tag >> 60) & 0xf;
        const uint32_t body = flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop;
        if (trace_on() && guard < 40) std::fprintf(stderr, "[VU1]   tag @%03x %016llx\n", (addr + total) & 0x3ff, static_cast<unsigned long long>(tag));
        total += 1 + body;
        if (((tag >> 15) & 1) != 0 || total >= 0x400) break;
    }
    return std::min(total, 0x400u);
}

void run_interpreter(Vu1& vu, uint32_t start, const std::function<void(uint32_t)>& kick) {
    vu.st.xgkick_hook = kick;
    VuMicroRun run;  // (execute_microprogram, with VU1's wrap of branch targets in its 2048-instruction micro memory)
    run.start(vu.st, vu.micro.data(), vu.micro.size(), start);
    run.set_pc_mask(0x7ff);
    for (uint64_t executed = 0; ++executed <= 2000000 && run.step();) {
    }
    run.finish();
    vu.st.xgkick_hook = nullptr;
}

namespace {
// testing (RAC2_VU1_VERIFY=1): the port and the interpreter from the same state, compared: the kicked packets
// (address, contents), the registers, the flags and the data memory afterwards; the port's results go on
void verify_port(Vu1& vu, uint32_t start, const Registered& port, const std::function<void(uint32_t)>& kick_at) {
    struct Kick {
        uint32_t addr;
        std::vector<uint8_t> data;
    };
    auto grab = [](VUState& st, std::vector<Kick>& out) {
        return [&st, &out](uint32_t addr) {
            const uint32_t qwc = gif_packet_qwc(st, addr);
            Kick k{addr, std::vector<uint8_t>(static_cast<size_t>(qwc) * 16)};
            for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&k.data[q * 16], &st.mem[((addr + q) & 0x3ff) << 4], 16);
            out.push_back(std::move(k));
        };
    };
    Vu1 ref = vu;
    std::vector<Kick> want, got;
    run_interpreter(ref, start, grab(ref.st, want));
    const VUState before = vu.st;
    port.fn(vu.st, start, [&](uint32_t addr) {
        grab(vu.st, got)(addr);
        kick_at(addr);
    });
    static int reports = 0;
    const int reports_before = reports;
    auto bad = [&](const char* what, int i) {
        if (reports++ - reports_before < 3 && reports < 200)
            std::fprintf(stderr, "[vu1-verify] %s start %03x: %s %d differs\n", port.name, start, what, i);
    };
    if (want.size() != got.size()) bad("kick count", static_cast<int>(got.size() - want.size()));
    for (size_t i = 0; i < std::min(want.size(), got.size()); ++i)
        if (want[i].addr != got[i].addr || want[i].data != got[i].data) { bad("kick", static_cast<int>(i)); break; }
    for (int r = 0; r < 32; ++r)
        if (std::memcmp(&ref.st.vf[r], &vu.st.vf[r], 16) != 0) bad("vf", r);
    for (int r = 0; r < 16; ++r)
        if (ref.st.vi[r] != vu.st.vi[r]) bad("vi", r);
    if (std::memcmp(&ref.st.acc, &vu.st.acc, 16) != 0) bad("acc", 0);
    if (std::memcmp(&ref.st.q, &vu.st.q, 4) != 0) bad("q", 0);
    if (ref.st.macflag != vu.st.macflag || ref.st.statusflag != vu.st.statusflag || ref.st.clipflag != vu.st.clipflag) bad("flags", 0);
    if (ref.st.mem != vu.st.mem) {
        int q = 0;
        while (std::memcmp(&ref.st.mem[q * 16], &vu.st.mem[q * 16], 16) == 0) ++q;
        bad("mem qword", q);
    }
    static int traced = 0;
    if (reports != reports_before && traced < 3 && port.exact != nullptr) {
        // the first runs that differ: the exact port and the interpreter in lock step, to the first instruction they disagree on
        ++traced;
        Vu1 a = ref, b = ref;
        a.st = before;
        b.st = before;
        a.st.xgkick_hook = [](uint32_t) {};
        b.st.xgkick_hook = [](uint32_t) {};
        VuMicroRun ra, rb;
        ra.start(a.st, vu.micro.data(), vu.micro.size(), start);
        ra.set_pc_mask(0x7ff);
        rb.start(b.st, nullptr, 2048, start, port.exact);
        rb.set_pc_mask(0x7ff);
        for (uint64_t k = 0; k < 2000000; ++k) {
            const uint32_t pc = ra.pc();
            const bool ga = ra.step(), gb = rb.step();
            bool same = ga == gb && ra.pc() == rb.pc() && std::memcmp(a.st.vf.data(), b.st.vf.data(), sizeof a.st.vf) == 0 && a.st.vi == b.st.vi &&
                        std::memcmp(&a.st.acc, &b.st.acc, 16) == 0 && std::memcmp(&a.st.q, &b.st.q, 4) == 0 && a.st.macflag == b.st.macflag &&
                        a.st.statusflag == b.st.statusflag && a.st.clipflag == b.st.clipflag;
            if (!same) {
                std::fprintf(stderr, "[vu1-verify]   exact port: first difference at step %llu, pc %03x (%016llx): next pc %03x / %03x, running %d / %d\n",
                             static_cast<unsigned long long>(k), pc, static_cast<unsigned long long>(vu.micro[pc]), ra.pc(), rb.pc(), ga, gb);
                for (int r = 0; r < 32; ++r)
                    if (std::memcmp(&a.st.vf[r], &b.st.vf[r], 16) != 0)
                        std::fprintf(stderr, "[vu1-verify]   vf%d %08x %08x %08x %08x / %08x %08x %08x %08x\n", r, a.st.vf[r].u[0], a.st.vf[r].u[1], a.st.vf[r].u[2],
                                     a.st.vf[r].u[3], b.st.vf[r].u[0], b.st.vf[r].u[1], b.st.vf[r].u[2], b.st.vf[r].u[3]);
                for (int r = 0; r < 16; ++r)
                    if (a.st.vi[r] != b.st.vi[r]) std::fprintf(stderr, "[vu1-verify]   vi%d %04x / %04x\n", r, static_cast<uint16_t>(a.st.vi[r]), static_cast<uint16_t>(b.st.vi[r]));
                std::fprintf(stderr, "[vu1-verify]   flags %x %x %x / %x %x %x q %08x / %08x\n", a.st.macflag, a.st.statusflag, a.st.clipflag, b.st.macflag, b.st.statusflag,
                             b.st.clipflag, *reinterpret_cast<uint32_t*>(&a.st.q), *reinterpret_cast<uint32_t*>(&b.st.q));
                break;
            }
            if (!ga) {
                std::fprintf(stderr, "[vu1-verify]   exact port: the same as the interpreter (%llu steps): the fast form differs\n", static_cast<unsigned long long>(k));
                break;
            }
        }
        // the fast form against the interpreter, at the end of each call (a block or more)
        a.st = before;
        b.st = before;
        ra.start(a.st, vu.micro.data(), vu.micro.size(), start);
        ra.set_pc_mask(0x7ff);
        rb.start(b.st, vu.micro.data(), 2048, start, port.fast);
        rb.set_pc_mask(0x7ff);
        for (uint64_t k = 0; k < 2000000; ++k) {
            const uint32_t pc = rb.pc();
            const uint64_t iss0 = rb.pipe().issued;
            const bool gb = rb.step();
            bool ga = true;
            while (ra.pipe().issued < rb.pipe().issued && (ga = ra.step())) {
            }
            const bool same = ra.pc() == rb.pc() && std::memcmp(a.st.vf.data(), b.st.vf.data(), sizeof a.st.vf) == 0 && a.st.vi == b.st.vi &&
                              std::memcmp(&a.st.acc, &b.st.acc, 16) == 0 && a.st.macflag == b.st.macflag && a.st.statusflag == b.st.statusflag &&
                              a.st.clipflag == b.st.clipflag && a.st.mem == b.st.mem;
            if (!same) {
                std::fprintf(stderr, "[vu1-verify]   fast form: first difference in the call from pc %03x (issued %llu -> %llu): pc %03x / %03x\n", pc,
                             static_cast<unsigned long long>(iss0), static_cast<unsigned long long>(rb.pipe().issued), ra.pc(), rb.pc());
                for (int r = 0; r < 32; ++r)
                    if (std::memcmp(&a.st.vf[r], &b.st.vf[r], 16) != 0)
                        std::fprintf(stderr, "[vu1-verify]   vf%d %08x %08x %08x %08x / %08x %08x %08x %08x\n", r, a.st.vf[r].u[0], a.st.vf[r].u[1], a.st.vf[r].u[2],
                                     a.st.vf[r].u[3], b.st.vf[r].u[0], b.st.vf[r].u[1], b.st.vf[r].u[2], b.st.vf[r].u[3]);
                for (int r = 0; r < 16; ++r)
                    if (a.st.vi[r] != b.st.vi[r]) std::fprintf(stderr, "[vu1-verify]   vi%d %04x / %04x\n", r, static_cast<uint16_t>(a.st.vi[r]), static_cast<uint16_t>(b.st.vi[r]));
                std::fprintf(stderr, "[vu1-verify]   flags %x %x %x / %x %x %x\n", a.st.macflag, a.st.statusflag, a.st.clipflag, b.st.macflag, b.st.statusflag, b.st.clipflag);
                if (a.st.mem != b.st.mem) {
                    int q = 0;
                    while (std::memcmp(&a.st.mem[q * 16], &b.st.mem[q * 16], 16) == 0) ++q;
                    std::fprintf(stderr, "[vu1-verify]   mem qword %03x\n", q);
                }
                break;
            }
            if (!gb || !ga) break;
        }
    }
    static uint64_t runs = 0;
    static std::map<std::pair<const char*, uint32_t>, std::pair<uint64_t, uint64_t>> tally;  // (port, start) -> (runs, runs that differ)
    auto& t = tally[{port.name, start}];
    ++t.first;
    if (reports != reports_before) ++t.second;
    if ((++runs & 0x3fff) == 0) {
        std::fprintf(stderr, "[vu1-verify] %llu runs compared\n", static_cast<unsigned long long>(runs));
        for (const auto& kv : tally)
            if (kv.second.second != 0)
                std::fprintf(stderr, "[vu1-verify]   %s start %03x: %llu of %llu runs differ\n", kv.first.first, kv.first.second,
                             static_cast<unsigned long long>(kv.second.second), static_cast<unsigned long long>(kv.second.first));
    }
    (void)before;
}
}  // namespace

uint64_t program_hash(uint32_t prog) { return prog >= 1 && prog <= registry().size() ? registry()[prog - 1].hash : 0; }

const char* program_name(uint32_t prog) {
    if (prog == 0) return "(EE: GIF path 2/3)";
    return prog <= registry().size() ? registry()[prog - 1].name : "(interpreter)";
}

namespace {
struct HandPort {
    uint64_t hash;
    uint32_t start, addr2, n2;
    uint64_t hash2;
    uint16_t vi_scratch;
    HandFn fn;
    const char* name;
    uint32_t vf_keep;
};
std::vector<HandPort>& hand_ports() {
    static std::vector<HandPort> v;
    return v;
}
// the generated port a hand port runs in place of, and its start (run_original)
thread_local const Registered* t_original = nullptr;
thread_local uint32_t t_original_start = 0;
// the hand port for a start of a registered port (null: none), its second code range checked once per micro memory change
const HandPort* hand_port_for(const Vu1& vu, const Registered& port, uint32_t start) {
    static const bool off = std::getenv("RAC2_VU1_HAND") != nullptr && std::atoi(std::getenv("RAC2_VU1_HAND")) == 0;
    if (off || hand_ports().empty()) return nullptr;
    for (const HandPort& h : hand_ports()) {
        if (h.hash != port.hash || h.start != start) continue;
        if (h.n2 == 0) return &h;
        thread_local uint64_t memo_gen = 0;
        thread_local const HandPort* memo_port = nullptr;
        thread_local const Vu1* memo_vu = nullptr;  // (per VU1, as port_at's tables)
        thread_local bool memo_ok = false;
        const uint64_t gen = g_micro_gen.load(std::memory_order_relaxed);
        if (memo_gen != gen || memo_port != &h || memo_vu != &vu) {
            memo_gen = gen;
            memo_port = &h;
            memo_vu = &vu;
            memo_ok = h.addr2 + h.n2 <= vu.micro.size() && code_is(vu.micro.data() + h.addr2, h.n2, h.hash2);
        }
        return memo_ok ? &h : nullptr;
    }
    return nullptr;
}
struct HandTally {
    uint64_t runs = 0, fallbacks = 0, kick_diff = 0, mem_diff = 0, vi_diff = 0, vf_diff = 0;
};
std::mutex g_hand_mutex;
std::map<std::pair<std::string, uint32_t>, HandTally>& hand_tally() {
    static std::map<std::pair<std::string, uint32_t>, HandTally> m;
    return m;
}
// (testing, RAC2_VU1_HAND_VERIFY) the generated port on the real state, the hand port on a copy; their kicks, data memory and
// registers compared (the registers the program keeps across starts: vi; vf21..vf23)
void hand_verify(Vu1& vu, uint32_t start, const Registered& port, const HandPort& h, const std::function<void(uint32_t)>& kick_at) {
    auto copy = std::make_unique<VUState>(vu.st);
    static const char* const dump = std::getenv("RAC2_VU1_HAND_DUMP");  // (the states the first differences started from, <dir>/hand_<n>.bin)
    thread_local std::unique_ptr<Vu1> pre;
    if (dump != nullptr) {
        if (!pre) pre = std::make_unique<Vu1>();
        *pre = vu;
    }
    std::vector<std::vector<uint8_t>> hk, gk;
    auto grab = [](const VUState& st, uint32_t addr, std::vector<std::vector<uint8_t>>& out) {
        const uint32_t qwc = gif_packet_qwc(st, addr);
        std::vector<uint8_t> b(static_cast<size_t>(qwc) * 16);
        for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&b[q * 16], &st.mem[((addr + q) & 0x3ff) << 4], 16);
        out.push_back(std::move(b));
    };
    t_original = &port;
    t_original_start = start;
    const bool ran = h.fn(*copy, [&](uint32_t addr) { grab(*copy, addr, hk); });
    port.fn(vu.st, start, [&](uint32_t addr) {
        grab(vu.st, addr, gk);
        kick_at(addr);
    });
    std::lock_guard<std::mutex> lock(g_hand_mutex);
    HandTally& t = hand_tally()[{h.name, start}];
    ++t.runs;
    if (!ran) {
        ++t.fallbacks;
        return;
    }
    const bool kd = hk != gk, md = std::memcmp(copy->mem.data(), vu.st.mem.data(), copy->mem.size()) != 0;
    bool id = false;
    for (int r = 0; r < 16; ++r) id |= ((h.vi_scratch >> r) & 1) == 0 && copy->vi[r] != vu.st.vi[r];
    bool fd = false;
    for (int r = 0; r < 32; ++r) fd |= ((h.vf_keep >> r) & 1) != 0 && std::memcmp(&copy->vf[r], &vu.st.vf[r], sizeof(VUVector)) != 0;
    t.kick_diff += kd;
    t.mem_diff += md;
    t.vi_diff += id;
    t.vf_diff += fd;
    static int shown = 0;
    if ((kd || md || id || fd) && shown < 8) {
        ++shown;
        std::fprintf(stderr, "[vu1-hand] %s start %03x differs: kicks %d (%zu / %zu) memory %d vi %d vf %d\n", h.name, start, kd, hk.size(), gk.size(), md, id, fd);
        for (int r = 0; r < 32 && fd; ++r)
            if (((h.vf_keep >> r) & 1) != 0 && std::memcmp(&copy->vf[r], &vu.st.vf[r], sizeof(VUVector)) != 0)
                std::fprintf(stderr, "  vf%02d hand %08x %08x %08x %08x gen %08x %08x %08x %08x\n", r, copy->vf[r].u[0], copy->vf[r].u[1], copy->vf[r].u[2],
                             copy->vf[r].u[3], vu.st.vf[r].u[0], vu.st.vf[r].u[1], vu.st.vf[r].u[2], vu.st.vf[r].u[3]);
        for (uint32_t a = 0; a < 1024 && md; ++a)
            if (std::memcmp(&copy->mem[a * 16], &vu.st.mem[a * 16], 16) != 0) {
                const uint32_t* x = reinterpret_cast<const uint32_t*>(&copy->mem[a * 16]);
                const uint32_t* y = reinterpret_cast<const uint32_t*>(&vu.st.mem[a * 16]);
                std::fprintf(stderr, "  qw %03x hand %08x %08x %08x %08x gen %08x %08x %08x %08x\n", a, x[0], x[1], x[2], x[3], y[0], y[1], y[2], y[3]);
                static int lines = 0;
                if (++lines % 12 == 0) break;
            }
        for (int r = 0; r < 16 && id; ++r)
            if (((h.vi_scratch >> r) & 1) == 0 && copy->vi[r] != vu.st.vi[r]) std::fprintf(stderr, "  vi%02d hand %04x gen %04x\n", r, copy->vi[r] & 0xffff, vu.st.vi[r] & 0xffff);
        if (dump != nullptr) {
            char path[512];
            std::snprintf(path, sizeof path, "%s/hand_%d.bin", dump, shown);
            write_state(*pre, start, path);
            std::snprintf(path, sizeof path, "%s/hand_%d_gen.mem", dump, shown);
            if (FILE* f = std::fopen(path, "wb")) { std::fwrite(vu.st.mem.data(), 1, vu.st.mem.size(), f); std::fclose(f); }
            std::snprintf(path, sizeof path, "%s/hand_%d_hand.mem", dump, shown);
            if (FILE* f = std::fopen(path, "wb")) { std::fwrite(copy->mem.data(), 1, copy->mem.size(), f); std::fclose(f); }
        }
    }
}
}  // namespace

void register_hand_port(uint64_t hash, uint32_t start, uint32_t addr2, uint32_t n2, uint64_t hash2, uint16_t vi_scratch, HandFn fn, const char* name,
                        uint32_t vf_keep) {
    hand_ports().push_back({hash, start, addr2, n2, hash2, vi_scratch, fn, name, vf_keep});
}

void run_original(VUState& st, const std::function<void(uint32_t)>& kick) {
    if (t_original != nullptr) t_original->fn(st, t_original_start, kick);
}
void run_original_at(VUState& st, uint32_t start, const std::function<void(uint32_t)>& kick) {
    if (t_original != nullptr) t_original->fn(st, start, kick);
}

void hand_verify_report() {
    std::lock_guard<std::mutex> lock(g_hand_mutex);
    for (const auto& [k, t] : hand_tally())
        std::fprintf(stderr, "[vu1-hand] %s start %03x: %llu runs, %llu left to the generated port; differing: kicks %llu memory %llu vi %llu vf %llu\n",
                     k.first.c_str(), k.second, static_cast<unsigned long long>(t.runs), static_cast<unsigned long long>(t.fallbacks),
                     static_cast<unsigned long long>(t.kick_diff), static_cast<unsigned long long>(t.mem_diff), static_cast<unsigned long long>(t.vi_diff),
                     static_cast<unsigned long long>(t.vf_diff));
}

namespace {
// (testing, RAC2_VU1_CLIP_TEST=1) whether a program's start depends on the clip flag the programs before it left: run twice on copies
// of its state, the flag 0 and all ones, what it kicks and leaves in memory compared; and as found against as every program before it, run,
// would have left it (with RAC2_MRP_WORLD_DIRECT=0: the starts the world's walk takes do not come here). A report at each power of two
void clip_test(const Vu1& vu, uint32_t start, const Registered& port) {
    struct Out {
        std::vector<uint8_t> kicks;
        std::unique_ptr<VUState> st;
    };
    auto run = [&](uint32_t flag) {
        Out o;
        o.st = std::make_unique<VUState>(vu.st);
        o.st->clipflag = flag;
        VUState& st = *o.st;
        port.fn(st, start, [&](uint32_t addr) {
            const uint32_t qwc = gif_packet_qwc(st, addr);
            for (uint32_t q = 0; q < qwc; ++q) {
                const uint8_t* b = &st.mem[((addr + q) & 0x3ff) << 4];
                o.kicks.insert(o.kicks.end(), b, b + 16);
            }
        });
        return o;
    };
    struct Tally {
        uint64_t runs = 0, kicks = 0, mem = 0, left = 0;
        std::map<uint32_t, uint64_t> in;    // the flag as the start found it
        std::map<uint32_t, uint64_t> out;   // the flag it leaves, when that does not depend on the one it found
        uint64_t wrong = 0, other = 0;      // kicks other than with the flag every program before it, run, would have left; that flag another
    };
    static uint32_t truth = 0;
    static std::map<std::pair<std::string, uint32_t>, Tally> tally;
    static uint64_t n = 0;
    static std::mutex m;
    const Out a = run(0), b = run(0xffffff), found = run(vu.st.clipflag), real = run(truth);
    std::lock_guard<std::mutex> lock(m);
    Tally& t = tally[{port.name, start}];
    ++t.runs;
    t.other += truth != vu.st.clipflag;
    t.wrong += found.kicks != real.kicks;
    if (a.st->clipflag == b.st->clipflag && (t.out.size() < 64 || t.out.count(a.st->clipflag) != 0)) ++t.out[a.st->clipflag];
    truth = real.st->clipflag;
    t.kicks += a.kicks != b.kicks;
    t.mem += a.st->mem != b.st->mem;
    t.left += a.st->clipflag != b.st->clipflag;
    if (t.in.size() < 64 || t.in.count(vu.st.clipflag) != 0) ++t.in[vu.st.clipflag];
    if (++n < 1024 || (n & (n - 1)) != 0) return;
    for (const auto& [k, v] : tally)
        std::fprintf(stderr, "[clip-test] %llu: %s start %03x: %llu runs, the kicks differ in %llu, the memory in %llu, the flag left in %llu; found with %zu values, 0 in %llu; leaves %zu values, 0 in %llu; found another than the real one in %llu, KICKS WRONG in %llu\n",
                     static_cast<unsigned long long>(n), k.first.c_str(), k.second, static_cast<unsigned long long>(v.runs), static_cast<unsigned long long>(v.kicks),
                     static_cast<unsigned long long>(v.mem), static_cast<unsigned long long>(v.left), v.in.size(),
                     static_cast<unsigned long long>(v.in.count(0) != 0 ? v.in.at(0) : 0), v.out.size(),
                     static_cast<unsigned long long>(v.out.count(0) != 0 ? v.out.at(0) : 0), static_cast<unsigned long long>(v.other), static_cast<unsigned long long>(v.wrong));
}
}  // namespace

void start_program(Vu1& vu, uint32_t start, const KickSink& kick) {
    g_last_start = start;
    ++vu.st.data_gen;
    g_last_prog = kStatProgs - 1;  // (no port: the interpreter, or skipped)
    vu.top = vu.tops;
    vu.itop = vu.itops;
    vu.dbf = !vu.dbf;
    vu.tops = (vu.base + (vu.dbf ? vu.ofst : 0)) & 0x3ff;
    vu.st.xtop = vu.top;
    static const long badcap = std::getenv("RAC2_VU1_BADCAP") != nullptr ? std::strtol(std::getenv("RAC2_VU1_BADCAP"), nullptr, 16) : -1;
    if (badcap >= 0 && static_cast<long>(start) == badcap) {  // (testing: the state kept for badcap_save)
        if (!g_badcap) g_badcap = std::make_unique<Vu1>();
        *g_badcap = vu;
        g_badcap_start = start;
    }
    // (testing, RAC2_VU1_DROP=<text>) the kicks of the programs whose name holds the text are dropped: what they draw
    static const char* const drop = std::getenv("RAC2_VU1_DROP");
    auto kick_at = [&vu, &kick, start](uint32_t addr) {
        if (drop != nullptr && std::strstr(program_name(g_last_prog), drop) != nullptr) return;
        const uint32_t qwc = gif_packet_qwc(vu.st, addr);
        if (trace_on()) std::fprintf(stderr, "[VU1] kick %03x qwc %u\n", addr, qwc);
        std::vector<uint8_t> buf(static_cast<size_t>(qwc) * 16);
        for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&buf[q * 16], &vu.st.mem[((addr + q) & 0x3ff) << 4], 16);
        static const char* const pkt_dir = std::getenv("RAC2_VU1_PKTDUMP");  // testing: kicks #20000. as files <dir>/pkt_<n>_s<start>_a<addr>.bin
        if (pkt_dir != nullptr) {
            static int kicks = 0;
            static const int from = std::getenv("RAC2_VU1_PKTFROM") != nullptr ? std::atoi(std::getenv("RAC2_VU1_PKTFROM")) : 20000;
            static const int only_start = std::getenv("RAC2_VU1_PKTSTART") != nullptr ? static_cast<int>(std::strtol(std::getenv("RAC2_VU1_PKTSTART"), nullptr, 16)) : -1;
            if (only_start >= 0 && static_cast<int>(start) != only_start) {
            } else if (qwc < static_cast<uint32_t>(std::getenv("RAC2_VU1_PKTMIN") != nullptr ? std::atoi(std::getenv("RAC2_VU1_PKTMIN")) : 0)) {
            } else if (++kicks >= from && kicks < from + 60) {
                char path[512];
                std::snprintf(path, sizeof path, "%s/pkt_%05d_s%03x_a%03x.bin", pkt_dir, kicks, start, addr);
                if (FILE* f = std::fopen(path, "wb")) { std::fwrite(buf.data(), 1, buf.size(), f); std::fclose(f); }
            }
        }
        if (g_kick_tap) g_kick_tap(buf.data(), qwc);
        if (kick) kick(buf.data(), qwc);
    };
    static const char* const capture_dir = std::getenv("RAC2_VU1_CAPTURE");
    if (capture_dir != nullptr) capture(vu, start, capture_dir);  // testing: the oracle's inputs
    static const bool skip = std::getenv("RAC2_VU1_SKIP") != nullptr;  // testing: nothing drawn by VU1
    if (skip) return;
    static const bool interp_env = std::getenv("RAC2_VU1_INTERP") != nullptr;
    const bool interp = interp_env || g_force_interpreter;
    if (trace_on()) std::fprintf(stderr, "[VU1] start %03x tops %03x\n", start, vu.tops);
    if (!interp) {
        const Registered* found = port_at(vu, start);
        if (found != nullptr) {
            g_last_prog = std::min<uint32_t>(static_cast<uint32_t>(found - registry().data()) + 1, kStatProgs - 2);
            // (the debug tools' layers) the starts counted; a hidden program not run: nothing it draws is drawn
            if (g_last_prog < kLayerProgs) {
                g_layer_starts[g_last_prog].fetch_add(1, std::memory_order_relaxed);
                if ((g_layers_hidden.load(std::memory_order_relaxed) >> g_last_prog & 1) != 0) return;
            }
            static const bool clip_on = std::getenv("RAC2_VU1_CLIP_TEST") != nullptr;
            if (clip_on) clip_test(vu, start, *found);
            if (g_start_hook && g_start_hook(vu, start, found->hash, found->fn, kick_at)) return;
            // (testing, RAC2_VU1_CAPTURE_PROG=<dir>:<name text>:<n>) the starting states of the programs whose name holds the text,
            // n of them spread over the run (every 7th start), as <dir>/vu1p_<start>_<k>.bin
            static const char* const cap_prog = std::getenv("RAC2_VU1_CAPTURE_PROG");
            if (cap_prog != nullptr) {
                static const std::string spec(cap_prog);
                static const size_t c1 = spec.find(':'), c2 = spec.find(':', c1 + 1);
                static const std::string cdir = spec.substr(0, c1), ctext = spec.substr(c1 + 1, c2 - c1 - 1);
                static const int cmax = std::atoi(spec.c_str() + c2 + 1);
                static int calls = 0, saved = 0;
                if (saved < cmax && std::strstr(found->name, ctext.c_str()) != nullptr && (calls++ % 7) == 0) {
                    char path[512];
                    std::snprintf(path, sizeof path, "%s/vu1p_%03x_%04d.bin", cdir.c_str(), start, saved++);
                    write_state(vu, start, path);
                }
            }
            if (const HandPort* h = hand_port_for(vu, *found, start)) {
                static const bool hverify = std::getenv("RAC2_VU1_HAND_VERIFY") != nullptr;
                if (hverify) {
                    hand_verify(vu, start, *found, *h, kick_at);
                    return;
                }
                static const bool hstats = std::getenv("RAC2_PASS_STATS") != nullptr;
                const auto t0 = hstats ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                t_original = found;
                t_original_start = start;
                if (h->fn(vu.st, kick_at)) {
                    if (hstats) {
                        g_prog_ns[g_last_prog] += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
                        ++g_prog_runs[g_last_prog];
                    }
                    return;
                }
            }
            static const bool verify = std::getenv("RAC2_VU1_VERIFY") != nullptr;
            if (verify) {
                verify_port(vu, start, *found, kick_at);
                return;
            }
            static const bool pass_stats = std::getenv("RAC2_PASS_STATS") != nullptr;
            if (pass_stats) {
                const auto t0 = std::chrono::steady_clock::now();
                found->fn(vu.st, start, kick_at);
                g_prog_ns[g_last_prog] += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
                ++g_prog_runs[g_last_prog];
            } else {
                found->fn(vu.st, start, kick_at);
            }
            if (trace_on()) std::fprintf(stderr, "[VU1] ran %s start %03x: vi11 %d vi13 %d\n", found->name, start, vu.st.vi[11], vu.st.vi[13]);
            return;
        }
    }
    // testing (RAC2_VU_FALLBACK=1): the starts no port ran (on the interpreter, or skipped), by start and micro image, printed at exit
    static const bool fb_on = std::getenv("RAC2_VU_FALLBACK") != nullptr;
    if (fb_on) {
        const auto t0 = std::chrono::steady_clock::now();
        const std::pair<uint32_t, uint64_t> key{start, code_hash(vu.micro.data(), static_cast<uint32_t>(vu.micro.size()))};
        // (RAC2_VU1_DUMP_IMAGES=<dir>: each micro image a program started on, once, as <dir>/img_<hash>.bin: the VU1 generator's input)
        static const char* const img_dir = std::getenv("RAC2_VU1_DUMP_IMAGES");
        if (img_dir != nullptr) {
            static std::set<uint64_t> written;
            std::lock_guard<std::mutex> lock(g_fb_mutex);
            if (written.insert(key.second).second) {
                char path[512];
                std::snprintf(path, sizeof path, "%s/img_%016llx.bin", img_dir, static_cast<unsigned long long>(key.second));
                if (FILE* f = std::fopen(path, "wb")) { std::fwrite(vu.micro.data(), 8, vu.micro.size(), f); std::fclose(f); }
            }
            static std::set<std::pair<uint32_t, uint64_t>> starts;
            if (starts.insert(key).second) {
                char path[512];
                std::snprintf(path, sizeof path, "%s/starts.txt", img_dir);
                if (FILE* f = std::fopen(path, "a")) { std::fprintf(f, "%016llx %03x\n", static_cast<unsigned long long>(key.second), start); std::fclose(f); }
            }
        }
        if (img_dir != nullptr && (interp || g_interpreter_fallback)) {
            // the code the run went through: each pc it ran (x) and each pc a taken jump landed on (j), per image: <dir>/cover_<hash>.txt
            static std::map<uint64_t, std::pair<std::set<uint32_t>, std::set<uint32_t>>> cover;
            vu.st.xgkick_hook = kick_at;
            VuMicroRun run;
            run.start(vu.st, vu.micro.data(), vu.micro.size(), start);
            run.set_pc_mask(0x7ff);
            auto& c = cover[key.second];
            bool grew = c.first.insert(start).second;
            for (uint64_t k = 0; ++k <= 2000000;) {
                const uint32_t pc = run.pc();
                if (!run.step()) break;
                if (run.pc() < 2048 && c.first.insert(run.pc()).second) grew = true;
                if (run.pc() != pc + 1 && run.pc() < 2048 && c.second.insert(run.pc()).second) grew = true;
            }
            run.finish();
            vu.st.xgkick_hook = nullptr;
            if (grew) {
                char path[512];
                std::snprintf(path, sizeof path, "%s/cover_%016llx.txt", img_dir, static_cast<unsigned long long>(key.second));
                if (FILE* f = std::fopen(path, "w")) {
                    for (uint32_t pc : c.first) std::fprintf(f, "x %03x\n", pc);
                    for (uint32_t pc : c.second) std::fprintf(f, "j %03x\n", pc);
                    std::fclose(f);
                }
            }
            return;
        }
        if (interp) run_interpreter(vu, start, kick_at);
        const auto ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
        {
            std::lock_guard<std::mutex> lock(g_fb_mutex);
            auto& e = vu1_fallbacks()[key];
            ++e.first;
            e.second += ns;
        }
        if (interp) return;
    }
    if (interp || g_interpreter_fallback) {
        run_interpreter(vu, start, kick_at);
        return;
    }
    static std::set<uint32_t> logged;
    if (logged.insert(start).second)
        std::fprintf(stderr, "[VU1] no port for the microprogram started at %03x: skipped\n", start);
}

bool vif1_command(Vu1& vu, uint32_t code, const uint8_t* data, const KickSink& kick) {
    const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff, num = (code >> 16) & 0xff;
    switch (cmd) {
    case 0x01: vu.cl = imm & 0xff; vu.wl = (imm >> 8) & 0xff; return true;  // STCYCL
    case 0x02: vu.ofst = imm & 0x3ff; vu.dbf = false; vu.tops = vu.base; return true;  // OFFSET
    case 0x03: vu.base = imm & 0x3ff; return true;                       // BASE
    case 0x04: vu.itops = imm & 0x3ff; return true;                      // ITOP
    case 0x05: vu.mode = imm & 3; return true;                           // STMOD
    case 0x14: case 0x15: start_program(vu, imm, kick); vu.next_pc = imm; return true;  // MSCAL / MSCALF
    case 0x17: start_program(vu, vu.next_pc, kick); return true;         // MSCNT
    case 0x20: vu.mask = r32(data); return true;                         // STMASK
    case 0x30: for (int i = 0; i < 4; ++i) vu.row[i] = r32(data + 4 * i); return true;  // STROW
    case 0x31: for (int i = 0; i < 4; ++i) vu.col[i] = r32(data + 4 * i); return true;  // STCOL
    case 0x4a: {                                                         // MPG
        const uint32_t n = num == 0 ? 256 : num;
        // testing (RAC2_VU1_DUMP_SETS=<dir>): the microprograms the game uploads, one file per distinct set (consecutive MPGs from address 0),
        // the generators' input: set_<n instructions>_<hash>.bin
        static const char* const dump_dir = std::getenv("RAC2_VU1_DUMP_SETS");
        if (dump_dir != nullptr) {
            struct Dump {
                std::vector<uint64_t> words;
                std::set<uint64_t> done;
                const char* dir = nullptr;
                void flush() {
                    if (words.size() < 16) { words.clear(); return; }
                    const uint64_t h = code_hash(words.data(), static_cast<uint32_t>(words.size()));
                    if (done.insert(h).second) {
                        char path[512];
                        std::snprintf(path, sizeof path, "%s/set_%04zx_%016llx.bin", dir, words.size(), static_cast<unsigned long long>(h));
                        if (FILE* f = std::fopen(path, "wb")) { std::fwrite(words.data(), 8, words.size(), f); std::fclose(f); }
                    }
                    words.clear();
                }
                ~Dump() { flush(); }
            };
            static Dump dump;
            dump.dir = dump_dir;
            if (imm == 0) dump.flush();
            if (dump.words.size() == imm && imm + n <= 0x800) {
                const uint64_t* w = reinterpret_cast<const uint64_t*>(data);
                dump.words.insert(dump.words.end(), w, w + n);
            }
        }
        if (trace_on()) std::fprintf(stderr, "[VU1] MPG at %03x n %u hash %016llx\n", imm, n, static_cast<unsigned long long>(code_hash(reinterpret_cast<const uint64_t*>(data), n)));
        // (the same code loaded again -- the game sends its programs each frame -- keeps the ports found for it: g_micro_gen)
        bool changed = false;
        for (uint32_t i = 0; i < n; ++i) {
            uint64_t w;
            std::memcpy(&w, data + 8 * i, 8);
            uint64_t& m = vu.micro[(imm + i) & 0x7ff];
            changed |= m != w;
            m = w;
        }
        if (changed) ++g_micro_gen;
        return true;
    }
    default:
        if (cmd >= 0x60) {
            unpack(vu, code, data);
            if (g_unpack_hook != nullptr) g_unpack_hook(vu.st, code, (code & 0x8000) != 0 ? (code & 0x3ff) + vu.tops : code & 0x3ff);
            return true;
        }
        return false;
    }
}

}  // namespace rac2::vu1
