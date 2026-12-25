// Immutable page data for the game panels and the memory card / modal screens.
#pragma once

#include <runtime/recomp/rc_menu.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>

namespace rac2::rc {

struct MenuLine {
    std::string name, value;
    Action action = Action::Open;
    bool enabled = true;
    Button button = NoButton;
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

struct MenuView {
    bool main = false, dialog = false, reference = false;
    std::shared_ptr<const MenuFont> font;
    std::string title, path, help;
    std::vector<MenuLine> lines, guide;
    std::vector<MenuSlot> slots;
    int selected = 0, count = 0;
    int language = 0;
    uint32_t content = 0, scene = 0, owner = 0;
    std::vector<std::string> style_names;
    int style = 0;
    bool front = false, tabs = false, confirm = false;
    bool yes = false, listening = false;
    uint16_t affirmative = 0;
    int option_window = -1; // first entry in the game's smaller Options widget
    // The label sheet has a pad symbol in the ampersand cell.
    const char* conjunction() const {
        constexpr const char* words[] = {"and", "et", "und", "y", "e"};
        return words[language];
    }
    bool operator==(const MenuView&) const = default;
};

// Only card pages and blocking game prompts use the captured frame.
// Share native coordinates with their pointer targets.
struct CardLayout {
    static constexpr float pitch = 60, top = 65, left = 43, right = 469;
    static constexpr float answer_y = 379, answer_width = 206;
    static float width(float aspect) { return 512 * std::max(1.f, aspect * .75f); }
    static float offset(float aspect) { return (width(aspect) - 512) * .5f; }
};

// Set by the existing menu-frame hook. Valid for this image only.
struct MenuTables {
    uint32_t strings, metrics, textures, bank;
};
extern MenuTables menu_tables;
void menu_presentation(bool enabled);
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
// available to the capture harness. The scene keeps the shape of the game's
// picture (`scene_aspect`: the box of main.cpp's picture_aspect), with black
// bars around it; the cards use the whole window.
class MenuPicture {
    std::shared_ptr<const MenuView> last_;
    std::vector<uint32_t> pixels_;
    std::shared_ptr<const struct MenuContent> content_;
    int width_ = 0, height_ = 0;
    float aspect_ = 0;

  public:
    const uint32_t* get(int width, int height, float scene_aspect);
};

} // namespace rac2::rc
