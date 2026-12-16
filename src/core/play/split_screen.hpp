#pragma once

// **Several players on one screen**: which part of it is whose, the "press + to
// join" a controller without a player gets, and how wide a part may look.
//
// The screen is divided between the players *on it*, lowest number first, and not
// between the slots: Players 1 and 3 share it as two do. A player who looks at a
// gamepad of their own is simply not in the list. How many there can be is the
// port's to say (see player_slots.hpp); four is what the layouts know.

#include "core/play/player_slots.hpp"
#include "core/settings/settings_file.hpp"
#include "core/util/types.hpp"

namespace mc::play {

inline constexpr int kMaxPanes = 4;

// A part of the screen in its pixels, `y` from the top.
struct Pane {
    int x = 0, y = 0;
    int width = 0, height = 0;

    bool contains(int px, int py) const
    {
        return px >= x && py >= y && px < x + width && py < y + height;
    }
    bool operator==(const Pane& o) const
    {
        return x == o.x && y == o.y && width == o.width && height == o.height;
    }
    bool operator!=(const Pane& o) const { return !(*this == o); }
};

// **The parts for `count` players on a screen of `width` by `height`**, in the
// order the players are in. One has all of it, two a half each, and of three the
// first has a half and the others a quarter each; `layout` says which way the
// halves lie. Together they always cover every pixel once. Returns how many were
// written, `count` up to `kMaxPanes`.
int splitScreen(int count, int width, int height, settings::SplitLayout layout, Pane* out);

// **How tall a view `fov` degrees high may be in a part this wide**, in degrees.
// A half that lies across a television is 32 by 9: at the game's own height it
// would be looked out of at 136 degrees, and the edges smear. Never more than
// `fov`, and that unchanged for anything up to 21 by 9.
float paneFov(float fov, int width, int height);

// **A picture of a part, on a screen of its own** that is `screenWidth` by
// `screenHeight`: the smallest box of that screen's shape the part fits into, in the
// part's pixels, with `x` and `y` the bars it leaves at the left and the top. What
// goes to a gamepad is laid out for the part and shown in the middle of this; what is
// touched there comes back through it.
Pane boxAround(int width, int height, int screenWidth, int screenHeight);

// **"Press + to join"**, for controllers nobody plays on. The first press shows it
// for a few seconds; another one while it is there is the answer to it.
class JoinPrompt {
public:
    static constexpr u32 kShownMs = 4000;

    enum class Notice : u8 {
        None,
        Join,      // "press + to join"
        Full,      // every player there can be is playing
        Handheld,  // ...until the console is docked
    };

    // `pad` pressed the button. `refusal` is `None` when there is room. True when
    // it joins now.
    bool press(int pad, Notice refusal, u32 nowMs);
    // What `pad` is shown now.
    Notice notice(int pad, u32 nowMs) const;
    // The controller to show one for, the latest to have pressed, or -1.
    int newest(u32 nowMs) const;
    void clear(int pad);
    void clear();

private:
    struct Entry {
        Notice notice = Notice::None;
        u32 atMs = 0;
    };
    Entry entries_[kMaxPads];
};

}  // namespace mc::play
