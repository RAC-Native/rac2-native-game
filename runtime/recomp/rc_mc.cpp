// The memory card server (0x80000400) of the host IOP (rc_iop.h): the game's libmc (0x127348..; the old mcserv
// protocol) on a directory of the host, one per port: $RAC2_SAVE_DIR/mc0 (default ./saves/mc0) is the card in
// slot 1, formatted, 8 MB; there is no card in slot 2.
//
// The requests (the send buffer, by function number; the result word is the reply's first):
//   0xfe init        reply {0, mcserv version, mcman version} (the library wants >= 0x20a / 0x20e)
//   0x01 GetInfo     +4 port, +8 slot, +0xc / +0x10 / +0x14 format / free / type wanted, +0x1c the EE area the end
//                    function (0x127c68) copies type (+0), free clusters (+4), format (+0x90) from
//   0x02 Open        +0 port, +4 slot, +8 mode, +0x14 name
//   0x03 Close       +0 fd
//   0x04 Seek        +0 fd, +0x10 offset, +0x14 origin
//   0x05 Read        +0 fd, +0xc size, +0x18 EE buffer, +0x1c the unaligned head / tail area (counts at +0 / +4)
//   0x06 Write       +0 fd, +0xc size (aligned part), +0x14 head bytes, +0x18 EE buffer (aligned part), +0x20 head
//   0x0d GetDir      +0 port, +4 slot, +8 flags (non-zero: the listing goes on), +0xc max entries, +0x10 EE table
//                    (64-byte sceMcTblGetDir entries), +0x14 name pattern
//   0x0f Delete      +0 port, +4 slot, +0x14 name
//   0x10 / 0x11      Format / Unformat: +4 port, +8 slot
//
// Ratchet & Clank 1's saves: the game looks on the card for RC1's save folder (BASCUS-97199RATCHET/save%d.bin; the
// PAL and Japanese discs' too) and, with one, gives the Megacorp discount. rac1-native keeps its card as plain files
// too (its memcard folder: one folder per disc, save0.bin ..), so that folder is shown on this card as it is, read
// only, when the card has none of its own by that name (mc_set_rc1_saves; rc1_dir).
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_mc.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/sif/sif_rpc.h>
#include <platform/platform.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace rac2::rc {

