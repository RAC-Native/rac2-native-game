// See rc_port_check.h.
//   RAC2_PORT_CHECK=<name>[,<name>...] | all   the ports checked (the oracle's names, src/game/ports.cpp)
//   RAC2_PORT_CHECK_EVERY=<n>                 one call in n checked (default 1)
//   RAC2_PORT_CHECK_VSYNCS=<a>-<b>            only the calls in vsyncs a..b (default: all)
//   RAC2_PORT_CHECK_CASES=<n>                 the calls checked per port (default 200), then the port just runs
//   RAC2_PORT_CHECK_KEEP=port | original      the run whose results the game goes on from (default port)
//   RAC2_PORT_CHECK_HI=0                      s0..s7 by their low 64 bits (an original that works in MMI registers and restores
//                                             them with ld leaves its own bits in the high halves; a port keeps the caller's)
//   RAC2_PORT_CHECK_SHOW=<n>                  the differing calls printed per port (default 3)
//   RAC2_PORT_CHECK_SPR=0                     the scratchpad, its transfers and the hardware registers are not compared
//                                             (a port that does its work in the host's memory)
#include "rc_port_check.h"

#include <runtime/recomp/rc_hw.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/vu/vu0.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace rac2::rc {

namespace {

constexpr uint32_t kRam = 0x02000000u;
constexpr uint32_t kPage = 4096;
constexpr uint32_t kPages = (kRam + SPR_SIZE) / kPage;  // RAM's, then the scratchpad's
constexpr uint32_t kStackSkip = 0x10000u;               // (below the caller's $sp: the original's own frame, as the oracle)
constexpr int kWordsShown = 8;

uint64_t env_u64(const char* name, uint64_t dflt) {
    const char* v = std::getenv(name);
    return v != nullptr && *v != 0 ? std::strtoull(v, nullptr, 0) : dflt;
}
const uint64_t g_every = std::max<uint64_t>(1, env_u64("RAC2_PORT_CHECK_EVERY", 1));
const uint64_t g_max_cases = env_u64("RAC2_PORT_CHECK_CASES", 200);
const uint64_t g_show = env_u64("RAC2_PORT_CHECK_SHOW", 3);
const bool g_keep_original = [] {
    const char* v = std::getenv("RAC2_PORT_CHECK_KEEP");
    return v != nullptr && std::strcmp(v, "original") == 0;
}();
const std::pair<uint64_t, uint64_t> g_vsyncs = [] {
    const char* v = std::getenv("RAC2_PORT_CHECK_VSYNCS");
    if (v == nullptr || *v == 0) return std::pair<uint64_t, uint64_t>{0, UINT64_MAX};
    char* end = nullptr;
    const uint64_t a = std::strtoull(v, &end, 0);
    const uint64_t b = end != nullptr && *end == '-' ? std::strtoull(end + 1, nullptr, 0) : a;
    return std::pair<uint64_t, uint64_t>{a, b};
}();

// a port's counts, over its copies
struct Stats {
    const char* name;
    const char* image;  // (the one it was written from)
    uint32_t addr;
    int sites;
    Ret ret;
    uint64_t calls = 0, eligible = 0, cases = 0, bad = 0, skipped = 0;  // (skipped: the original let another thread run)
    uint64_t transfers[10] = {}, irqs = 0;                               // (the original's, in the cases)
};
// a port at one address (a copy of its function in another image is another)
struct Port {
    const char* image;
    uint32_t addr;
    Fn fn, orig;
    Stats* st;
};
constexpr int kMaxPorts = 256;
Port g_ports[kMaxPorts];
int g_nports = 0;
std::vector<Stats*> g_checked;
bool g_in_check = false;  // (a port the checked one calls runs unchecked)

void summary(const Stats& p) {
    std::string dma;
    char b[64];
    for (int ch = 0; ch < 10; ++ch)
        if (p.transfers[ch] != 0) {
            std::snprintf(b, sizeof b, "%s%s %" PRIu64, dma.empty() ? "" : ", ", hw_channel_name(ch), p.transfers[ch]);
            dma += b;
        }
    std::fprintf(stderr, "[port-check] %s (%s 0x%08x, %d image%s): %" PRIu64 "/%" PRIu64 " calls match; DMA transfers compared: %s",
                 p.name, p.image, p.addr, p.sites, p.sites == 1 ? "" : "s", p.cases - p.bad, p.cases, dma.empty() ? "none" : dma.c_str());
    if (p.irqs != 0) std::fprintf(stderr, " (%" PRIu64 " end interrupts held to the replay)", p.irqs);
    if (p.skipped != 0) std::fprintf(stderr, "; %" PRIu64 " not checked (another thread ran in the original's call)", p.skipped);
    std::fprintf(stderr, "; %s's results kept\n", g_keep_original ? "the original" : "the port");
}

void report_all() {
    for (const Stats* p : g_checked)
        if (p->cases < g_max_cases) summary(*p);  // (the others said it at their last case)
}

bool same(const u128& a, const u128& b) { return a.lo == b.lo && a.hi == b.hi; }

// The state a checked call starts from, and what the original left (reused from call to call)
struct Scratch {
    std::vector<uint8_t> snap = std::vector<uint8_t>(size_t{kPages} * kPage);  // RAM then the scratchpad, before
    std::vector<int32_t> orig_page = std::vector<int32_t>(kPages, -1);         // a page the original wrote: its copy's index
    std::vector<uint32_t> orig_dirty;
    std::vector<uint8_t> orig_pages;
    HwState hw_in, hw_orig;
    DmaCapture dma_orig, dma_port;
};
Scratch& scratch() {
    static Scratch* s = new Scratch();
    return *s;
}

uint8_t* live(uint32_t page) {
    return page < kRam / kPage ? ee_detail::g_ram + size_t{page} * kPage : ee_detail::g_spr + size_t{page - kRam / kPage} * kPage;
}
uint32_t ee_addr(uint32_t off) { return off < kRam ? off : SPR_BASE + (off - kRam); }
const uint8_t* expected(const Scratch& s, uint32_t page) {
    const int32_t i = s.orig_page[page];
    return i >= 0 ? s.orig_pages.data() + size_t(i) * kPage : s.snap.data() + size_t{page} * kPage;
}

uint32_t word_at(const uint8_t* p) {
    uint32_t w;
    std::memcpy(&w, p, 4);
    return w;
}

// The first difference between the transfers the two runs started (the later ones mostly follow from it), "" for none.
std::string dma_diff(const DmaCapture& o, const DmaCapture& q) {
    char b[256];
    const size_t n = std::min(o.transfers.size(), q.transfers.size());
    for (size_t i = 0; i < n; ++i) {
        const DmaCapture::Transfer &a = o.transfers[i], &c = q.transfers[i];
        if (a.ch != c.ch || a.chcr != c.chcr || a.madr != c.madr || a.qwc != c.qwc || a.tadr != c.tadr || a.irq != c.irq || a.n != c.n) {
            std::snprintf(b, sizeof b,
                          "  DMA transfer %zu: original %s chcr %08x madr %08x qwc %u tadr %08x (%zu pieces%s), port %s chcr %08x madr %08x "
                          "qwc %u tadr %08x (%zu pieces%s)\n",
                          i, hw_channel_name(a.ch), a.chcr, a.madr, a.qwc, a.tadr, a.n, a.irq ? ", interrupt" : "", hw_channel_name(c.ch), c.chcr,
                          c.madr, c.qwc, c.tadr, c.n, c.irq ? ", interrupt" : "");
            return b;
        }
        for (size_t j = 0; j < a.n; ++j) {
            const DmaCapture::Piece &pa = o.pieces[a.first + j], &pc = q.pieces[c.first + j];
            if (pa.is_tag != pc.is_tag || pa.addr != pc.addr || pa.qwc != pc.qwc || pa.tag != pc.tag) {
                std::snprintf(b, sizeof b,
                              "  DMA transfer %zu (%s, tadr %08x), piece %zu: original %s at %08x qwc %u (tag %08x), port %s at %08x qwc %u (tag %08x)\n",
                              i, hw_channel_name(a.ch), a.tadr, j, pa.is_tag ? "tag codes" : "data", pa.addr, pa.qwc, pa.tag,
                              pc.is_tag ? "tag codes" : "data", pc.addr, pc.qwc, pc.tag);
                return b;
            }
            const uint8_t *da = o.bytes.data() + pa.off, *dc = q.bytes.data() + pc.off;
            const size_t len = o.piece_bytes(pa);
            if (std::memcmp(da, dc, len) == 0) continue;
            size_t k = 0;
            while (std::memcmp(da + k, dc + k, 4) == 0) k += 4;
            std::snprintf(b, sizeof b,
                          "  DMA transfer %zu (%s, tadr %08x), piece %zu (%s at %08x, tag %08x): [%08x]: original %08x, port %08x\n", i,
                          hw_channel_name(a.ch), a.tadr, j, pa.is_tag ? "tag codes" : "data", pa.addr, pa.tag,
                          static_cast<uint32_t>(pa.addr + k), word_at(da + k), word_at(dc + k));
            return b;
        }
    }
    if (o.transfers.size() != q.transfers.size()) {
        std::snprintf(b, sizeof b, "  DMA: the original started %zu transfers, the port %zu", o.transfers.size(), q.transfers.size());
        std::string s = b;
        const DmaCapture& more = o.transfers.size() > n ? o : q;
        const DmaCapture::Transfer& t = more.transfers[n];
        std::snprintf(b, sizeof b, " (the first more: %s chcr %08x madr %08x qwc %u tadr %08x)\n", hw_channel_name(t.ch), t.chcr, t.madr, t.qwc, t.tadr);
        return s + b;
    }
    return "";
}

void check(const Port& port, Ctx& c) {
    Stats& p = *port.st;
    Scratch& s = scratch();
    g_in_check = true;
    const Ctx in = c;
    const uint64_t vsync = kernel_vsyncs();

    // the state before
    hw_save(s.hw_in);
    const std::shared_ptr<vu0::Saved> vu_in = vu0::save();
    std::memcpy(s.snap.data(), ee_detail::g_ram, kRam);
    std::memcpy(s.snap.data() + kRam, ee_detail::g_spr, SPR_SIZE);

    // the original, its transfers captured
    s.dma_orig.clear();
    uint64_t switches = kernel_switches();
    hw_capture(&s.dma_orig);
    port.orig(c);
    hw_capture(nullptr);
    if (kernel_switches() != switches) {  // (the other threads' work can't be put back: this call is the original's)
        ++p.skipped;
        hw_replay(s.dma_orig);
        g_in_check = false;
        return;
    }
    const Ctx out = c;
    hw_save(s.hw_orig);
    const std::shared_ptr<vu0::Saved> vu_orig = vu0::save();
    // (its pages kept, then put back as they were)
    for (const uint32_t pg : s.orig_dirty) s.orig_page[pg] = -1;
    s.orig_dirty.clear();
    for (uint32_t pg = 0; pg < kPages; ++pg) {
        uint8_t* m = live(pg);
        const uint8_t* before = s.snap.data() + size_t{pg} * kPage;
        if (std::memcmp(m, before, kPage) == 0) continue;
        s.orig_page[pg] = static_cast<int32_t>(s.orig_dirty.size());
        s.orig_dirty.push_back(pg);
        if (s.orig_pages.size() < s.orig_dirty.size() * kPage) s.orig_pages.resize(s.orig_dirty.size() * kPage);
        std::memcpy(s.orig_pages.data() + (s.orig_dirty.size() - 1) * kPage, m, kPage);
        std::memcpy(m, before, kPage);
    }
    hw_restore(s.hw_in);
    vu0::restore(*vu_in);
    c = in;

    // the port, from the same state
    s.dma_port.clear();
    switches = kernel_switches();
    hw_capture(&s.dma_port);
    port.fn(c);
    hw_capture(nullptr);
    const bool port_switched = kernel_switches() != switches;
    ++p.cases;
    for (const DmaCapture::Transfer& t : s.dma_orig.transfers) {
        ++p.transfers[t.ch];
        p.irqs += t.irq ? 1 : 0;
    }

    // the differences: the registers the caller reads, the memory (not the original's frame below $sp), the transfers,
    // the hardware registers, VU0's memories
    std::string diffs;
    char b[192];
    const auto reg = [&](const char* what, const u128& o, const u128& q) {
        if (same(o, q)) return;
        std::snprintf(b, sizeof b, "  %s: original %016" PRIx64 "%016" PRIx64 ", port %016" PRIx64 "%016" PRIx64 "\n", what, o.hi, o.lo,
                      q.hi, q.lo);
        diffs += b;
    };
    if (port_switched) diffs += "  another thread ran in the port's call, not in the original's\n";
    if (p.ret == Ret::Int && out.gpr[2].lo != c.gpr[2].lo) reg("v0", {out.gpr[2].lo, 0}, {c.gpr[2].lo, 0});
    if (p.ret == Ret::Float) {
        uint32_t o, q;
        std::memcpy(&o, &out.fpr[0], 4);
        std::memcpy(&q, &c.fpr[0], 4);
        if (o != q) reg("f0", {o, 0}, {q, 0});
    }
    static const char* const kSaved[] = {"s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7"};
    static const bool high_halves = env_u64("RAC2_PORT_CHECK_HI", 1) != 0;
    for (int r = 16; r <= 23; ++r) {
        u128 o = out.gpr[r], q = c.gpr[r];
        if (!high_halves) o.hi = q.hi = 0;
        reg(kSaved[r - 16], o, q);
    }
    reg("gp", out.gpr[28], c.gpr[28]);
    reg("sp", out.gpr[29], c.gpr[29]);
    reg("fp", out.gpr[30], c.gpr[30]);
    reg("ra", out.gpr[31], c.gpr[31]);  // (the original's: hand-written assembly may leave another, the tie stages' subroutines)
    const uint32_t sp = static_cast<uint32_t>(in.gpr[29].lo);
    const uint32_t skip_lo = sp < kRam && sp > kStackSkip ? sp - kStackSkip : 0, skip_hi = sp < kRam ? sp : 0;
    int shown = 0;
    std::vector<uint32_t> differ;  // (pages)
    static const bool compare_spr = env_u64("RAC2_PORT_CHECK_SPR", 1) != 0;
    for (uint32_t pg = 0; pg < (compare_spr ? kPages : kRam / kPage); ++pg) {
        const uint8_t *now = live(pg), *want = expected(s, pg);
        if (std::memcmp(now, want, kPage) == 0) continue;
        differ.push_back(pg);
        for (uint32_t w = 0; w < kPage; w += 4) {
            const uint32_t off = pg * kPage + w;
            if (std::memcmp(now + w, want + w, 4) == 0 || (off >= skip_lo && off < skip_hi)) continue;
            if (shown++ < kWordsShown) {
                std::snprintf(b, sizeof b, "  [%08x]: original %08x, port %08x\n", ee_addr(off), word_at(want + w), word_at(now + w));
                diffs += b;
            }
        }
    }
    if (shown > kWordsShown) diffs += "  ... " + std::to_string(shown - kWordsShown) + " more words\n";
    if (compare_spr) {
        diffs += dma_diff(s.dma_orig, s.dma_port);
        HwState now;
        hw_save(now);
        int hw_shown = 0;
        const auto regs = [&](const std::vector<uint32_t>& o, const std::vector<uint32_t>& q, uint32_t base) {
            for (size_t i = 0; i < o.size(); ++i)
                if (o[i] != q[i] && hw_shown++ < 4) {
                    std::snprintf(b, sizeof b, "  [hw %08x]: original %08x, port %08x\n", static_cast<uint32_t>(base + i * 4), o[i], q[i]);
                    diffs += b;
                }
        };
        regs(s.hw_orig.ee, now.ee, 0x10000000u);
        regs(s.hw_orig.gs, now.gs, 0x12000000u);
        const vu0::Vu0 &vo = vu0::saved_vu(*vu_orig), &vq = vu0::global();
        for (uint32_t a = 0; a < 4096; a += 4)
            if (std::memcmp(&vo.st.mem[a], &vq.st.mem[a], 4) != 0) {
                std::snprintf(b, sizeof b, "  VU0 data [%03x]: original %08x, port %08x\n", a, word_at(&vo.st.mem[a]), word_at(&vq.st.mem[a]));
                diffs += b;
                break;
            }
        if (vo.micro != vq.micro) diffs += "  VU0 micro memory differs\n";
        // (RAC2_PORT_CHECK_VU=1) VU0's registers too, every lane (a register the port leaves otherwise is read by what runs next: a
        // w lane the generated code stores, vec3_cross's vf3.w)
        static const bool vu_regs = std::getenv("RAC2_PORT_CHECK_VU") != nullptr && std::atoi(std::getenv("RAC2_PORT_CHECK_VU")) != 0;
        if (vu_regs) {
            const VUState &o = vo.st, &q = vq.st;
            for (int r = 0; r < 33; ++r) {
                const VUVector& a = r < 32 ? o.vf[static_cast<size_t>(r)] : o.acc;
                const VUVector& w = r < 32 ? q.vf[static_cast<size_t>(r)] : q.acc;
                if (std::memcmp(&a, &w, 16) != 0) {
                    std::snprintf(b, sizeof b, "  VU0 %s%d: original %08x %08x %08x %08x, port %08x %08x %08x %08x\n", r < 32 ? "vf" : "acc", r < 32 ? r : 0,
                                  a.u[0], a.u[1], a.u[2], a.u[3], w.u[0], w.u[1], w.u[2], w.u[3]);
                    diffs += b;
                }
            }
            if (std::memcmp(o.vi.data(), q.vi.data(), sizeof o.vi) != 0) diffs += "  VU0 vi registers differ\n";
            if (std::memcmp(&o.q, &q.q, 4) != 0 || std::memcmp(&o.i, &q.i, 4) != 0 || std::memcmp(&o.r, &q.r, 4) != 0 || std::memcmp(&o.p, &q.p, 4) != 0)
                diffs += "  VU0 Q / I / R / P differ\n";
            if (o.macflag != q.macflag || o.statusflag != q.statusflag || o.clipflag != q.clipflag) {
                std::snprintf(b, sizeof b, "  VU0 flags: original mac %04x status %03x clip %06x, port mac %04x status %03x clip %06x\n", o.macflag, o.statusflag,
                              o.clipflag, q.macflag, q.statusflag, q.clipflag);
                diffs += b;
            }
        }
    }
    if (!diffs.empty() && ++p.bad <= g_show) {
        std::fprintf(stderr, "[port-check] %s: call %" PRIu64 " (%s 0x%08x, vsync %" PRIu64 ", ra %08x, a0 %08x a1 %08x a2 %08x a3 %08x) differs:\n%s",
                     p.name, p.calls, port.image, port.addr, vsync, in.r32(31), in.r32(4), in.r32(5), in.r32(6), in.r32(7), diffs.c_str());
    }

    // the results kept, then their transfers handed on
    if (g_keep_original && !port_switched) {
        for (const uint32_t pg : differ) std::memcpy(live(pg), expected(s, pg), kPage);
        hw_restore(s.hw_orig);
        vu0::restore(*vu_orig);
        c = out;
        hw_replay(s.dma_orig);
    } else {
        hw_replay(s.dma_port);
    }
    g_in_check = false;
    if (p.cases == g_max_cases) summary(p);
}

template <int N>
void trampoline(Ctx& c) {
    const Port& p = g_ports[N];
    Stats& st = *p.st;
    ++st.calls;
    if (!g_in_check && st.cases < g_max_cases) {
        const uint64_t vs = kernel_vsyncs();
        if (vs >= g_vsyncs.first && vs <= g_vsyncs.second && st.eligible++ % g_every == 0) {
            check(p, c);
            return;
        }
    }
    p.fn(c);
}

template <int... N>
constexpr auto trampolines(std::integer_sequence<int, N...>) {
    return std::array<Fn, sizeof...(N)>{trampoline<N>...};
}
constexpr auto kTrampolines = trampolines(std::make_integer_sequence<int, kMaxPorts>{});

}  // namespace

