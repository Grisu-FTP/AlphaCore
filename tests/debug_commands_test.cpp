// The debug menu's Set Time and Teleport arithmetic: the clock only moves
// forward, and a typed "x y z" is read the way the row promises.

#include "core/play/debug_commands.hpp"
#include "framework.hpp"

using namespace mc;
using mc::play::debug::kDayLength;
using mc::play::debug::kDayTime;
using mc::play::debug::kNightTime;
using mc::play::debug::nextTimeOfDay;
using mc::play::debug::parseTeleport;
using mc::play::debug::TeleportTarget;

TEST(set_time_moves_forward_within_the_same_day)
{
    CHECK_EQ(nextTimeOfDay(0, kDayTime), kDayTime);
    CHECK_EQ(nextTimeOfDay(500, kNightTime), kNightTime);
    CHECK_EQ(nextTimeOfDay(5 * kDayLength + 200, kNightTime), 5 * kDayLength + kNightTime);
}

TEST(set_time_never_winds_the_clock_back)
{
    // Already past this day's morning: the next one.
    CHECK_EQ(nextTimeOfDay(2 * kDayLength + 18000, kDayTime), 3 * kDayLength + kDayTime);
    CHECK_EQ(nextTimeOfDay(kDayLength + 20000, kNightTime), 2 * kDayLength + kNightTime);
    // Already there: nothing moves.
    CHECK_EQ(nextTimeOfDay(7 * kDayLength + kNightTime, kNightTime), 7 * kDayLength + kNightTime);
}

TEST(set_time_survives_a_negative_clock)
{
    const i64 now = -100;
    const i64 next = nextTimeOfDay(now, kDayTime);
    CHECK(next >= now);
    CHECK_EQ(((next % kDayLength) + kDayLength) % kDayLength, kDayTime);
}

TEST(teleport_reads_three_numbers_and_centres_whole_ones)
{
    TeleportTarget t;
    CHECK(parseTeleport("10 50 1000", &t));
    CHECK_EQ(t.x, 10.5);
    CHECK_EQ(t.y, 50.0);
    CHECK_EQ(t.z, 1000.5);

    CHECK(parseTeleport("  -3,64   -17 ", &t));
    CHECK_EQ(t.x, -2.5);
    CHECK_EQ(t.y, 64.0);
    CHECK_EQ(t.z, -16.5);

    CHECK(parseTeleport("1.25 70.5 -8.75", &t));
    CHECK_EQ(t.x, 1.25);
    CHECK_EQ(t.y, 70.5);
    CHECK_EQ(t.z, -8.75);
}

TEST(teleport_refuses_anything_but_three_numbers)
{
    TeleportTarget t;
    CHECK(!parseTeleport("", &t));
    CHECK(!parseTeleport("10 50", &t));
    CHECK(!parseTeleport("10 50 1000 4", &t));
    CHECK(!parseTeleport("10 fifty 1000", &t));
    CHECK(!parseTeleport("10 50 1e3", &t));
    CHECK(!parseTeleport("inf 50 0", &t));
    CHECK(!parseTeleport("10 50 -", &t));
    CHECK(!parseTeleport("0 64 99999999", &t));
}