namespace {

namespace fs = std::filesystem;

bool g_trace = false;

uint32_t phys(uint32_t a) { return a & 0x1fffffffu; }
uint32_t r32(uint32_t a) { return rd<uint32_t>(phys(a)); }
void w32(uint32_t a, uint32_t v) { wr<uint32_t>(phys(a), v); }
void w16(uint32_t a, uint16_t v) { wr<uint16_t>(phys(a), v); }
void w8(uint32_t a, uint8_t v) { wr<uint8_t>(phys(a), v); }
std::string str(uint32_t a, uint32_t max) {
    std::string s;
    for (uint32_t i = 0; i < max; ++i) {
        const char ch = static_cast<char>(rd<uint8_t>(phys(a + i)));
        if (ch == 0) break;
        s += ch;
    }
    return s;
}

// libmc's results
constexpr int32_t kNoCard = -10, kNotFound = -4, kBadFd = -5;
constexpr uint32_t kAttrDir = 0x8427, kAttrFile = 0x8497;  // sceMcFileAttr of a directory / a file
constexpr uint32_t kFreeClusters = 8000;                    // (of 8192 1-KB clusters)

fs::path card_root(uint32_t port) {
    const char* e = std::getenv("RAC2_SAVE_DIR");
    return fs::path(e != nullptr && *e != 0 ? e : "saves") / ("mc" + std::to_string(port));
}

// RC1's save folders (the discs': North America, Europe, Japan)
bool rc1_folder(const std::string& name) {
    return name == "BASCUS-97199RATCHET" || name == "BESCES-50916RATCHET" || name == "BISCPS-15037RATCHET";
}

std::string g_rc1_saves;  // (mc_set_rc1_saves)

// The folder holding RC1's save folders: the one given (itself, or its memcard / saves / saves/mc0 / mc0), else
// rac1-native's default card folder ($RAC1_MEMCARD_DIR; $XDG_DATA_HOME/rac1-native/memcard,
// ~/.local/share/rac1-native/memcard; %APPDATA%\rac1-native\memcard on Windows). Empty: none found.
const fs::path& rc1_dir() {
    static const fs::path dir = [] {
        std::vector<fs::path> bases;
        if (const char* e = std::getenv("RAC2_RC1_SAVES"); e != nullptr && *e != 0) bases.emplace_back(e);
        else if (!g_rc1_saves.empty()) bases.emplace_back(g_rc1_saves);
        if (const char* e = std::getenv("RAC1_MEMCARD_DIR"); e != nullptr && *e != 0) bases.emplace_back(e);
        if (const char* e = std::getenv("XDG_DATA_HOME"); e != nullptr && *e != 0) bases.push_back(fs::path(e) / "rac1-native" / "memcard");
        if (const char* e = std::getenv("HOME"); e != nullptr && *e != 0) bases.push_back(fs::path(e) / ".local" / "share" / "rac1-native" / "memcard");
        if (const char* e = std::getenv("APPDATA"); e != nullptr && *e != 0) bases.push_back(fs::path(e) / "rac1-native" / "memcard");
        std::error_code ec;
        for (const fs::path& b : bases) {
            for (const fs::path& d : {b, b / "memcard", b / "saves" / "mc0", b / "saves", b / "mc0"}) {
                for (const char* f : {"BASCUS-97199RATCHET", "BESCES-50916RATCHET", "BISCPS-15037RATCHET"}) {
                    if (fs::is_directory(d / f, ec)) {
                        std::fprintf(stderr, "[mc] Ratchet & Clank 1's saves: %s\n", (d / f).string().c_str());
                        return d;
                    }
                }
            }
        }
        return fs::path();
    }();
    return dir;
}

// A card path ("/BASCUS-97268SAVE/data.bin", relative to the current directory "/" here) on the host. `reading`: an
// RC1 save folder the card lacks is rac1-native's (read only: writes stay on this card).
fs::path host_path(uint32_t port, std::string name, bool reading = false) {
    while (!name.empty() && name[0] == '/') name.erase(0, 1);
    std::vector<std::string> parts;
    std::string part;
    for (const char ch : name + "/") {
        if (ch != '/') {
            part += ch;
            continue;
        }
        // (a part with a Windows separator or a drive is dropped too: the path stays in the card's folder)
        if (!part.empty() && part != "." && part != ".." && part.find_first_of("\\:") == std::string::npos)
            parts.push_back(part);
        part.clear();
    }
    fs::path p = card_root(port);
    std::error_code ec;
    if (reading && port == 0 && !parts.empty() && rc1_folder(parts[0]) && !fs::exists(p / parts[0], ec) && !rc1_dir().empty())
        p = rc1_dir();
    for (const std::string& x : parts) p /= x;
    return p;
}

// An open file: its bytes in memory. One opened for writing is put back on the card only at its close, written to a file
// beside it and then renamed over it, so a game closed, a crash or a full disk during a save leaves the old save whole
// (before, the file was truncated at the open and written in place). A failed write is the close's error (kWriteFailed).
struct McFile {
    fs::path path;
    std::vector<char> data;
    std::size_t pos = 0;
    bool writable = false, dirty = false;
    bool rings = false;  // (its quick select rings read or written)
};
constexpr int32_t kWriteFailed = -2;  // (sceMcResNoEntry's neighbour: the card full or not written)
bool commit(const McFile& f) {
    fs::path tmp = f.path;
    tmp += ".writing";
    std::error_code ec;
    {
        std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
        if (o.is_open()) o.write(f.data.data(), static_cast<std::streamsize>(f.data.size()));
        if (o.is_open()) o.flush();
        if (!o.is_open() || !o.good()) {
            o.close();
            fs::remove(tmp, ec);
            std::fprintf(stderr, "[mc] %s: not saved (could not write %s)\n", f.path.string().c_str(), tmp.string().c_str());
            return false;
        }
    }
    if (fs::file_size(tmp, ec) != f.data.size() || ec) {
        fs::remove(tmp, ec);
        std::fprintf(stderr, "[mc] %s: not saved (short write)\n", f.path.string().c_str());
        return false;
    }
    fs::rename(tmp, f.path, ec);
    if (ec) {
        std::fprintf(stderr, "[mc] %s: not saved (%s)\n", f.path.string().c_str(), ec.message().c_str());
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}
std::map<int, McFile> g_fds;
constexpr int kSaveHead = 8 + 7416;  // a save's head, what the list of saves shows
bool own_save(const fs::path& p) {   // (not RC1's, which the game only looks into)
    return p.extension() == ".bin" && p.filename().string().rfind("save", 0) == 0 &&
           p.parent_path().filename().string().find("97199") == std::string::npos &&
           p.parent_path().parent_path() == card_root(0);
}
int g_next_fd = 1;
bool g_info_given[2] = {};

bool glob(const char* pat, const char* s) {
    for (; *pat != 0; ++pat, ++s) {
        if (*pat == '*') {
            for (const char* t = s;; ++t) {
                if (glob(pat + 1, t)) return true;
                if (*t == 0) return false;
            }
        }
        if (*s == 0 || (*pat != '?' && *pat != *s)) return false;
    }
    return *s == 0;
}

void put_clock(uint32_t at, fs::file_time_type ft) {
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(ft - fs::file_time_type::clock::now() +
                                                                                       std::chrono::system_clock::now());
    const std::time_t tt = std::chrono::system_clock::to_time_t(sys);
    std::tm t{};
    platform::utc_time(tt, &t);
    // sceMcStDateTime: resv, sec, min, hour, day, month, year (u16)
    w8(at + 0, 0);
    w8(at + 1, static_cast<uint8_t>(t.tm_sec));
    w8(at + 2, static_cast<uint8_t>(t.tm_min));
    w8(at + 3, static_cast<uint8_t>(t.tm_hour));
    w8(at + 4, static_cast<uint8_t>(t.tm_mday));
    w8(at + 5, static_cast<uint8_t>(t.tm_mon + 1));
    w16(at + 6, static_cast<uint16_t>(t.tm_year + 1900));
}

// One sceMcTblGetDir entry: created, modified (8 bytes each), size, attributes (u16), reserved, PDA, name[32].
void put_entry(uint32_t at, const std::string& name, uint32_t size, uint32_t attr, fs::file_time_type when) {
    for (uint32_t i = 0; i < 64; ++i) w8(at + i, 0);
    put_clock(at + 0, when);
    put_clock(at + 8, when);
    w32(at + 16, size);
    w16(at + 20, static_cast<uint16_t>(attr));
    for (size_t i = 0; i < name.size() && i < 31; ++i) w8(at + 32 + static_cast<uint32_t>(i), static_cast<uint8_t>(name[i]));
}

int32_t get_dir(uint32_t port, const std::string& pattern, uint32_t flags, uint32_t max, uint32_t table) {
    if (flags != 0) return 0;  // (the listing in one go)
    const fs::path pp = host_path(port, pattern, true);
    const fs::path dir = pp.parent_path();
    const std::string pat = pp.filename().string();
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return kNotFound;
    uint32_t n = 0;
    const bool root = dir == card_root(port) || dir == rc1_dir();
    if (!root) {  // a directory lists "." and ".." first, as the card's does
        for (const char* dot : {".", ".."}) {
            if (n < max && glob(pat.c_str(), dot)) put_entry(table + 64 * n++, dot, 0, kAttrDir, fs::last_write_time(dir, ec));
        }
    }
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        const std::string name = e.path().filename().string();
        if (n >= max) break;
        if (!glob(pat.c_str(), name.c_str())) continue;
        const bool is_dir = e.is_directory(ec);
        put_entry(table + 64 * n++, name, is_dir ? 0 : static_cast<uint32_t>(e.file_size(ec)), is_dir ? kAttrDir : kAttrFile,
                  e.last_write_time(ec));
    }
    return static_cast<int32_t>(n);
}

int32_t mc_call(uint32_t fno, uint32_t s, uint32_t recv, uint32_t rsize) {
    switch (fno) {
    case 0xfe:
        if (rsize >= 12) {
            w32(recv + 4, 0x20e);
            w32(recv + 8, 0x20e);
        }
        return 0;
    case 0x01: {
        const uint32_t port = r32(s + 4), area = r32(s + 0x1c);
        if (port != 0) {  // no card: its type, free space and format 0 (the area is shared: else slot 1's were read again,
            w32(area + 0, 0);  // and the Gadgetron vendor on Barlow asked slot 2 for RC1's saves every 25 vsyncs, its
            w32(area + 4, 0);  // "No RC1 save data found." over the weapons' names)
            w32(area + 0x90, 0);
            return kNoCard;
        }
        std::error_code ec;
        fs::create_directories(card_root(port), ec);
        w32(area + 0, 2);  // a PS2 memory card
        w32(area + 4, kFreeClusters);
        w32(area + 0x90, 1);  // formatted
        const bool first = !g_info_given[port];
        g_info_given[port] = true;
        return first ? -1 : 0;  // (-1: a formatted card was put in)
    }
    case 0x02: {
        const uint32_t port = r32(s), mode = r32(s + 8);
        const std::string name = str(s + 0x14, 0x400);
        if (port != 0) return kNoCard;
        const bool create = (mode & 0x200) != 0, write = (mode & 3) != 1;
        const fs::path p = host_path(port, name, (mode & 0x40) == 0 && !create && !write);
        std::error_code ec;
        if (mode & 0x40) {  // a directory
            if (fs::exists(p, ec)) return -4;
            fs::create_directories(p, ec);
            return ec ? -7 : 0;
        }
        if (!fs::exists(p, ec) && !create) return kNotFound;
        McFile f;
        f.path = p;
        f.writable = write;
        if (fs::exists(p, ec)) {
            std::ifstream in(p, std::ios::binary);
            if (!in.is_open()) return kNotFound;
            if ((mode & 0x400) == 0) f.data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            else f.dirty = true;  // (O_TRUNC: empty, on the card at the close)
        } else {
            f.dirty = true;  // (created: on the card at the close)
        }
        const int fd = g_next_fd++;
        g_fds[fd] = std::move(f);
        return fd;
    }
    case 0x03: {
        const auto it = g_fds.find(static_cast<int>(r32(s)));
        if (it == g_fds.end()) return kBadFd;
        const bool ok = !it->second.writable || !it->second.dirty || commit(it->second);
        g_fds.erase(it);
        return ok ? 0 : kWriteFailed;
    }
    case 0x04: {
        const auto it = g_fds.find(static_cast<int>(r32(s)));
        if (it == g_fds.end()) return kBadFd;
        const int32_t off = static_cast<int32_t>(r32(s + 0x10));
        McFile& f = it->second;
        const uint32_t whence = r32(s + 0x14);
        const int64_t base = whence == 0 ? 0 : whence == 1 ? static_cast<int64_t>(f.pos) : static_cast<int64_t>(f.data.size());
        const int64_t to = base + off;
        if (to < 0) return -1;
        f.pos = static_cast<std::size_t>(to);
        return static_cast<int32_t>(f.pos);
    }
    case 0x05: {
        const auto it = g_fds.find(static_cast<int>(r32(s)));
        const uint32_t area = r32(s + 0x1c);
        if (area != 0) {
            w32(area, 0);
            w32(area + 4, 0);
        }
        if (it == g_fds.end()) return kBadFd;
        const uint32_t n = std::min<uint32_t>(r32(s + 0xc), 8u * 1024 * 1024), buf = r32(s + 0x18);  // (a card holds 8 MB)
        McFile& f = it->second;
        const auto got = static_cast<uint32_t>(f.pos < f.data.size() ? std::min<std::size_t>(n, f.data.size() - f.pos) : 0);
        for (uint32_t i = 0; i < got; ++i) w8(buf + i, static_cast<uint8_t>(f.data[f.pos + i]));
        f.pos += got;
        // (the list of saves reads each one's head; a load reads on)
        if (!it->second.rings && got != 0 && f.pos > static_cast<std::size_t>(kSaveHead) && own_save(it->second.path)) {
            it->second.rings = true;
            rings_load(it->second.path.string());
        }
        return static_cast<int32_t>(got);
    }
    case 0x06: {
        const auto it = g_fds.find(static_cast<int>(r32(s)));
        if (it == g_fds.end()) return kBadFd;
        const uint32_t head = r32(s + 0x14), n = r32(s + 0xc), buf = r32(s + 0x18);
        std::vector<char> data;
        for (uint32_t i = 0; i < head && i < 16; ++i) data.push_back(static_cast<char>(rd<uint8_t>(phys(s + 0x20 + i))));
        for (uint32_t i = 0; i < n; ++i) data.push_back(static_cast<char>(rd<uint8_t>(phys(buf + i))));
        McFile& f = it->second;
        if (!f.writable) return kBadFd;
        if (f.data.size() < f.pos + data.size()) f.data.resize(f.pos + data.size());
        std::copy(data.begin(), data.end(), f.data.begin() + static_cast<std::ptrdiff_t>(f.pos));
        f.pos += data.size();
        f.dirty = true;
        if (!it->second.rings && own_save(it->second.path)) {
            it->second.rings = true;
            rings_store(it->second.path.string());
        }
        return static_cast<int32_t>(data.size());
    }
    case 0x0d: {
        const uint32_t port = r32(s);
        if (port != 0) return kNoCard;
        return get_dir(port, str(s + 0x14, 0x400), r32(s + 8), r32(s + 0xc), r32(s + 0x10));
    }
    case 0x0f: {
        const uint32_t port = r32(s);
        if (port != 0) return kNoCard;
        std::error_code ec;
        const fs::path p = host_path(port, str(s + 0x14, 0x400));
        if (!fs::exists(p, ec)) return kNotFound;
        fs::remove(p, ec);  // (a directory only when empty, as the card's)
        return ec ? -6 : 0;
    }
    case 0x10: case 0x11: return r32(s + 4) == 0 ? 0 : kNoCard;
    default: {
        static std::set<uint32_t> said;
        if (said.insert(fno).second) std::fprintf(stderr, "[mc] call 0x%x not modelled (-1)\n", fno);
        return -1;
    }
    }
}

}  // namespace

void mc_trace(bool on) { g_trace = on; }

void mc_set_rc1_saves(const std::string& dir) { g_rc1_saves = dir; }

void mc_start() {
    if (const char* e = std::getenv("RAC2_TRACE_MC")) g_trace = g_trace || std::atoi(e) != 0;
    sif_rpc_register(0x80000400u, [](uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
        for (uint32_t i = 0; i + 4 <= rsize; i += 4) w32(recv + i, 0);
        const int32_t r = mc_call(fno, send, recv, rsize);
        if (rsize >= 4) w32(recv, static_cast<uint32_t>(r));
        if (g_trace) {
            if (fno == 0x02 || fno == 0x0d || fno == 0x0f)
                std::fprintf(stderr, "[mc] 0x%x %s -> %d\n", fno, str(send + 0x14, 0x400).c_str(), r);
            else
                std::fprintf(stderr, "[mc] 0x%x -> %d\n", fno, r);
        }
    });
}

}  // namespace rac2::rc
