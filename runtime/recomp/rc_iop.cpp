// The host IOP of the recompiled game: see rc_iop.h. The request layouts are those of the game's EE libraries
// (libcdvd 0x124980.., the fileio client 0x11e0d8.., iopheap 0x11e7a0.., loadfile 0x11e938..; SCUS-97268 v1.01).
#include <runtime/recomp/rc_bug_fixes.h>
#include <runtime/recomp/rc_iop.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_mc.h>
#include <runtime/recomp/rc_runtime.h>
#include <rac/ps2/movie_hw.h>
#include <rac/ps2/snd989_iop.h>
#include <runtime/iop/stash_iop.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/languages.h>
#include <runtime/sif/sif_rpc.h>

#include <formats/iso9660.h>
#include <platform/platform.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rac2::rc {

namespace {

const formats::Iso* g_iso = nullptr;
bool g_trace = false;

uint32_t phys(uint32_t a) { return a & 0x1fffffffu; }  // (the libraries pass uncached 0x2000_0000 mirrors too)
uint32_t r32(uint32_t a) { return rd<uint32_t>(phys(a)); }
void w32(uint32_t a, uint32_t v) { wr<uint32_t>(phys(a), v); }
void fill(uint32_t a, uint32_t n, uint8_t v = 0) {
    for (uint32_t i = 0; i < n; ++i) wr<uint8_t>(phys(a + i), v);
}
std::string str(uint32_t a, uint32_t max) {
    std::string s;
    for (uint32_t i = 0; i < max; ++i) {
        const char ch = static_cast<char>(rd<uint8_t>(phys(a + i)));
        if (ch == 0) break;
        s += ch;
    }
    return s;
}

// The reply words of a call, from w[0] on, the rest of the receive buffer zero.
void reply(uint32_t recv, uint32_t rsize, std::initializer_list<uint32_t> w) {
    fill(recv, rsize);
    uint32_t off = 0;
    for (const uint32_t v : w) {
        if (off + 4 > rsize) break;
        w32(recv + off, v);
        off += 4;
    }
}

void unknown(const char* server, uint32_t fno) {
    static std::set<std::pair<std::string, uint32_t>> said;
    if (said.insert({server, fno}).second) std::fprintf(stderr, "[iop] %s: call 0x%x not modelled (zeros)\n", server, fno);
}

// (testing) RAC2_WARP=<n>: a new game starts on level n -- the table of contents (RC2.HDR at sector 1001; at +0x4ff8
// each level's {sector, sectors} of its LEVEL / AUDIO / SCENE WAD headers, 0x18 bytes) gets level n's entry for level 0's,
// and when that LEVEL header is read the current level (core 0x1a79f0, the argument of the header reader 0x133aa0)
// becomes n, so the tables indexed by the level (memory budgets among them) are level n's.
void warp_toc(uint32_t lba, uint32_t sectors, uint32_t ee) {
    static const int to = [] {
        const char* e = std::getenv("RAC2_WARP");
        return e != nullptr ? std::atoi(e) : 0;
    }();
    static uint32_t level_lba = 0;
    constexpr uint32_t kTable = 0x4ff8, kEntry = 0x18, kCurrentLevel = 0x1a79f0;
    if (to <= 0 || to > 26) return;
    if (level_lba != 0 && lba == level_lba) {
        uint32_t cur;
        std::memcpy(&cur, ee_detail::g_ram + kCurrentLevel, 4);
        if (cur == 0) {
            const uint32_t v = static_cast<uint32_t>(to);
            std::memcpy(ee_detail::g_ram + kCurrentLevel, &v, 4);
            std::fprintf(stderr, "[iop] warp: current level %d\n", to);
        }
        return;
    }
    if (lba != 1001 || static_cast<uint64_t>(sectors) * formats::kSector < kTable + kEntry * 27) return;
    uint8_t* toc = ee_detail::g_ram + phys(ee) + kTable;
    std::memcpy(toc, toc + kEntry * static_cast<uint32_t>(to), kEntry);
    std::memcpy(&level_lba, toc, 4);
    g_disc_read_ee_hook = warp_toc;
    std::fprintf(stderr, "[iop] warp: level %d in level 0's place\n", to);
}

// Sectors from the disc into EE memory. False past the end of the image.
bool disc_to_ee(uint32_t lba, uint32_t sectors, uint32_t ee) {
    std::vector<uint8_t> buf;
    disc_log_read(lba, sectors);
    if (data_disc_sector(lba)) {
        buf.resize(static_cast<size_t>(sectors) * formats::kSector);
        if (!data_disc_read(lba, sectors, buf.data())) return false;
    } else {
        if (g_iso == nullptr || !g_iso->read(lba, static_cast<uint64_t>(sectors) * formats::kSector, buf)) return false;
        disc_mods_after_read(lba, buf.size(), buf.data());
        languages_after_read(lba, buf.size(), buf.data());
        languages_load_starts(lba, buf.size());
    }
    const uint32_t a = phys(ee);
    if (a + buf.size() > 0x02000000u) return false;
    std::memcpy(ee_detail::g_ram + a, buf.data(), buf.size());
    warp_toc(lba, sectors, ee);
    return buf.size() == static_cast<size_t>(sectors) * formats::kSector;
}

uint8_t bcd(int v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); }

