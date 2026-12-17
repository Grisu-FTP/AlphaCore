// Which controller is which player. Player 1 is the one that must never go
// wrong: nobody else moves a menu, so an empty slot 1 that nothing fills is a
// console that cannot be used.

#include "core/play/player_slots.hpp"
#include "framework.hpp"

#include <vector>

using namespace mc;
using namespace mc::play;

namespace {

constexpr u32 kRed = 0xFF3C28, kBlue = 0x0AB9E6, kGrey = 0x828282, kGreen = 0x1EDC00;

PadInfo pad(int id, int kind = 0, u32 left = kGrey, u32 right = kGrey)
{
    PadInfo info;
    info.id = u8(id);
    info.kind = u8(kind);
    info.colour[0] = left;
    info.colour[1] = right;
    return info;
}

UserRef account(int n)
{
    u8 id[16] = {u8(n)};
    return UserRef::fromAccount(id);
}

struct Bench {
    PlayerSlots slots;
    explicit Bench(int players)
    {
        slots.setPrimaryUser(account(1));
        slots.setPlayerCount(players);
    }
    bool sync(const std::vector<PadInfo>& pads) { return slots.sync(pads.data(), int(pads.size())); }
    bool act(bool player, int index) { return slots.act(PadPlace{player, index}); }
    int bench(int index) const { return slots.padAt(PadPlace{false, index}); }

    // Every controller is in exactly one place, inside the slots there are.
    bool sound() const
    {
        int found = 0;
        for (int id = 0; id < kMaxPads; ++id) {
            int places = slots.held() == id ? 1 : 0;
            for (int i = 0; i < slots.playerCount(); ++i) {
                places += slots.padFor(i) == id;
            }
            for (int i = 0; i < slots.benchCount(); ++i) {
                places += bench(i) == id;
            }
            if (places != (slots.connected(id) ? 1 : 0)) {
                return false;
            }
            found += places;
        }
        return found == slots.padCount();
    }
};

}  // namespace

TEST(the_lowest_controller_is_player_one_and_the_rest_wait)
{
    Bench b(4);
    // In whatever order they turn up.
    b.sync({pad(2)});
    CHECK_EQ(b.slots.padFor(0), 2);
    b.sync({pad(0), pad(1), pad(2)});
    CHECK_EQ(b.slots.padFor(0), 0);
    CHECK_EQ(b.slots.padFor(1), -1);
    CHECK_EQ(b.slots.benchCount(), 3);
    CHECK(!b.sync({pad(0), pad(1), pad(2)}));
    CHECK(b.sound());
}

TEST(the_first_press_settles_who_player_one_is)
{
    Bench b(2);
    b.sync({pad(0), pad(1)});
    // Not an answer to a question, so the press still counts as a press.
    CHECK(!b.slots.pressed(1));
    CHECK_EQ(b.slots.padFor(0), 1);
    CHECK(!b.slots.pressed(0));
    CHECK_EQ(b.slots.padFor(0), 1);
    // A better guess no longer matters.
    b.sync({pad(1)});
    b.sync({pad(0), pad(1)});
    CHECK_EQ(b.slots.padFor(0), 1);
    CHECK(b.sound());
}

TEST(nothing_is_lost_before_anything_was_there)
{
    Bench b(2);
    CHECK(!b.slots.playerOneLost());
    b.sync({});
    CHECK(!b.slots.playerOneLost());
    CHECK_EQ(b.slots.menuPad(), -1);
}

TEST(player_one_gone_is_filled_by_the_next_to_arrive)
{
    Bench b(2);
    b.sync({pad(0)});
    b.slots.pressed(0);
    b.sync({});
    CHECK(b.slots.playerOneLost());
    b.sync({pad(3)});
    CHECK(!b.slots.playerOneLost());
    CHECK_EQ(b.slots.padFor(0), 3);
}

