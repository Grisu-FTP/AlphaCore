// The wait before a remote world is entered. The pumps are what guest_rules_test.cpp
// drives its two consoles with.

#include "core/play/session_pump.hpp"
#include "framework.hpp"

using mc::play::JoinWait;

TEST(a_remote_world_waits_for_the_place_and_then_for_the_ground)
{
    JoinWait wait;
    CHECK(!wait.step(false, true, 0));
    CHECK(!wait.step(false, true, 60000));  // no time limit on being placed
    CHECK(!wait.step(true, false, 60000));
    CHECK(wait.step(true, true, 60001));
}

TEST(the_ground_is_waited_for_only_so_long)
{
    JoinWait wait;
    CHECK(!wait.step(true, false, 1000));
    CHECK(!wait.step(true, false, 1000 + JoinWait::kGroundGraceMs));
    CHECK(wait.step(true, false, 1001 + JoinWait::kGroundGraceMs));
    // The next world has a wait of its own.
    wait.reset();
    CHECK(!wait.step(true, false, 100000));
}
