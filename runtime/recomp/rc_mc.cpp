// The memory card server (0x80000400) of the host IOP (rc_iop.h): the game's libmc (0x127348..; the old mcserv
// protocol) on the engine's virtual card (rac/ps2/memcard.h, the one rac1, rac3 and Deadlocked use): each request is the
// engine's stand-in for that libmc call, its result taken at once (mc_sync). The card in slot 1 is the player's, as in the
// other games: $RAC2_MEMCARD_DIR, else memcard in the data folder (~/.local/share/rac2-native/memcard, %APPDATA% on
// Windows); $RAC2_SAVE_DIR/mc0 when RAC2_SAVE_DIR is set (the old layout, the tests' and the launcher's); a headless run's
// card in memory only, empty, unless one of them is set. The saves of the old default, ./saves/mc0, are copied to the new
// card once, when it has none. Each write reaches the card's folder at once, the file replaced whole (the engine's
// write_file_replace: a crash or a full disk never leaves half a save; a failed write is the game's error). No card in
// slot 2.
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
// PAL and Japanese discs' too) when the special vendor's window opens (level 4), and gives the RC1 weapons they own at no cost. rac1-native keeps its card as plain files
// too (its memcard folder: one folder per disc, save0.bin ..), so that folder is shown on this card as it is, never
// written back, when the card has none of its own by that name (show_rc1_saves; the engine's rac/games/earlier_saves.h).
#include <runtime/kernel/languages.h>
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_recovered.h>
#include <runtime/recomp/rc_mc.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/sif/sif_rpc.h>
#include <platform/platform.h>

