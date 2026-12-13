// A gamepad's own screen and corner buttons: where they go, and that nobody is
// disconnected by a press that was meant for something else.

#include "framework.hpp"

#include "core/gui/pad_panel.hpp"

using namespace mc;
using namespace mc::gui;

namespace {

using Spot = PadPanel::Spot;

bool inside(const MenuRect& r, int width, int height)
{
    return r.x >= 0 && r.y >= 0 && r.x + r.w <= width && r.y + r.h <= height;
}

bool apart(const MenuRect& a, const MenuRect& b)
{
    return a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
}

PadPanelInput pressed(bool PadPanelInput::* what)
{
    PadPanelInput in;
    in.*what = true;
    return in;
}

PadPanelInput finger(const MenuRect& r)
{
    PadPanelInput in;
    in.touched = true;
    in.x = r.x + r.w / 2;
    in.y = r.y + r.h / 2;
    return in;
}

}  // namespace

TEST(the_corner_buttons_are_alike_and_clear_of_the_menus_column)
{
    for (const auto& size : {std::pair{427, 240}, std::pair{480, 270}, std::pair{640, 360}}) {
        const PadCorners corners = padCorners(size.first, size.second);
        CHECK(inside(corners.style, size.first, size.second));
        CHECK(inside(corners.disconnect, size.first, size.second));
        CHECK_EQ(corners.style.w, corners.disconnect.w);
        CHECK_EQ(corners.style.h, corners.disconnect.h);
        CHECK_EQ(corners.style.x, corners.disconnect.x);
        // Past the end of a title button: 220 wide, and its outline.
        CHECK(corners.style.x >= size.first / 2 + 112);
    }
    // Too narrow for that, and it still fits.
    CHECK(inside(padCorners(320, 240).style, 320, 240));
}

TEST(everything_on_a_gamepads_own_screen_has_its_place)
{
    for (const auto& size : {std::pair{320, 240}, std::pair{427, 240}, std::pair{640, 360}}) {
        const PadPanelLayout at = padPanelLayout(size.first, size.second);
        const MenuRect* all[] = {&at.exitPairing, &at.disconnect, &at.seat[0],
                                 &at.seat[1],     &at.seat[2],    &at.seat[3]};
        for (const MenuRect* a : all) {
            CHECK(inside(*a, size.first, size.second));
            CHECK(a->y >= at.statusY + 10);
            CHECK(a->y + a->h <= at.hintY);
            for (const MenuRect* b : all) {
                CHECK(a == b || apart(*a, *b));
            }
        }
        CHECK(at.disconnect.x + at.disconnect.w < at.dividerX);
        CHECK(at.seat[0].x > at.dividerX);
        CHECK(at.captionY + 20 <= at.hintY);
    }
}

TEST(the_pair_menu_is_closed_from_the_gamepad)
{
    const PadPanelLayout at = padPanelLayout(427, 240);
    PadPanel panel;
    CHECK(panel.update({}, at, true) == Spot::None);
    CHECK(panel.cursor() == Spot::ExitPairing);
    CHECK(panel.update(pressed(&PadPanelInput::accept), at, true) == Spot::ExitPairing);
    CHECK(panel.update(pressed(&PadPanelInput::back), at, true) == Spot::ExitPairing);
    panel.update(pressed(&PadPanelInput::right), at, true);
    CHECK(panel.cursor() == Spot::Disconnect);
    CHECK(panel.update(pressed(&PadPanelInput::accept), at, true) == Spot::Disconnect);
    panel.update(pressed(&PadPanelInput::left), at, true);
    CHECK(panel.cursor() == Spot::ExitPairing);
}

TEST(without_a_pair_menu_a_press_is_not_a_goodbye)
{
    const PadPanelLayout at = padPanelLayout(427, 240);
    PadPanel panel;
    CHECK(panel.update(pressed(&PadPanelInput::accept), at, false) == Spot::None);
    CHECK(panel.update(pressed(&PadPanelInput::back), at, false) == Spot::None);
    // The cursor was on the button that went.
    panel.update({}, at, true);
    CHECK(panel.update(pressed(&PadPanelInput::accept), at, false) == Spot::None);
    panel.update(pressed(&PadPanelInput::left), at, false);
    CHECK(panel.cursor() == Spot::Disconnect);
    CHECK(panel.update(pressed(&PadPanelInput::accept), at, false) == Spot::Disconnect);
}

TEST(a_finger_presses_a_square_where_it_came_down_and_went_up)
{
    const PadPanelLayout at = padPanelLayout(427, 240);
    PadPanel panel;
    CHECK(panel.update(finger(at.disconnect), at, true) == Spot::None);
    CHECK(panel.cursor() == Spot::Disconnect);  // which brings its words up
    CHECK(panel.update({}, at, true) == Spot::Disconnect);
    // Slid off, slid on, and the other one.
    panel.update(finger(at.disconnect), at, true);
    panel.update(finger(at.seat[0]), at, true);
    CHECK(panel.update({}, at, true) == Spot::None);
    panel.update(finger(at.seat[0]), at, true);
    panel.update(finger(at.disconnect), at, true);
    CHECK(panel.update({}, at, true) == Spot::None);
    panel.update(finger(at.exitPairing), at, true);
    CHECK(panel.update({}, at, true) == Spot::ExitPairing);
    panel.update(finger(at.exitPairing), at, false);
    CHECK(panel.update({}, at, false) == Spot::None);
}
