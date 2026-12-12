#pragma once

// **A button that does one thing alone and another with a second button.**
//
// The debug menu opens on two buttons held together, and on the Wii U one of
// the two (`-`) already swaps the screens. Acting on its press would swap them
// on the way into the menu, so the button acts when it is let go, and only if
// the second one did not join it. Either may land last.

#include "core/util/types.hpp"

namespace mc::gui {

class HoldChord {
public:
    enum class Event : u8 {
        None,
        Tap,    // the button was let go and the other never joined it
        Chord,  // both are down, and one of them landed this frame
    };

    // Once a frame. `pressed` is the frame the button landed on; a button that
    // landed and left inside one frame still taps.
    Event step(bool held, bool pressed, bool otherHeld, bool otherPressed)
    {
        if (pressed) {
            pending_ = true;
        }
        if (held && otherHeld && (pressed || otherPressed)) {
            pending_ = false;
            return Event::Chord;
        }
        if (pending_ && !held) {
            pending_ = false;
            return Event::Tap;
        }
        return Event::None;
    }

    // Something else took the pad (a system keyboard): a press still down from
    // before it is not a tap when it ends.
    void cancel() { pending_ = false; }

private:
    bool pending_ = false;
};

}  // namespace mc::gui
