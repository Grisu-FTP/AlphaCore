#pragma once

// **The Controllers screen**: the players' slots in a row, the unassigned
// controllers in a row below them, and Back.
//
//               Controllers
//      +------+ +------+ +------+ +------+
//      |P1    | |P2    | |P3    | |P4    |
//      |  ##  | |      | |      | |      |      controller
//      |  ()  | |      | |      | |      |      the user's picture
//      | :... | |      | |      | |      |      the controller's lights
//      | Anna | |      | |      | |      |      and name
//      +------+ +------+ +------+ +------+
//                Unassigned
//          +----+ +----+ +----+
//          | ## | | ## | |    |
//          +----+ +----+ +----+
//  [ Pair Consoles ]  [ Back ]  [ Connect as Gamepad ]
//
// Accept picks a controller up and puts it down again, changing it over with one
// that is already there, as a stack in the inventory does. How many slots there
// are, and what they hold, is `play::PlayerSlots`; this is where the squares go,
// the cursor over them and what a press means. The port draws the squares and
// keeps the list of users.
//
// The two buttons beside Back lead to the screens that make controllers out of
// other consoles (core/net/pad_link.hpp). Each has a shoulder button too, and is
// only there where the port offers it: see `ControllerMenuOffer`.

#include "core/play/player_slots.hpp"
#include "core/util/types.hpp"

namespace mc::gui {

struct MenuRect {
    int x = 0, y = 0, w = 0, h = 0;

    bool contains(int px, int py) const
    {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

// The room a controller's picture has in a square, and a user's picture in the
// two sizes of one.
inline constexpr int kPadArtWidth = 34;
inline constexpr int kPadArtHeight = 28;
inline constexpr int kPlayerPictureEdge = 20;
inline constexpr int kBenchPictureEdge = 12;
// The room for a controller's player lights, under the picture in either size.
inline constexpr int kPadLightsWidth = 14;
inline constexpr int kPadLightsHeight = 2;

// **Where everything goes**, in the GUI pixels of a `width` x `height` screen.
struct ControllerMenuLayout {
    int width = 0, height = 0;
    int players = 0, bench = 0;
    int titleY = 0;
    int benchLabelY = 0;
    // The line that says what the cursor is on, or what went wrong.
    int hintY = 0;
    MenuRect player[play::kMaxPlayers];
    MenuRect unassigned[play::kMaxPads];
    MenuRect back;
    // Beside Back; no width where the screen is too narrow for their words, and
    // the shoulder buttons are all there is.
    MenuRect pair;
    MenuRect connect;

    const MenuRect& square(const play::PadPlace& place) const
    {
        return place.player ? player[place.index] : unassigned[place.index];
    }
};

ControllerMenuLayout controllerMenuLayout(int width, int height, int players, int bench);

// Inside a square: the controller's picture, the user's under it, the lights
// under that and, in a player's, the middle and top of the name.
struct PadSquareLayout {
    int artX = 0, artY = 0;
    int pictureX = 0, pictureY = 0, pictureEdge = 0;
    int lightsX = 0, lightsY = 0;
    int nameX = 0, nameY = 0;
};
PadSquareLayout padSquareLayout(const MenuRect& square, bool player);

// One frame of input, reduced to presses. A direction held repeats in the
// caller.
struct ControllerMenuInput {
    bool up = false, down = false, left = false, right = false;
    bool accept = false;
    bool back = false;
    bool user = false;  // choose who plays on the controller under the cursor
    bool pair = false;     // the screen that lets other consoles in
    bool connect = false;  // the one that makes this console a controller
    bool style = false;    // the next screen style for the one under the cursor
    bool unlock = false;   // three in a row lift `connectLocked`
    // A pointer that moved, and a finger (or a click) at GUI pixels. The cursor
    // follows both; a square is pressed on the lift, as the menus' rows are.
    bool pointed = false;
    bool touchHeld = false;
    bool touchUp = false;
    int x = 0, y = 0;
};

// What the port has to offer beside the squares, this frame.
struct ControllerMenuOffer {
    bool pair = false;
    bool connect = false;
    // It is there and refuses, until `unlock` has been pressed three times.
    bool connectLocked = false;
    // A bit for each controller, by id, that has a screen of its own.
    u32 styled = 0;
};

class ControllerMenu {
public:
    enum class Action : u8 {
        None,
        Moved,       // the cursor went somewhere else
        Changed,     // a controller was picked up or put down
        ChooseUser,  // for `chosenPad`: put the list of users up
        FixedUser,   // the same, asked of Player 1, whose user is fixed
        Pair,        // put the screen for letting consoles in up
        Connect,     // put the one for being a controller up
        Locked,      // the same, refused: see `connectLocked`
        Unlocked,    // the third press
        ChangeStyle,  // of `chosenPad`
        Close,       // the hand is empty and Player 1 has a controller again
    };

    // Opens on Player 1's slot.
    void open();

    Action update(const ControllerMenuInput& in, const ControllerMenuLayout& layout,
                  play::PlayerSlots& slots,
                  const ControllerMenuOffer& offer = ControllerMenuOffer{});

    // Whether `connectLocked` still counts, for the button's colour.
    bool unlocked() const { return unlocked_; }

    // The cursor: a square, or Back.
    bool onBack() const { return back_; }
    const play::PadPlace& cursor() const { return cursor_; }
    int chosenPad() const { return chosenPad_; }

private:
    struct Spot {
        bool hit = false;
        bool back = false;
        bool pair = false, connect = false;
        play::PadPlace place;

        bool operator==(const Spot& o) const
        {
            return hit == o.hit && back == o.back && pair == o.pair && connect == o.connect
                   && place == o.place;
        }
    };
    static Spot spotAt(const ControllerMenuLayout& layout, int x, int y);
    void goTo(const Spot& spot);
    bool step(const ControllerMenuInput& in, const ControllerMenuLayout& layout);
    Action press(play::PlayerSlots& slots);
    Action chooseUser(const play::PlayerSlots& slots);
    Action connect(const ControllerMenuOffer& offer) const;
    Action changeStyle(const play::PlayerSlots& slots, const ControllerMenuOffer& offer);

    play::PadPlace cursor_{true, 0};
    bool back_ = false;
    Spot pressed_;
    int chosenPad_ = -1;
    int unlockPresses_ = 0;
    bool unlocked_ = false;
};

}  // namespace mc::gui
