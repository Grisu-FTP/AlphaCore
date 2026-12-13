// The Controllers screen: where its squares go on every screen a port has, and
// what a press on one does.

#include "core/gui/controller_menu.hpp"
#include "core/gui/pixel_art.hpp"
#include "framework.hpp"

#include <vector>

using namespace mc;
using namespace mc::gui;
using play::PadInfo;
using play::PadPlace;

namespace {

bool inside(const MenuRect& r, int width, int height)
{
    return r.x >= 0 && r.y >= 0 && r.w > 0 && r.x + r.w <= width && r.y + r.h <= height;
}

bool apart(const MenuRect& a, const MenuRect& b)
{
    return a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
}

struct Screen {
    play::PlayerSlots slots;
    ControllerMenu menu;

    Screen(int players, int pads)
    {
        u8 id[16] = {1};
        slots.setPrimaryUser(play::UserRef::fromAccount(id));
        slots.setPlayerCount(players);
        plug(pads);
        slots.pressed(0);
        menu.open();
    }
    void plug(int pads)
    {
        std::vector<PadInfo> list;
        for (int i = 0; i < pads; ++i) {
            PadInfo info;
            info.id = u8(i);
            info.colour[0] = u32(i + 1);
            list.push_back(info);
        }
        slots.sync(list.data(), pads);
    }
    ControllerMenuLayout layout() const
    {
        return controllerMenuLayout(427, 240, slots.playerCount(), slots.benchCount());
    }
    ControllerMenuOffer offer;

    ControllerMenu::Action send(const ControllerMenuInput& in)
    {
        return menu.update(in, layout(), slots, offer);
    }
    ControllerMenu::Action press(bool ControllerMenuInput::*button)
    {
        ControllerMenuInput in;
        in.*button = true;
        return send(in);
    }
    ControllerMenu::Action tap(int x, int y)
    {
        ControllerMenuInput in;
        in.x = x;
        in.y = y;
        in.touchHeld = true;
        send(in);
        in.touchHeld = false;
        in.touchUp = true;
        return send(in);
    }
};

using In = ControllerMenuInput;
using Action = ControllerMenu::Action;

}  // namespace

TEST(every_square_fits_every_screen)
{
    const int screens[][2] = {{320, 180}, {320, 240}, {427, 240}, {480, 270}, {640, 360}, {400, 240}};
    for (const auto& screen : screens) {
        for (int players = 1; players <= 4; ++players) {
            for (int bench = 0; bench <= 9; ++bench) {
                const int w = screen[0], h = screen[1];
                const ControllerMenuLayout l = controllerMenuLayout(w, h, players, bench);
                std::vector<MenuRect> all = {l.back,
                                             {0, l.titleY, w, 8},
                                             {0, l.benchLabelY, w, 8},
                                             {0, l.hintY, w, 8}};
                for (int i = 0; i < players; ++i) {
                    all.push_back(l.player[i]);
                }
                if (l.pair.w > 0) {
                    all.push_back(l.pair);
                    all.push_back(l.connect);
                }
                for (int i = 0; i < bench; ++i) {
                    all.push_back(l.unassigned[i]);
                    CHECK(l.unassigned[i].w >= kPadArtWidth - 2);
                }
                for (usize a = 0; a < all.size(); ++a) {
                    CHECK(inside(all[a], w, h));
                    for (usize b = a + 1; b < all.size(); ++b) {
                        CHECK(apart(all[a], all[b]));
                    }
                }
            }
        }
    }
}

TEST(what_is_in_a_square_stays_in_it)
{
    const ControllerMenuLayout l = controllerMenuLayout(320, 180, 4, 4);
    const PadSquareLayout top = padSquareLayout(l.player[0], true);
    CHECK(top.nameY + 8 <= l.player[0].y + l.player[0].h);
    CHECK(top.artY + kPadArtHeight <= top.pictureY);
    const PadSquareLayout low = padSquareLayout(l.unassigned[0], false);
    CHECK(low.pictureY + low.pictureEdge < low.lightsY);
    CHECK(low.lightsY + kPadLightsHeight < l.unassigned[0].y + l.unassigned[0].h);
    CHECK(top.pictureY + top.pictureEdge < top.lightsY);
    CHECK(top.lightsY + kPadLightsHeight < top.nameY);
}