TEST(player_one_gone_is_filled_by_the_first_to_press)
{
    Bench b(2);
    b.sync({pad(0), pad(1), pad(2)});
    b.slots.pressed(0);
    CHECK_EQ(b.slots.join(1), 1);
    b.sync({pad(1), pad(2)});
    CHECK(b.slots.playerOneLost());
    // Even one that is another player by now, and that press is used up.
    CHECK(b.slots.pressed(1));
    CHECK_EQ(b.slots.padFor(0), 1);
    CHECK_EQ(b.slots.padFor(1), -1);
    // The old one comes back to a place that is taken.
    b.sync({pad(0), pad(1), pad(2)});
    CHECK_EQ(b.slots.padFor(0), 1);
    CHECK(b.sound());
}

TEST(a_player_who_comes_back_has_the_slot_they_left)
{
    Bench b(4);
    b.sync({pad(0), pad(1), pad(2)});
    b.slots.pressed(0);
    b.act(false, 0);
    b.act(true, 2);
    CHECK_EQ(b.slots.padFor(2), 1);
    b.slots.chooseUser(1, account(7));
    b.sync({pad(0), pad(2)});
    CHECK_EQ(b.slots.padFor(2), -1);
    CHECK(b.sound());
    b.sync({pad(0), pad(1), pad(2)});
    CHECK_EQ(b.slots.padFor(2), 1);
    CHECK(b.slots.userOf(1) == account(7));
}

TEST(a_held_controller_goes_down_and_changes_over)
{
    Bench b(4);
    b.sync({pad(0), pad(1), pad(2)});
    b.slots.pressed(0);
    CHECK(!b.act(true, 1));  // nothing to pick up
    CHECK(b.act(false, 0));
    CHECK_EQ(b.slots.held(), 1);
    CHECK(b.sound());
    CHECK(b.act(true, 1));
    CHECK_EQ(b.slots.held(), -1);
    CHECK(b.act(false, 1));
    CHECK(b.act(true, 1));
    CHECK_EQ(b.slots.padFor(1), 2);
    CHECK_EQ(b.slots.held(), 1);
    CHECK(b.sound());
    // Back to the place that was left empty, not to the one now taken.
    b.slots.cancel();
    CHECK_EQ(b.bench(1), 1);
    CHECK(b.sound());
}

TEST(a_place_that_does_not_exist_takes_nothing)
{
    Bench b(2);
    b.sync({pad(0), pad(1)});
    b.slots.pressed(0);
    b.act(false, 0);
    CHECK(!b.act(true, 2));
    CHECK(!b.act(false, 2));
    CHECK(!b.act(true, -1));
    CHECK_EQ(b.slots.held(), 1);
}

TEST(player_ones_own_controller_drives_until_the_slot_is_filled)
{
    Bench b(2);
    b.sync({pad(0), pad(1)});
    b.slots.pressed(0);
    b.act(true, 0);
    CHECK_EQ(b.slots.padFor(0), -1);
    CHECK_EQ(b.slots.menuPad(), 0);
    CHECK(!b.slots.playerOneLost());
    CHECK(!b.slots.pressed(1));  // not up for grabs
    b.act(true, 1);
    CHECK_EQ(b.slots.menuPad(), 0);  // put down in slot 2, still the one
    b.act(false, 0);
    b.act(true, 0);
    CHECK_EQ(b.slots.menuPad(), 1);
    CHECK(b.sound());
}

TEST(a_new_controller_does_not_take_the_slot_from_under_the_hand)
{
    Bench b(2);
    b.sync({pad(0)});
    b.slots.pressed(0);
    b.act(true, 0);
    b.sync({pad(0), pad(1)});
    CHECK_EQ(b.slots.padFor(0), -1);
    CHECK_EQ(b.slots.menuPad(), 0);
    b.slots.cancel();
    CHECK_EQ(b.slots.padFor(0), 0);
    CHECK(b.sound());
}

