// Options > Gameplay > Intro Movies: which of the front end's movies play by themselves (rac3-native has the same row). Those are the
// logos and the intro at the start, and the ones the title runs when nobody plays; New Game's follow a press of a button, and the
// levels' are not the front end's.
#pragma once

#include <cstdint>
#include <cstring>

namespace rac2::rc {

class IntroMovies {
public:
    // Once a vsync: the image loaded (rc::overlay_name; null: none yet) and the pad's buttons as the game sees them.
    void vsync(const char* image, uint16_t buttons) {
        const bool front = front_end(image);
        // (a button held as the front end loads -- Quit's Cross -- is no press of its own)
        if (front && front_ && (buttons & ~held_) != 0) pressed_ = true;
        if (!front) pressed_ = false;
        front_ = front;
        held_ = buttons;
    }
    // A movie of `image`'s starts now: nobody asked for it.
    bool own(const char* image) const { return front_end(image) && !pressed_; }

private:
    // ("front" from the start, "front2" once a level was left for the title: the same front end, linked again)
    static bool front_end(const char* image) {
        return image != nullptr && (std::strcmp(image, "front") == 0 || std::strcmp(image, "front2") == 0);
    }
    bool front_ = false, pressed_ = false;
    uint16_t held_ = 0;
};

}  // namespace rac2::rc
