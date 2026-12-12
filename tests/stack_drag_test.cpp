// Dragging a stack across slots: the even split and the one-in-each.

#include "core/gui/stack_drag.hpp"
#include "framework.hpp"

#include "blocks.hpp"  // generated; see tools/configure.py

using namespace mc;
using gui::StackDrag;
using item::ContainerSession;
using item::Inventory;
using mcver::Block;

namespace {

// The player's own screen with `count` cobblestone on the cursor.
struct Held {
    Inventory inventory;
    ContainerSession session;
    StackDrag drag;

    explicit Held(int count)
    {
        inventory.set(9, item::ItemId(Block::Cobblestone), count);
        session.openInventory();
        session.click(nullptr, inventory, at(0), 0);
    }
    // The n-th backpack slot, and what it holds.
    int at(int n) const { return session.containerSlots() + n; }
    int in(int n) { return int(session.slotAt(inventory, at(n)).count); }
    int cursor() const { return int(session.cursor().count); }

    StackDrag::Result step(const StackDrag::Frame& f)
    {
        return drag.update(f, session, nullptr, inventory);
    }
};

StackDrag::Frame place(int slot, bool pressed)
{
    StackDrag::Frame f;
    f.here = slot;
    f.clicked = pressed ? slot : -1;
    f.placePressed = pressed;
    f.placeHeld = true;
    return f;
}

StackDrag::Frame one(int slot)
{
    StackDrag::Frame f;
    f.here = slot;
    f.oneHeld = true;
    return f;
}

}  // namespace

TEST(a_split_shares_the_stack_evenly_between_the_slots_it_crosses)
{
    Held h(10);
    const StackDrag::Result first = h.step(place(h.at(1), true));
    CHECK(first.tookClick);
    CHECK(first.changed);
    CHECK_EQ(h.in(1), 10);  // alone, it is the ordinary click
    CHECK_EQ(h.cursor(), 0);

    h.step(place(h.at(2), false));
    CHECK_EQ(h.in(1), 5);
    CHECK_EQ(h.in(2), 5);
    h.step(place(h.at(3), false));
    CHECK_EQ(h.in(1), 3);
    CHECK_EQ(h.in(2), 3);
    CHECK_EQ(h.in(3), 3);
    CHECK_EQ(h.cursor(), 1);
    CHECK_EQ(h.drag.count(), 3);

    // Back over one already in it changes nothing, and letting go ends it.
    CHECK(!h.step(place(h.at(1), false)).changed);
    CHECK(!h.step(StackDrag::Frame{}).changed);
    CHECK(!h.drag.splitting());
    CHECK_EQ(h.cursor(), 1);
}

TEST(a_split_takes_no_more_slots_than_it_has_items)
{
    Held h(2);
    h.step(place(h.at(1), true));
    h.step(place(h.at(2), false));
    h.step(place(h.at(3), false));
    CHECK_EQ(h.in(1), 1);
    CHECK_EQ(h.in(2), 1);
    CHECK_EQ(h.in(3), 0);
    CHECK_EQ(h.drag.count(), 2);
}

TEST(a_press_on_another_item_is_left_to_the_ordinary_swap)
{
    Held h(4);
    h.inventory.set(10, item::ItemId(Block::Dirt), 3);
    const StackDrag::Result r = h.step(place(h.at(1), true));
    CHECK(!r.tookClick);
    CHECK(!r.changed);
    CHECK(!h.drag.splitting());
}

TEST(one_goes_into_each_slot_entered_and_again_on_the_way_back)
{
    Held h(10);
    // The press: the ordinary right click has slot 1, the drag only notes it.
    StackDrag::Frame press = one(h.at(1));
    press.clicked = h.at(1);
    press.one = true;
    press.onePressed = true;
    CHECK(!h.step(press).tookClick);
    h.session.click(nullptr, h.inventory, h.at(1), 1);
    CHECK_EQ(h.in(1), 1);

    CHECK(!h.step(one(h.at(1))).changed);  // still on it: no more
    CHECK(h.step(one(h.at(2))).changed);
    CHECK(!h.step(one(h.at(2))).changed);
    CHECK(h.step(one(h.at(1))).changed);
    CHECK_EQ(h.in(1), 2);
    CHECK_EQ(h.in(2), 1);
    CHECK_EQ(h.cursor(), 7);
}

TEST(a_finger_drags_both_ways_without_a_button_of_its_own)
{
    Held h(6);
    StackDrag::Frame down;
    down.touched = down.touchHeld = true;
    down.here = down.clicked = h.at(1);
    CHECK(h.step(down).tookClick);
    StackDrag::Frame move;
    move.touchHeld = true;
    move.here = h.at(2);
    h.step(move);
    CHECK_EQ(h.in(1), 3);
    CHECK_EQ(h.in(2), 3);
    h.step(StackDrag::Frame{});
    CHECK(!h.drag.splitting());

    Held g(6);
    down.here = down.clicked = g.at(1);
    down.oneHeld = down.one = true;
    CHECK(!g.step(down).tookClick);
    g.session.click(nullptr, g.inventory, g.at(1), 1);
    move.oneHeld = true;
    move.here = g.at(2);
    g.step(move);
    CHECK_EQ(g.in(2), 1);
    CHECK_EQ(g.cursor(), 4);
}
