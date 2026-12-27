// Options > Exit to Desktop, the last of our pages in the game's pause menu (runtime/recomp/rc_menu.h): closes the program as the
// window's close button does. The game's own Quit Game goes back to its title screen. The row starts at No; left or right choose
// Yes, then cross closes: no single press does, nor the cross that opened the page.
#pragma once

#include <runtime/recomp/rc_menu.h>

#include <atomic>
#include <string>

namespace rac2::host {

class ExitMenu {
public:
    ExitMenu() {
#if defined(__PROSPERO__)
        page_.entry = "Exit to Launcher";
        page_.help = "Close the game and go back to the launcher.";
#else
        page_.entry = "Exit to Desktop";
        page_.help = "Close the game.";
#endif
        page_.rows = 2;
        page_.notes = 1;
        page_.user = this;
        page_.row = [](void* self, int i, std::string& name, std::string& value) {
            const bool yes = static_cast<ExitMenu*>(self)->yes_;
            name = i == 0 ? "Close the Game" : i == 1 ? "Note" : "";
            value = i == 0 ? (yes ? "Yes (Cross)" : "No") : i == 1 ? "Progress not saved is lost" : "";
        };
        page_.step = [](void* self, int i, int dir) {
            auto* m = static_cast<ExitMenu*>(self);
            if (i != 0) return;
            if (dir != 0) m->yes_ = !m->yes_;
            else if (m->yes_) m->chosen_ = true;
        };
        page_.opened = [](void* self) { static_cast<ExitMenu*>(self)->yes_ = false; };
    }
    ExitMenu(const ExitMenu&) = delete;
    ExitMenu& operator=(const ExitMenu&) = delete;

    const rc::MenuPage* page() const { return &page_; }
    bool chosen() const { return chosen_; }  // (the host's thread)

private:
    rc::MenuPage page_{};
    bool yes_ = false;  // (the game's thread's)
    std::atomic<bool> chosen_{false};
};

}  // namespace rac2::host
