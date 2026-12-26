// The C-Stick Deadzone row: the default changes nothing, and a wide deadzone
// still lets the view turn slowly. See core/settings/stick_deadzone.hpp.

#include "framework.hpp"

#include "core/settings/stick_deadzone.hpp"

#include <cmath>

using namespace mc;
using namespace mc::settings;

TEST(stick_deadzone_default_leaves_the_reading_alone)
{
    CHECK_EQ(applyStickDeadzone(0.09f, 0.1f), 0.0f);
    CHECK_EQ(applyStickDeadzone(-0.09f, 0.1f), 0.0f);
    CHECK_EQ(applyStickDeadzone(0.3f, 0.1f), 0.3f);
    CHECK_EQ(applyStickDeadzone(-0.3f, 0.1f), -0.3f);
    CHECK_EQ(applyStickDeadzone(1.2f, 0.1f), 1.0f);
    // None at all is the raw stick.
    CHECK_EQ(applyStickDeadzone(0.01f, 0.0f), 0.01f);
}

TEST(stick_deadzone_when_wide_starts_slow_and_still_reaches_full_speed)
{
    CHECK_EQ(applyStickDeadzone(0.49f, 0.5f), 0.0f);
    CHECK(std::fabs(applyStickDeadzone(0.5f, 0.5f) - 0.1f) < 1e-5f);
    CHECK(std::fabs(applyStickDeadzone(-0.5f, 0.5f) + 0.1f) < 1e-5f);
    CHECK(std::fabs(applyStickDeadzone(1.0f, 0.5f) - 1.0f) < 1e-5f);
    CHECK(std::fabs(applyStickDeadzone(-1.5f, 0.5f) + 1.0f) < 1e-5f);
}

TEST(stick_deadzone_clamps_to_whole_steps_in_range)
{
    CHECK_EQ(clampStickDeadzone(-5), kMinStickDeadzone);
    CHECK_EQ(clampStickDeadzone(400), kMaxStickDeadzone);
    CHECK_EQ(clampStickDeadzone(12), 10);
    CHECK_EQ(clampStickDeadzone(13), 15);
    CHECK_EQ(clampStickDeadzone(kDefaultStickDeadzone), kDefaultStickDeadzone);
}
