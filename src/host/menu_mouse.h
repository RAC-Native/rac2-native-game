#pragma once
#if defined(__ANDROID__)
#include <rac/ui/sdl_touch.h>
#endif
// The mouse over the game's own menus, the window's side (docs/menu-mouse.md): while a menu is open the cursor is not
// captured, is drawn in the menus' colours by the system, and its buttons and wheel are the menu's pointer's
// (runtime/recomp/rc_menu_pointer.h), not their bindings. On the main thread, as SDL asks.
#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>

#include "host/controls.h"
#include <rac/ui/cursor.h>
#include <runtime/recomp/rc_menu_pointer.h>

namespace rac2::host {

class MenuMouse {
public:
#if defined(__ANDROID__)
    rac::ui::SdlTouch touch;
#endif
    MenuMouse() = default;
    MenuMouse(const MenuMouse&) = delete;
    MenuMouse& operator=(const MenuMouse&) = delete;
    ~MenuMouse() { drop(); }

    bool open() const { return open_; }       // a menu of the game's is open, the mouse is its
    bool takes() const { return open_ && !rebinding_; }  // its clicks and its wheel (a rebinding on the Controls page takes them all)

    // Once a frame, before the devices are read. `free`: nothing else has the mouse (the debug tools). `captured`: Mouse
    // Look has it now. `look`: Mouse Look may take it in play. `on`: Mouse in Menus (off: no menu is the mouse's). Returns whether it is to be captured from now.
    bool frame(SDL_Window* window, bool on, bool free, bool captured, bool look, bool rebinding, float picture_aspect, float view_aspect) {
        const bool focused = (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
        const bool was = open_;
        rac::ui::Pointer& p = rc::menu_pointer_state();
        p.set_enabled(on);
        open_ = on && free && rc::menu_pointer_open();
        rebinding_ = rebinding;
        if (open_ && !was) resume_ = captured;
        p.set_active(open_);
        if (open_) {
            int w = 0, h = 0;
            float x = 0.0f, y = 0.0f;
            SDL_GetWindowSize(window, &w, &h);
            SDL_MouseButtonFlags b = SDL_GetMouseState(&x, &y);
#if defined(__ANDROID__)
            b = touch.sample(b, x, y);
#endif
            p.set_mapping(rc::menu_pointer_mapping(static_cast<float>(w), static_cast<float>(h), picture_aspect, view_aspect));
            p.sample(static_cast<double>(x), static_cast<double>(y), (b & SDL_BUTTON_LMASK) != 0, (b & SDL_BUTTON_RMASK) != 0,
                     focused && !rebinding && !captured && x >= 0.0f && y >= 0.0f && x < static_cast<float>(w) && y < static_cast<float>(h));
            cursor(h, !focused ? kSystem : !p.cursor_shown() ? kHidden : rc::menu_pointer_over() ? 1 : 0);
            return false;
        }
        cursor(0, kSystem);
        // (the menu left: the mouse the game's again, if it was or if it was used there)
        if (was && free) return focused && look && (resume_ || p.used());
        return captured;
    }
    void wheel(float y) { rc::menu_pointer_state().wheel(static_cast<double>(y)); }
    // The devices as read: the pointer's buttons are not the game's
    void take(controls::HostState& s) const {
        if (!takes()) return;
        s.mouse_buttons[0] = false;  // (SDL's numbers: left 1, middle 2, right 3)
        s.mouse_buttons[2] = false;
    }
    // What the pad then holds: a press of a key or of a pad puts the pointer to rest
    void pad(const controls::PadOutput& o) {
        const auto tilted = [](float v) { return std::fabs(v) > 0.6f; };
        const unsigned now = o.held | (tilted(o.lx) || tilted(o.ly) ? 0x10000u : 0u);
        if (takes() && (now & ~held_) != 0) rc::menu_pointer_state().other_input();
        held_ = now;
    }

private:
    static constexpr int kSystem = -1, kHidden = -2;
    bool open_ = false, rebinding_ = false, resume_ = false;
    unsigned held_ = 0;
    SDL_Cursor* cursors_[2] = {};  // over nothing, over an item
    int size_ = 0, now_ = kSystem;

    void drop() {
        for (SDL_Cursor*& c : cursors_) {
            if (c != nullptr) SDL_DestroyCursor(c);
            c = nullptr;
        }
    }
    void cursor(int window_h, int which) {
        ImGuiIO& io = ImGui::GetIO();  // (the overlay sets the cursor each frame: not while it is ours)
        if (which == kSystem) {
            if (now_ == kSystem) return;
            io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
            SDL_SetCursor(SDL_GetDefaultCursor());
            SDL_ShowCursor();
            now_ = kSystem;
            return;
        }
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        if (which >= 0) {
            if (const int size = rac::ui::cursor_size(window_h); size != size_) {
                // (the menus' pale blue, the yellow of their selection over an item)
                constexpr rac::ui::CursorStyle kStyles[2] = {{{0xd8, 0xf4, 0xff}, {0x6c, 0xb4, 0xe4}, {0x1e, 0x50, 0x86}, {8, 8, 14}},
                                                             {{0xff, 0xff, 0xa0}, {0xff, 0xd8, 0x10}, {0x96, 0x6c, 0x08}, {8, 8, 14}}};
                SDL_SetCursor(SDL_GetDefaultCursor());
                drop();
                for (int i = 0; i < 2; ++i) {
                    rac::ui::CursorImage img = rac::ui::cursor_image(size, kStyles[i]);
                    SDL_Surface* s = SDL_CreateSurfaceFrom(img.size, img.size, SDL_PIXELFORMAT_RGBA32, img.rgba.data(), img.size * 4);
                    if (s == nullptr) continue;
                    cursors_[i] = SDL_CreateColorCursor(s, img.hot_x, img.hot_y);  // (null: the system's arrow)
                    SDL_DestroySurface(s);
                }
                size_ = size;
                now_ = -3;
            }
        }
        if (which == now_) return;
        now_ = which;
        if (which == kHidden) {
            SDL_HideCursor();
            return;
        }
        SDL_SetCursor(cursors_[which] != nullptr ? cursors_[which] : SDL_GetDefaultCursor());
        SDL_ShowCursor();
    }
};

}  // namespace rac2::host