TEST(closing_with_slot_one_empty_puts_its_controller_back)
{
    Bench b(2);
    b.sync({pad(0), pad(1)});
    b.slots.pressed(0);
    b.act(true, 0);
    b.act(true, 1);
    b.slots.finish();
    CHECK_EQ(b.slots.padFor(0), 0);
    CHECK_EQ(b.slots.padFor(1), -1);
    b.act(true, 0);
    b.slots.finish();
    CHECK_EQ(b.slots.padFor(0), 0);
    CHECK_EQ(b.slots.held(), -1);
    CHECK(b.sound());
}

TEST(a_controller_unplugged_in_the_hand_is_gone)
{
    Bench b(2);
    b.sync({pad(0), pad(1)});
    b.slots.pressed(0);
    b.act(false, 0);
    b.sync({pad(0)});
    CHECK_EQ(b.slots.held(), -1);
    CHECK(b.sound());
    b.act(true, 0);
    b.sync({});
    CHECK_EQ(b.slots.held(), -1);
    CHECK(b.slots.playerOneLost());
}

TEST(fewer_players_unassigns_and_more_brings_them_back)
{
    Bench b(4);
    b.sync({pad(0), pad(1), pad(2)});
    b.slots.pressed(0);
    b.act(false, 0);
    b.act(true, 2);
    b.act(false, 1);
    b.act(true, 3);
    b.slots.setPlayerCount(2);
    CHECK_EQ(b.slots.padFor(2), -1);
    CHECK(b.sound());
    // One of them is moved meanwhile.
    b.act(b.slots.placeOf(1).player, b.slots.placeOf(1).index);
    b.act(true, 1);
    b.slots.setPlayerCount(4);
    CHECK_EQ(b.slots.padFor(1), 1);
    CHECK_EQ(b.slots.padFor(2), -1);
    CHECK_EQ(b.slots.padFor(3), 2);
    CHECK(b.sound());
}

TEST(the_consoles_new_order_counts_and_users_follow_their_controllers)
{
    Bench b(4);
    const PadInfo red = pad(1, 0, kRed, kRed), blue = pad(2, 0, kBlue, kBlue);
    b.sync({red, blue});
    b.slots.pressed(1);
    b.slots.join(2);
    b.slots.chooseUser(2, account(7));
    // Swapped in one go, as after a visit to the console's own screen.
    PadInfo first = blue, second = red;
    first.id = 1;
    second.id = 2;
    b.sync({first, second});
    CHECK_EQ(b.slots.padFor(0), 1);
    CHECK_EQ(b.slots.padFor(1), 2);
    CHECK(b.slots.userOf(1) == account(1));  // slot 1 is the primary user's
    b.act(true, 0);
    b.act(true, 1);
    b.act(true, 0);
    CHECK(b.slots.userOf(1) == account(7));  // out of it, blue is who it was
    CHECK(b.sound());
}

TEST(users_survive_a_reorder_that_drops_everybody_first)
{
    Bench b(4);
    b.sync({pad(1, 0, kRed, kRed), pad(2, 0, kBlue, kBlue), pad(3, 0, kGreen, kGreen)});
    b.slots.pressed(1);
    b.slots.chooseUser(2, account(7));
    b.slots.chooseUser(3, account(8));
    b.sync({});
    b.sync({pad(1, 0, kRed, kRed)});
    b.sync({pad(1, 0, kRed, kRed), pad(2, 0, kGreen, kGreen)});
    b.sync({pad(1, 0, kRed, kRed), pad(2, 0, kGreen, kGreen), pad(3, 0, kBlue, kBlue)});
    CHECK(b.slots.userOf(2) == account(8));
    CHECK(b.slots.userOf(3) == account(7));
}

TEST(two_alike_keep_the_user_with_the_number)
{
    Bench b(4);
    b.sync({pad(1), pad(2), pad(3)});
    b.slots.pressed(1);
    b.slots.chooseUser(3, account(7));
    b.sync({pad(1)});
    b.sync({pad(1), pad(2)});
    CHECK(b.slots.userOf(2) == UserRef{});
    b.sync({pad(1), pad(2), pad(3)});
    CHECK(b.slots.userOf(3) == account(7));
}

