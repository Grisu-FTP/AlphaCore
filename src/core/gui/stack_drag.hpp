#pragma once

// **Dragging a stack across the slots of a container screen**, with a pad or a
// finger, as later versions of the game let a mouse do.
//
//   * The *place* button held (or a plain finger) collects the slots the cursor
//     crosses and shares the stack out evenly between them, live.
//   * The *one* button held (or a finger with it held) drops one item into every
//     slot the cursor enters; entering a slot again drops another.
//   * A finger that picked a stack up and carried it to another slot puts it
//     down there as it lifts (`dropOnLift`). Over nothing, or over something
//     else, the stack stays on the cursor.
//
// A press that never leaves its slot ends up as the ordinary click would. The
// port keeps the cursor, the pointer and the pad; this is told which slot they
// are on and works the open `ContainerSession`.

#include "core/item/container_session.hpp"
#include "core/item/inventory.hpp"

namespace mc::gui {

class StackDrag {
public:
    static constexpr int kMaxSlots = 64;  // a stack: no slot past that gets one

    struct Frame {
        int here = -1;        // the slot the cursor is on, or -1 for none
        // The click this frame would make, as the port worked it out.
        int clicked = -1;     // its slot, or -1 for no click
        bool one = false;     // ...with the second button
        bool quick = false;   // ...as a shift-click
        bool touched = false;    // a finger landed this frame
        bool touchHeld = false;  // a finger is down
        // The finger has gone far enough to mean another slot; looked at on the
        // frame it lifts. A port that leaves it out carries stacks by two taps.
        bool dropOnLift = false;
        bool placePressed = false, placeHeld = false;
        bool onePressed = false, oneHeld = false;
    };

    struct Result {
        bool tookClick = false;  // the drag has it: do not click as well
        bool changed = false;    // a stack moved
    };

    Result update(const Frame& in, item::ContainerSession& session, tick::TickWorld* world,
                  item::Inventory& inventory);

    void reset();

    // The slots a split has collected, for the highlight.
    bool splitting() const { return splitting_; }
    int count() const { return splitting_ ? count_ : 0; }
    int slot(int i) const { return slots_[i]; }

private:
    bool dropOne(int here, item::ContainerSession& session, tick::TickWorld* world,
                 item::Inventory& inventory);
    bool share(item::ContainerSession& session, tick::TickWorld* world,
               item::Inventory& inventory);

    bool splitting_ = false;
    bool byTouch_ = false;   // the split is a finger's, not the button's
    bool touchOne_ = false;  // a finger is dropping one per slot
    int from_ = -1;          // where the finger that is down picked a stack up
    int over_ = -1;          // ...and the slot it is over now
    int last_ = -1;          // the slot the last single item went into
    int count_ = 0;
    int slots_[kMaxSlots] = {};
    int placed_[kMaxSlots] = {};  // what the split has put in each
    item::ItemStack proto_;       // the item being shared out
    int total_ = 0;               // how many the cursor held at the start
};

}  // namespace mc::gui