#include <rac/games/earlier_saves.h>
#include <rac/platform/platform.h>
#include <rac/kept/kept.h>
#include <rac/ps2/memcard.h>

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace rac2::rc {

namespace {

namespace fs = std::filesystem;

bool g_trace = false;
bool g_player_card = false;  // (mc_use_player_card: the window's run)

uint32_t phys(uint32_t a) { return a & 0x1fffffffu; }
uint32_t r32(uint32_t a) { return rd<uint32_t>(phys(a)); }
void w32(uint32_t a, uint32_t v) { wr<uint32_t>(phys(a), v); }
std::string str(uint32_t a, uint32_t max) {
    std::string s;
    for (uint32_t i = 0; i < max; ++i) {
        const char ch = static_cast<char>(rd<uint8_t>(phys(a + i)));
        if (ch == 0) break;
        s += ch;
    }
    return s;
}

constexpr int32_t kNoCard = -10, kBadFd = -5;
constexpr const char* kFolder = "BASCUS-97268RATCHET";  // (Going Commando's NTSC save folder)

std::string g_rc1_saves;   // (mc_set_rc1_saves)
bool g_rc1_wanted = true;  // (mc_want_rc1_saves)
rac::kept::Kept* g_kept = nullptr;  // (mc_keep_settings)
bool g_played = false;  // a level ran since the title's menu was last shown (mc_image)
std::string g_card_dir;   // the card's host folder ("": in memory only)

// Ratchet & Clank 1's saves shown on the card: where the variable or the setting says, else where the engine finds them (the player's
// run only: a headless run has them when RAC2_RC1_SAVES names them)
void show_rc1_saves() {
    namespace games = rac::games;
    const auto given = rac::platform::environment_path("RAC2_RC1_SAVES");
    if (!given && (!g_player_card || !g_rc1_wanted)) return;
    std::vector<games::SaveFolder> folders;
    if (given) folders = games::save_folders_in(games::Game::kRac1, *given);
    else if (!g_rc1_saves.empty()) folders = games::save_folders_in(games::Game::kRac1, fs::path(g_rc1_saves));
    if (folders.empty() && !given) folders = games::save_folders(games::Game::kRac1);
    for (const games::SaveFolder& s : folders)  // (its files whole or blank: games::card_files)
        if (mc_card_show_files(s.name, games::card_files(s)))
            std::fprintf(stderr, "[mc] Ratchet & Clank 1's saves (%s): %s (read only)\n", s.region.c_str(), s.path.string().c_str());
    if (folders.empty()) std::fprintf(stderr, "[mc] no saves of Ratchet & Clank 1 found (rc1_saves=<folder> in settings.ini names them)\n");
}

// The player's card: its folder (above), the old default's saves copied in when it has none
std::string card_dir() {
    if (const char* e = std::getenv("RAC2_SAVE_DIR"); e != nullptr && *e != 0) return (fs::path(e) / "mc0").string();
    if (const char* e = std::getenv("RAC2_MEMCARD_DIR"); e != nullptr && *e != 0) return e;
    if (!g_player_card) return "";
    const fs::path dir = mc_default_card_dir();
    std::error_code ec;
    const fs::path old = fs::path("saves") / "mc0";
    if (!fs::exists(dir / kFolder, ec) && fs::is_directory(old / kFolder, ec) && fs::absolute(old, ec) != fs::absolute(dir, ec)) {
        fs::create_directories(dir, ec);
        fs::copy(old / kFolder, dir / kFolder, fs::copy_options::recursive | fs::copy_options::skip_existing, ec);
        for (const auto& e : fs::directory_iterator("saves", ec))  // (the quick select rings kept beside: rc_rings.cpp)
            if (e.path().extension() == ".rings") fs::copy_file(e.path(), dir.parent_path() / e.path().filename(), fs::copy_options::skip_existing, ec);
        std::fprintf(stderr, "[mc] the saves of %s copied to %s%s\n", fs::absolute(old).string().c_str(), dir.string().c_str(),
                     ec ? (" (" + ec.message() + ")").c_str() : "");
    }
    return dir.string();
}

// A libmc call made on the engine's card, its result taken at once: mc_sync writes it in EE memory, a word of the
// request's lent for it and put back (the reply may be a single word)
uint32_t g_send = 0;
int32_t finish(uint32_t, uint32_t, int32_t accepted) {
    if (accepted != 0) return accepted;
    const uint32_t keep = r32(g_send);
    const int32_t done = mc_sync(0, 0, g_send);
    const int32_t r = static_cast<int32_t>(r32(g_send));
    w32(g_send, keep);
    return done == 1 ? r : -1;
}

// The open files: their names on the card, for the quick select rings kept beside a save
struct Open {
    std::string name;
    bool rings = false, written = false, failed = false, empty = false;
};
std::map<int32_t, Open> g_open;
constexpr int32_t kSaveHead = 8 + 7416;  // a save's head, what the list of saves shows
bool own_save(const std::string& name) {  // (a save of this game, not RC1's, which the game only looks into)
    const fs::path p(name);
    const std::string f = p.filename().string();
    return p.extension() == ".bin" && f.rfind("save", 0) == 0 && p.parent_path().filename().string() == kFolder;
}
std::string host_of(const std::string& name) {
    std::string n = name;
    while (!n.empty() && n[0] == '/') n.erase(0, 1);
    return g_card_dir.empty() ? std::string() : (fs::path(g_card_dir) / n).string();
}

int32_t mc_call(uint32_t fno, uint32_t s, uint32_t recv, uint32_t rsize) {
    switch (fno) {
    case 0xfe:
        if (rsize >= 12) {
            w32(recv + 4, 0x20e);
            w32(recv + 8, 0x20e);
        }
        return 0;
    case 0x01: {  // (the area is shared: else slot 1's were read again, and the Gadgetron vendor on Barlow asked slot 2
                  // for RC1's saves every 25 vsyncs, its "No RC1 save data found." over the weapons' names)
        const uint32_t port = r32(s + 4), area = r32(s + 0x1c);
        if (port != 0) {
            w32(area + 0, 0);
            w32(area + 4, 0);
            w32(area + 0x90, 0);
            return kNoCard;
        }
        return finish(recv, rsize, mc_get_info(0, 0, area + 0, area + 4, area + 0x90));
    }
    case 0x02: {
        const uint32_t port = r32(s), mode = r32(s + 8);
        if (port != 0) return kNoCard;
        // (the old protocol's O_TRUNC, 0x400: the engine's card truncates a file opened to write when told to create it;
        // the game's saves are written whole from the start)
        const int32_t fd = finish(recv, rsize, mc_open(0, 0, s + 0x14, static_cast<int32_t>(mode & 0x243)));
        if (fd >= 0 && (mode & 0x40) == 0) g_open[fd] = Open{str(s + 0x14, 0x400)};
        return fd;
    }
    case 0x03: {
        const int32_t fd = static_cast<int32_t>(r32(s));
        const int32_t result = finish(recv, rsize, mc_close(fd));
        if (auto file = g_open.extract(fd); file && result >= 0 && file.mapped().written && !file.mapped().failed) {
            const auto path = host_of(file.mapped().name);
            if (file.mapped().empty) recovered_delete(path);
            else rings_store(path);
        }
        return result;
    }
    case 0x04: return finish(recv, rsize, mc_seek(static_cast<int32_t>(r32(s)), static_cast<int32_t>(r32(s + 0x10)), static_cast<int32_t>(r32(s + 0x14))));
    case 0x05: {
        const int32_t fd = static_cast<int32_t>(r32(s));
        const uint32_t area = r32(s + 0x1c);
        if (area != 0) {  // (no unaligned head or tail: the whole read is in the buffer)
            w32(area, 0);
            w32(area + 4, 0);
        }
        const int32_t got = finish(recv, rsize, mc_read(fd, r32(s + 0x18), static_cast<int32_t>(std::min<uint32_t>(r32(s + 0xc), 8u * 1024 * 1024))));
        // (the list of saves reads each one's head; a load reads on)
        const auto it = g_open.find(fd);
        if (got > 0 && it != g_open.end() && !it->second.rings && own_save(it->second.name)) {
            const int32_t at = finish(recv, rsize, mc_seek(fd, 0, 1));
            if (at > kSaveHead && !g_card_dir.empty()) {
                it->second.rings = true;
                rings_load(host_of(it->second.name));
            }
        }
        return got;
    }
    case 0x06: {
        const int32_t fd = static_cast<int32_t>(r32(s));
        const uint32_t head = std::min<uint32_t>(r32(s + 0x14), 16u), n = r32(s + 0xc), buf = r32(s + 0x18);
        // (the head: the caller's first bytes, copied into the request too; in EE memory just before the aligned part)
        const int32_t put = finish(recv, rsize, mc_write(fd, buf - head, static_cast<int32_t>(n + head)));
        const auto it = g_open.find(fd);
        if (it != g_open.end() && own_save(it->second.name) && !g_card_dir.empty()) {
            if (put < 0 || static_cast<uint32_t>(put) != n + head) it->second.failed = true;
            else if (put > 0) {
                // Initialising a card writes every slot, including blanks.
                // Field zero is the level number (-1 for an empty slot).
                const auto data = buf - head;
                if (!it->second.written && put >= kSaveHead && r32(data) == kSaveHead - 8 &&
                    r32(data + 16) == 0 && r32(data + 20) == 4)
                    it->second.empty = r32(data + 24) == ~0u;
                it->second.written = true;
            }
        }
        return put;
    }
    case 0x0d: {
        if (r32(s) != 0) return kNoCard;
        return finish(recv, rsize, mc_get_dir(0, 0, s + 0x14, r32(s + 8) != 0 ? 1 : 0, static_cast<int32_t>(r32(s + 0xc)), r32(s + 0x10)));
    }
    case 0x0f: {
        if (r32(s) != 0) return kNoCard;
        const auto name = str(s + 0x14, 0x400);
        const auto result = finish(recv, rsize, mc_delete(0, 0, s + 0x14));
        if (result >= 0 && own_save(name) && !g_card_dir.empty()) recovered_delete(host_of(name));
        return result;
    }
    case 0x10: case 0x11: return r32(s + 4) == 0 ? 0 : kNoCard;
    default: {
        static std::set<uint32_t> said;
        if (said.insert(fno).second) std::fprintf(stderr, "[mc] call 0x%x not modelled (-1)\n", fno);
        return -1;
    }
    }
    (void)kBadFd;
}

}  // namespace

void mc_trace(bool on) { g_trace = on; }

void mc_set_rc1_saves(const std::string& dir) { g_rc1_saves = dir; }

void mc_want_rc1_saves(bool on) { g_rc1_wanted = on; }
void mc_keep_settings(rac::kept::Kept* kept) { g_kept = kept; }

void mc_new_game() {
    if (g_kept != nullptr) g_kept->fresh();
}

void mc_image(const char* image) {
    if (image != nullptr && std::strncmp(image, "level", 5) == 0) g_played = true;
}

void mc_menu_shown(const char* image) {
    if (!g_played || image == nullptr || std::strncmp(image, "front", 5) != 0) return;  // ("front" at the start, "front2" after a level)
    g_played = false;
    rings_new_game();
    if (g_kept != nullptr) std::fprintf(stderr, "[mc] back at the title: the general settings\n");
}

void mc_use_player_card() { g_player_card = true; }

std::string mc_player_card_dir() {
    mc_use_player_card();
    return card_dir();
}

void mc_start() {
    if (const char* e = std::getenv("RAC2_TRACE_MC")) g_trace = g_trace || std::atoi(e) != 0;
    g_card_dir = card_dir();
    mc_card_insert(g_card_dir);
    // (save0.bin gone or cut short: the game finds no save data and offers to make it, and a yes wrote a new game over every slot. It
    // makes them with mode 0x203 and saves with 2, so the slots that hold a save can stay)
    mc_card_keep_saves(true);
    if (g_kept != nullptr)
        mc_card_on_save([](SaveEvent what, const std::string& path, const fs::path& save) {
            if (fs::path(path).parent_path() != kFolder) return;  // (another game's, on a card the player put it on)
            std::error_code ec;
            const bool there = fs::exists(rac::kept::beside(save), ec);
            if (what == SaveEvent::kLoaded) g_kept->loaded(save);
            else if (what == SaveEvent::kDeleted) g_kept->deleted(save);
            else if (!g_kept->written(save)) return;
            std::fprintf(stderr, "[mc] %s: %s\n", path.c_str(),
                         what == SaveEvent::kWritten ? "written, its settings beside it" :
                         what == SaveEvent::kDeleted ? "deleted" : there ? "loaded, its settings too" : "loaded, without settings of its own");
        });
    std::fprintf(stderr, "[mc] the card: %s\n", g_card_dir.empty() ? "in memory" : g_card_dir.c_str());
    show_rc1_saves();
    sif_rpc_register(0x80000400u, [](uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
        for (uint32_t i = 0; i + 4 <= rsize; i += 4) w32(recv + i, 0);
        g_send = send;
        const int32_t r = mc_call(fno, send, recv, rsize);
        languages_keep_text();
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