TEST(colours_that_arrive_late_are_the_same_controller)
{
    Bench b(2);
    b.sync({pad(0, 0, 0, 0)});
    b.slots.pressed(0);
    b.act(true, 0);
    b.sync({pad(0, 0, kRed, kBlue)});
    CHECK_EQ(b.slots.held(), 0);
    b.slots.cancel();
    // One half of the pair taken off: another picture, the same controller.
    b.sync({pad(0, 1, kRed, 0)});
    CHECK_EQ(b.slots.padFor(0), 0);
    CHECK(!b.slots.playerOneLost());
}

TEST(a_user_comes_back_even_when_the_colours_are_late)
{
    Bench b(2);
    b.sync({pad(0), pad(1, 0, kRed, kBlue)});
    b.slots.pressed(0);
    b.slots.chooseUser(1, account(7));
    b.sync({pad(0)});
    b.sync({pad(0), pad(1, 0, 0, 0)});
    b.sync({pad(0), pad(1, 0, kRed, kBlue)});
    CHECK(b.slots.userOf(1) == account(7));
}

TEST(taking_over_changes_places_with_player_one)
{
    Bench b(4);
    b.sync({pad(0), pad(1), pad(2)});
    b.slots.pressed(0);
    CHECK(!b.slots.takeOver(0));
    CHECK(!b.slots.takeOver(9));
    const PadPlace waiting = b.slots.placeOf(2);
    CHECK(b.slots.takeOver(2));
    CHECK_EQ(b.slots.menuPad(), 2);
    CHECK(b.slots.placeOf(0) == waiting);
    CHECK(b.slots.userOf(2) == account(1));
    // From another player's slot, whose guest stays with it.
    b.slots.join(1);
    CHECK(b.slots.takeOver(1));
    CHECK_EQ(b.slots.padFor(0), 1);
    CHECK_EQ(b.slots.padFor(1), 2);
    CHECK(b.slots.userOf(2) == UserRef::guest(1));
    CHECK(b.sound());
}

TEST(taking_over_empties_the_hand)
{
    Bench b(2);
    b.sync({pad(0), pad(1), pad(2)});
    b.slots.pressed(0);
    // Player 1's own, carried off and put down elsewhere.
    b.act(true, 0);
    CHECK(!b.slots.takeOver(0));
    CHECK_EQ(b.slots.held(), 0);
    CHECK(b.slots.takeOver(1));
    CHECK_EQ(b.slots.held(), -1);
    CHECK_EQ(b.slots.menuPad(), 1);
    CHECK(b.sound());
    // The very one that is held.
    const PadPlace other = b.slots.placeOf(2);
    b.act(other.player, other.index);
    CHECK_EQ(b.slots.held(), 2);
    CHECK(b.slots.takeOver(2));
    CHECK_EQ(b.slots.held(), -1);
    CHECK_EQ(b.slots.padFor(0), 2);
    CHECK(b.sound());
}

TEST(join_takes_the_first_free_slot)
{
    Bench b(2);
    b.sync({pad(0), pad(1), pad(2)});
    b.slots.pressed(0);
    CHECK_EQ(b.slots.join(2), 1);
    CHECK_EQ(b.slots.join(2), 1);
    CHECK_EQ(b.slots.join(1), -1);
    CHECK_EQ(b.slots.join(9), -1);
    b.slots.setPlayerCount(4);
    CHECK_EQ(b.slots.join(1), 2);
    CHECK(b.sound());
}

TEST(guests_are_numbered_from_the_lowest_free)
{
    Bench b(4);
    b.sync({pad(0), pad(1), pad(2)});
    b.slots.pressed(0);
    CHECK(b.slots.userOf(0) == account(1));
    CHECK(b.slots.userOf(1) == UserRef{});
    b.slots.join(1);
    CHECK(b.slots.userOf(1) == UserRef::guest(1));
    b.slots.join(2);
    CHECK(b.slots.userOf(2) == UserRef::guest(2));
    // Unassigned again: the guest is free, for whoever takes a slot next.
    b.act(true, 1);
    b.act(false, 0);
    CHECK(b.slots.userOf(1) == UserRef{});
    CHECK(!b.slots.taken(UserRef::guest(1), 2));
}