// --- cdvd ---------------------------------------------------------------------------------------------------------

// sceCdInit(mode) 0x124e08: the reply's +0xc byte (0xff / 0xfe: no drive, a debug one) and its +4 / +8 words
// (>> 8 under 2: an old drive) decide its result.
void cd_init(uint32_t fno, uint32_t, uint32_t, uint32_t recv, uint32_t rsize) {
    if (fno != 0) return unknown("cdvd init", fno);
    reply(recv, rsize, {1, 0x200, 0x200, 0});
}

// sceCdDiskReady(mode) 0x1250e8: 2, SCECdComplete (6 would be not ready).
void cd_disk_ready(uint32_t, uint32_t, uint32_t, uint32_t recv, uint32_t rsize) { reply(recv, rsize, {2}); }

// The S commands (ps2sdk's numbering): 1 ReadClock (0x1256d8), 4 GetError (0x125588), 0x16 Break (0x125620),
// 0x22 MMode (0x1252e0).
void cd_s(uint32_t fno, uint32_t, uint32_t, uint32_t recv, uint32_t rsize) {
    switch (fno) {
    case 0x01: {
        // (RAC2_VCLOCK: a fixed date, 2026-01-01 00:00:00, plus the virtual clock's seconds)
        const std::time_t now = std::getenv("RAC2_VCLOCK") != nullptr ? 1767225600 + static_cast<std::time_t>(clock_ns() / 1000000000ull) : std::time(nullptr);
        std::tm t{};
        platform::local_time(now, &t);
        reply(recv, rsize, {1});
        // sceCdCLOCK: stat, second, minute, hour, pad, day, month, year (BCD)
        const uint8_t clk[8] = {0, bcd(t.tm_sec), bcd(t.tm_min), bcd(t.tm_hour), 0, bcd(t.tm_mday), bcd(t.tm_mon + 1), bcd(t.tm_year % 100)};
        for (int i = 0; i < 8 && 4u + i < rsize; ++i) wr<uint8_t>(phys(recv + 4 + i), clk[i]);
        return;
    }
    case 0x04: reply(recv, rsize, {0}); return;
    case 0x16: case 0x22: reply(recv, rsize, {1}); return;
    default: unknown("cdvd S", fno); reply(recv, rsize, {0}); return;
    }
}

// The N commands: 1 sceCdRead (0x1253a8), 0xe the drive's state before a read (0x124af0; 6 = not ready).
// sceCdRead's request: lsn, sectors, EE buffer, mode (try count, spindle, data pattern), then the EE addresses of
// the unaligned head / tail area (its byte counts at +0 / +4: none, the host reads straight into the buffer) and
// of a word left as it is. Its end function (the caller's: rc_libkernel) clears the library's busy flag.
void cd_n(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    switch (fno) {
    case 0x01: {
        const uint32_t lsn = r32(send), n = r32(send + 4), buf = r32(send + 8), mode = r32(send + 12);
        const uint32_t pattern = (mode >> 16) & 0xff;
        if (pattern != 0) std::fprintf(stderr, "[iop] cdvd read: data pattern %u not modelled (2048-byte sectors)\n", pattern);
        if (!disc_to_ee(lsn, n, buf)) std::fprintf(stderr, "[iop] cdvd read %u sectors at %u: past the disc\n", n, lsn);
        if (g_trace) std::fprintf(stderr, "[iop] cdvd read lsn %u x%u -> %08x\n", lsn, n, buf);
        const uint32_t fix = r32(send + 16);
        if (fix != 0) {
            w32(fix, 0);
            w32(fix + 4, 0);
        }
        reply(recv, rsize, {});
        return;
    }
    case 0x0e: reply(recv, rsize, {0x14}); return;  // (a PS2 DVD, should it be the disk type)
    default: unknown("cdvd N", fno); reply(recv, rsize, {0}); return;
    }
}

