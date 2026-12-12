// The debug rows' text, and the frame counter behind one of them.

#include "core/play/debug_overlay.hpp"
#include "framework.hpp"

#include <string>

using namespace mc;
namespace debug = mc::play::debug;

TEST(debug_rows_say_where_the_player_is_and_what_is_alive)
{
    debug::Lines lines;
    play::Camera eye;
    eye.x = 10.5;
    eye.y = 65.62;
    eye.z = -3.25;
    debug::addCoordinates(&lines, eye);
    CHECK_EQ(std::string(lines[0]), std::string("XYZ: 10.50 / 65.62 / -3.25"));

    play::EntityStats live;
    live.animals = 4;
    live.monsters = 3;
    live.drops = 2;
    live.vehicles = 1;
    live.particles = 9;
    debug::addEntities(&lines, live);
    CHECK_EQ(std::string(lines[1]), std::string("Entities: 10, 9 particles"));
    CHECK_EQ(std::string(lines[2]),
             std::string("  4 animals, 3 monsters, 2 drops, 1 vehicles"));
    debug::addHeap(&lines, usize(256) << 20, usize(1024) << 20);
    CHECK_EQ(std::string(lines[3]), std::string("RAM (heap): 256 / 1024 MB (25%)"));
    debug::addHeap(&lines, 0, 0);
    CHECK_EQ(std::string(lines[4]), std::string("RAM: n/a"));
}

TEST(debug_rows_are_cut_and_counted_rather_than_overrun)
{
    debug::Lines lines;
    for (int i = 0; i < debug::Lines::kMax + 5; ++i) {
        lines.add("%0200d", i);
    }
    CHECK_EQ(lines.count(), debug::Lines::kMax);
    CHECK_EQ(std::string(lines[0]).size(), usize(debug::Lines::kLength - 1));
    lines.clear();
    CHECK_EQ(lines.count(), 0);
}

TEST(the_frame_rate_is_over_the_time_that_really_passed)
{
    debug::FrameRate rate;
    CHECK(!rate.frame(5000000000));
    CHECK_EQ(rate.fps(), -1.0f);
    int closed = 0;
    for (int i = 1; i <= 30; ++i) {
        closed += rate.frame(5000000000 + i64(i) * 40000000) ? 1 : 0;  // 25 a second
    }
    CHECK_EQ(closed, 1);
    CHECK(rate.fps() > 24.9f && rate.fps() < 25.1f);
}
