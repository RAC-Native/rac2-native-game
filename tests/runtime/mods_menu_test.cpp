// The title menu's Options > Mods (src/host/mods_menu.cpp, runtime/recomp/rc_menu.cpp) on made-up mods, with the menu's hooks called on a
// made-up piece of the game's memory: no disc, no window. docs/mods.md. The pictures are not checked here.
#include <platform/platform.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/recomp/rc_menu_screen.h>
#include <runtime/recomp/rc_runtime.h>
#include <src/host/mods_menu.h>

#include <rac/mods/library.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace rac2;

// No VU0 code is needed.
namespace rac2::vu0 {
void register_generated_programs() {}
}

namespace {
int g_bad = 0;
#define CHECK(x) ((x) ? void() : (void)(++g_bad, std::printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #x)))

// the game's side: the title's Options page (kTitle: its handler kEnter, its list of the game's own entries), the Camera page, the widgets
constexpr uint32_t kSelf = 0x100000, kSound = 0x101000, kDraw = 0x102000, kMeasure = 0x103000, kEnter = 0x104000;
constexpr uint32_t kState = 0x1900000, kTitle = 0x1901000, kRecord = 0x1902000, kList = 0x1903000, kWidget = 0x1904000, kIcons = 0x1905000,
                   kCamera = 0x1906000;
constexpr uint32_t kUp = 0x1000, kRight = 0x2000, kDown = 0x4000, kCross = 0x40;
constexpr uint32_t kOurList = 0xf0c00 + 5 * 0x40;  // (rc_menu.cpp's kTitleItems, with six pages before it: as it was without the Mods page)

std::vector<std::string> g_drawn;
int g_sounds = 0;
bool g_drawing = false;
void self(rc::Ctx& c) {
    if (g_drawing) rc::menu_row(c, 1);
}
void sound(rc::Ctx&) { ++g_sounds; }
void draw(rc::Ctx& c) { g_drawn.push_back(rc::menu_string_at(c.r32(7))); }
void measure(rc::Ctx& c) { c.set32(2, static_cast<int32_t>(rc::menu_string_at(c.r32(4)).size() * 7)); }
constexpr rc::FnEntry kFns[] = {{kSelf, self}, {kSound, sound}, {kDraw, draw}, {kMeasure, measure}};
constexpr rc::ImageDesc kImage{"test", kSelf, kMeasure + 4, 0, kFns, 4};

void w32(uint32_t a, uint32_t v) { rc::wr<uint32_t>(a, v); }
uint32_t r32(uint32_t a) { return rc::rd<uint32_t>(a); }

// The title's Options list made by the game: how many entries the menu shows
std::size_t title_list() {
    constexpr uint32_t ids[4] = {0x31e4, 0x31e5, 0x2d9a, 0x2d99};
    for (uint32_t i = 0; i < 4; ++i) {
        w32(kList + i * 0x14, 0x3f800000);
        w32(kList + i * 0x14 + 4, ids[i]);
        w32(kIcons + i * 4, 100 + i);
    }
    w32(kWidget + 0x178, kIcons);
    w32(kWidget + 0x17c, 4);
    w32(kState + 0x14, kTitle);
    w32(kTitle + 0xe8, kRecord);
    w32(kRecord, kEnter);
    rc::Ctx c;
    c.set32(4, kWidget);
    c.set32(5, kList);
    c.set32(16, 0);
    rc::menu_display_list(c, kState, kEnter, kCamera);
    CHECK(c.r32(5) == kOurList);
    rc::MenuView v;
    CHECK(rc::menu_options_view(kState, kOurList, 0, v));
    return v.lines.size();
}
void press(uint32_t pad) {
    rc::Ctx c;
    c.set32(4, kWidget);
    c.set32(5, static_cast<int32_t>(pad));
    CHECK(rc::menu_page_update(c, kSelf, kState, kSound));
}
rc::MenuView view() {
    rc::MenuView v;
    CHECK(rc::menu_options_view(kState, 0, 0, v));
    return v;
}
std::vector<std::string> classic() {
    g_drawn.clear();
    g_drawing = true;
    rc::Ctx c;
    c.set32(4, kWidget);
    CHECK(rc::menu_page_draw(c, kSelf, kState));
    g_drawing = false;
    return g_drawn;
}
uint32_t jal(uint32_t to) { return 3u << 26 | to >> 2; }

void put(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
std::string get(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
}  // namespace

int main() {
    init_memory();
    rc::register_image(&kImage);
    rc::menu_presentation(false);
    w32(kSelf + 0x180, jal(kDraw));
    w32(kDraw + 0x34, jal(kMeasure));
    for (uint32_t i = 0; i < 0x200; i += 4) w32(kCamera + i, 0xca000000 + i);

    // the six sections every run has
    rc::MenuPage six[6];
    const rc::MenuPage* pages[6];
    for (int i = 0; i < 6; ++i) {
        six[i].entry = "Page";
        six[i].help = "";
        six[i].rows = 1;
        six[i].row = [](void*, int, std::string& name, std::string&) { name = "Row"; };
        pages[i] = &six[i];
    }
    six[2].section = [](const rc::MenuPage&, rc::Section, int, std::vector<rc::PauseRow>&) {};
    rc::menu_set_pages(pages, 6);

    // without mods: the six, and nothing written where the Mods page would be
    CHECK(title_list() == 6);
    CHECK(r32(0xf2000) == 0 && r32(0xf0000) == 0xca000000);

    const fs::path root = fs::temp_directory_path() / "rac2-mods-menu-test";
    fs::remove_all(root);
    put(root / "mods/a/mod.json", R"({"name": "Forest & more", "author": "Ania", "version": "2", "description": "Leaves. )" + std::string(40, 'x') +
                                      " " + std::string(40, 'y') + " " + std::string(40, 'z') + " " + std::string(40, 'w') + R"("})");
    put(root / "mods/b/mod.json", R"({"name": "Citt\u00e0 \u2605", "game": "rac3"})");
    put(root / "mods/c/mod.json", R"({"name": "Vibration"})");
    put(root / "mods/d/mod.json", R"({"name": "Program"})");
    put(root / "mods/d/code/x.cpp", "");
    rac::mods::Library library;
    rac::mods::Config config;
    config.game = "rac2";
    config.code_subtree = "code";
    config.mods = (root / "mods").string();
    config.choices = (root / "mods.txt").string();
    library.find(std::move(config));
    CHECK(library.list().size() == 4);