TEST(the_cursor_walks_the_rows_and_back)
{
    Screen s(4, 3);
    CHECK(s.press(&In::left) == Action::None);
    CHECK(s.press(&In::right) == Action::Moved);
    CHECK((s.menu.cursor() == PadPlace{true, 1}));
    s.press(&In::down);
    CHECK(!s.menu.cursor().player);
    s.press(&In::down);
    CHECK(s.menu.onBack());
    CHECK(s.press(&In::down) == Action::None);
    CHECK(s.press(&In::right) == Action::None);
    s.press(&In::up);
    CHECK(!s.menu.onBack());
    CHECK(!s.menu.cursor().player);
    s.press(&In::up);
    CHECK(s.menu.cursor().player);
    CHECK(s.press(&In::up) == Action::None);
}

TEST(accept_carries_a_controller_to_a_slot)
{
    Screen s(4, 2);
    s.press(&In::down);
    while (s.menu.cursor().index > 0) {
        s.press(&In::left);
    }
    CHECK(s.press(&In::accept) == Action::Changed);
    CHECK_EQ(s.slots.held(), 1);
    s.press(&In::up);
    while (s.menu.cursor().index < 1) {
        s.press(&In::right);
    }
    CHECK(s.press(&In::accept) == Action::Changed);
    CHECK_EQ(s.slots.padFor(1), 1);
    CHECK(s.press(&In::back) == Action::Close);
}

TEST(back_empties_the_hand_before_it_leaves)
{
    Screen s(2, 1);
    s.press(&In::accept);
    CHECK_EQ(s.slots.held(), 0);
    CHECK(s.press(&In::user) == Action::None);  // not while something is held
    CHECK(s.press(&In::back) == Action::Changed);
    CHECK_EQ(s.slots.padFor(0), 0);
    CHECK(s.press(&In::back) == Action::Close);
}

TEST(the_back_button_never_leaves_player_one_without_a_controller)
{
    Screen s(2, 1);
    s.press(&In::accept);
    const MenuRect back = s.layout().back;
    CHECK(s.tap(back.x + 1, back.y + 1) == Action::Close);
    CHECK_EQ(s.slots.held(), -1);
    CHECK_EQ(s.slots.padFor(0), 0);
}

TEST(a_user_is_chosen_for_anybody_but_player_one)
{
    Screen s(2, 2);
    CHECK(s.press(&In::user) == Action::FixedUser);
    s.press(&In::right);
    CHECK(s.press(&In::user) == Action::None);  // an empty slot
    s.slots.join(1);
    CHECK(s.press(&In::user) == Action::ChooseUser);
    CHECK_EQ(s.menu.chosenPad(), 1);
}

TEST(a_tap_picks_up_and_a_tap_on_the_name_asks_who)
{
    Screen s(2, 2);
    s.slots.join(1);
    const MenuRect square = s.layout().player[1];
    const PadSquareLayout in = padSquareLayout(square, true);
    CHECK(s.tap(square.x + 5, in.pictureY + 2) == Action::ChooseUser);
    CHECK(s.tap(square.x + 5, square.y + 5) == Action::Changed);
    CHECK_EQ(s.slots.held(), 1);
    // With something in the hand the whole square is the square.
    CHECK(s.tap(square.x + 5, in.pictureY + 2) == Action::Changed);
    CHECK_EQ(s.slots.padFor(1), 1);
    // Slid off before the lift: nothing.
    In slide;
    slide.touchHeld = true;
    slide.x = square.x + 5;
    slide.y = square.y + 5;
    s.send(slide);
    slide.touchHeld = false;
    slide.touchUp = true;
    slide.x = 0;
    slide.y = 0;
    CHECK(s.send(slide) == Action::None);
    CHECK_EQ(s.slots.held(), -1);
}

