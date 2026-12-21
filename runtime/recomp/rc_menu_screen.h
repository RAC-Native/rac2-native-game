// A replacement picture for the full-screen menus. The game thread publishes
// text in the game's encoding. The window thread never reads the EE.
#pragma once

#include <runtime/recomp/rc_menu.h>

#include <array>
#include <cstdint>
#include <memory>

namespace rac2::rc {

enum class Icon {
    Save,
    Load,
    Pad,
    Av,
    Display,
    Cube,
    Speaker,
    Globe,
    Sliders,
    Exit,
    Aim,
    Camera,
    Buttons,
    Mouse,
    Pulse,
    Eye,
    Person,
    Strafe,
    Modern,
    Expand,
    Stick,
    Dpad,
    Play,
    Previous,
    Next,
    Key,
    Missions,
    Weapon,
    Bag,
    Tools,
    Help,
    Star,
    Bolt,
    Crystal,
    Moon,
    Ore
};

struct MenuLine {
    std::string name, value;
    Icon icon;
    Action action = Action::Open;
    bool enabled = true;
    bool operator==(const MenuLine&) const = default;
};

struct MenuFont {
    struct Metric {
        uint8_t x, y;
        int8_t offset, advance;
    };
    std::array<Metric, 256> metrics{};
    std::array<uint32_t, 256 * 128> pixels{};
};

using MenuThumbnail = std::array<uint32_t, 256 * 128>;
struct MenuSlot {
    std::shared_ptr<const MenuThumbnail> preview;
    std::string bolts;
    bool operator==(const MenuSlot&) const = default;
};

enum class MenuBody { List, Weapons, Gadgets, Items, Quick, Reference, Reader, Map, Missions, Dialog };
using ItemImage = std::array<uint32_t, 32 * 32>;
struct MenuTile {
    int cell;
    std::shared_ptr<const ItemImage> image;
    bool operator==(const MenuTile&) const = default;
};

struct MenuView {
    MenuBody body = MenuBody::List;
    std::vector<MenuTile> tiles;
    std::array<std::shared_ptr<const ItemImage>, 8> ring{};
    std::array<std::string, 4> groups{};
    int socket = 0;
    std::string detail;

    std::shared_ptr<const MenuFont> font;
    std::string title, path, help;
    std::vector<MenuLine> lines, guide;
    std::vector<MenuSlot> slots;
    int selected = 0, top = 0, count = 0;
    int language = 0, hud = 0;
    uint32_t content = 0, scene = 0, owner = 0;
    std::vector<std::string> style_names;
    int style = 0;
    bool front = false, tabs = false, confirm = false, browse = false;
    bool yes = false;
    uint16_t affirmative = 0;
    int option_window = -1; // first entry in the game's smaller Options widget
    int capacity() const { return option_window >= 0 ? count : 8; }
    bool operator==(const MenuView&) const = default;
};

struct MenuLayout {
    struct Bounds {
        float x, y, w, h;
    };
    Bounds tile(MenuBody body, int cell) const;
    Bounds socket(int i) const;
    float split() const { return (left + right) * .5f; }
    float width, left, right, y, pitch;
    MenuLayout(const MenuView& view, float aspect);
    float field(const MenuView& view, const MenuLine& row) const;
    float row_end(const MenuView& view) const;
};

// Set by the existing menu-frame hook. Valid for this image only.
struct MenuTables {
    uint32_t strings, metrics, textures, bank;
};
extern MenuTables menu_tables;
uint32_t menu_item_rows();
void menu_presentation(bool enabled, int hud);
bool menu_hd();
float menu_aspect();
std::vector<PauseRow> menu_bindings();

const MenuPage* menu_desktop_exit();
std::string menu_desktop_warning();
bool menu_options_view(uint32_t state, uint32_t list, int selected, MenuView& view);
std::string menu_encode(const std::string& s);
std::string menu_translate(const std::string& s);
std::string menu_string_at(uint32_t address);
std::string menu_label(uint32_t id);
std::string menu_list_help(uint32_t list, int index);
bool menu_prepare(MenuView& view);
void menu_begin();
// The game's own page, or a list in its panel (rc_menu_list): the packets
// reach the GS. `trace` is what the pointer log says of a page without a view.
void menu_native(const MenuView* list, const std::string& trace = {});
bool menu_is_native();
// Keep the scene alone until its picture is back. False while it is due.
bool menu_capture();
void menu_keep();
void menu_publish(MenuView view);
void menu_hide();
void menu_tick();
bool menu_asking();
uint16_t menu_answer_pad(uint16_t buttons);
std::shared_ptr<const MenuView> menu_question();

// One consumer per executable. In headless mode the same picture is
// available to the capture harness.
class MenuPicture {
    std::shared_ptr<const MenuView> last_;
    std::vector<uint32_t> pixels_;
    std::shared_ptr<const struct MenuContent> content_;
    int width_ = 0, height_ = 0;

  public:
    const uint32_t* get(int width, int height);
};

} // namespace rac2::rc