    rc::menu_set_title_page(host::mods_menu_page(library));
    CHECK(title_list() == 7);
    CHECK(r32(0xf2000 + 0x10) == 0xca000010 && r32(0xf2000 + 0xe0) == kTitle);  // (the Camera page's copy, back to the title's Options)
    rc::MenuView list;
    CHECK(rc::menu_options_view(kState, kOurList, 0, list));
    CHECK(list.lines[5].name == "Mods" && list.lines[5].value == "Mods on: 2" && list.lines[6].name == "Page");

    // the page
    w32(kState + 0x14, 0xf2000);
    press(0);
    rc::MenuView v = view();
    CHECK(v.title == "Mods" && v.lines.size() == 4 && v.selected == 0);
    CHECK(v.lines[0].name == "Forest + more" && v.lines[0].value == "On");
    CHECK(v.help.starts_with("Leaves. ") && v.help.ends_with("...") && v.help.size() <= 133);
    CHECK(v.lines[1].name == "Citt\x84 ?" || v.lines[1].name == "Citt\x85 ?");  // (a letter of the font's; a star it has not)
    CHECK(v.lines[2].name == "Vibration");                                       // (not our own row of that name)
    press(kCross);  // (every way to press switches a row)
    CHECK(view().lines[0].value == "Off at restart" && get(root / "mods.txt").find("a off") != std::string::npos);
    press(kRight);
    CHECK(view().lines[0].value == "On" && g_sounds == 2);
    press(kDown);
    CHECK(view().selected == 1 && view().help.find("another game") != std::string::npos);
    press(kUp);
    CHECK(view().selected == 0);
    // a mod with code: a second press, and another row chosen in between drops the question
    press(kUp);
    press(kCross);
    CHECK(view().lines[3].value == "Sure? Cross: on" && view().help.find("trust its source") != std::string::npos);
    press(kDown);
    press(kUp);
    CHECK(view().lines[3].value == "Off");
    press(kCross);
    press(kCross);
    CHECK(view().lines[3].value == "On at restart" && get(root / "mods.txt").find("d on-code") != std::string::npos);
    press(kDown);

    // the classic page draws the same rows
    const std::vector<std::string> drawn = classic();
    CHECK(drawn.size() >= 8 && drawn[1] == "Forest + more" && drawn[2] == "On" && drawn[3].starts_with("Citt") && drawn[5] == "Vibration");

    std::printf(g_bad == 0 ? "mods menu: passed\n" : "mods menu: %d check(s) FAILED\n", g_bad);
    return g_bad != 0;
}