// The guests are the console's local profiles, and there may be few of them.
TEST(a_slot_is_given_one_of_the_guests_there_are)
{
    Bench b(4);
    b.slots.setGuests({UserRef::guest(7), UserRef::guest(3)});
    b.sync({pad(0), pad(1), pad(2), pad(3)});
    b.slots.pressed(0);
    b.slots.join(1);
    b.slots.join(2);
    b.slots.join(3);
    CHECK(b.slots.userOf(1) == UserRef::guest(7));
    CHECK(b.slots.userOf(2) == UserRef::guest(3));
    CHECK(b.slots.userOf(3) == UserRef{});
    // Nobody chose that one, so it is there to be chosen, and the slot takes what is left.
    CHECK(!b.slots.taken(UserRef::guest(7), 3));
    b.slots.chooseUser(3, UserRef::guest(7));
    CHECK(b.slots.userOf(3) == UserRef::guest(7));
    CHECK(b.slots.userOf(1) == UserRef{});
    CHECK(b.slots.taken(UserRef::guest(7), 1));
    // One more, for the one without.
    b.slots.setGuests({UserRef::guest(7), UserRef::guest(3), UserRef::guest(8)});
    CHECK(b.slots.userOf(1) == UserRef::guest(8));
    CHECK(b.slots.userChosen(3));
}

TEST(a_guest_who_is_deleted_plays_on_no_controller)
{
    Bench b(4);
    b.slots.setGuests({UserRef::guest(1), UserRef::guest(2)});
    b.sync({pad(0), pad(1), pad(2, 0, kRed)});
    b.slots.pressed(0);
    b.slots.join(1);
    b.slots.join(2);
    b.slots.chooseUser(1, UserRef::guest(2));
    b.slots.chooseUser(2, account(7));
    b.slots.setGuests({UserRef::guest(1)});
    CHECK(b.slots.userOf(1) == UserRef::guest(1));
    CHECK(!b.slots.userChosen(1));
    CHECK(b.slots.userOf(2) == account(7));
    // Nor do they come back with one that was off.
    b.slots.chooseUser(1, UserRef::guest(1));
    b.sync({pad(0), pad(2, 0, kRed)});
    b.slots.setGuests({});
    b.sync({pad(0), pad(1), pad(2, 0, kRed)});
    CHECK(b.slots.userOf(1) == UserRef{});
    CHECK(b.sound());
}

TEST(a_guest_stays_with_the_slot_in_a_change_over)
{
    Bench b(2);
    b.sync({pad(0), pad(1), pad(2)});
    b.slots.pressed(0);
    b.slots.join(1);
    const PadPlace other = b.slots.placeOf(2);
    b.act(other.player, other.index);
    b.act(true, 1);
    CHECK(b.slots.userOf(2) == UserRef::guest(1));
}

TEST(a_user_plays_on_one_controller)
{
    Bench b(4);
    b.sync({pad(0), pad(1), pad(2)});
    b.slots.pressed(0);
    b.slots.chooseUser(1, account(7));
    CHECK(b.slots.taken(account(7), 2));
    CHECK(!b.slots.taken(account(7), 1));
    CHECK(b.slots.taken(account(1), 2));  // the primary user always is
    b.slots.chooseUser(2, account(7));
    CHECK(b.slots.userOf(2) == UserRef{});
    b.slots.chooseUser(2, account(1));
    CHECK(b.slots.userOf(2) == UserRef{});
    // Somebody else took the name while its controller was off.
    b.sync({pad(0), pad(2)});
    b.slots.chooseUser(2, account(7));
    b.sync({pad(0), pad(1), pad(2)});
    CHECK(b.slots.userOf(1) == UserRef{});
    CHECK(b.slots.userOf(2) == account(7));
}