// --- fileio -------------------------------------------------------------------------------------------------------
// The client (0x11e0d8 open, 0x11e360 close, 0x11e4e0 read) sends {semaphore, EE address of the result word, 4,
// args...}; the reply word says the request was taken, the result comes later (the IOP's SIF command, handler
// 0x11d9c0) into the result word, with the semaphore signalled. Here both at once. (A read's semaphore is negated
// in one mode.)

struct OpenFile {
    uint32_t lba = 0, size = 0, pos = 0;
};
std::map<int, OpenFile> g_files;
int g_next_fd = 1;

std::string iso_name(std::string path) {  // "cdrom0:\DIR\FILE.EXT;1" -> "DIR/FILE.EXT"
    const size_t colon = path.find(':');
    if (colon != std::string::npos) path = path.substr(colon + 1);
    const size_t semi = path.find(';');
    if (semi != std::string::npos) path = path.substr(0, semi);
    for (char& ch : path) ch = ch == '\\' ? '/' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    while (!path.empty() && path[0] == '/') path.erase(0, 1);
    return path;
}

void fileio(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    if (fno == 0xff) {  // the client's init
        reply(recv, rsize, {1});
        return;
    }
    const int32_t sema = static_cast<int32_t>(r32(send));
    const uint32_t result_at = r32(send + 4);
    int32_t result = -1;
    switch (fno) {
    case 0: {  // open(path, flags)
        const std::string path = str(send + 0x14, 0x400);
        if (g_trace) {
            std::fprintf(stderr, "[iop] fileio open request:");
            for (uint32_t i = 0; i < 0x40; i += 4) std::fprintf(stderr, " %08x", r32(send + i));
            std::fprintf(stderr, "\n");
        }
        const formats::IsoFile* f = g_iso ? g_iso->find(iso_name(path)) : nullptr;
        if (f == nullptr) {
            std::fprintf(stderr, "[iop] fileio open \"%s\" (flags %x): no such file; request:", path.c_str(), r32(send + 12));
            for (uint32_t i = 0; i < 0x30; i += 4) std::fprintf(stderr, " %08x", r32(send + i));
            std::fprintf(stderr, "\n");
            result = -2;  // ENOENT
        } else {
            result = g_next_fd++;
            g_files[result] = OpenFile{f->lba, f->size, 0};
        }
        if (g_trace) std::fprintf(stderr, "[iop] fileio open %s -> %d\n", path.c_str(), result);
        break;
    }
    case 1:  // close(fd)
        result = g_files.erase(static_cast<int>(r32(send + 12))) ? 0 : -9;
        break;
    case 2: {  // read(fd, buf, size)
        const auto it = g_files.find(static_cast<int>(r32(send + 12)));
        if (it == g_files.end()) {
            result = -9;
            break;
        }
        OpenFile& f = it->second;
        const uint32_t buf = r32(send + 16), want = r32(send + 20);
        const uint32_t n = std::min(want, f.size - std::min(f.pos, f.size));
        std::vector<uint8_t> data;
        const uint32_t first = f.pos / formats::kSector, skip = f.pos % formats::kSector;
        if (n > 0) disc_log_read(f.lba + first, (skip + n + formats::kSector - 1) / formats::kSector);
        if (n > 0 && g_iso->read(f.lba + first, skip + n, data) && data.size() >= skip + n) {
            disc_mods_after_read(f.lba + first, data.size(), data.data());
            languages_after_read(f.lba + first, data.size(), data.data());
            languages_load_starts(f.lba + first, data.size());
            for (uint32_t i = 0; i < n; ++i) wr<uint8_t>(phys(buf + i), data[skip + i]);
            f.pos += n;
            result = static_cast<int32_t>(n);
        } else {
            result = n == 0 ? 0 : -5;
        }
        if (g_trace) std::fprintf(stderr, "[iop] fileio read %u -> %d\n", want, result);
        break;
    }
    default:
        unknown("fileio", fno);
        break;
    }
    if (result_at != 0) w32(result_at, static_cast<uint32_t>(result));
    reply(recv, rsize, {1});
    kernel_signal_sema(sema < 0 ? -sema : sema);
}