bool port_check_wanted(const char* name) {
    const char* v = std::getenv("RAC2_PORT_CHECK");
    if (v == nullptr || *v == 0) return false;
    const std::string list = std::string(",") + v + ",";
    return list == ",all," || list.find(std::string(",") + name + ",") != std::string::npos;
}

void port_check_add(const char* image, uint32_t addr, const std::vector<Site>& sites, Fn port, const char* name, Ret ret) {
    if (g_nports + static_cast<int>(sites.size()) > kMaxPorts) {
        std::fprintf(stderr, "[port-check] too many ports (rc_port_check.cpp kMaxPorts): %s not checked\n", name);
        for (const Site& s : sites) register_override(s.image, s.addr, port);
        return;
    }
    Stats* st = new Stats{name, image, addr, static_cast<int>(sites.size()), ret};
    g_checked.push_back(st);
    static bool once = (std::atexit(report_all), true);
    (void)once;
    for (const Site& s : sites) {
        const int n = g_nports++;
        g_ports[n] = {s.image, s.addr, port, generated(s.image, s.addr), st};
        register_override(s.image, s.addr, kTrampolines[n]);
    }
    std::string when = "all calls";
    if (g_vsyncs.second != UINT64_MAX) when = "the calls in vsyncs " + std::to_string(g_vsyncs.first) + "-" + std::to_string(g_vsyncs.second);
    std::fprintf(stderr, "[port-check] checking %s (%s 0x%08x, %zu image%s): one in %" PRIu64 " of %s, %" PRIu64 " cases; %s's results kept\n", name,
                 image, addr, sites.size(), sites.size() == 1 ? "" : "s", g_every, when.c_str(), g_max_cases,
                 g_keep_original ? "the original" : "the port");
}

}  // namespace rac2::rc
