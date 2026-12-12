// A guest's fog follows the ground it has been sent.

#include "core/render/guest_fog.hpp"
#include "framework.hpp"

using mc::render::GuestFog;

TEST(a_guests_fog_stops_one_ring_short_until_everything_is_there)
{
    GuestFog fog;
    CHECK_EQ(fog.step(10, 6, 0.016f), 5.0f);  // the first frame does not fade
    fog.reset();
    CHECK_EQ(fog.step(10, 10, 0.016f), 10.0f);
    fog.reset();
    CHECK_EQ(fog.step(10, -1, 0.016f), 2.0f);  // nothing yet: not a wall of fog
    fog.reset();
    CHECK_EQ(fog.step(1, 0, 0.016f), 1.0f);  // and never past what is sent
}

TEST(a_guests_fog_eases_and_closes_in_faster_than_it_opens)
{
    GuestFog fog;
    fog.step(10, 5, 0.016f);  // 4
    const float opened = fog.step(10, 10, 0.1f) - 4.0f;
    CHECK(opened > 0.0f && opened < 6.0f);
    fog.reset();
    fog.step(10, 10, 0.016f);  // 10
    const float closed = 10.0f - fog.step(10, 5, 0.1f);
    CHECK(closed > opened);
    for (int i = 0; i < 600; ++i) {
        fog.step(10, 5, 0.016f);
    }
    const float settled = fog.step(10, 5, 0.016f);
    CHECK(settled > 3.99f && settled < 4.01f);
}