// --- iopheap, loadfile ---------------------------------------------------------------------------------------------

uint32_t g_heap = 0x00010000u;  // the IOP RAM the allocations come from

// 0x11e828 (mode, size, address) sends {size, mode, address}: fno 4 allocates (AllocSysMemory), fno 2 frees
// (FreeSysMemory(address)).
void iopheap(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    switch (fno) {
    case 0x04: {
        const uint32_t n = (r32(send) + 255) & ~255u, a = g_heap;
        const bool ok = a + n <= 0x001f0000u;
        if (ok) g_heap = a + n;
        if (g_trace) std::fprintf(stderr, "[iop] AllocSysMemory(%u, 0x%x) -> %08x\n", r32(send + 4), r32(send), ok ? a : 0);
        reply(recv, rsize, {ok ? a : 0});
        return;
    }
    case 0x02: reply(recv, rsize, {0}); return;
    default: unknown("iopheap", fno); reply(recv, rsize, {0}); return;
    }
}

int g_next_module = 2;

void loadfile(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    switch (fno) {
    case 0xff:  // init: the module's version, which 0x11ea38 checks against the library's (the word at 0x134684)
        reply(recv, rsize, {r32(0x00134684u)});
        return;
    default:  // the module loads: a new module id, resident (its result 0)
        std::fprintf(stderr, "[iop] loadfile 0x%x %s: module %d (host: nothing loaded)\n", fno, str(send + 8, 252).c_str(), g_next_module);
        reply(recv, rsize, {static_cast<uint32_t>(g_next_module++), 0});
        return;
    }
}

template <void (*F)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t)>
SifRpcServer traced(const char* name) {
    return [name](uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize) {
        if (g_trace) std::fprintf(stderr, "[iop] %s 0x%x send %08x/%u recv %08x/%u\n", name, fno, send, ssize, recv, rsize);
        F(fno, send, ssize, recv, rsize);
    };
}

}  // namespace

void iop_trace(bool on) { g_trace = on; }

const formats::Iso* iop_disc() { return g_iso; }

void iop_start(const formats::Iso* iso, const char* iso_path_for_disc) {
    g_iso = iso;
    languages_init(iso, iso_path_for_disc != nullptr ? iso_path_for_disc : "");
    if (const char* e = std::getenv("RAC2_TRACE_IOP")) g_trace = g_trace || std::atoi(e) != 0;
    sif_rpc_register(0x80000592u, traced<cd_init>("cdvd init"));
    sif_rpc_register(0x80000593u, traced<cd_s>("cdvd S"));
    sif_rpc_register(0x80000595u, traced<cd_n>("cdvd N"));
    sif_rpc_register(0x8000059au, traced<cd_disk_ready>("cdvd ready"));
    sif_rpc_register(0x80000001u, traced<fileio>("fileio"));
    sif_rpc_register(0x80000003u, traced<iopheap>("iopheap"));
    sif_rpc_register(0x80000006u, traced<loadfile>("loadfile"));
    // rac1's: the same Insomniac stash daemon and 989snd (the sound's state advances with snd989_iop_render)
    if (!disc_is_open() && iso_path_for_disc != nullptr) disc_open(iso_path_for_disc);
    stash_iop_start();
    mc_start();
    // the engine's 989snd (group iop, rac3's form): the SPU2's 48 voices, then its servers
    snd989_set_voice_limit(48);
    movie_hw_set_end_silent(true);  // (a block flagged 7 is silence: RAC2's movies)
    fix_silent_lines_start();
    snd989_iop_start();
    sif_rpc_register(0x00123456u, traced<snd989_cmd_server>("989snd"));
    sif_rpc_register(0x00123457u, traced<snd989_loader_server>("989snd loader"));
}

}  // namespace rac2::rc

namespace rac2 {
// (what the engine's group iop asks of the game) the session's clock while online: none, the host's own
int64_t iop_clock_net() { return 0; }
}  // namespace rac2
