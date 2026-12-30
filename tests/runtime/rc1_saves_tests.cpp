// Ratchet & Clank 1's saves on Going Commando's card: made-up saves in a folder, found and shown by rc_mc.cpp, then read through the
// memory card server's requests in the order the game's own code makes them (its special vendor, level 4). No game data.
//   rac2-rc1-saves-tests <scratch folder>
#include <runtime/kernel/disc.h>
#include <runtime/recomp/rc_mc.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/sif/sif_rpc.h>

#include <rac/platform/platform.h>
#include <rac/ps2/ee_memory.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace rac2::vu0 {
void register_generated_programs() {}
}

namespace {
namespace fs = std::filesystem;
using namespace rac2;
using Bytes = std::vector<uint8_t>;

constexpr uint32_t kClient = 0x100000, kSend = 0x101000, kRecv = 0x102000, kBuf = 0x110000, kRead = 0x2800;
constexpr uint32_t kBombGlove = 0x0a, kWalloper = 0x12, kTeslaClaw = 0x13;
int g_failed = 0;

void check(bool ok, const char* what) {
    std::printf("[rc1 saves] %s: %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++g_failed;
}

uint32_t checksum(const uint8_t* p, size_t n) {
    uint32_t c = 0xedb88320u;
    for (; n != 0; --n) {
        c ^= static_cast<uint32_t>(*p++) << 8;
        for (int k = 0; k < 8; ++k) c = (c & 0x8000u) != 0 ? (c << 1) ^ 0x1f45u : c << 1;
    }
    return c & 0xffffu;
}
void put(Bytes& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
Bytes made_save(std::initializer_list<uint32_t> items) {
    Bytes r;
    put(r, 10), put(r, 0x40);
    r.resize(r.size() + 0x40);
    for (uint32_t i : items) r[8 + i] = 1;
    put(r, 0xffffffffu), put(r, 0);
    Bytes b;
    put(b, 0x1530), put(b, 0xaa4), put(b, static_cast<uint32_t>(r.size())), put(b, checksum(r.data(), r.size()));
    b.insert(b.end(), r.begin(), r.end());
    b.resize(59912);
    return b;
}
void write(const fs::path& path, const Bytes& b) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}
Bytes read(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

// The card's server, asked as the game's libmc asks it
int32_t call(uint32_t fno) {
    sif_call_rpc(kClient, fno, 0, kSend, 0x414, kRecv, 4, 0, 0);
    return static_cast<int32_t>(rc::rd<uint32_t>(kRecv));
}
void clear_send() {
    for (uint32_t i = 0; i < 0x414; i += 4) rc::wr<uint32_t>(kSend + i, 0);
}
// (not "open": Windows' C runtime has one of its own, and a name written in place would go to it)
int32_t open_card(const std::string& name, uint32_t mode) {
    clear_send();
    rc::wr<uint32_t>(kSend + 8, mode);
    for (uint32_t i = 0; i <= name.size(); ++i) rc::wr<uint8_t>(kSend + 0x14 + i, static_cast<uint8_t>(name.c_str()[i]));
    return call(2);
}
int32_t read_card(int32_t fd) {
    clear_send();
    rc::wr<uint32_t>(kSend, static_cast<uint32_t>(fd));
    rc::wr<uint32_t>(kSend + 0xc, kRead);
    rc::wr<uint32_t>(kSend + 0x18, kBuf);
    return call(5);
}
void close_card(int32_t fd) {
    clear_send();
    rc::wr<uint32_t>(kSend, static_cast<uint32_t>(fd));
    call(3);
}

// The game's search: each region's saves 0 to 4, a region left at a file that does not open or is short (which stays open), a save whose
// checksum is wrong passed over. The items owned in any of them; `found`: a save was read
uint64_t search(bool& found) {
    uint64_t owned = 0;
    found = false;
    for (const char* folder : {"BASCUS-97199RATCHET", "BESCES-50916RATCHET", "BISCPS-15037RATCHET"})
        for (int n = 0; n < 5; ++n) {
            const int32_t fd = open_card("/" + std::string(folder) + "/save" + std::to_string(n) + ".bin", 1);
            if (fd < 0) break;
            if (read_card(fd) != static_cast<int32_t>(kRead)) break;
            close_card(fd);
            Bytes b(kRead);
            for (uint32_t i = 0; i < kRead; ++i) b[i] = rc::rd<uint8_t>(kBuf + i);
            uint32_t length, sum;
            std::memcpy(&length, &b[8], 4), std::memcpy(&sum, &b[12], 4);
            if (sum == 0 || length > kRead - 16 || checksum(&b[16], length) != sum) continue;
            found = true;
            for (uint32_t i = 0; i < 0x40; ++i)  // (record 10, first in a made save)
                if (b[16 + 8 + i] != 0) owned |= 1ull << i;
        }
    return owned;
}
void start(const fs::path& rc1) {
    rac::platform::set_environment("RAC2_RC1_SAVES", rc1.string());
    rc::mc_start();
    sif_bind_rpc(kClient, 0x80000400u, 0);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    init_memory();
    const fs::path top = fs::absolute(argv[1]);
    std::error_code ec;
    fs::remove_all(top / "none", ec), fs::remove_all(top / "rac1", ec), fs::remove_all(top / "rac2", ec);
    rac::platform::set_environment("RAC2_MEMCARD_DIR", (top / "rac2").string());
    bool found = false;
    check(!disc_is_open(), "no disc needed");  // (and its object taken in the link, before the engine's movies ask for it)

    start(top / "none");
    check(search(found) == 0 && !found, "no saves");

    const fs::path us = top / "rac1" / "BASCUS-97199RATCHET", eu = top / "rac1" / "BESCES-50916RATCHET";
    for (int n = 0; n < 5; ++n) write(eu / ("save" + std::to_string(n) + ".bin"), made_save({}));
    start(top / "rac1");
    check(search(found) == 0 && found, "a new game's saves: found, nothing owned");

    write(eu / "save4.bin", made_save({kTeslaClaw}));
    start(top / "rac1");
    check(search(found) == 1ull << kTeslaClaw, "a European disc's, the last slot");

    // an American card with everything wrong but two saves
    const Bytes good = made_save({kBombGlove});
    write(us / "save1.bin", {});
    write(us / "save2.bin", good);
    Bytes bad = made_save({kTeslaClaw + 1});
    bad[0x20] ^= 1;
    write(us / "save3.bin", bad);
    write(us / "save4.bin", made_save({kWalloper}));
    start(top / "rac1");
    check(search(found) == (1ull << kTeslaClaw | 1ull << kBombGlove | 1ull << kWalloper), "both discs', behind a missing, an empty and a damaged save");

    bool again = true;
    int first_bad = -1;  // (the visit that found nothing, told when it fails)
    for (int visit = 0; visit < 40; ++visit)
        if (search(found) == 0) {
            if (first_bad < 0) first_bad = visit;
            again = false;
        }
    const int32_t own = open_card("/mine.bin", 0x203);
    if (!again || own < 0) std::printf("[rc1 saves] the first visit that found nothing: %d; the game's own save opened: %d\n", first_bad, own);
    check(again && own >= 0, "forty visits to the vendor: the game can still open a save of its own");
    close_card(own);

    const int32_t fd = open_card("/BASCUS-97199RATCHET/save2.bin", 3);
    clear_send();
    rc::wr<uint32_t>(kSend, static_cast<uint32_t>(fd));
    rc::wr<uint32_t>(kSend + 0xc, 16);
    rc::wr<uint32_t>(kSend + 0x18, kBuf + 0x4000);
    call(6);
    close_card(fd);
    if (fd < 0) std::printf("[rc1 saves] the other game's save opened: %d\n", fd);
    check(fd >= 0 && read(us / "save2.bin") == good && !fs::exists(us / "save0.bin") && !fs::exists(top / "rac2" / "BASCUS-97199RATCHET"),
          "a write reaches neither the other game's folder nor ours");

    std::printf("[rc1 saves] %s\n", g_failed == 0 ? "passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
