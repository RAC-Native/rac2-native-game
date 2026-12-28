// Exercise the actual hooks and ring editor on synthetic EE data.
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_menu_screen.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/recomp/rc_recovered.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/recomp/rc_weapon_menu.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <vector>

using namespace rac2::rc;
namespace fs = std::filesystem;
namespace {
int errors, targets, sound;
void check(bool ok, const char* message) {
    if (!ok) {
        ++errors;
        std::fprintf(stderr, "FAIL %s\n", message);
    }
}
constexpr uint32_t ring = 0x1a73b8, table = 0x300000, rows = 0x310000, widget = 0x320000;
constexpr WeaponBindings game{0x400000, 0x350000, 0x360000, 0x100000, 0, 0, 0, 0, 0};

void target(uint32_t, int i, rac::ui::Rect box) {
    ++targets;
    if (i == 512) check(box.w == 45 && box.h == 37, "unexpected recovered target");
}
void setup(Ctx& c) {
    for (unsigned i = 0; i < 56; ++i) {
        wr<uint8_t>(0x139568 + i, i);
        wr<uint16_t>(rows + i * 0xe0 + 0x3c, 100 + i);
    }
    for (unsigned i = 0; i <= 24; ++i) wr<uint16_t>(game.weapons + i * 10 + 6, i == 24 ? 0xffff : i + 1);
    for (unsigned i = 0; i <= 8; ++i) wr<uint16_t>(game.gadgets + i * 10 + 6, i == 8 ? 0xffff : i == 3 ? 0 : i + 25);
    c.set32(5, table + 8 * 0x1c);
    c.set32(9, 0x139568);
    c.set32(10, rows);
    rings_fill_out(c);
    c.set32(4, widget);
    c.set32(5, 0);
}
}  // namespace

int weapon_menu_tests() {
    std::vector<uint8_t> ram(32u << 20);
    rac2::ee_detail::g_ram = ram.data();
    Ctx c{};
    setup(c);
    static const FnEntry fns[] = {{game.sound, [](Ctx& k) { sound = k.r32(4); }}};
    static const ImageDesc image{"synthetic", 0x100000, 0x100004, 0, fns, 1};
    register_image(&image);
    auto press = [&](int keys) {
        c.set32(5, keys);
        return quick_input(c, game);
    };
    menu_presentation(false);
    check(!press(kPadDown), "classic page intercepted");
    menu_presentation(true);
    if (menu_hd()) {
        auto focus = [] { return weapon_focus(widget, -1); };
        wr<uint8_t>(0x139568 + 17, 118);
        check(game.valid(), "upgraded weapon rejected");
        wr<uint8_t>(0x139568 + 17, 255);
        check(!game.valid(), "invalid variant accepted");
        wr<uint8_t>(0x139568 + 17, 17);
        check(press(kPadUp) && focus() == 0x50, "top did not wrap");
        check(weapon_targets(widget, 1, target) && targets == 29, "unexpected classic target count");
        check(weapon_destination(widget, 4) == 4, "ordinary pointer destination changed");
        press(kPadLeft);
        check(focus() == 0x112, "gadget link");
        press(kPadLeft);
        press(kPadLeft);
        check(focus() == 0x53, "gadget gap should lead to weapons");
        press(kPadCross);
        check(sound == 5 && rd<uint32_t>(widget + 0x7cc) == 1, "reject unowned item and advance");
        set_quick_extra(34);
        press(kPadDown);
        check(focus() == 512 && rd<uint32_t>(widget + 0x820) == 34, "missing recovered entry");
        press(kPadUp);
        check(focus() == 0x53, "lost previous column");
        targets = 0;
        check(weapon_targets(widget, 1, target) && targets == 30, "empty targets registered");
        check(!weapon_choose(widget, 513) && weapon_choose(widget, 512), "pointer on extension");
        for (unsigned i = 0; i < 8; ++i)
            check((weapon_destination(widget, i) + 1) % 8 == i, "destination offset");
        press(kPadCross);
        check(sound == 4 && quick_item(2) == 34 && !rd<uint32_t>(ring + 8), "wrong destination");
        weapon_leave();
        c.set32(18, widget);
        c.set32(23, kPadUp);
        weapons_input(c, game);
        weapons_selected(c);
        check(focus() == 512 && c.r32(21) == 34 && !rd<uint8_t>(0x1a7af8 + 34), "Weapons granted the item");
        set_quick_extra(34, []() -> uint32_t { return 49; });
        weapons_ammo(c);
        check(c.r32(19) == 49, "missing live ammo on the Weapons page");
        weapon_leave();
        wr<uint16_t>(game.weapons + 246, 0);
        check(!press(0), "invalid list accepted");
    }
    const auto path = fs::temp_directory_path() / ("rac2-weapons-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(path)) return 1;
    auto save = (path / "card" / "folder" / "save1").string();
    auto side = path / "folder-save1.recovered";
    set_quick_extra(0);
    rings_load(save);
    rings_store(save);
    check(!fs::exists(side), "empty sidecar");
    set_quick_extra(34);
    check(quick_item(0) == 34 && quick_item(1) == 0, "automatic placement");
    for (unsigned i = 0; i < 8; ++i) wr<uint32_t>(ring + 4 * i, i + 1);
    setup(c);
    check(quick_item(0) == 1 && quick_item(7) == 8, "full ring");
    check(quick_assign(7, 34) && quick_assign(0, 34) && quick_item(7) == 8, "moving lost the covered item");
    rings_commit_in(c);
    rings_store(save);
    for (unsigned i = 0; i < 8; ++i) check(rd<uint32_t>(ring + i * 4) == i + 1, "ring bytes changed");
    check(fs::exists(side), "no sidecar");
    rings_load((path / "card" / "folder" / "save2").string());
    check(quick_item(0) == 1, "placement leaked to another save");
    rings_load(save);
    check(quick_item(0) == 34, "lost saved placement");
    // the original page: it moves an item in the table alone, and the copy underneath goes as the ring is kept
    wr<uint32_t>(table + 5 * 0x1c + 0x18, 1);
    rings_commit_in(c);
    check(quick_item(0) == 34 && rd<uint32_t>(ring) == 0 && rd<uint32_t>(ring + 5 * 4) == 1, "a copy left underneath");
    wr<uint32_t>(ring, 1);
    wr<uint32_t>(ring + 5 * 4, 6);
    setup(c);
    set_quick_extra(0);
    check(quick_item(0) == 1, "disable did not uncover slot");
    set_quick_extra(34);
    wr<uint8_t>(0x1a7af8 + 2, 1);
    check(quick_assign(0, 2), "ordinary assignment");
    rings_commit_in(c);
    check(quick_item(0) == 2 && rd<uint32_t>(ring + 4) == 0, "duplicate survived");
    for (const char* bad : {"", "recovered-v1 2 3", "recovered-v1 1 2 9", "recovered-v1 2 3 4 x", "unknown 1 2 3"}) {
        std::ofstream(side) << bad;
        rings_load(save);
        check(quick_item(0) == 2 && quick_item(1) == 34, "bad file did not reset placement");
    }
    std::ofstream(side) << "recovered-v1 1 3 6\n";
    rings_load(save);
    set_quick_rings(true);
    setup(c);
    for (unsigned i : {2, 5, 0}) {
        c.set32(5, kPadR2);
        rings_page_in(c, game.sound);
        check(quick_item(i) == 34, "per-ring placement");
    }
    recovered_delete(save);
    check(!fs::exists(side), "sidecar survived deletion");
    fs::remove(path);
    rac2::ee_detail::g_ram = nullptr;
    return errors;
}
