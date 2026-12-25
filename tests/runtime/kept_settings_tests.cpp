// The settings kept with each saved game (src/host/kept_settings.h, rc_mc.cpp): made-up saves written, loaded, listed and deleted
// through the memory card server's requests, as the game's own code asks them. No game data.
//   rac2-kept-settings-tests <scratch folder>
#include "host/kept_settings.h"

#include <runtime/kernel/disc.h>
#include <runtime/recomp/rc_mc.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/sif/sif_rpc.h>

#include <rac/platform/platform.h>
#include <rac/ps2/ee_memory.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace rac2::vu0 {
void register_generated_programs() {}
}

namespace {
namespace fs = std::filesystem;
namespace rcl = rac::control;
using namespace rac2;
using Bytes = std::vector<uint8_t>;

constexpr uint32_t kClient = 0x100000, kSend = 0x101000, kRecv = 0x102000, kBuf = 0x110000;
constexpr uint32_t kBlock = 0x400, kSize = 0x2000;  // (a made save: the first block's size, then the blocks)
int g_failed = 0;

void check(bool ok, const char* what) {
    std::printf("[kept settings] %s: %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++g_failed;
}
Bytes read(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
Bytes made_save(uint8_t seed) {
    Bytes b(kSize);
    for (uint32_t i = 0; i < kSize; ++i) b[i] = static_cast<uint8_t>(i * 7 + seed);
    for (int i = 0; i < 4; ++i) b[static_cast<size_t>(i)] = static_cast<uint8_t>(kBlock >> (8 * i));
    return b;
}

// The card's server, asked as the game's libmc asks it
int32_t call(uint32_t fno) {
    sif_call_rpc(kClient, fno, 0, kSend, 0x414, kRecv, 4, 0, 0);
    return static_cast<int32_t>(rc::rd<uint32_t>(kRecv));
}
void clear_send() {
    for (uint32_t i = 0; i < 0x414; i += 4) rc::wr<uint32_t>(kSend + i, 0);
}
int32_t named(uint32_t fno, const std::string& name, uint32_t mode) {
    clear_send();
    rc::wr<uint32_t>(kSend + 8, mode);
    for (uint32_t i = 0; i <= name.size(); ++i) rc::wr<uint8_t>(kSend + 0x14 + i, static_cast<uint8_t>(name.c_str()[i]));
    return call(fno);
}
int32_t transfer(uint32_t fno, int32_t fd, uint32_t size) {
    clear_send();
    rc::wr<uint32_t>(kSend, static_cast<uint32_t>(fd));
    rc::wr<uint32_t>(kSend + 0xc, size);
    rc::wr<uint32_t>(kSend + 0x18, kBuf);
    return call(fno);
}
void close_card(int32_t fd) {
    clear_send();
    rc::wr<uint32_t>(kSend, static_cast<uint32_t>(fd));
    call(3);
}
void write_save(const std::string& name, const Bytes& b) {
    for (uint32_t i = 0; i < b.size(); ++i) rc::wr<uint8_t>(kBuf + i, b[i]);
    const int32_t fd = named(2, name, 0x203);
    check(fd >= 0 && transfer(6, fd, static_cast<uint32_t>(b.size())) == static_cast<int32_t>(b.size()), "a save written");
    close_card(fd);
}
void read_save(const std::string& name, uint32_t size) {
    const int32_t fd = named(2, name, 1);
    transfer(5, fd, size);
    close_card(fd);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    init_memory();
    const fs::path top = fs::absolute(argv[1]) / "kept";
    std::error_code ec;
    fs::remove_all(top, ec);
    rac::platform::set_environment("RAC2_MEMCARD_DIR", (top / "memcard").string());
    check(!disc_is_open(), "no disc needed");  // (and its object taken in the link, before the engine's movies ask for it)

    // the settings' values, there and back
    host::Settings general;
    rcl::Settings style;
    host::Settings changed = general;
    changed.fades = general.fades != 0 ? 0 : 1;
    changed.vendor_buy_all = general.vendor_buy_all != 0 ? 0 : 1;
    changed.skip_cutscenes = general.skip_cutscenes != 0 ? 0 : 1;
    changed.quick_rings = general.quick_rings != 0 ? 0 : 1;
    changed.vsync = general.vsync != 0 ? 0 : 1;  // (the machine's: not kept)
    rcl::Settings modern = style;
    modern.style = rcl::Style::kModern;
    modern.aim_side = 0.5f;
    modern.adaptive_triggers = !style.adaptive_triggers;  // (the pad's: not kept)
    host::Settings s = general;
    host::kept_apply(host::kept_values(changed), s);
    check(s.fades == changed.fades && s.vendor_buy_all == changed.vendor_buy_all && s.skip_cutscenes == changed.skip_cutscenes &&
              s.quick_rings == changed.quick_rings && s.vsync == general.vsync,
          "the gameplay rows kept, the picture's not");
    changed.fades = 1;
    check(host::kept_values(changed).at(host::kKeptFades) == rac::kept::number(0), "Fades in rac1's numbers (0 fast)");
    changed.fades = general.fades != 0 ? 0 : 1;
    rcl::Settings c = style;
    host::kept_apply(host::kept_values(modern), c);
    check(c.style == rcl::Style::kModern && c.aim_side == modern.aim_side && c.adaptive_triggers == style.adaptive_triggers && c.vibration == style.vibration,
          "the control style kept, its pad's switches not");
    s = general;
    host::kept_apply({{host::kKeptRings, {9}}, {host::kKeptControl, {}}}, s);
    check(s.quick_rings == general.quick_rings, "a value that is not one of the setting's: left");

    // the saves
    rac::kept::Kept kept(host::kKeptMagic);
    const auto values = [](const host::Settings& a, const rcl::Settings& b) {
        rac::kept::Values v = host::kept_values(a);
        v.merge(host::kept_values(b));
        return v;
    };
    kept.start(values(general, style));
    rc::mc_keep_settings(&kept);
    rc::mc_start();
    sif_bind_rpc(kClient, 0x80000400u, 0);
    const std::string folder = "BASCUS-97268RATCHET";
    named(2, "/" + folder, 0x40);  // (its folder made)
    const Bytes one = made_save(1), two = made_save(2);
    write_save("/" + folder + "/save0.bin", one);  // with the general settings
    kept.choose(values(changed, modern));           // the player's choice, general too
    write_save("/" + folder + "/save1.bin", two);
    const fs::path at0 = top / (folder + "-save0.pc"), at1 = top / (folder + "-save1.pc");
    check(fs::exists(at0) && fs::exists(at1), "a file beside the card for each save");
    check(read(top / "memcard" / folder / "save0.bin") == one && read(top / "memcard" / folder / "save1.bin") == two, "the saves are the game's own bytes");
    size_t inside = 0;
    for (const auto& e : fs::directory_iterator(top / "memcard" / folder)) inside += e.path().extension() == ".pc" ? 1 : 0;
    check(inside == 0, "nothing of ours in the game's folder");

    rac::kept::Values v;
    kept.take(v);
    read_save("/" + folder + "/save0.bin", 8);
    check(!kept.take(v), "a save's first bytes read, as the list does: nothing changes");
    read_save("/" + folder + "/save0.bin", kSize);
    check(kept.take(v) && v == values(general, style), "the first save loaded: its settings");
    kept.settle(v);
    check(kept.general() == values(changed, modern), "and the general ones as the player left them");
    read_save("/" + folder + "/save1.bin", kSize);
    check(kept.take(v) && v == values(changed, modern), "the second save loaded: its own");
    kept.settle(v);
    read_save("/" + folder + "/save0.bin", kSize);
    kept.take(v);
    kept.settle(v);
    rc::mc_new_game();
    check(kept.take(v) && v == values(changed, modern), "a new game: the general settings");
    kept.settle(v);

    // back at the title from a level: the general settings and no rings of the save loaded, once and only at its menu
    const fs::path rings0 = top / (folder + "-save0.rings"), rings2 = top / (folder + "-save2.rings"), rings3 = top / (folder + "-save3.rings");
    std::ofstream(rings0) << "rings 1\n1 2 3 4 5 6 7 8\n0 0 0 0 0 0 0 0\n";
    rc::mc_menu_shown("front");
    check(!kept.take(v), "the title at the start: nothing changes");
    read_save("/" + folder + "/save0.bin", kSize);  // (loaded at the title)
    rc::mc_menu_shown("front");
    check(kept.take(v) && v == values(general, style), "a save loaded at the title, its menu still shown: its settings stay");
    kept.settle(v);
    rc::mc_image("level01");
    rc::mc_menu_shown("level01");
    check(!kept.take(v), "a level's pause menu: nothing changes");
    read_save("/" + folder + "/save0.bin", kSize);  // (loaded from the pause menu, through the front end's code)
    kept.take(v);
    kept.settle(v);
    rc::mc_image("front2");
    rc::mc_image("level02");
    check(!kept.take(v), "a load that goes through the front end's code: its settings stay");
    write_save("/" + folder + "/save2.bin", one);
    check(fs::exists(rings2), "a save written in the level: the loaded one's rings with it");
    rc::mc_image("front2");
    rc::mc_menu_shown("front2");
    write_save("/" + folder + "/save3.bin", one);  // (New Game's slot, before the window has taken the change)
    check(kept.take(v) && v == values(changed, modern), "back at the title: the general settings");
    kept.settle(v);
    check(read(top / (folder + "-save3.pc")) == rac::kept::to_bytes(values(changed, modern), host::kKeptMagic), "the new game's save: the general settings");
    check(!fs::exists(rings3), "and no rings of the save loaded before");
    rc::mc_menu_shown("front2");
    check(!kept.take(v), "the title's menu again: nothing changes");

    fs::remove(at0);
    read_save("/" + folder + "/save0.bin", kSize);
    kept.take(v);
    check(kept.general() == values(changed, modern) && v == values(changed, modern), "a save without a file: the general settings");
    named(15, "/" + folder + "/save1.bin", 0);
    check(!fs::exists(top / "memcard" / folder / "save1.bin") && !fs::exists(at1), "a save deleted: its settings too");

    std::printf("[kept settings] %s\n", g_failed == 0 ? "passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
