// The small GUI rules the ports share: a held button's chord, the smooth chest
// scroll, the GUI scale and the version dot.

#include "core/gui/gui_scale.hpp"
#include "core/gui/hold_chord.hpp"
#include "core/gui/smooth_scroll.hpp"
#include "core/gui/version_dot.hpp"
#include "framework.hpp"

#include "version_config.hpp"  // generated; see tools/configure.py

using namespace mc;
using Event = gui::HoldChord::Event;

TEST(a_button_let_go_alone_is_a_tap_and_never_on_the_press)
{
    gui::HoldChord chord;
    CHECK(chord.step(true, true, false, false) == Event::None);
    CHECK(chord.step(true, false, false, false) == Event::None);
    CHECK(chord.step(false, false, false, false) == Event::Tap);
    CHECK(chord.step(false, false, false, false) == Event::None);
    // Down and up inside one frame.
    CHECK(chord.step(false, true, false, false) == Event::Tap);
}

TEST(two_buttons_are_a_chord_whichever_lands_last_and_then_no_tap)
{
    gui::HoldChord chord;
    chord.step(true, true, false, false);
    CHECK(chord.step(true, false, true, true) == Event::Chord);
    CHECK(chord.step(true, false, true, false) == Event::None);  // once, not held
    CHECK(chord.step(false, false, true, false) == Event::None);

    CHECK(chord.step(false, false, true, true) == Event::None);
    CHECK(chord.step(true, true, true, false) == Event::Chord);
    CHECK(chord.step(false, false, false, false) == Event::None);
}

TEST(a_cancelled_press_does_not_tap_when_it_ends)
{
    gui::HoldChord chord;
    chord.step(true, true, false, false);
    chord.cancel();
    CHECK(chord.step(false, false, false, false) == Event::None);
}

TEST(a_tilted_stick_scrolls_whole_rows_and_stops_at_both_ends)
{
    gui::SmoothScroll scroll;
    int row = 0;
    for (int i = 0; i < 60; ++i) {
        row += scroll.step(0.5f, 1.0f / 60.0f, row, 40);
    }
    CHECK(row == 5 || row == 6);  // half of twelve a second, give or take a rounding
    CHECK(scroll.fraction() > -0.01f && scroll.fraction() < 1.0f);
    for (int i = 0; i < 600; ++i) {
        row += scroll.step(1.0f, 1.0f / 60.0f, row, 40);
    }
    CHECK_EQ(row, 40);
    CHECK_EQ(scroll.fraction(), 0.0f);
    for (int i = 0; i < 600; ++i) {
        row += scroll.step(-1.0f, 1.0f / 60.0f, row, 40);
    }
    CHECK_EQ(row, 0);
    CHECK_EQ(scroll.step(0.0f, 1.0f, 3, 40), 0);
    CHECK_EQ(scroll.step(1.0f, 1.0f, 0, 0), 0);  // nothing to scroll
}

TEST(the_gui_scale_is_the_originals_and_the_setting_never_cuts_a_window_off)
{
    CHECK_EQ(gui::originalGuiScale(1920, 1080), 4);
    CHECK_EQ(gui::originalGuiScale(1280, 720), 3);
    CHECK_EQ(gui::originalGuiScale(854, 480), 2);
    CHECK_EQ(gui::originalGuiScale(320, 200), 1);

    CHECK_EQ(gui::guiScaleFor(1920, 1080, 100), 4);
    CHECK_EQ(gui::guiScaleFor(1920, 1080, 50), 2);
    CHECK_EQ(gui::guiScaleFor(1920, 1080, 125), 5);
    CHECK_EQ(gui::guiScaleFor(1920, 1080, 150), 6);
    CHECK_EQ(gui::guiScaleFor(1280, 720, 150), 4);  // five leaves 256 x 144
    CHECK_EQ(gui::guiScaleFor(1920, 1080, 900), 6);
    CHECK_EQ(gui::guiScaleFor(320, 200, 50), 1);
}

TEST(a_version_dot_marks_only_other_versions)
{
    CHECK_EQ(gui::versionMark(""), 0);
    CHECK_EQ(gui::versionMark("???"), 0);
    CHECK_EQ(gui::versionMark(mcver::kId), 0);
    CHECK_EQ(gui::versionMark("a0.0.1"), -1);
    CHECK_EQ(gui::versionMark("b99.0"), 1);

    CHECK_EQ(gui::versionDotPixel(1, 0, 0), 0u);
    CHECK(gui::versionDotPixel(1, 3, 3) != gui::versionDotPixel(-1, 3, 3));
    CHECK_EQ(gui::versionDotPixel(1, 3, 0), gui::versionDotPixel(-1, 3, 0));  // the outline
}
