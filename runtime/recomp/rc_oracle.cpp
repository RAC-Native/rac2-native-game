// See rc_oracle.h.
//   RAC2_ORACLE=<name>[,<name>...] | all   the ports checked
//   RAC2_ORACLE_EVERY=<n>                 one call in n checked (default 97: the cases spread over the run)
//   RAC2_ORACLE_CASES=<n>                 the cases checked per port (default 1000), then the port just runs
#include "rc_oracle.h"

#include <runtime/ee/ee_interpreter.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace rac2::rc {

namespace {

constexpr uint32_t kRam = 0x02000000u;
constexpr uint32_t kStackSkip = 0x10000u;  // (below the caller's $sp: the original's own frame, which a port doesn't keep)

struct Port {
    const char* image;
    uint32_t addr;
    Fn fn;
    const char* name;
    Ret ret;
    bool check;
    uint64_t calls, cases, bad, failed;  // (failed: the interpreter could not run the original)
};
constexpr int kMaxPorts = 64;
Port g_ports[kMaxPorts];
int g_nports = 0;
bool g_in_check = false;  // (a port the checked one calls runs unchecked)

uint64_t env_u64(const char* name, uint64_t dflt) {
    const char* v = std::getenv(name);
    return v != nullptr && *v != 0 ? std::strtoull(v, nullptr, 0) : dflt;
}
const uint64_t g_every = std::max<uint64_t>(1, env_u64("RAC2_ORACLE_EVERY", 97));
const uint64_t g_max_cases = env_u64("RAC2_ORACLE_CASES", 1000);

bool wanted(const char* name) {
    const char* v = std::getenv("RAC2_ORACLE");
    if (v == nullptr || *v == 0) return false;
    const std::string list = std::string(",") + v + ",";
    return list == ",all," || list.find(std::string(",") + name + ",") != std::string::npos;
}

void summary(const Port& p) {
    std::fprintf(stderr, "[oracle] %s (%s 0x%08x): %" PRIu64 "/%" PRIu64 " cases match%s\n", p.name, p.image, p.addr,
                 p.cases - p.bad - p.failed, p.cases, p.failed != 0 ? " (some the interpreter could not run)" : "");
}

void report_all() {
    for (int i = 0; i < g_nports; ++i)
        if (g_ports[i].check && g_ports[i].cases < g_max_cases) summary(g_ports[i]);  // (the others said it at their last case)
}

bool same(const u128& a, const u128& b) { return a.lo == b.lo && a.hi == b.hi; }

void check(Port& p, Ctx& c) {
    g_in_check = true;
    const Ctx in = c;
    static EeInterpreter* ee = new EeInterpreter();
    static std::vector<EeInterpreter::Undo> undo;
    static std::vector<uint8_t> want(kRam + SPR_SIZE);

    // the original, on the interpreter: its memory kept, then put back
    ee->cpu() = in;
    ee->vu0() = vu0_sync();
    undo.clear();
    ee->set_undo_log(&undo);
    const bool ran = ee->run(p.addr, 200'000'000);
    ee->set_undo_log(nullptr);
    const EeCpu out = ee->cpu();
    std::memcpy(want.data(), ee_detail::g_ram, kRam);
    std::memcpy(want.data() + kRam, ee_detail::g_spr, SPR_SIZE);
    EeInterpreter::undo(undo);

    // the port, on the game's state
    p.fn(c);
    ++p.cases;
    g_in_check = false;
    if (!ran) {
        if (++p.failed <= 3)
            std::fprintf(stderr, "[oracle] %s: case %" PRIu64 ": the interpreter stopped: %s\n", p.name, p.cases, ee->error().c_str());
        return;
    }

    // the differences: registers the caller reads, then the memory (not the original's frame below $sp)
    std::string diffs;
    char b[160];
    const auto reg = [&](const char* what, const u128& o, const u128& q) {
        if (same(o, q)) return;
        std::snprintf(b, sizeof b, "  %s: original %016" PRIx64 "%016" PRIx64 ", port %016" PRIx64 "%016" PRIx64 "\n", what, o.hi, o.lo,
                      q.hi, q.lo);
        diffs += b;
    };
    if (p.ret == Ret::Int && out.gpr[2].lo != c.gpr[2].lo) reg("v0", {out.gpr[2].lo, 0}, {c.gpr[2].lo, 0});
    if (p.ret == Ret::Float) {
        uint32_t o, q;
        std::memcpy(&o, &out.fpr[0], 4);
        std::memcpy(&q, &c.fpr[0], 4);
        if (o != q) reg("f0", {o, 0}, {q, 0});
    }
    static const char* const kSaved[] = {"s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7"};
    for (int r = 16; r <= 23; ++r) reg(kSaved[r - 16], out.gpr[r], c.gpr[r]);
    reg("gp", out.gpr[28], c.gpr[28]);
    reg("sp", out.gpr[29], c.gpr[29]);
    reg("fp", out.gpr[30], c.gpr[30]);
    reg("ra", in.gpr[31], c.gpr[31]);
    const uint32_t sp = static_cast<uint32_t>(in.gpr[29].lo);
    const uint32_t skip_lo = sp < kRam && sp > kStackSkip ? sp - kStackSkip : 0, skip_hi = sp < kRam ? sp : 0;
    int shown = 0;
    const auto mem = [&](const uint8_t* now, const uint8_t* orig, uint32_t base, uint32_t size) {
        for (uint32_t a = 0; a < size; a += 4096) {
            if (std::memcmp(now + a, orig + a, 4096) == 0) continue;
            for (uint32_t w = a; w < a + 4096; w += 4) {
                const uint32_t addr = base + w;
                if (std::memcmp(now + w, orig + w, 4) == 0 || (addr >= skip_lo && addr < skip_hi)) continue;
                if (shown++ < 8) {
                    uint32_t o, q;
                    std::memcpy(&o, orig + w, 4);
                    std::memcpy(&q, now + w, 4);
                    std::snprintf(b, sizeof b, "  [%08x]: original %08x, port %08x\n", addr, o, q);
                    diffs += b;
                }
            }
        }
    };
    mem(ee_detail::g_ram, want.data(), 0, kRam);
    mem(ee_detail::g_spr, want.data() + kRam, SPR_BASE, SPR_SIZE);
    if (shown > 8) diffs += "  ... " + std::to_string(shown - 8) + " more words\n";
    if (!diffs.empty() && ++p.bad <= 3) {
        std::fprintf(stderr, "[oracle] %s: case %" PRIu64 " differs (a0 %08x a1 %08x a2 %08x a3 %08x, ra %08x):\n%s", p.name, p.cases,
                     in.r32(4), in.r32(5), in.r32(6), in.r32(7), in.r32(31), diffs.c_str());
    }
    if (p.cases == g_max_cases) summary(p);
}

template <int N>
void trampoline(Ctx& c) {
    Port& p = g_ports[N];
    if (!g_in_check && p.cases < g_max_cases && p.calls++ % g_every == 0) check(p, c);
    else p.fn(c);
}

template <int... N>
constexpr auto trampolines(std::integer_sequence<int, N...>) {
    return std::array<Fn, sizeof...(N)>{trampoline<N>...};
}
constexpr auto kTrampolines = trampolines(std::make_integer_sequence<int, kMaxPorts>{});

}  // namespace

void register_port(const char* image, uint32_t addr, Fn port, const char* name, Ret ret) {
    if (g_nports == kMaxPorts) {
        std::fprintf(stderr, "[oracle] too many ports (rc_oracle.cpp kMaxPorts): %s not registered\n", name);
        return;
    }
    if (generated(image, addr) == nullptr) {
        std::fprintf(stderr, "[oracle] %s: no generated function at %s 0x%08x (the port's address?)\n", name, image, addr);
        return;
    }
    const int n = g_nports++;
    g_ports[n] = {image, addr, port, name, ret, wanted(name), 0, 0, 0, 0};
    if (!g_ports[n].check) {
        register_override(image, addr, port);
        return;
    }
    static bool once = (std::atexit(report_all), true);
    (void)once;
    std::fprintf(stderr, "[oracle] checking %s (%s 0x%08x): one call in %" PRIu64 ", %" PRIu64 " cases\n", name, image, addr, g_every,
                 g_max_cases);
    register_override(image, addr, kTrampolines[n]);
}

}  // namespace rac2::rc
