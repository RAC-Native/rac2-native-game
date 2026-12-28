// The run-time side of the recompiled code: see rc_runtime.h.
#include <runtime/recomp/rc_runtime.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_stop.h>
#include <runtime/vu/vu0.h>
#include <platform/platform.h>

#include <rac/crash/crash.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace rac2::rc {

void stop(const char* fmt, ...) {
    char why[256];
    va_list a;
    va_start(a, fmt);
    std::vsnprintf(why, sizeof why, fmt, a);
    va_end(a);
    std::fprintf(stderr, "%s\n", why);
    ::rac::crash::reason(why);
    std::abort();
}

Hw g_hw;

// --- memory ---------------------------------------------------------------------------------------------------
namespace {

constexpr uint32_t kRam = 0x02000000u;  // 32 MB
constexpr uint32_t kHostRam = 0x04000000u;  // (and the host's own 32 MB above them: the moby pass's packets, ovl/moby_pass.cpp)

// The host pointer for an address that is RAM or scratchpad (any mirror), else nullptr.
uint8_t* host_ptr(uint32_t a) {
    if ((a >> 28) == 0x7) {
        if (a - SPR_BASE < SPR_SIZE) return ee_detail::g_spr + (a - SPR_BASE);
        return nullptr;
    }
    const uint32_t phys = a & 0x1fffffffu;  // kseg0 / kseg1, the uncached mirrors (0x2000_0000, 0x3000_0000)
    if (phys < 0x10000000u) return ee_detail::g_ram + (phys & (kHostRam - 1));
    return nullptr;
}

bool is_hw(uint32_t phys) { return phys >= 0x10000000u && phys < 0x12010000u; }

void unmapped(const char* what, uint32_t a) {
    static const bool stop = std::getenv("RAC2_STOP_UNMAPPED") != nullptr;  // (debugging: a backtrace at the first)
    if (stop) rc::stop("[rc] %s of unmapped %08x", what, a);
    static int n = 0;
    if (n++ < 32) std::fprintf(stderr, "[rc] %s of unmapped %08x\n", what, a);
}

}  // namespace

template <typename T> T rd_slow(uint32_t a) {
    if (uint8_t* p = host_ptr(a)) {
        T v;
        std::memcpy(&v, p, sizeof(T));
        return v;
    }
    const uint32_t phys = a & 0x1fffffffu;
    if (is_hw(phys)) {
        if (!g_hw.read32) return T{};
        if constexpr (sizeof(T) == 8) {
            return static_cast<T>(g_hw.read32(phys) | (static_cast<uint64_t>(g_hw.read32(phys + 4)) << 32));
        } else {
            const uint32_t w = g_hw.read32(phys & ~3u);
            return static_cast<T>(w >> ((phys & 3) * 8));
        }
    }
    if (phys >= 0x1fc00000u && phys < 0x20000000u) return T{};  // BIOS ROM: not modelled
    unmapped("read", a);
    return T{};
}
template <typename T> void wr_slow(uint32_t a, T v) {
    if (uint8_t* p = host_ptr(a)) {
        std::memcpy(p, &v, sizeof(T));
        return;
    }
    const uint32_t phys = a & 0x1fffffffu;
    if (is_hw(phys)) {
        if (!g_hw.write32) return;
        if constexpr (sizeof(T) == 8) {
            g_hw.write32(phys, static_cast<uint32_t>(v));
            g_hw.write32(phys + 4, static_cast<uint32_t>(static_cast<uint64_t>(v) >> 32));
        } else {
            g_hw.write32(phys, static_cast<uint32_t>(v));  // (byte / halfword register writes: as the value)
        }
        return;
    }
    unmapped("write", a);
}
template uint8_t rd_slow<uint8_t>(uint32_t);
template int8_t rd_slow<int8_t>(uint32_t);
template uint16_t rd_slow<uint16_t>(uint32_t);
template int16_t rd_slow<int16_t>(uint32_t);
template uint32_t rd_slow<uint32_t>(uint32_t);
template int32_t rd_slow<int32_t>(uint32_t);
template uint64_t rd_slow<uint64_t>(uint32_t);
template void wr_slow<uint8_t>(uint32_t, uint8_t);
template void wr_slow<uint16_t>(uint32_t, uint16_t);
template void wr_slow<uint32_t>(uint32_t, uint32_t);
template void wr_slow<uint64_t>(uint32_t, uint64_t);

