// Options > Graphics: a page of the host's settings inside the game's own pause menu, drawn and navigated by the game
// (rc_menu.cpp; the hooks: tools/recomp/fixes.py _options_menu). The host gives the page's rows; the game thread asks
// for their texts and steps them.
//
// The method (rac1-native's src/game/enhance/graphics.cpp, on rac2's menu; level 13's addresses):
//  - The pause menu is one object (its pointer at 0x1a904c) holding a widget per page kind at fixed offsets; a page
//    (more than 0x100 bytes: its frame's boxes, +0xe0 its parent, +0xe8 its handlers' record) is static data of the level. The
//    menu's state (0x1ff740) holds the current page at +0x14, the next at +0x18.
//  - The Options list (8 entries of 0x14 bytes {alpha 1.0, text id, action, page, 0}: HelpDesk 0x2d93, Save, Load,
//    Controls, Sound, Camera 0x2d98, Subtitles, Quit Game 0x2d9b) is shown by the menu's list widget (+0x3be08), with a
//    help text and an icon per entry from tables of the level (0x2999d0, 0x299a30). Its frame is a model with 8 bars and
//    no more, so the list stays 8 long: a window over the entries that scrolls past either end,
//    the level's own tables rewritten in place with the window's entries (rc::menu_lists, rc::menu_list_update).
//  - Our entries (Display, Graphics: menu_set_pages) open our pages: each a copy of the Camera page (action 3, our page; its parent the Options page). The
//    Camera page's widget (+0x3d060) draws 4 rows "name: value" (texts 0x2de2, 0x2de1, 0x2f18, 0x31e4, the selected one
//    lit by +0x2a8) under the title at +0x1e0; its update moves the selection and toggles the camera's settings. When the
//    current page is ours, the widget's update runs with no presses (its frame's animation) and ours moves the selection
//    over our rows (4 shown at a time) and steps them; its draw runs with our title, our selection, and the rows' texts
//    answered by the text lookup (a row's name for the Camera row's, the value for the next lookup).
//  - The game's own 16:9 (its byte 0x1a7bb1, kept off by rc_game.cpp: the host's Aspect Ratio widens the view instead)
//    is not offered: the Camera page's last row (0x31e4, "16:9") is drawn empty and its selection skips it, and the
//    display list (front end's Options, 5 entries of 0x14 bytes in every image's data: 16:9 0x31e4, Progressive Scan
//    0x31e5, Vibration 0x2d9a, Subtitles 0x2d99, the end) loses its first two entries as it is set (its entries open
//    their pages by their own fields, not by their place).
//  - The title menu's Options page is that display list (the menu object's widget at +0x3e1d8: 4 rows, an icon each): our
//    grouped entries replace the separate Vibration and Subtitles links. The list scrolls like the pause
//    menu's; the pages are copies of that image's Camera page with the title's page as their parent.
//  - With the host's six pages (menu_set_pages) they are sections, docs/controls.md "The Options pages": the Camera widget
//    draws its frame, title and buttons with its four lines emptied, and eight rows with the selected one's help are
//    drawn with the widget's own label call, found in its code (rc_menu.cpp draw_pause). RAC2_PAUSE_SECTIONS=0: four rows.
//  - Our texts: ids 0x7e00.. answered by the text lookup (0x2fecb8) before the game's table, the strings in a free
//    block of EE RAM (0xf0000.., in the PS2 kernel's first megabyte: nothing of the game or of the run time is there).
#ifndef RAC2_RUNTIME_RECOMP_RC_MENU_H
#define RAC2_RUNTIME_RECOMP_RC_MENU_H

#include <string>
#include <vector>
#include "rc_icons.h"

namespace rac2::rc {

enum class Section { Controller, Style, Camera, Buttons, Mouse, Feedback, Count };
struct MenuPage;
enum class Action { Change, Open, Bind, Detect, Reset, Confirm, Tab, Toggle, Volume, Select, Overwrite, Busy };
enum class GameSetting { None, Music, Effects, Stereo, Subtitles, Vertical, Horizontal, Speed, QuickPause, TextHelp, VoiceHelp, Rumble };
struct PauseRow {
    const MenuPage* source;
    int index;
    std::string name, value, help;
    std::string note = {};  // said in the help's place (a binding swapped, the defaults restored), in English
    std::vector<std::string> tabs = {};
    int active_tab = 0;
    Action action = Action::Change;
    GameSetting setting = GameSetting::None;
    bool listening = false;
    Button button = NoButton;
    bool enabled = true;
};

struct MenuPage {
    const char* entry;  // the Options entry's name and the page's title
    const char* help;   // the entry's help in the Options page
    int rows;
    // (the game thread) row i's name and value, in the game's font (ASCII)
    void (*row)(void* user, int i, std::string& name, std::string& value);
    // (the game thread) row i stepped: +1 / -1 (left / right: to the ends), 0 the next value round (cross)
    void (*step)(void* user, int i, int dir);
    void* user;
    // (the game thread; optional) the rows now, when they change as the page is stepped (else `rows`)
    int (*count)(void* user) = nullptr;
    // the last rows: a note, drawn and not selected
    int notes = 0;
    // (the game thread; optional) the page opened from the Options list
    void (*opened)(void* user) = nullptr;
    // The display settings provider also stores two rows used by other sections.
    int vibration_row = -1, game_speed_row = -1;
    bool (*step_vibration)(void* user, int i, int dir, bool enabled) = nullptr;
    // The Controls page can also supply one section at a time for the pause widget.
    void (*section)(const MenuPage&, Section, int language, std::vector<PauseRow>&) = nullptr;
    // The title's page (menu_set_title_page) has words of its own: they are not in rc_pause_text.h.
    enum class Text { Entry, Help, Note };  // (Note: the HD index's, beside the entry)
    std::string (*text)(void* user, Text what, int language) = nullptr;
    void (*moved)(void* user) = nullptr;  // (the game thread; optional) another row selected
    bool (*enabled)(void* user, int i) = nullptr;
};

// a text of ours the game looks up by its number: the LaserMines' name (src/game/hero/laser_mines.cpp)
constexpr uint32_t kTextLaserMines = 0x7e40;

// The page shown as Options > Graphics (nullptr, the default: the game's menu as it is). Before the game runs.
void menu_set_page(const MenuPage* page);
// Our pages, in this order after Camera in the Options list (six at most: Display, Graphics, PC Controls, Language, Advanced, Exit to Desktop). Before the game runs.
void menu_set_pages(const MenuPage* const* pages, int n);
// One more page in the title menu's Options alone, before Exit to Desktop (Mods: src/host/mods_menu.h). After menu_set_pages with the six
// sections (else ignored), before the game runs. Its rows come from `section` (each with its help; every one takes left, right and
// cross), its words from `text`. Without the call the menus, and the EE RAM they use, are what they were.
void menu_set_title_page(const MenuPage* page);

}  // namespace rac2::rc

#endif
