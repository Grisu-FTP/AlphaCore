// The camera's matrices: where things land on the screen, and what a hurt or a
// walking player does to that.

#include "framework.hpp"

#include "core/play/view_matrix.hpp"
#include "core/util/frustum.hpp"

#include <cmath>

using namespace mc;

namespace {

Vec3 apply(const Mat4& m, Vec3 p)
{
    return {m.m[0][0] * p.x + m.m[0][1] * p.y + m.m[0][2] * p.z + m.m[0][3],
            m.m[1][0] * p.x + m.m[1][1] * p.y + m.m[1][2] * p.z + m.m[1][3],
            m.m[2][0] * p.x + m.m[2][1] * p.y + m.m[2][2] * p.z + m.m[2][3]};
}

bool near(float a, float b, float tolerance = 1.0e-4f)
{
    return std::fabs(a - b) <= tolerance;
}

}  // namespace

TEST(yaw_zero_looks_south_with_west_on_the_right)
{
    const Mat4 view = play::lookView({0.0f, 0.0f, 0.0f}, 0.0f, 0.0f);
    const Vec3 south = apply(view, {0.0f, 0.0f, 5.0f});
    CHECK(near(south.x, 0.0f) && near(south.y, 0.0f) && near(south.z, -5.0f));
    CHECK(apply(view, {-3.0f, 0.0f, 5.0f}).x > 0.0f);
    // Positive pitch looks down, so what is level rises on the screen.
    const Mat4 down = play::lookView({0.0f, 0.0f, 0.0f}, 0.0f, 30.0f);
    CHECK(apply(down, {0.0f, 0.0f, 5.0f}).y > 0.0f);
}

TEST(a_still_unhurt_camera_has_no_effects)
{
    const Mat4 effect = play::cameraEffects(play::Camera{});
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            CHECK(effect.m[r][c] == (r == c ? 1.0f : 0.0f));
        }
    }
}

TEST(the_bob_sways_dips_and_rolls_as_the_jar_does)
{
    // Half a stride in: sin = 1, cos = 0, so all sway and roll and no dip.
    const Mat4 side = play::bobCameraEffect(0.5f, 0.1f, 0.0f);
    CHECK(near(side.m[0][3], 0.05f));
    CHECK(near(side.m[1][3], 0.0f));
    CHECK(near(side.m[1][0], std::sin(0.3f * 3.14159265f / 180.0f), 1.0e-5f));
    // On the foot: no sway, the whole dip, and the pitch of cos(0.2).
    const Mat4 foot = play::bobCameraEffect(1.0f, 0.1f, 0.0f);
    CHECK(near(foot.m[0][3], 0.0f));
    CHECK(near(foot.m[1][3], -0.1f));
    CHECK(near(foot.m[2][1],
               std::sin(std::cos(0.2f) * 0.5f * 3.14159265f / 180.0f), 1.0e-5f));
    // The tilt is a plain pitch on top.
    CHECK(near(play::bobCameraEffect(0.5f, 0.0f, 10.0f).m[2][1],
               std::sin(10.0f * 3.14159265f / 180.0f)));
}

TEST(the_hurt_lean_is_outside_the_bob)
{
    play::Camera camera;
    camera.hurtRoll = 8.0f;
    camera.hurtYaw = 40.0f;
    camera.bobWalk = 0.3f;
    camera.bobAmplitude = 0.1f;
    camera.bobTilt = 2.0f;
    const Mat4 both = play::cameraEffects(camera);
    const Mat4 wanted = play::multiply(play::hurtCameraEffect(0.0f, 8.0f, 40.0f),
                                       play::bobCameraEffect(0.3f, 0.1f, 2.0f));
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            CHECK(near(both.m[r][c], wanted.m[r][c], 1.0e-6f));
        }
    }
    // A death rolls the view whether or not a hit still leans it.
    play::Camera dead;
    dead.deathRoll = 20.0f;
    CHECK(near(play::cameraEffects(dead).m[0][0], std::cos(20.0f * 3.14159265f / 180.0f)));
}

TEST(the_far_plane_reaches_the_corner_column)
{
    // Looking along the diagonal of an eight-chunk square, its corner is drawn.
    const int chunks = 8;
    Frustum frustum;
    const Mat4 view = play::lookView({8.0f, 0.0f, 8.0f}, -45.0f, 0.0f);
    frustum.setFromViewProjection(
        play::multiply(play::perspective(70.0f, 16.0f / 9.0f, 0.05f, play::farPlaneFor(chunks)),
                       view),
        ClipRange::NegativeOneToOne);
    const float corner = float((chunks + 1) * 16) - 0.5f;
    const Vec3 p{corner, 0.0f, corner};
    CHECK(frustum.testBox(p, p));
}
