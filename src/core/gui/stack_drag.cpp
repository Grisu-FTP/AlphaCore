// Dragging a stack across slots -- see stack_drag.hpp.

#include "core/gui/stack_drag.hpp"

namespace mc::gui {

void StackDrag::reset()
{
    splitting_ = false;
    byTouch_ = false;
    touchOne_ = false;
    from_ = over_ = -1;
    last_ = -1;
    count_ = 0;
}

bool StackDrag::dropOne(int here, item::ContainerSession& session, tick::TickWorld* world,
                        item::Inventory& inventory)
{
    return session.takesOne(inventory, here) && session.click(world, inventory, here, 1).changed;
}

StackDrag::Result StackDrag::update(const Frame& in, item::ContainerSession& session,
                                    tick::TickWorld* world, item::Inventory& inventory)
{
    Result out;
    if (session.cursor().empty() && !splitting_) {
        last_ = -1;
        touchOne_ = false;
    }

    // **Carried by a finger**: the press is the ordinary click that picks it up,
    // and the lift the one that puts it down.
    if (in.touched) {
        from_ = session.cursor().empty() && !in.quick ? in.clicked : -1;
        over_ = from_;
    } else if (from_ >= 0 && in.touchHeld) {
        over_ = in.here;
    } else if (from_ >= 0) {
        if (in.dropOnLift && over_ >= 0 && over_ != from_
            && session.takesOne(inventory, over_)) {
            out.changed = session.click(world, inventory, over_, 0).changed;
        }
        from_ = over_ = -1;
    }

    // **One in each, by finger.** The press itself is the ordinary right click
    // and drops the first.
    if (in.touched && in.oneHeld && in.clicked >= 0 && in.one && !in.quick
        && !session.cursor().empty()) {
        touchOne_ = true;
        last_ = in.clicked;
    } else if (touchOne_) {
        if (!in.touchHeld) {
            touchOne_ = false;
            last_ = -1;
        } else if (in.here < 0) {
            last_ = -1;
        } else if (in.here != last_ && !session.cursor().empty()) {
            out.changed = dropOne(in.here, session, world, inventory);
            last_ = in.here;
        }
    }

    // **One in each, by button**, stick or d-pad alike. The press itself is the
    // ordinary right click, so its frame only says where it was.
    if (!in.touched && !touchOne_ && !byTouch_) {
        if (in.oneHeld && !in.onePressed && in.here >= 0 && in.here != last_
            && !session.cursor().empty()) {
            out.changed = dropOne(in.here, session, world, inventory) || out.changed;
        }
        if (in.oneHeld) {
            last_ = in.here;
        } else if (!splitting_) {
            last_ = -1;
        }
    }

    // **The even split.** It starts only where the stack could be put down; a
    // press on a slot holding something else is still the swap.
    const bool press = in.placePressed || (in.touched && !in.oneHeld);
    if (press && !in.quick && !in.one && in.clicked >= 0 && !session.cursor().empty()
        && session.takesOne(inventory, in.clicked)) {
        splitting_ = true;
        byTouch_ = in.touched;
        count_ = 1;
        slots_[0] = in.clicked;
        placed_[0] = 0;
        proto_ = session.cursor();
        total_ = session.cursor().count;
        out.tookClick = true;
        out.changed = share(session, world, inventory) || out.changed;
    } else if (splitting_) {
        if (!(byTouch_ ? in.touchHeld : in.placeHeld)) {
            splitting_ = false;
            byTouch_ = false;
        } else if (in.here >= 0 && count_ < kMaxSlots && count_ < total_) {
            // **No more slots than there are items**: one past that would make
            // an even share of none and take every slot's back.
            bool seen = false;
            for (int i = 0; i < count_; ++i) {
                seen = seen || slots_[i] == in.here;
            }
            if (!seen && session.accepts(inventory, in.here, proto_)) {
                placed_[count_] = 0;
                slots_[count_++] = in.here;
                out.changed = share(session, world, inventory) || out.changed;
            }
        }
    }
    return out;
}

// Every collected slot holds `total / n` of what the drag carries and the rest
// stays on the cursor. Slots give back first, so the cursor has the items to
// hand out.
bool StackDrag::share(item::ContainerSession& session, tick::TickWorld* world,
                      item::Inventory& inventory)
{
    const int each = total_ / count_;
    bool any = false;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < count_; ++i) {
            const int delta = each - placed_[i];
            if (delta == 0 || (pass == 0) != (delta < 0)) {
                continue;
            }
            const int moved = session.adjustDrag(world, inventory, slots_[i], proto_, delta);
            placed_[i] += moved;
            any = any || moved != 0;
        }
    }
    return any;
}

}  // namespace mc::gui
