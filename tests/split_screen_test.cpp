// Who gets which part of a shared screen, and the "press + to join" before it.

#include "core/play/split_screen.hpp"
#include "framework.hpp"

#include <vector>

using namespace mc;
using namespace mc::play;
using settings::SplitLayout;

namespace {

// Every pixel belongs to exactly one part.
bool tiles(const Pane* panes, int count, int width, int height)
{
    long area = 0;
    for (int i = 0; i < count; ++i) {
        const Pane& a = panes[i];
        if (a.x < 0 || a.y < 0 || a.width <= 0 || a.height <= 0 || a.x + a.width > width
            || a.y + a.height > height) {
            return false;
        }
        area += long(a.width) * a.height;
        for (int j = i + 1; j < count; ++j) {
            const Pane& b = panes[j];
            if (a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height
                && b.y < a.y + a.height) {
                return false;
            }
        }
    }
    return area == long(width) * height;
}

}  // namespace

TEST(split_screen_covers_every_pixel_once)
{
    for (const SplitLayout layout : {SplitLayout::TopBottom, SplitLayout::SideBySide}) {
        for (int count = 1; count <= kMaxPanes; ++count) {
            for (const int odd : {0, 1}) {
                Pane panes[kMaxPanes];
                CHECK_EQ(splitScreen(count, 1920 + odd, 1080 + odd, layout, panes), count);
                CHECK(tiles(panes, count, 1920 + odd, 1080 + odd));
            }
        }
    }
}

TEST(split_screen_gives_two_players_a_half_each)
{
    Pane panes[kMaxPanes];
    splitScreen(2, 1920, 1080, SplitLayout::TopBottom, panes);
    CHECK((panes[0] == Pane{0, 0, 1920, 540}));
    CHECK((panes[1] == Pane{0, 540, 1920, 540}));
    splitScreen(2, 1920, 1080, SplitLayout::SideBySide, panes);
    CHECK((panes[0] == Pane{0, 0, 960, 1080}));
    CHECK((panes[1] == Pane{960, 0, 960, 1080}));
}

TEST(split_screen_gives_the_first_of_three_players_half)
{
    Pane panes[kMaxPanes];
    splitScreen(3, 1920, 1080, SplitLayout::TopBottom, panes);
    CHECK((panes[0] == Pane{0, 0, 1920, 540}));
    CHECK((panes[1] == Pane{0, 540, 960, 540}));
    CHECK((panes[2] == Pane{960, 540, 960, 540}));
    splitScreen(3, 1920, 1080, SplitLayout::SideBySide, panes);
    CHECK((panes[0] == Pane{0, 0, 960, 1080}));
    CHECK((panes[1] == Pane{960, 0, 960, 540}));
    CHECK((panes[2] == Pane{960, 540, 960, 540}));
}

TEST(split_screen_has_four_quarters_and_nothing_for_nobody)
{
    Pane panes[kMaxPanes];
    CHECK_EQ(splitScreen(0, 1920, 1080, SplitLayout::TopBottom, panes), 0);
    CHECK_EQ(splitScreen(9, 1280, 720, SplitLayout::SideBySide, panes), kMaxPanes);
    for (const Pane& pane : panes) {
        CHECK_EQ(pane.width, 640);
        CHECK_EQ(pane.height, 360);
    }
    CHECK(panes[1].contains(640, 0));
    CHECK(!panes[1].contains(639, 0));
    CHECK(!panes[1].contains(640, 360));
}

TEST(pane_fov_is_only_lowered_where_a_part_is_very_wide)
{
    CHECK_EQ(paneFov(70.0f, 1920, 1080), 70.0f);
    CHECK_EQ(paneFov(70.0f, 960, 1080), 70.0f);
    CHECK_EQ(paneFov(70.0f, 2560, 1080), 70.0f);
    const float wide = paneFov(70.0f, 1920, 540);
    CHECK(wide > 51.0f && wide < 53.0f);
    CHECK_EQ(paneFov(70.0f, 0, 0), 70.0f);
}

TEST(join_prompt_takes_two_presses)
{
    JoinPrompt prompt;
    using Notice = JoinPrompt::Notice;
    CHECK_EQ(prompt.newest(1000), -1);
    CHECK(!prompt.press(3, Notice::None, 1000));
    CHECK(prompt.notice(3, 1001) == Notice::Join);
    CHECK_EQ(prompt.newest(1001), 3);
    CHECK(prompt.press(3, Notice::None, 1000 + JoinPrompt::kShownMs - 1));
    CHECK(prompt.notice(3, 1000 + JoinPrompt::kShownMs - 1) == Notice::None);
}

TEST(join_prompt_goes_by_itself_and_another_controllers_press_is_not_the_answer)
{
    JoinPrompt prompt;
    using Notice = JoinPrompt::Notice;
    // Across the wrap of the clock, too.
    const u32 start = 0xFFFFFF00u;
    CHECK(!prompt.press(1, Notice::None, start));
    CHECK(!prompt.press(2, Notice::None, start + 100));
    CHECK_EQ(prompt.newest(start + 200), 2);
    CHECK(prompt.notice(1, start + JoinPrompt::kShownMs) == Notice::None);
    CHECK(!prompt.press(1, Notice::None, start + JoinPrompt::kShownMs));
    CHECK_EQ(prompt.newest(start + JoinPrompt::kShownMs + 1), 1);
}

TEST(join_prompt_says_why_there_is_no_room_and_never_joins_then)
{
    JoinPrompt prompt;
    using Notice = JoinPrompt::Notice;
    CHECK(!prompt.press(1, Notice::Full, 10));
    CHECK(!prompt.press(1, Notice::Full, 20));
    CHECK(prompt.notice(1, 30) == Notice::Full);
    // Docked meanwhile: the notice was no offer, so this is the first press.
    CHECK(!prompt.press(1, Notice::None, 40));
    CHECK(prompt.notice(1, 50) == Notice::Join);
    // And room that went while the offer was up.
    CHECK(!prompt.press(1, Notice::Handheld, 60));
    CHECK(prompt.notice(1, 70) == Notice::Handheld);
    prompt.clear();
    CHECK_EQ(prompt.newest(80), -1);
}

TEST(a_part_is_shown_whole_in_the_middle_of_a_gamepads_screen)
{
    // Its own shape: no bars.
    CHECK(play::boxAround(960, 540, 1280, 720) == (play::Pane{0, 0, 960, 540}));
    // Half a television, lying and standing.
    CHECK(play::boxAround(1920, 540, 1280, 720) == (play::Pane{0, 270, 1920, 1080}));
    CHECK(play::boxAround(960, 1080, 1280, 720) == (play::Pane{480, 0, 1920, 1080}));
    // Nothing to show is not a division by it.
    CHECK(play::boxAround(0, 0, 1280, 720) == (play::Pane{0, 0, 0, 0}));
}