u128 rd128_slow(uint32_t a) {
    if (uint8_t* p = host_ptr(a)) {
        u128 v;
        std::memcpy(&v, p, 16);
        return v;
    }
    const uint32_t phys = a & 0x1fffffffu;
    if (is_hw(phys) && g_hw.read128) return g_hw.read128(phys);
    if (is_hw(phys) && g_hw.read32)
        return u128{g_hw.read32(phys) | (static_cast<uint64_t>(g_hw.read32(phys + 4)) << 32),
                    g_hw.read32(phys + 8) | (static_cast<uint64_t>(g_hw.read32(phys + 12)) << 32)};
    if (!is_hw(phys)) unmapped("read128", a);
    return u128{0, 0};
}
void wr128_slow(uint32_t a, const u128& v) {
    if (uint8_t* p = host_ptr(a)) {
        std::memcpy(p, &v, 16);
        return;
    }
    const uint32_t phys = a & 0x1fffffffu;
    if (is_hw(phys)) {
        if (g_hw.write128) g_hw.write128(phys, v);
        return;
    }
    unmapped("write128", a);
}

// --- dispatch ---------------------------------------------------------------------------------------------------
namespace {

constexpr uint32_t kCodeLo = 0x00100000u, kCodeHi = 0x00500000u;  // every image's code lies here
constexpr uint32_t kOverlayLo = 0x001a7c80u;                     // the overlays' place (the front end's too)

struct Registry {
    std::vector<const ImageDesc*> images;
    std::unordered_map<std::string, std::unordered_map<uint32_t, Fn>> overrides;
    std::vector<Fn> table = std::vector<Fn>((kCodeHi - kCodeLo) / 4, nullptr);
    const ImageDesc* overlay = nullptr;  // the overlay whose functions are in the table
    bool overlay_dirty = true;
    std::vector<uint8_t> overlay_sample;  // sampled() of the overlay when it was identified
    uint32_t gen = 1;  // moved at each change of the table (lookup's cache)
};
Registry& reg() {
    static Registry r;
    return r;
}

uint64_t fnv1a64(const uint8_t* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

void install(const ImageDesc* d, bool on) {
    Registry& r = reg();
    const auto ov = r.overrides.find(d->name);
    for (uint32_t i = 0; i < d->nfns; ++i) {
        const uint32_t a = d->fns[i].addr;
        if (a < kCodeLo || a >= kCodeHi) continue;
        Fn f = d->fns[i].fn;
        if (ov != r.overrides.end()) {
            const auto o = ov->second.find(a);
            if (o != ov->second.end()) f = o->second;
        }
        r.table[(a - kCodeLo) / 4] = on ? f : nullptr;
    }
    ++r.gen;
}

bool matches(const ImageDesc* d) {
    const uint32_t n = d->text_hi - d->text_lo;
    if (d->text_hi > kRam) return false;
    return fnv1a64(ee_detail::g_ram + d->text_lo, n) == d->text_hash;
}

// A cheap fingerprint of an image's code range as it is in RAM: 64 spread chunks of 64 bytes, copied. A FlushCache marks
// the overlay dirty many times a frame; a loaded overlay replaces the whole range, so its chunks tell whether the one
// identified is still there without hashing megabytes. (Compared as bytes, not hashed: hashing them byte by byte was
// 0.5 % of the game's thread.)
void sample(const ImageDesc* d, uint8_t* out) {
    const uint32_t n = d->text_hi - d->text_lo;
    for (uint32_t i = 0; i < 64; ++i) {
        const uint32_t off = static_cast<uint32_t>(static_cast<uint64_t>(n - 64) * i / 63);
        std::memcpy(out + i * 64, ee_detail::g_ram + d->text_lo + off, 64);
    }
}
std::vector<uint8_t> sampled(const ImageDesc* d) {
    std::vector<uint8_t> s(64 * 64);
    sample(d, s.data());
    return s;
}
bool same_sample(const ImageDesc* d, const std::vector<uint8_t>& kept) {
    alignas(64) uint8_t now[64 * 64];
    sample(d, now);
    return kept.size() == sizeof now && std::memcmp(now, kept.data(), sizeof now) == 0;
}

void (*g_image_select)(const char*) = nullptr;

void identify_overlay() {
    Registry& r = reg();
    r.overlay_dirty = false;
    if (r.overlay != nullptr && same_sample(r.overlay, r.overlay_sample)) return;
    if (r.overlay != nullptr && matches(r.overlay)) {
        r.overlay_sample = sampled(r.overlay);
        return;
    }
    if (r.overlay != nullptr) install(r.overlay, false);
    r.overlay = nullptr;
    for (const ImageDesc* d : r.images) {
        if (d->text_lo < kOverlayLo || !matches(d)) continue;
        r.overlay = d;
        r.overlay_sample = sampled(d);
        if (g_image_select != nullptr) g_image_select(d->name);
        install(d, true);
        std::fprintf(stderr, "[rc] overlay %s\n", d->name);
        return;
    }
    std::fprintf(stderr, "[rc] the code in the overlay region is none of the generated images\n");
}

}  // namespace

const char* overlay_name() {
    const ImageDesc* o = reg().overlay;
    return o != nullptr ? o->name : nullptr;
}

void set_image_select(void (*select)(const char* image)) { g_image_select = select; }

void register_image(const ImageDesc* d) {
    Registry& r = reg();
    r.images.push_back(d);
    if (d->text_lo < kOverlayLo) install(d, true);  // the resident code
}

void register_override(const char* image, uint32_t addr, Fn fn) {
    Registry& r = reg();
    r.overrides[image][addr] = fn;
    for (const ImageDesc* d : r.images)
        if (std::string(d->name) == image && (d->text_lo < kOverlayLo || d == r.overlay)) install(d, true);
}

Fn generated(const char* image, uint32_t addr) {
    for (const ImageDesc* d : reg().images) {
        if (std::string(d->name) != image) continue;
        for (uint32_t i = 0; i < d->nfns; ++i)
            if (d->fns[i].addr == addr) return d->fns[i].fn;
    }
    return nullptr;
}

namespace {
struct Same {
    const char *ref_image, *image;
    uint32_t ref_addr, addr;
};
std::vector<Same>& sames() {
    static std::vector<Same> v;
    return v;
}
}  // namespace

void register_same(const char* ref_image, uint32_t ref_addr, const char* image, uint32_t addr) {
    sames().push_back({ref_image, image, ref_addr, addr});
}

std::vector<Site> same_sites(const char* image, uint32_t addr) {
    std::vector<Site> out;
    for (const Same& s : sames())
        if (s.ref_addr == addr && std::strcmp(s.ref_image, image) == 0) out.push_back({s.image, s.addr});
    return out;
}

void overlay_changed() { reg().overlay_dirty = true; }

// (lookup) the last functions found, by address: the table (8 MB) is read at random, a miss in the caches each call (1 % of the
// game's thread). An entry holds while the table is the same (Registry::gen). RAC2_LOOKUP_CACHE=0: none.
struct LookupSlot {
    uint32_t addr = 0, gen = 0;
    Fn f = nullptr;
};
thread_local LookupSlot t_lookup[1024];
const bool g_lookup_cache = [] {
    const char* e = std::getenv("RAC2_LOOKUP_CACHE");
    return e == nullptr || e[0] != '0';
}();

Fn lookup(uint32_t addr) {
    Registry& r = reg();
    if (addr >= kCodeLo && addr < kCodeHi && (addr & 3) == 0) {
        if (addr >= kOverlayLo && r.overlay_dirty) identify_overlay();
        LookupSlot& slot = t_lookup[(addr >> 2) & 1023];
        if (slot.addr == addr && slot.gen == r.gen && g_lookup_cache) return slot.f;
        if (Fn f = r.table[(addr - kCodeLo) / 4]) {
            slot = {addr, r.gen, f};
            return f;
        }
        if (addr >= kOverlayLo && !r.overlay_dirty) {  // (the overlay was replaced without a FlushCache)
            identify_overlay();
            if (Fn f = r.table[(addr - kCodeLo) / 4]) return f;
        }
    }
    // (the report's call stack: the generated functions on the way, whose names hold their addresses)
    stop("[rc] no function at %08x (overlay %s): add it to tools/recomp/seeds", addr, r.overlay ? r.overlay->name : "none");
}

// --- services ---------------------------------------------------------------------------------------------------
void syscall(Ctx& c, uint32_t pc) { kernel_syscall(c, pc); }

void brk(Ctx& c, uint32_t pc, uint32_t code) {
    (void)c;
    std::fprintf(stderr, "[rc] break %u at %08x\n", code, pc);
}

void bad(Ctx& c, uint32_t pc, uint32_t insn, const char* why) {
    stop("[rc] %s at %08x (%08x), ra %08x", why, pc, insn, static_cast<uint32_t>(c.gpr[31].lo));
}

uint64_t clock_ns() {
    static const bool virt = std::getenv("RAC2_VCLOCK") != nullptr && std::atoi(std::getenv("RAC2_VCLOCK")) != 0;
    if (virt) {
        static uint64_t vsync = 0, reads = 0;
        const uint64_t v = kernel_vsyncs();
        if (v != vsync) vsync = v, reads = 0;
        return v * 1000000000ull / 60ull + std::min<uint64_t>(++reads, 16000) * 1000ull;
    }
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return static_cast<uint64_t>(duration_cast<nanoseconds>(steady_clock::now() - t0).count());
}

uint32_t mfc0(int reg) {
    if (reg == 9) return static_cast<uint32_t>(clock_ns() * 294912ull / 1000000ull);  // Count: the EE clock, 294.912 MHz
    if (reg == 15) return 0x2e20;  // PRId: the R5900
    return 0;
}
void mtc0(int, uint32_t) {}

void cop2(Ctx& c, uint32_t in) {
    vu0::Vu0& v = vu0::global();
    const uint32_t rs = (in >> 21) & 31, rt = (in >> 16) & 31, rd = (in >> 11) & 31;
    const bool transfer = rs == 0x01 || rs == 0x02 || rs == 0x05 || rs == 0x06;
    // macro operations and interlocked transfers wait for a running micro program; plain transfers reach its
    // registers as they are
    if (vu0::running() && (!transfer || (in & 1) != 0)) vu0::drain();
    if (rd == 27 && (rs == 0x02 || rs == 0x06)) {  // CMSAR0
        if (rs == 0x06) v.cmsar0 = static_cast<uint32_t>(c.gpr[rt].lo) & 0xffff;
        else if (rt != 0) c.gpr[rt].lo = v.cmsar0;
        return;
    }
    execute_cop2_instruction(v.st, in, c.gpr, true);
    if (rs == 0x06 && vu0::running()) vu0::run_until_blocked();  // (a CTC2 releases a program waiting on the EE)
}
void vcallms(Ctx&, uint32_t start) { vu0::call(start); }
void vcallmsr(Ctx&) { vu0::call(vu0::global().cmsar0); }

// (no wait for a running program: LQC2 / SQC2 do not interlock, as in the EE interpreter)
void lqc2(int vf, const u128& q) {
    if (vf == 0) return;
    auto& r = vu0::global().st.vf[vf];
    r.u[0] = static_cast<uint32_t>(q.lo);
    r.u[1] = static_cast<uint32_t>(q.lo >> 32);
    r.u[2] = static_cast<uint32_t>(q.hi);
    r.u[3] = static_cast<uint32_t>(q.hi >> 32);
}
u128 sqc2(int vf) {
    const auto& r = vu0::global().st.vf[vf];
    return u128{(static_cast<uint64_t>(r.u[1]) << 32) | r.u[0], (static_cast<uint64_t>(r.u[3]) << 32) | r.u[2]};
}

}  // namespace rac2::rc