TEST(the_cursor_survives_rows_that_shrink)
{
    Screen s(4, 4);
    for (int i = 0; i < 3; ++i) {
        s.press(&In::right);
    }
    s.slots.setPlayerCount(2);
    s.send(In{});
    CHECK((s.menu.cursor() == PadPlace{true, 1}));
    s.press(&In::down);
    for (int i = 0; i < 4; ++i) {
        s.press(&In::right);
    }
    s.plug(1);
    s.send(In{});
    CHECK((s.menu.cursor() == PadPlace{false, 0}));
    s.plug(0);
    s.send(In{});
    CHECK((s.menu.cursor() == PadPlace{true, 0}));
}

TEST(the_buttons_beside_back_are_there_where_their_words_fit)
{
    CHECK(controllerMenuLayout(427, 240, 4, 1).pair.w >= 120);
    CHECK(controllerMenuLayout(640, 360, 2, 1).connect.w >= 120);
    CHECK_EQ(controllerMenuLayout(320, 240, 4, 1).pair.w, 0);
}

TEST(pairing_and_connecting_are_only_there_when_offered)
{
    Screen s(2, 1);
    CHECK(s.press(&In::pair) == Action::None);
    CHECK(s.press(&In::connect) == Action::None);
    const MenuRect pair = s.layout().pair, connect = s.layout().connect;
    CHECK(s.tap(pair.x + 2, pair.y + 2) == Action::None);
    s.offer.pair = s.offer.connect = true;
    CHECK(s.press(&In::pair) == Action::Pair);
    CHECK(s.press(&In::connect) == Action::Connect);
    CHECK(s.tap(pair.x + 2, pair.y + 2) == Action::Pair);
    CHECK(s.tap(connect.x + 2, connect.y + 2) == Action::Connect);
    CHECK((s.menu.cursor() == PadPlace{true, 0}));
    // Not with a controller in the hand.
    s.press(&In::accept);
    CHECK(s.press(&In::pair) == Action::None);
    CHECK(s.tap(connect.x + 2, connect.y + 2) == Action::None);
}

TEST(three_presses_in_a_row_lift_the_lock)
{
    Screen s(2, 1);
    s.offer.connect = s.offer.connectLocked = true;
    CHECK(s.press(&In::connect) == Action::Locked);
    s.press(&In::unlock);
    s.press(&In::unlock);
    CHECK(s.press(&In::connect) == Action::Locked);  // starts the count again
    CHECK(s.press(&In::unlock) == Action::None);
    s.send(In{});
    CHECK(s.press(&In::unlock) == Action::None);
    CHECK(s.press(&In::unlock) == Action::Unlocked);
    CHECK(s.press(&In::connect) == Action::Connect);
    s.menu.open();
    CHECK(s.press(&In::connect) == Action::Locked);
}

TEST(only_a_controller_with_a_screen_has_a_style)
{
    Screen s(2, 2);
    s.slots.join(1);
    s.offer.styled = 1u << 1;
    CHECK(s.press(&In::style) == Action::None);
    s.press(&In::right);
    CHECK(s.press(&In::style) == Action::ChangeStyle);
    CHECK_EQ(s.menu.chosenPad(), 1);
    s.press(&In::down);
    s.press(&In::down);
    CHECK(s.menu.onBack());
    CHECK(s.press(&In::style) == Action::None);
}

TEST(pixel_art_comes_out_as_runs)
{
    static constexpr const char* kRows[] = {"AAB.", ".AA.", "...."};
    constexpr PixelArt art = pixelArt(kRows);
    CHECK_EQ(art.width, 4);
    CHECK_EQ(art.height, 3);
    int runs = 0, pixels = 0;
    paintPixelArt(
        art, [](char c) { return c == 'A' ? 1u : 2u; },
        [&](int x, int y, int w, u32 argb) {
            ++runs;
            pixels += w;
            (void)x;
            (void)y;
            (void)argb;
        });
    CHECK_EQ(runs, 3);
    CHECK_EQ(pixels, 5);
}
