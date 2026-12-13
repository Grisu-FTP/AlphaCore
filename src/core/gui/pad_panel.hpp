#pragma once

// **What a console that is a gamepad shows of its own**: two small buttons in the
// corners over the other console's GUI, and, while there is nothing of it to
// show, a screen that can be left without anybody being Player 1.
//
//              Connected to Anna's Switch
//                  Waiting for a player
//
//      +------+  +------+    |    +------+ +------+
//      | exit |  | dis- |    |    |  ##  | |  ##  |
//      |      |  |connect    |    +------+ +------+
//      +------+  +------+    |    +------+ +------+
//       Close the pair menu  |    |      | |      |
//                            |    +------+ +------+
//
// The squares on the left are pressed with this console's own buttons or a
// finger; those on the right are the consoles that are in (`net::pad::Seat`).
// Where they go and what a press means is here; the port draws them.

#include "core/gui/controller_menu.hpp"
#include "core/util/types.hpp"

namespace mc::gui {

// ---- the corners ------------------------------------------------------------

// **Beside the column the menus keep in the middle and not over it**: each ends
// at the screen's right edge and begins past the end of the title's buttons. The
// style button at the bottom, the way out at the top.
struct PadCorners {
    MenuRect style;
    MenuRect disconnect;
};
PadCorners padCorners(int width, int height);

// ---- the screen -------------------------------------------------------------

inline constexpr int kPadPanelSeats = 4;
inline constexpr int kPadPanelIconEdge = 24;

struct PadPanelLayout {
    int titleY = 0, statusY = 0;
    MenuRect exitPairing;
    MenuRect disconnect;
    // The middle and the first line of what the square under the cursor does.
    int captionX = 0, captionY = 0;
    int dividerX = 0, dividerTop = 0, dividerBottom = 0;
    MenuRect seat[kPadPanelSeats];
    int hintY = 0;
};
PadPanelLayout padPanelLayout(int width, int height);

struct PadPanelInput {
    bool left = false, right = false, up = false, down = false;
    bool accept = false, back = false;
    // A finger at GUI pixels: a square is pressed on the lift.
    bool touched = false;
    int x = 0, y = 0;
};

class PadPanel {
public:
    enum class Spot : u8 { None, ExitPairing, Disconnect };

    void open() { *this = PadPanel{}; }

    // What was pressed this frame, if anything. `pairing` is whether the other
    // console's pairing screen is up; without it there is nothing to exit.
    //
    // **The cursor begins nowhere unless there is a screen to exit**: the A that
    // makes somebody a player on the other console must not disconnect this one.
    Spot update(const PadPanelInput& in, const PadPanelLayout& layout, bool pairing);

    Spot cursor() const { return cursor_; }

private:
    Spot cursor_ = Spot::None;
    bool pairing_ = false;
    bool touched_ = false;
    Spot pressed_ = Spot::None;  // where the finger is, if it came down on one
    bool held_ = false;          // it did not slide in from elsewhere
};

}  // namespace mc::gui