// The one in slot 1 plays as the primary user, whoever it was for before.
TEST(a_player_who_changes_places_with_player_one_can_be_who_they_were)
{
    for (const bool byHand : {false, true}) {
        Bench b(4);
        b.sync({pad(0, 0, kRed, kRed), pad(1, 0, kBlue, kBlue), pad(2)});
        b.slots.pressed(0);
        b.slots.join(1);
        b.slots.chooseUser(1, account(7));
        if (byHand) {
            b.act(true, 1);
            b.act(true, 0);
            b.act(true, 1);
            b.slots.finish();
        } else {
            CHECK(b.slots.takeOver(1));
        }
        CHECK_EQ(b.slots.padFor(0), 1);
        CHECK_EQ(b.slots.padFor(1), 0);
        CHECK(!b.slots.taken(account(7), 0));
        b.slots.chooseUser(0, account(7));
        CHECK(b.slots.userChosen(0));
        CHECK(b.slots.userOf(0) == account(7));
        CHECK(b.slots.userOf(1) == account(1));
        CHECK(b.slots.taken(account(7), 2));

        // And back again: one of the two is that user, and never both.
        CHECK(b.slots.takeOver(0));
        CHECK(!b.slots.userChosen(1));
        CHECK(!b.slots.taken(account(7), 1));
        b.slots.chooseUser(1, account(7));
        CHECK(b.slots.userOf(1) == account(7));
        CHECK(!b.slots.userChosen(0));
        CHECK(b.sound());
    }
}

// Every move there is, in no sensible order: whatever happens, each controller
// is in one place and there is always a way to a Player 1.
TEST(no_sequence_loses_a_controller)
{
    u32 seed = 12345;
    const auto roll = [&seed](int n) {
        seed = seed * 1103515245u + 12345u;
        return int((seed >> 16) % u32(n));
    };
    Bench b(4);
    std::vector<PadInfo> pads;
    for (int turn = 0; turn < 20000; ++turn) {
        switch (roll(11)) {
        case 0: {
            pads.clear();
            for (int id = 0; id < 9; ++id) {
                if (roll(3) != 0) {
                    const u32 colours[] = {0, kRed, kBlue, kGrey};
                    pads.push_back(pad(id, roll(2), colours[roll(4)], colours[roll(4)]));
                }
            }
            b.sync(pads);
            break;
        }
        case 1:
            b.slots.setPlayerCount(roll(2) != 0 ? 4 : 2);
            break;
        case 2:
            b.slots.join(roll(9));
            break;
        case 3:
            b.slots.finish();
            break;
        case 4:
            b.slots.chooseUser(roll(9), account(1 + roll(5)));
            break;
        case 5:
            b.slots.cancel();
            break;
        case 6:
            b.slots.takeOver(roll(9));
            break;
        case 7:
            b.slots.chooseUser(roll(9), UserRef::guest(1 + roll(4)));
            break;
        case 8: {
            std::vector<UserRef> guests;
            for (int number = 1; number <= 4; ++number) {
                if (roll(2) != 0) {
                    guests.push_back(UserRef::guest(number));
                }
            }
            b.slots.setGuests(guests);
            break;
        }
        default:
            b.act(roll(2) != 0, roll(9));
            break;
        }
        CHECK(b.sound());
        if (b.slots.padCount() > 0 && b.slots.menuPad() < 0) {
            const int id = pads[usize(roll(int(pads.size())))].id;
            b.slots.pressed(id);
            CHECK(b.slots.menuPad() >= 0);
            CHECK(b.sound());
        }
        for (int a = 0; a < 9; ++a) {
            CHECK(!b.slots.connected(a) || b.slots.userOf(a).kind == UserRef::Kind::None
                  || b.slots.padFor(0) == a || !b.slots.taken(b.slots.userOf(a), a));
        }
    }
}
